#include "art.h"

#include <JPEGDEC.h>
#include <esp_heap_caps.h>

#include <atomic>
#include <mutex>
#include <new>

#include "fetch.h"

// Background colors the covers lie on; the rounded corners are blended into
// them beforehand, so drawing them costs nothing.
static const uint32_t kBgPage = 0x141518;
static const uint32_t kBgCard = 0x212328;
static const uint32_t kBgSleep = 0x0B0C0E;

static const int kThumbCount = 64;

struct Thumb {
  String url;
  int size = 0;
  uint8_t status = 0;  // 0 = free, 1 = ready, 2 = failed
  uint16_t* pixels = nullptr;
  lv_image_dsc_t dsc;
};

struct MainArt {
  uint16_t* large = nullptr;
  uint16_t* small = nullptr;
  lv_image_dsc_t dscLarge;
  lv_image_dsc_t dscSmall;
};

static std::mutex g_mutex;
static TaskHandle_t g_task = nullptr;
static std::atomic<uint32_t> g_version{1};

// Main cover in two buffers: one on screen, one to work in.
static MainArt g_main[2];
static String g_mainUrl;
static bool g_mainDirty = false;
static bool g_mainValid = false;
static int g_front = 0;
static int g_shown = 0;

static Thumb g_thumbs[kThumbCount];
static std::vector<ArtWish> g_wishes;

static JPEGDEC* g_jpeg = nullptr;

static void* bigAlloc(size_t bytes) {
  void* p = heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p != nullptr ? p : heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_8BIT);
}

static void initDsc(lv_image_dsc_t& dsc, uint16_t* pixels, int size) {
  memset(&dsc, 0, sizeof(dsc));
  dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc.header.cf = LV_COLOR_FORMAT_RGB565;
  dsc.header.w = size;
  dsc.header.h = size;
  dsc.header.stride = size * 2;
  dsc.data_size = (uint32_t)size * size * 2;
  dsc.data = (const uint8_t*)pixels;
}

// ---------------------------------------------------------------------------
// Downloading
// ---------------------------------------------------------------------------

static bool download(const String& url, MemorySink& sink) {
  return fetchUrl(url, sink, 5000) == HTTP_CODE_OK && !sink.overflow && sink.length > 100;
}

// ---------------------------------------------------------------------------
// Decoding and shrinking
// ---------------------------------------------------------------------------

struct Canvas {
  uint16_t* pixels = nullptr;
  int width = 0;
  int height = 0;
};

static int onJpegBlock(JPEGDRAW* d) {
  Canvas* c = (Canvas*)d->pUser;
  int w = d->iWidthUsed < d->iWidth ? d->iWidthUsed : d->iWidth;
  if (d->x + w > c->width) w = c->width - d->x;
  if (w <= 0) return 1;
  for (int row = 0; row < d->iHeight; row++) {
    int y = d->y + row;
    if (y >= c->height) break;
    memcpy(c->pixels + (size_t)y * c->width + d->x, d->pPixels + (size_t)row * d->iWidth, (size_t)w * 2);
  }
  return 1;
}

/// Decodes a JPEG, already shrunk to just above target. Release with heap_caps_free.
static bool decode(MemorySink& file, int target, Canvas& out) {
  if (g_jpeg == nullptr || !g_jpeg->openRAM(file.data, (int)file.length, onJpegBlock)) return false;
  int w = g_jpeg->getWidth();
  int h = g_jpeg->getHeight();
  int side = w < h ? w : h;
  int options = 0;
  int divide = 1;
  if (g_jpeg->getJPEGType() == JPEG_MODE_PROGRESSIVE || side / 8 >= target) {
    options = JPEG_SCALE_EIGHTH;  // progressive: the decoder can only do 1/8
    divide = 8;
  } else if (side / 4 >= target) {
    options = JPEG_SCALE_QUARTER;
    divide = 4;
  } else if (side / 2 >= target) {
    options = JPEG_SCALE_HALF;
    divide = 2;
  }
  out.width = (w + divide - 1) / divide;
  out.height = (h + divide - 1) / divide;
  bool ok = false;
  if (out.width > 0 && out.height > 0 && (size_t)out.width * out.height <= 1200 * 1200) {
    out.pixels = (uint16_t*)bigAlloc((size_t)out.width * out.height * 2);
    if (out.pixels != nullptr) {
      memset(out.pixels, 0, (size_t)out.width * out.height * 2);
      g_jpeg->setUserPointer(&out);
      g_jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
      ok = g_jpeg->decode(0, 0, options) == 1;
    }
  }
  g_jpeg->close();
  if (!ok) {
    heap_caps_free(out.pixels);
    out.pixels = nullptr;
  }
  return ok;
}

/// Scales the center of src to size x size, averaging per pixel.
static void resample(const Canvas& src, uint16_t* dst, int size) {
  int side = src.width < src.height ? src.width : src.height;
  int ox = (src.width - side) / 2;
  int oy = (src.height - side) / 2;
  // Four samples per target pixel, in 16.16 fixed point with linear blending.
  const int64_t step = ((int64_t)side << 16) / size;
  for (int y = 0; y < size; y++) {
    for (int x = 0; x < size; x++) {
      uint32_t r = 0, g = 0, b = 0;
      for (int s = 0; s < 4; s++) {
        int64_t fx = step * x + ((s & 1) ? step * 3 / 4 : step / 4) - 32768;
        int64_t fy = step * y + ((s & 2) ? step * 3 / 4 : step / 4) - 32768;
        if (fx < 0) fx = 0;
        if (fy < 0) fy = 0;
        int x0 = (int)(fx >> 16);
        int y0 = (int)(fy >> 16);
        if (x0 > side - 1) x0 = side - 1;
        if (y0 > side - 1) y0 = side - 1;
        int x1 = x0 + 1 < side ? x0 + 1 : x0;
        int y1 = y0 + 1 < side ? y0 + 1 : y0;
        uint32_t wx = (uint32_t)(fx & 0xFFFF) >> 12;  // 0-15
        uint32_t wy = (uint32_t)(fy & 0xFFFF) >> 12;
        const uint16_t* a = src.pixels + (size_t)(oy + y0) * src.width + ox;
        const uint16_t* c = src.pixels + (size_t)(oy + y1) * src.width + ox;
        const uint16_t p[4] = {a[x0], a[x1], c[x0], c[x1]};
        const uint32_t k[4] = {(16 - wx) * (16 - wy), wx * (16 - wy), (16 - wx) * wy, wx * wy};
        for (int i = 0; i < 4; i++) {
          r += (p[i] >> 11) * k[i];
          g += ((p[i] >> 5) & 63) * k[i];
          b += (p[i] & 31) * k[i];
        }
      }
      dst[y * size + x] = (uint16_t)(((r + 512) >> 10) << 11 | ((g + 512) >> 10) << 5 | ((b + 512) >> 10));
    }
  }
}

/// Blends the four corners into the background, with a soft edge.
static void roundCorners(uint16_t* px, int size, int radius, uint32_t bg) {
  const int br = (bg >> 19) & 31, bgn = (bg >> 10) & 63, bb = (bg >> 3) & 31;
  for (int y = 0; y < radius; y++) {
    for (int x = 0; x < radius; x++) {
      float dx = radius - x - 0.5f;
      float dy = radius - y - 0.5f;
      float cover = radius - sqrtf(dx * dx + dy * dy) + 0.5f;
      if (cover >= 1.0f) continue;
      int a = cover <= 0.0f ? 0 : (int)(cover * 32.0f);
      const int xs[2] = {x, size - 1 - x};
      const int ys[2] = {y, size - 1 - y};
      for (int i = 0; i < 4; i++) {
        uint16_t& p = px[ys[i >> 1] * size + xs[i & 1]];
        int r = ((p >> 11) * a + br * (32 - a)) >> 5;
        int g = (((p >> 5) & 63) * a + bgn * (32 - a)) >> 5;
        int b = ((p & 31) * a + bb * (32 - a)) >> 5;
        p = (uint16_t)(r << 11 | g << 5 | b);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Task
// ---------------------------------------------------------------------------

static void loadMain(const String& url) {
  int back;
  // Wait until the screen has taken over the previous cover, so we never write
  // to a buffer that is being shown.
  for (int i = 0; i < 100; i++) {
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      if (g_shown == g_front || !g_mainValid) break;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    back = 1 - g_shown;
  }
  bool ok = false;
  if (url.length() > 0) {
    MemorySink file;
    Canvas canvas;
    if (download(url, file) && decode(file, kArtMain, canvas)) {
      resample(canvas, g_main[back].large, kArtMain);
      heap_caps_free(canvas.pixels);
      Canvas large;
      large.pixels = g_main[back].large;
      large.width = large.height = kArtMain;
      resample(large, g_main[back].small, kArtSmall);
      roundCorners(g_main[back].large, kArtMain, 16, kBgPage);
      roundCorners(g_main[back].small, kArtSmall, 6, kBgSleep);
      ok = true;
    } else {
      Serial.println("Cover not loaded: " + url);
    }
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_mainDirty) return;  // the track has changed again in the meantime
  g_mainValid = ok;
  if (ok) g_front = back;
  g_version++;
}

static Thumb* findThumb(const String& url, int size) {
  for (int i = 0; i < kThumbCount; i++) {
    if (g_thumbs[i].status != 0 && g_thumbs[i].size == size && g_thumbs[i].url == url) return &g_thumbs[i];
  }
  return nullptr;
}

/// Finds a free slot, or a cover that nobody needs any more.
static Thumb* freeThumb() {
  for (int i = 0; i < kThumbCount; i++) {
    if (g_thumbs[i].status == 0) return &g_thumbs[i];
  }
  for (int i = 0; i < kThumbCount; i++) {
    bool needed = false;
    for (size_t w = 0; w < g_wishes.size() && !needed; w++) {
      needed = g_wishes[w].size == g_thumbs[i].size && g_wishes[w].url == g_thumbs[i].url;
    }
    if (!needed) return &g_thumbs[i];
  }
  return nullptr;
}

static bool loadNextThumb() {
  ArtWish wish;
  Thumb* slot = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (size_t i = 0; i < g_wishes.size(); i++) {
      if (g_wishes[i].url.length() == 0 || findThumb(g_wishes[i].url, g_wishes[i].size) != nullptr) continue;
      slot = freeThumb();
      if (slot == nullptr) return false;
      wish = g_wishes[i];
      slot->status = 0;
      break;
    }
  }
  if (slot == nullptr) return false;
  MemorySink file;
  Canvas canvas;
  bool ok = download(wish.url, file) && decode(file, wish.size, canvas);
  if (ok) {
    resample(canvas, slot->pixels, wish.size);
    heap_caps_free(canvas.pixels);
    roundCorners(slot->pixels, wish.size, 6, kBgCard);
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  slot->url = wish.url;
  slot->size = wish.size;
  initDsc(slot->dsc, slot->pixels, wish.size);
  slot->status = ok ? 1 : 2;
  if (ok) g_version++;
  return true;
}

static void artTask(void*) {
  while (true) {
    if (WiFi.status() == WL_CONNECTED) {
      String url;
      bool dirty = false;
      {
        std::lock_guard<std::mutex> lock(g_mutex);
        dirty = g_mainDirty;
        g_mainDirty = false;
        url = g_mainUrl;
      }
      if (dirty) {
        loadMain(url);
        continue;
      }
      if (loadNextThumb()) {
        vTaskDelay(1);
        continue;
      }
    }
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
  }
}

void artBegin() {
  void* mem = bigAlloc(sizeof(JPEGDEC));
  if (mem != nullptr) g_jpeg = new (mem) JPEGDEC();
  for (int i = 0; i < 2; i++) {
    g_main[i].large = (uint16_t*)bigAlloc(kArtMain * kArtMain * 2);
    g_main[i].small = (uint16_t*)bigAlloc(kArtSmall * kArtSmall * 2);
    if (g_main[i].large == nullptr || g_main[i].small == nullptr) return;
    initDsc(g_main[i].dscLarge, g_main[i].large, kArtMain);
    initDsc(g_main[i].dscSmall, g_main[i].small, kArtSmall);
  }
  for (int i = 0; i < kThumbCount; i++) {
    g_thumbs[i].pixels = (uint16_t*)bigAlloc(kArtThumb * kArtThumb * 2);
    if (g_thumbs[i].pixels == nullptr) return;
  }
  // Lower priority than the Sonos task: control comes before pictures.
  xTaskCreatePinnedToCore(artTask, "covers", 12288, nullptr, 1, &g_task, 0);
}

void artSetMain(const String& url) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (url == g_mainUrl && (g_mainDirty || g_mainValid)) return;
    g_mainUrl = url;
    g_mainDirty = true;
  }
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

void artSetThumbs(const std::vector<ArtWish>& wishes) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_wishes = wishes;
  }
  if (g_task != nullptr) xTaskNotifyGive(g_task);
}

uint32_t artVersion() { return g_version; }

void artMain(const lv_image_dsc_t** large, const lv_image_dsc_t** small) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_shown = g_front;
  *large = g_mainValid ? &g_main[g_front].dscLarge : nullptr;
  *small = g_mainValid ? &g_main[g_front].dscSmall : nullptr;
}

const lv_image_dsc_t* artThumb(const String& url, int size) {
  if (url.length() == 0) return nullptr;
  std::lock_guard<std::mutex> lock(g_mutex);
  Thumb* t = findThumb(url, size);
  return (t != nullptr && t->status == 1) ? &t->dsc : nullptr;
}
