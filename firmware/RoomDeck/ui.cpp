#include "ui.h"

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <WiFi.h>
#include <lvgl.h>
#include <time.h>

#include <vector>

#include "art.h"
#include "config.h"
#include "display_init.h"
#include "lang.h"
#include "lights.h"
#include "smartlife.h"
#include "sonos_app.h"
#include "nas.h"
#include "faults.h"
#include "sonos_icons.h"
#include "update.h"

LV_FONT_DECLARE(font_jost_64)
LV_FONT_DECLARE(font_jost_22)
LV_FONT_DECLARE(font_jost_18)
LV_FONT_DECLARE(font_sans_14b)
LV_FONT_DECLARE(font_sans_14)
LV_FONT_DECLARE(font_sans_12)
LV_FONT_DECLARE(font_mono_12)

using app::Page;

#define VERSION "21"
// The updater recognizes this program and its version by this mark.
static const char kMark[] = "ROOMDECK-FIRMWARE:" VERSION;

// Colors of the design.
static constexpr uint32_t C_PRIMARY = 0xF97316;
static constexpr uint32_t C_ON_PRIMARY = 0x141518;
static constexpr uint32_t C_PRIMARY_DIM = 0x7D451B;  // orange border at 40%
static constexpr uint32_t C_NAV_ACTIVE = 0x2C231E;
static constexpr uint32_t C_BG = 0x141518;
static constexpr uint32_t C_LOW = 0x1A1C20;
static constexpr uint32_t C_CARD = 0x212328;
static constexpr uint32_t C_HIGH = 0x2A2D33;
static constexpr uint32_t C_HIGHEST = 0x343840;
static constexpr uint32_t C_TEXT = 0xF3F4F6;
static constexpr uint32_t C_MUTED = 0x9CA3AF;
static constexpr uint32_t C_BORDER = 0x2E3138;
// Round buttons. The screen has few dark shades (RGB565): a dark circle on a
// dark background gets no soft edge and looks angular.
static constexpr uint32_t C_BUTTON = 0x454B57;
static constexpr uint32_t C_BUTTON_DOWN = 0x646C7A;
static constexpr uint32_t C_BUTTON_ON = 0xF97316;  // on: same orange as play
static constexpr uint32_t C_ERROR = 0xF87171;
static constexpr uint32_t C_OK = 0x4ADE80;
static constexpr uint32_t C_SLEEP = 0x0B0C0E;

static constexpr int kNavW = 116;
static constexpr int kPages = 8;

static lv_obj_t* g_pages[kPages];
static lv_obj_t* g_navButtons[kPages];
static lv_obj_t* g_navIcons[kPages];
static lv_obj_t* g_navLabels[kPages];
static lv_obj_t* g_sleep = nullptr;
static lv_obj_t* g_toast = nullptr;
static uint32_t g_toastUntil = 0;
static Page g_page = Page::Now;

// Now Playing
static lv_obj_t *g_npArt, *g_npArtIcon, *g_npGroup, *g_npTitle, *g_npArtist, *g_npSeek, *g_npPos, *g_npDur;
static lv_obj_t *g_npShuffle, *g_npPrev, *g_npPlay, *g_npNext, *g_npRepeat, *g_npRepeatOne, *g_npVol, *g_npVolText, *g_npMute;
static lv_obj_t *g_npTimer, *g_npTimerText;
// On-screen keyboard
static lv_obj_t *g_kbPanel, *g_kbTitle, *g_kbText, *g_kbKeys;
static String g_kbValue;
static size_t g_kbMin = 1;
static void (*g_kbDone)(const String& value) = nullptr;
// Wifi (panel on top of Settings)
static lv_obj_t *g_wiPanel, *g_wiStatus, *g_wiList;
static String g_wiChosen;
static lv_obj_t *g_muNas, *g_muPill;
// NAS (panel on top of Music)
static constexpr int kNasRow = 54;   // height per row
static constexpr int kNasPool = 6;   // this many rows really exist
struct NasRow {
  int index = -1;
  lv_obj_t *card, *image, *symbol, *title, *sub, *button;
};
struct NasLevel {
  String where;
  String title;
  nas::ListPtr list;
  int scroll = 0;
};
static lv_obj_t *g_naPanel, *g_naTitle, *g_naBack, *g_naSearch, *g_naAz, *g_naActions, *g_naList, *g_naSpace, *g_naNote,
    *g_naRetry, *g_azPanel;
static NasRow g_naRows[kNasPool];
static std::vector<NasLevel> g_naPath;
static std::vector<ArtWish> g_naWishes(kNasPool);
static bool g_naWishesDirty = false;
static int g_naAsked = -1;  // offset of the piece that is on its way
// Alarms (panels on top of Rooms)
static lv_obj_t *g_waPanel, *g_waList;
static String g_waArmed;  // alarm waiting for the second tap to be deleted
static uint32_t g_waArmedAt = 0;
static lv_obj_t *g_nwPanel, *g_nwHour, *g_nwMinute, *g_nwDays[7], *g_nwDayText[7], *g_nwRoom, *g_nwMusic, *g_nwVol,
    *g_nwVolText, *g_nwRepeat;
static int g_nwH = 7, g_nwM = 0;
static bool g_nwDay[7] = {true, true, true, true, true, false, false};  // Monday first
static String g_nwRoomUuid;
static String g_nwMusicId;  // SQ:n, empty = Sonos chime
// Picker for room or music
struct Choice {
  String id;
  String name;
};
static lv_obj_t *g_piPanel, *g_piTitle, *g_piList;
static std::vector<Choice> g_piChoices;
static String* g_piTarget = nullptr;
// Sleep timer (panel on top of Now Playing)
static const int kTimerChoices[] = {15, 30, 45, 60, 90, 120};
static lv_obj_t *g_tiPanel, *g_tiHint, *g_tiOff, *g_tiOffText;
// Lights (the panels lie on top of the page)
struct LampCard {
  String id;
  lv_obj_t *card, *icon, *name, *status, *slider;
  lv_obj_t* swatch;    // button with the current color
  lv_obj_t* moves[3];  // signs on the buttons up, stop and down
};
static std::vector<LampCard> g_lampCards;
struct LampRow {
  String id;
  lv_obj_t *name, *status, *shown;
};
static std::vector<LampRow> g_lampRows;
static lv_obj_t *g_laList, *g_lsPanel, *g_lsStatus, *g_lsList, *g_lsHub, *g_lsHubName, *g_lsHubStatus;
static String g_lsChosen;  // light whose name or category is being chosen
static lv_obj_t *g_laNav, *g_laRooms, *g_laTitle, *g_ldPanel, *g_ldTitle, *g_ldName, *g_ldChips;
static String g_laGroup;       // category shown, empty = everything
static String g_laRoomsFor = "?", g_ldChipsFor = "?";  // what the buttons were built for
static std::vector<String> g_laGroups, g_ldGroups;
// These are always there to choose; your own categories come in addition.
static const char* const kGroups[] = {"Living room", "Kitchen", "TV room", "Bedroom", "Bathroom", "Garden"};
static lv_obj_t *g_slPanel, *g_slText, *g_slStart, *g_slPaper, *g_slCode;
static smartlife::Stage g_slStage = smartlife::Stage::Idle;
static lv_obj_t *g_lcPanel, *g_lcTitle, *g_lcValue, *g_lcSlider;
static String g_lcLamp;  // light whose color is being chosen
static const int kHues[] = {lights::kNoHue, 0, 20, 45, 80, 120, 160, 185, 210, 240, 275, 320};
static const int kHueCount = sizeof(kHues) / sizeof(kHues[0]);
static lv_obj_t* g_lcSwatches[kHueCount];

// Rooms: one card per group
struct GroupCard {
  String uuid;
  lv_obj_t *card, *icon, *name, *status;
};
static std::vector<GroupCard> g_groupCards;
static lv_obj_t *g_kmCount, *g_kmList;
// Volume
struct VolumeCard {
  String uuid;
  lv_obj_t *card, *slider, *value, *mute;
};
static std::vector<VolumeCard> g_volCards;
static lv_obj_t *g_voValue, *g_voGroup, *g_voSlider, *g_voMute, *g_voList;
// Music
static lv_obj_t *g_muGroup, *g_muList;
static std::vector<lv_obj_t*> g_muArt;
static std::vector<ArtWish> g_muWishes;
// Queue
static lv_obj_t *g_quCount, *g_quClear, *g_quClearText, *g_quList;
static std::vector<lv_obj_t*> g_quArt;
static std::vector<ArtWish> g_quWishes;
static uint32_t g_clearArmed = 0;
static uint32_t g_updateArmed = 0;
// Groups
struct RoomTile {
  String uuid;
  lv_obj_t *card, *box, *check, *status;
};
static std::vector<RoomTile> g_roomTiles;
static std::vector<std::vector<String>> g_grTargets;  // the rooms per quick choice
static std::vector<lv_obj_t*> g_grChipObjs;           // the button per quick choice
static std::vector<std::vector<String>> g_saved;      // quick groups saved by the user
static bool g_chipsStale = true;
static uint32_t g_forgetArmed = 0;
static const size_t kMaxSaved = 8;
static std::vector<String> g_grSelection;             // ticked rooms
static bool g_grEdited = false;                       // ticked but not applied yet
static lv_obj_t *g_grHint, *g_grSplit, *g_grSplitText, *g_grApply, *g_grApplyText, *g_grChips, *g_grList;
static lv_obj_t *g_grSave, *g_grSaveText;
// Settings
static lv_obj_t *g_seBrightText, *g_seWifi, *g_seIp, *g_seServer, *g_seVersion, *g_seFaults, *g_seUpdate, *g_seLanguage, *g_seKeyboard, *g_seOff, *g_seSpeakers, *g_seBass, *g_seBassText, *g_seTreble,
    *g_seTrebleText, *g_seLoud;
static int g_brightness = 75;
static bool g_autoDim = true;
static bool g_saver = true;
// Screensaver
static lv_obj_t *g_slClock, *g_slDate, *g_slGroup, *g_slArt, *g_slTitle, *g_slArtist;
static lv_obj_t* g_dot = nullptr;  // shows where the board feels your finger
static bool g_showDot = false;
static bool g_asleep = false;
static const int kOffMinutes[] = {1, 2, 5, 10, 30, 0};  // choices for screen off without music, 0 = never
static int g_offMinutes = 2;
static bool g_dark = false;       // backlight off because nothing plays
static uint32_t g_musicAt = 0;    // last moment we saw music playing
static bool g_swallow = false;
static int g_light = -1;

static uint32_t g_seenNow = 0, g_seenLamps = 0, g_seenRooms = 0, g_seenVolume = 0, g_seenQueue = 0, g_seenMusic = 0, g_seenSound = 0,
                g_seenMsg = 0, g_seenLink = 0, g_seenArt = 0, g_seenAlarms = 0,
                g_seenWifi = 0, g_seenNas = 0;

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------

/// Only changes a label when the text differs; saves redrawing.
static void setText(lv_obj_t* label, const String& text) {
  if (strcmp(lv_label_get_text(label), text.c_str()) != 0) lv_label_set_text(label, text.c_str());
}

static void setHidden(lv_obj_t* obj, bool hidden) {
  if (lv_obj_is_hidden(obj) != hidden) lv_obj_set_hidden(obj, hidden);
}

static void setSlider(lv_obj_t* slider, int value) {
  // Never adjust while a finger is on it.
  if (lv_obj_has_state(slider, LV_STATE_PRESSED)) return;
  if (lv_slider_get_value(slider) != value) lv_slider_set_value(slider, value, LV_ANIM_OFF);
}

static lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_scrollable(o, false);
  return o;
}

static lv_obj_t* fill(lv_obj_t* o, uint32_t color, int radius) {
  lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  return o;
}

static void border(lv_obj_t* o, uint32_t color) {
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, lv_color_hex(color), 0);
}

static lv_obj_t* card(lv_obj_t* parent, int x, int y, int w, int h, uint32_t bg = C_CARD, uint32_t edge = C_BORDER) {
  lv_obj_t* o = fill(box(parent, x, y, w, h), bg, 12);
  border(o, edge);
  return o;
}

/// Makes an area tappable, with a lighter color while pressed.
/// Inside a scrolling list only on release, otherwise scrolling starts something.
static void tappable(lv_obj_t* o, uint32_t pressed, lv_event_cb_t cb, intptr_t data = 0) {
  lv_obj_set_clickable(o, true);
  lv_obj_set_style_bg_color(o, lv_color_hex(pressed), LV_STATE_PRESSED);
  lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, (void*)data);
}

/// Button outside a list: responds at first touch, up to margin pixels next to
/// what you see. A finger is much wider than an icon.
static void instant(lv_obj_t* o, uint32_t pressed, int margin, lv_event_cb_t cb, intptr_t data = 0) {
  lv_obj_set_clickable(o, true);
  lv_obj_set_ext_click_area(o, margin);
  lv_obj_set_style_bg_color(o, lv_color_hex(pressed), LV_STATE_PRESSED);
  lv_obj_add_event_cb(o, cb, LV_EVENT_PRESSED, (void*)data);
}

static lv_obj_t* text(lv_obj_t* parent, int x, int y, int w, const lv_font_t* font, uint32_t color,
                      const char* value = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_pos(l, x, y);
  if (w > 0) {
    lv_obj_set_size(l, w, lv_font_get_line_height(font));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  }
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_label_set_text(l, value);
  return l;
}

static lv_obj_t* icon(lv_obj_t* parent, const lv_image_dsc_t* src, uint32_t color) {
  lv_obj_t* i = lv_image_create(parent);
  sonos_icon_set(i, src, lv_color_hex(color));
  return i;
}

static void setIconColor(lv_obj_t* i, uint32_t color) {
  if (!lv_color_eq(lv_obj_get_style_image_recolor(i, LV_PART_MAIN), lv_color_hex(color)))
    lv_obj_set_style_image_recolor(i, lv_color_hex(color), 0);
}

/// Round button inside a list (margin < 0) or outside (margin = extra touch area).
static lv_obj_t* roundButton(lv_obj_t* parent, int x, int y, int size, const lv_image_dsc_t* src, uint32_t bg,
                             uint32_t pressed, uint32_t color, int margin, lv_event_cb_t cb, intptr_t data = 0) {
  lv_obj_t* b = fill(box(parent, x, y, size, size), bg, LV_RADIUS_CIRCLE);
  if (margin >= 0) {
    instant(b, pressed, margin, cb, data);
  } else {
    tappable(b, pressed, cb, data);
    lv_obj_set_ext_click_area(b, -margin);
  }
  lv_obj_center(icon(b, src, color));
  return b;
}

static lv_obj_t* slider(lv_obj_t* parent, int x, int y, int w, int lo, int hi, lv_event_cb_t cb) {
  lv_obj_t* s = lv_slider_create(parent);
  lv_obj_remove_style_all(s);
  lv_obj_set_pos(s, x, y);
  lv_obj_set_size(s, w, 8);
  lv_slider_set_range(s, lo, hi);
  lv_obj_set_ext_click_area(s, 18);
  lv_obj_set_style_radius(s, 4, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_HIGHEST), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(s, 4, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_PRIMARY), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_PRIMARY), LV_PART_KNOB);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_pad_all(s, 7, LV_PART_KNOB);
  lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(s, cb, LV_EVENT_RELEASED, nullptr);
  // The last position also counts when the finger ends next to the slider.
  lv_obj_add_event_cb(s, cb, LV_EVENT_PRESS_LOST, nullptr);
  // A list below must not take over the drag as scrolling.
  lv_obj_remove_flag(s, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER));
  return s;
}

static lv_obj_t* toggle(lv_obj_t* parent, int x, int y, int w, int h, lv_event_cb_t cb, intptr_t data = 0) {
  lv_obj_t* s = lv_switch_create(parent);
  lv_obj_remove_style_all(s);
  lv_obj_set_pos(s, x, y);
  lv_obj_set_size(s, w, h);
  lv_obj_set_ext_click_area(s, 10);
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_HIGHEST), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_PRIMARY), (lv_style_selector_t)LV_PART_INDICATOR | (lv_style_selector_t)LV_STATE_CHECKED);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, (lv_style_selector_t)LV_PART_INDICATOR | (lv_style_selector_t)LV_STATE_CHECKED);
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_MUTED), LV_PART_KNOB);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_ON_PRIMARY), (lv_style_selector_t)LV_PART_KNOB | (lv_style_selector_t)LV_STATE_CHECKED);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_pad_all(s, -2, LV_PART_KNOB);
  lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, (void*)data);
  return s;
}

static void setToggle(lv_obj_t* s, bool on) {
  if (lv_obj_has_state(s, LV_STATE_CHECKED) == on) return;
  if (on) lv_obj_add_state(s, LV_STATE_CHECKED);
  else lv_obj_remove_state(s, LV_STATE_CHECKED);
}

/// True when a slider was released.
static bool isRelease(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  return code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST;
}

// ---- Gliding on after a swipe ----
// The momentum of LVGL counts in whole pixels per picture and therefore stops
// fast and jerky. Here a list goes on at the speed of the finger and slows down
// smoothly, by the clock, so also evenly when a picture takes longer.

struct ScrollPoint {
  uint32_t at;
  int y;
};
static const int kTrack = 8;
static ScrollPoint g_track[kTrack];  // last positions under the finger, newest first
static int g_trackCount = 0;
static lv_obj_t* g_glideList = nullptr;   // list that is gliding
static lv_obj_t* g_caughtList = nullptr;  // list that was just stopped with a finger
static int g_glideFrom = 0, g_glideAt = 0;
static float g_glideBy = 0;

static void glideStep(void* var, int32_t p) {
  lv_obj_t* list = (lv_obj_t*)var;
  // Something else moved the list: do not work against it.
  if (lv_obj_get_scroll_y(list) != g_glideAt) {
    lv_anim_delete(list, glideStep);
    return;
  }
  float left = 1.0f - p / 1024.0f;
  int target = g_glideFrom + (int)lroundf(g_glideBy * (1.0f - left * left * left));
  int last = g_glideAt + std::max(0, (int)lv_obj_get_scroll_bottom(list));
  g_glideAt = constrain(target, 0, last);
  lv_obj_scroll_to_y(list, g_glideAt, LV_ANIM_OFF);
  if (g_glideAt != target) lv_anim_delete(list, glideStep);  // at the edge
}

/// True when something covers the list, such as a message.
static bool isCovered(lv_obj_t* list, const lv_area_t& area) {
  auto overlaps = [&](lv_obj_t* parent, int from) {
    for (int i = from; i < (int)lv_obj_get_child_count(parent); i++) {
      lv_obj_t* o = lv_obj_get_child(parent, i);
      lv_area_t a;
      lv_obj_get_coords(o, &a);
      bool apart = a.x1 > area.x2 || a.x2 < area.x1 || a.y1 > area.y2 || a.y2 < area.y1;
      if (!lv_obj_is_hidden(o) && !apart) return true;
    }
    return false;
  };
  for (lv_obj_t* o = list; lv_obj_get_parent(o) != nullptr; o = lv_obj_get_parent(o)) {
    if (overlaps(lv_obj_get_parent(o), lv_obj_get_index(o) + 1)) return true;
  }
  return overlaps(lv_layer_top(), 0);
}

/// Lets the display shift the picture instead of redrawing the whole list.
static void onListMoved(lv_event_t* e) {
  static lv_obj_t* last = nullptr;
  static int lastY = 0;
  lv_obj_t* list = lv_event_get_current_target_obj(e);
  if (lv_event_get_target_obj(e) != list) return;
  int y = lv_obj_get_scroll_y(list);
  lv_area_t area;
  lv_obj_get_coords(list, &area);
  if (list == last && !isCovered(list, area)) displayShift(area, y - lastY);
  last = list;
  lastY = y;
}

static void onListScroll(lv_event_t* e) {
  lv_obj_t* list = lv_event_get_current_target_obj(e);
  if (lv_event_get_target_obj(e) != list || list == g_glideList) return;
  if (lv_event_get_code(e) == LV_EVENT_SCROLL_BEGIN) g_trackCount = 0;
  memmove(g_track + 1, g_track, sizeof(g_track) - sizeof(g_track[0]));
  g_track[0] = {millis(), (int)lv_obj_get_scroll_y(list)};
  g_trackCount = std::min(g_trackCount + 1, kTrack);
}

/// The finger lets go of a scrolling list.
static void onListThrow(lv_event_t* e) {
  lv_obj_t* list = lv_event_get_current_target_obj(e);
  // When the finger stood still first, the list stays where it is.
  if (lv_event_get_target_obj(e) != list || g_trackCount < 2 || millis() - g_track[0].at > 60) return;
  int first = 1;
  while (first + 1 < g_trackCount && g_track[0].at - g_track[first + 1].at <= 80) first++;
  uint32_t time = g_track[0].at - g_track[first].at;
  if (time < 8) return;
  float speed = constrain((float)(g_track[0].y - g_track[first].y) / time, -4.0f, 4.0f);  // pixels per ms
  if (fabsf(speed) < 0.1f) return;
  int duration = 450 + (int)(fabsf(speed) * 150);
  lv_anim_delete(list, glideStep);
  g_glideList = list;
  g_glideFrom = g_glideAt = lv_obj_get_scroll_y(list);
  g_glideBy = speed * duration / 3;  // this way the glide starts exactly as fast as the finger
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, list);
  lv_anim_set_duration(&a, duration);
  lv_anim_set_values(&a, 0, 1024);
  lv_anim_set_exec_cb(&a, glideStep);
  lv_anim_set_completed_cb(&a, [](lv_anim_t*) { g_glideList = nullptr; });
  lv_anim_set_deleted_cb(&a, [](lv_anim_t*) { g_glideList = nullptr; });
  lv_anim_start(&a);
}

static bool isInside(lv_obj_t* o, const lv_obj_t* list) {
  while (o != nullptr && o != list) o = lv_obj_get_parent(o);
  return o != nullptr;
}

/// A touch stops a gliding list and then operates nothing in that list.
static void onTouch(lv_event_t* e) {
  lv_indev_t* indev = (lv_indev_t*)lv_event_get_current_target(e);
  lv_obj_t* touched = (lv_obj_t*)lv_event_get_param(e);
  if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
    if (g_caughtList != nullptr && isInside(touched, g_caughtList)) lv_indev_stop_processing(indev);
    return;
  }
  g_caughtList = g_glideList;
  if (g_glideList == nullptr) return;
  lv_anim_delete(g_glideList, glideStep);
  bool direct = lv_obj_check_type(touched, &lv_slider_class) || lv_obj_check_type(touched, &lv_switch_class);
  if (direct && isInside(touched, g_caughtList)) lv_indev_wait_release(indev);
}

/// True while a finger scrolls the list or it is still gliding.
static bool isMoving(lv_obj_t* list) { return list == g_glideList || lv_obj_is_scrolling(list); }

/// List that scrolls vertically, without bouncing at the edges.
static lv_obj_t* scrollList(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* o = box(parent, x, y, w, h);
  lv_obj_set_scrollable(o, true);
  lv_obj_set_scroll_elastic(o, false);
  lv_obj_set_scroll_momentum(o, false);  // we do the gliding ourselves
  lv_obj_add_event_cb(o, onListMoved, LV_EVENT_SCROLL, nullptr);  // before all others
  lv_obj_add_event_cb(o, onListScroll, LV_EVENT_SCROLL_BEGIN, nullptr);
  lv_obj_add_event_cb(o, onListScroll, LV_EVENT_SCROLL, nullptr);
  lv_obj_add_event_cb(o, onListThrow, LV_EVENT_SCROLL_THROW_BEGIN, nullptr);
  lv_obj_set_scroll_dir(o, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_set_style_width(o, 3, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(o, 2, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(o, lv_color_hex(0x6B7280), LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_SCROLLBAR);
  return o;
}

static void emptyNote(lv_obj_t* list, const char* message) {
  lv_obj_t* l = text(list, 0, 70, 0, &font_sans_14, C_MUTED, message);
  lv_obj_set_width(l, lv_pct(100));
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

static lv_obj_t* artBox(lv_obj_t* parent, int x, int y, int size, const lv_image_dsc_t* placeholder) {
  lv_obj_t* b = fill(box(parent, x, y, size, size), C_HIGH, 6);
  lv_obj_center(icon(b, placeholder, 0x6B7280));
  lv_obj_t* img = lv_image_create(b);
  lv_obj_set_pos(img, 0, 0);
  lv_obj_set_hidden(img, true);
  return img;
}

static void showArt(lv_obj_t* img, const lv_image_dsc_t* src) {
  if (src != nullptr && lv_image_get_src(img) != src) lv_image_set_src(img, src);
  setHidden(img, src == nullptr);
}

static String percent(int v) { return String(v) + "%"; }

static String joinDot(const String& a, const String& b) {
  if (a.length() == 0) return b;
  if (b.length() == 0) return a;
  return a + " \xE2\x80\xA2 " + b;
}

// ---------------------------------------------------------------------------
// Navigation
// ---------------------------------------------------------------------------

static void applyThumbWishes() {
  if (!lv_obj_is_hidden(g_naPanel)) artSetThumbs(g_naWishes);
  else if (g_page == Page::Music) artSetThumbs(g_muWishes);
  else if (g_page == Page::Queue) artSetThumbs(g_quWishes);
}

static void showPage(Page page) {
  setHidden(g_tiPanel, true);
  setHidden(g_waPanel, true);
  setHidden(g_nwPanel, true);
  setHidden(g_piPanel, true);
  setHidden(g_naPanel, true);
  setHidden(g_azPanel, true);
  setHidden(g_lsPanel, true);
  setHidden(g_lcPanel, true);
  setHidden(g_ldPanel, true);
  if (!lv_obj_is_hidden(g_slPanel)) {
    smartlife::cancel();
    setHidden(g_slPanel, true);
  }
  setHidden(g_wiPanel, true);
  setHidden(g_kbPanel, true);
  if (page != Page::Groups && g_grEdited) {
    g_grEdited = false;  // ticks that were not applied are dropped
    g_seenRooms = 0;
  }
  g_page = page;
  for (int i = 0; i < kPages; i++) {
    bool on = i == (int)page;
    setHidden(g_pages[i], !on);
    lv_obj_set_style_bg_opa(g_navButtons[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    setIconColor(g_navIcons[i], on ? C_PRIMARY : C_MUTED);
    lv_obj_set_style_text_color(g_navLabels[i], lv_color_hex(on ? C_PRIMARY : C_MUTED), 0);
  }
  setHidden(g_laNav, page != Page::Lights);  // there the categories are on the left instead of the menu
  app::setPage(page);
  applyThumbWishes();
}

static void onNav(lv_event_t* e) { showPage((Page)(intptr_t)lv_event_get_user_data(e)); }

static void buildNav(lv_obj_t* screen) {
  static const lv_image_dsc_t* icons[kPages] = {
      &sonos_icon_now_playing_22, &sonos_icon_rooms_22,  &sonos_icon_library_22,  &sonos_icon_queue_22,
      &sonos_icon_volume_22,      &sonos_icon_groups_22, &sonos_icon_lamp_22,
      &sonos_icon_settings_22};
  static const char* names[kPages] = {"Now Playing", "Rooms", "Music", "Queue", "Volume", "Groups", "Lights",
                                       "Settings"};
  lv_obj_t* nav = fill(box(screen, 0, 0, kNavW, kDisplayHeight), C_LOW, 0);
  lv_obj_set_style_border_width(nav, 1, 0);
  lv_obj_set_style_border_side(nav, LV_BORDER_SIDE_RIGHT, 0);
  lv_obj_set_style_border_color(nav, lv_color_hex(C_BORDER), 0);
  for (int i = 0; i < kPages; i++) {
    lv_obj_t* b = box(nav, 4, 5 + i * 33, kNavW - 9, 31);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_NAV_ACTIVE), 0);
    lv_obj_set_clickable(b, true);
    lv_obj_set_ext_click_area(b, 2);
    // Respond at first touch, not on release.
    lv_obj_add_event_cb(b, onNav, LV_EVENT_PRESSED, (void*)(intptr_t)i);
    g_navButtons[i] = b;
    g_navIcons[i] = icon(b, icons[i], C_MUTED);
    lv_obj_align(g_navIcons[i], LV_ALIGN_LEFT_MID, 4, 0);
    g_navLabels[i] = text(b, 0, 0, 0, &font_sans_12, C_MUTED, tr(names[i]));
    lv_obj_align(g_navLabels[i], LV_ALIGN_LEFT_MID, 32, 0);
  }
}

static lv_obj_t* addPage(lv_obj_t* screen, Page page, const char* title) {
  lv_obj_t* p = fill(box(screen, kNavW, 0, kDisplayWidth - kNavW, kDisplayHeight), C_BG, 0);
  lv_obj_set_hidden(p, true);
  g_pages[(int)page] = p;
  if (title != nullptr) text(p, 12, 10, 0, &font_jost_22, C_TEXT, title);
  return p;
}

/// Panel over the right side of the screen, with a close button.
static lv_obj_t* addPanel(lv_obj_t* screen, const char* title, lv_event_cb_t close) {
  lv_obj_t* p = fill(box(screen, kNavW, 0, kDisplayWidth - kNavW, kDisplayHeight), C_BG, 0);
  lv_obj_set_clickable(p, true);  // keeps touches away from what lies below
  lv_obj_set_hidden(p, true);
  text(p, 12, 10, 0, &font_jost_22, C_TEXT, title);
  roundButton(p, 314, 9, 38, &sonos_icon_close, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 12, close);
  return p;
}

/// Opens or closes a panel. The same touch must not operate anything that
/// appears because of it.
static void showPanel(lv_obj_t* panel, bool open) {
  setHidden(panel, !open);
  lv_indev_wait_release(lv_indev_active());
}

/// Pill-shaped button or label at the top right.
static lv_obj_t* headerPill(lv_obj_t* page, int w, uint32_t bg, bool edge) {
  lv_obj_t* b = fill(box(page, kDisplayWidth - kNavW - 12 - w, 11, w, 28), bg, 14);
  if (edge) border(b, C_BORDER);
  return b;
}

// ---------------------------------------------------------------------------
// On-screen keyboard
// ---------------------------------------------------------------------------

static const char* const kLayoutNames[3] = {"QWERTY", "AZERTY", "QWERTZ"};
static int g_layout = 0;

// The three rows of letters per layout; the last row always has seven.
static const char* const kLetters[3][3] = {
    {"qwertyuiop", "asdfghjkl'", "zxcvbnm"},
    {"azertyuiop", "qsdfghjklm", "wxcvbn'"},
    {"qwertzuiop", "asdfghjkl'", "yxcvbnm"},
};
static const char* const kSigns[5] = {"!\"#$%&'()*", "+,-./:;<=>", "?@[\\]^_`{|", "}~\xC3\xA9\xC3\xA8\xC3\xAB\xC3\xA7\xC3\xBC"};
static const int kKeyBack = 38;  // position of the delete key
static const int kKeyOk = 43;

enum class Keys : uint8_t { Lower, Upper, Signs };
static Keys g_keys = Keys::Lower;
static char g_keyText[44][8];          // text per key
static const char* g_keyMap[44 + 5];   // the same keys, with line breaks, for LVGL

/// Prepares the texts of all keys.
static const char* const* keyMap() {
  int key = 0, at = 0;
  auto put = [&](const char* label, size_t length) {
    if (length > 7) length = 7;
    memcpy(g_keyText[key], label, length);
    g_keyText[key][length] = 0;
    g_keyMap[at++] = g_keyText[key++];
  };
  // A row of single characters; a character can be longer than one byte.
  auto row = [&](const char* chars) {
    while (*chars != 0) {
      size_t n = 1;
      while ((chars[n] & 0xC0) == 0x80) n++;
      char one[8];
      memcpy(one, chars, n);
      if (g_keys == Keys::Upper && n == 1) one[0] = (char)toupper(one[0]);
      put(one, n);
      chars += n;
    }
  };
  bool signs = g_keys == Keys::Signs;
  row(signs ? kSigns[0] : "1234567890");
  g_keyMap[at++] = "\n";
  for (int i = 0; i < 2; i++) {
    row(signs ? kSigns[i + 1] : kLetters[g_layout][i]);
    g_keyMap[at++] = "\n";
  }
  put(g_keys == Keys::Lower ? "ABC" : "abc", 3);
  row(signs ? kSigns[3] : kLetters[g_layout][2]);
  put(tr("Del"), strlen(tr("Del")));
  g_keyMap[at++] = "\n";
  put(signs ? "123" : "#+=", 3);
  put(".", 1);
  put(tr("space"), strlen(tr("space")));
  put("-", 1);
  put("OK", 2);
  g_keyMap[at] = "";
  return g_keyMap;
}

static void showKeys(Keys keys) {
  g_keys = keys;
  lv_buttonmatrix_set_map(g_kbKeys, keyMap());
  // Only Del may repeat while held.
  lv_buttonmatrix_set_button_ctrl_all(g_kbKeys, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
  for (int i = 0; i < 30; i++) lv_buttonmatrix_set_button_width(g_kbKeys, i, 2);
  for (int i = 30; i <= kKeyBack; i++) lv_buttonmatrix_set_button_width(g_kbKeys, i, i == 30 || i == kKeyBack ? 3 : 2);
  static const int widths[5] = {4, 2, 8, 2, 4};
  for (int i = 0; i < 5; i++) lv_buttonmatrix_set_button_width(g_kbKeys, kKeyBack + 1 + i, widths[i]);
  lv_buttonmatrix_clear_button_ctrl(g_kbKeys, kKeyBack, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
  lv_buttonmatrix_set_button_ctrl(g_kbKeys, kKeyOk, LV_BUTTONMATRIX_CTRL_CHECKED);  // OK in orange
}

/// Shows what was typed; the end of it when the text is long.
static void showTyped() {
  const char* s = g_kbValue.c_str();
  lv_point_t size;
  while (*s != 0) {
    lv_text_get_size(&size, s, &font_sans_14b, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x < 370) break;
    do s++;
    while ((*s & 0xC0) == 0x80);
  }
  setText(g_kbText, String(s) + "|");
}

static void onKey(lv_event_t*) {
  uint32_t id = lv_buttonmatrix_get_selected_button(g_kbKeys);
  if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
  String key = lv_buttonmatrix_get_button_text(g_kbKeys, id);
  if (key == "ABC") return showKeys(Keys::Upper);
  if (key == "abc" || key == "123") return showKeys(Keys::Lower);
  if (key == "#+=") return showKeys(Keys::Signs);
  if (key == "OK") {
    if (g_kbValue.length() < g_kbMin) {
      setText(g_kbTitle, trf("Too short: at least %s characters", String((int)g_kbMin)));
      lv_obj_set_style_text_color(g_kbTitle, lv_color_hex(C_ERROR), 0);
      return;
    }
    String value = g_kbValue;
    g_kbValue = "";
    showPanel(g_kbPanel, false);
    if (g_kbDone != nullptr) g_kbDone(value);
    return;
  }
  if ((int)id == kKeyBack) {
    int n = (int)g_kbValue.length();
    while (n > 0 && ((uint8_t)g_kbValue[n - 1] & 0xC0) == 0x80) n--;
    if (n > 0) g_kbValue.remove(n - 1);
  } else if (g_kbValue.length() < 63) {
    g_kbValue += (int)id == kKeyBack + 3 ? String(" ") : key;
  }
  showTyped();
}

/// Asks for a text. done only gets it on OK, from minimum characters.
static void askText(const String& title, const String& value, size_t minimum, void (*done)(const String&)) {
  g_kbValue = value;
  g_kbMin = minimum;
  g_kbDone = done;
  setText(g_kbTitle, title);
  lv_obj_set_style_text_color(g_kbTitle, lv_color_hex(C_MUTED), 0);
  showKeys(Keys::Lower);
  showTyped();
  setHidden(g_toast, true);
  showPanel(g_kbPanel, true);
}

static void buildKeyboard(lv_obj_t* screen) {
  g_kbPanel = fill(box(screen, 0, 0, kDisplayWidth, kDisplayHeight), C_BG, 0);
  lv_obj_set_clickable(g_kbPanel, true);
  lv_obj_set_hidden(g_kbPanel, true);
  lv_obj_t* field = card(g_kbPanel, 6, 6, 414, 46, C_LOW, C_PRIMARY_DIM);
  g_kbTitle = text(field, 12, 6, 390, &font_sans_12, C_MUTED);
  g_kbText = text(field, 12, 23, 390, &font_sans_14b, C_TEXT);
  roundButton(g_kbPanel, 431, 9, 40, &sonos_icon_close, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 8, [](lv_event_t*) {
    g_kbValue = "";
    showPanel(g_kbPanel, false);
  });
  g_kbKeys = lv_buttonmatrix_create(g_kbPanel);
  lv_obj_remove_style_all(g_kbKeys);
  lv_obj_set_pos(g_kbKeys, 0, 55);
  lv_obj_set_size(g_kbKeys, kDisplayWidth, 217);
  lv_obj_set_style_pad_all(g_kbKeys, 4, 0);
  lv_obj_set_style_pad_gap(g_kbKeys, 4, 0);
  const lv_style_selector_t down = (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_PRESSED;
  const lv_style_selector_t ok = (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_CHECKED;
  lv_obj_set_style_radius(g_kbKeys, 8, LV_PART_ITEMS);
  lv_obj_set_style_bg_opa(g_kbKeys, LV_OPA_COVER, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(g_kbKeys, lv_color_hex(C_HIGHEST), LV_PART_ITEMS);
  lv_obj_set_style_text_font(g_kbKeys, &font_sans_14b, LV_PART_ITEMS);
  lv_obj_set_style_text_color(g_kbKeys, lv_color_hex(C_TEXT), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(g_kbKeys, lv_color_hex(C_PRIMARY), ok);
  lv_obj_set_style_text_color(g_kbKeys, lv_color_hex(C_ON_PRIMARY), ok);
  lv_obj_set_style_bg_color(g_kbKeys, lv_color_hex(C_BUTTON_DOWN), down);
  showKeys(Keys::Lower);
  lv_obj_add_event_cb(g_kbKeys, onKey, LV_EVENT_VALUE_CHANGED, nullptr);
}

// ---------------------------------------------------------------------------
// Now Playing
// ---------------------------------------------------------------------------

static void onSeek(lv_event_t* e) {
  int v = lv_slider_get_value(g_npSeek);
  setText(g_npPos, sonos::formatClock(v));
  if (isRelease(e)) app::seek(v);
}

static void onGroupVolume(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target_obj(e);
  app::setGroupVolume(lv_slider_get_value(s));
}

static void onMute(lv_event_t*) { app::toggleGroupMute(); }

/// Remaining minutes of the sleep timer, rounded up. 0 = off.
static int timerMinutes() {
  app::Lock lock;
  const app::State& s = app::state();
  if (s.sleepLeft <= 0) return 0;
  int left = s.sleepLeft - (int)((millis() - s.sleepAt) / 1000);
  return left > 0 ? (left + 59) / 60 : 0;
}

static void updateTimer();

/// Opens or closes the sleep timer panel.
static void showTimerPanel(bool open) {
  updateTimer();
  showPanel(g_tiPanel, open);
}

static void onTimerChoice(lv_event_t* e) {
  app::setSleepTimer((int)(intptr_t)lv_event_get_user_data(e));
  showTimerPanel(false);
}

static void buildTimerPanel(lv_obj_t* screen) {
  g_tiPanel = addPanel(screen, tr("Sleep timer"), [](lv_event_t*) { showTimerPanel(false); });
  g_tiHint = text(g_tiPanel, 12, 42, 290, &font_sans_12, C_MUTED);
  for (int i = 0; i < 6; i++) {
    lv_obj_t* c = card(g_tiPanel, 12 + (i % 3) * 116, 66 + (i / 3) * 74, 108, 66);
    instant(c, C_HIGHEST, 4, onTimerChoice, kTimerChoices[i]);
    lv_obj_t* n = text(c, 0, 9, 106, &font_jost_22, C_TEXT, String(kTimerChoices[i]).c_str());
    lv_obj_t* m = text(c, 0, 39, 106, &font_sans_12, C_MUTED, tr("minutes"));
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
  }
  g_tiOff = card(g_tiPanel, 12, 216, 340, 44);
  instant(g_tiOff, C_HIGHEST, 4, onTimerChoice, 0);
  g_tiOffText = text(g_tiOff, 0, 0, 0, &font_sans_14b, C_TEXT, tr("Turn timer off"));
  lv_obj_center(g_tiOffText);
}

/// Speaker, or speaker with a slash when muted.
static void showMuted(lv_obj_t* button, bool muted) {
  lv_obj_t* i = lv_obj_get_child(button, 0);
  const lv_image_dsc_t* want = muted ? &sonos_icon_volume_off : &sonos_icon_volume;
  if (lv_image_get_src(i) != want) lv_image_set_src(i, want);
  setIconColor(i, muted ? C_ON_PRIMARY : C_TEXT);
  lv_obj_set_style_bg_color(button, lv_color_hex(muted ? C_BUTTON_ON : C_BUTTON), 0);
}

static void buildNow(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Now, nullptr);
  lv_obj_t* frame = fill(box(p, 12, 12, kArtMain, kArtMain), C_CARD, 16);
  g_npArtIcon = icon(frame, &sonos_icon_music, 0x6B7280);
  lv_obj_center(g_npArtIcon);
  g_npArt = lv_image_create(frame);
  lv_obj_set_pos(g_npArt, 0, 0);
  lv_obj_set_hidden(g_npArt, true);

  // Right of the cover: room, title and artist.
  const int x = 138, w = 214;
  lv_obj_t* pill = fill(box(p, x, 12, w, 28), C_CARD, 14);
  border(pill, C_BORDER);
  instant(pill, C_HIGH, 10, onNav, (intptr_t)Page::Rooms);
  lv_obj_align(icon(pill, &sonos_icon_groups_18, C_PRIMARY), LV_ALIGN_LEFT_MID, 7, 0);
  g_npGroup = text(pill, 28, 6, w - 37, &font_sans_12, C_TEXT);
  g_npTimer = roundButton(p, 318, 9, 34, &sonos_icon_moon_18, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 10,
                          [](lv_event_t*) { showTimerPanel(true); });
  g_npTimerText = text(g_npTimer, 32, 10, 0, &font_mono_12, C_ON_PRIMARY);
  g_npTitle = text(p, x, 58, w, &font_jost_22, C_TEXT);
  g_npArtist = text(p, x, 92, w, &font_sans_14, C_MUTED);

  // Below, over the full width: time, buttons and volume.
  g_npPos = text(p, 12, 131, 44, &font_mono_12, C_MUTED);
  g_npSeek = slider(p, 66, 134, 232, 0, 100, onSeek);
  g_npDur = text(p, 308, 131, 44, &font_mono_12, C_MUTED);
  lv_obj_set_style_text_align(g_npDur, LV_TEXT_ALIGN_RIGHT, 0);

  g_npShuffle = roundButton(p, 20, 169, 38, &sonos_icon_shuffle, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 14,
                            [](lv_event_t*) { app::toggleShuffle(); });
  g_npPrev = roundButton(p, 86, 167, 42, &sonos_icon_previous, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 14,
                         [](lv_event_t*) { app::previous(); });
  g_npPlay = roundButton(p, 156, 162, 52, &sonos_icon_play_28, C_PRIMARY, 0xFB923C, C_ON_PRIMARY, 14,
                         [](lv_event_t*) { app::playPause(); });
  g_npNext = roundButton(p, 236, 167, 42, &sonos_icon_next, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 14,
                         [](lv_event_t*) { app::next(); });
  g_npRepeat = roundButton(p, 306, 169, 38, &sonos_icon_repeat, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 14,
                           [](lv_event_t*) { app::nextRepeat(); });
  g_npRepeatOne = text(g_npRepeat, 16, 12, 0, &font_mono_12, C_ON_PRIMARY, "1");
  lv_obj_set_hidden(g_npRepeatOne, true);
  // The time bar wins where its touch area meets that of the buttons below.
  lv_obj_set_ext_click_area(g_npSeek, 11);
  lv_obj_move_foreground(g_npSeek);

  lv_obj_t* vol = card(p, 12, 223, 340, 42);
  g_npMute = roundButton(vol, 4, 3, 34, &sonos_icon_volume, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 6, onMute);
  g_npVol = slider(vol, 58, 16, 212, 0, 100, onGroupVolume);
  g_npVolText = text(vol, 288, 13, 40, &font_mono_12, C_PRIMARY);
  lv_obj_set_style_text_align(g_npVolText, LV_TEXT_ALIGN_RIGHT, 0);
}

/// A button that does nothing now gets a gray icon. The circle itself stays the
/// same: a darker circle looks angular on this screen.
static void setEnabled(lv_obj_t* button, bool on) {
  lv_obj_t* symbol = lv_obj_get_child(button, 0);
  lv_opa_t opa = on ? LV_OPA_COVER : LV_OPA_40;
  if (lv_obj_get_style_opa(symbol, LV_PART_MAIN) != opa) lv_obj_set_style_opa(symbol, opa, 0);
  if (lv_obj_is_clickable(button) != on) lv_obj_set_clickable(button, on);
}

/// Makes the room button as wide as its text, up to the sleep timer.
static void setGroupPill(const String& name) {
  lv_point_t size;
  lv_text_get_size(&size, name.c_str(), &font_sans_12, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  int room = lv_obj_get_style_x(g_npTimer, LV_PART_MAIN) - 138 - 12 - 37;
  int w = size.x + 2 < room ? size.x + 2 : room;
  if (lv_obj_get_style_width(g_npGroup, LV_PART_MAIN) != w) {
    lv_obj_set_width(g_npGroup, w);
    lv_obj_set_width(lv_obj_get_parent(g_npGroup), w + 37);
  }
  setText(g_npGroup, name);
}

/// Button and panel of the sleep timer; counts down by itself.
static void updateTimer() {
  int left = timerMinutes();
  static int shown = -1;
  if (left == shown) return;
  shown = left;
  bool on = left > 0;
  // Off: round button with a moon. On: orange, with the remaining minutes.
  int w = on ? (left > 99 ? 66 : 58) : 34;
  lv_obj_set_width(g_npTimer, w);
  lv_obj_set_x(g_npTimer, 352 - w);
  lv_obj_set_style_bg_color(g_npTimer, lv_color_hex(on ? C_BUTTON_ON : C_BUTTON), 0);
  lv_obj_t* moon = lv_obj_get_child(g_npTimer, 0);
  lv_obj_align(moon, LV_ALIGN_LEFT_MID, 8, 0);
  setIconColor(moon, on ? C_ON_PRIMARY : C_TEXT);
  setHidden(g_npTimerText, !on);
  setText(g_npTimerText, String(left));
  setGroupPill(lv_label_get_text(g_npGroup));
  setText(g_tiHint, on ? trn(left, "Music stops in 1 minute", "Music stops in %s minutes")
                       : String(tr("Stop the music after")));
  lv_obj_set_style_text_color(g_tiHint, lv_color_hex(on ? C_PRIMARY : C_MUTED), 0);
  lv_obj_set_clickable(g_tiOff, on);
  lv_obj_set_style_text_color(g_tiOffText, lv_color_hex(on ? C_TEXT : 0x6B7280), 0);
}

static void updateNow() {
  String title, artist, group;
  int duration;
  bool playing, queue;
  sonos::PlayMode mode;
  {
    app::Lock lock;
    const app::State& s = app::state();
    if (!s.wifi) {
      title = tr("No wifi");
      artist = s.wifiName.length() ? trf("Connecting to %s", s.wifiName) : String(tr("Choose your network in Settings"));
    } else if (!s.sonos) {
      title = tr("One moment");
      artist = tr("Looking for speakers");
    } else {
      title = s.title.length() ? s.title : String(tr(s.playing ? "Unknown track" : "No music"));
      artist = joinDot(s.artist, s.album);
    }
    group = s.groupName.length() ? s.groupName : String(tr("No speaker"));
    duration = s.duration;
    playing = s.playing;
    mode = s.playMode;
    // Sonos does not always give a duration for tracks from the NAS, so a queue
    // without a duration is not a live station.
    queue = s.fromQueue || duration > 0;
  }
  bool timed = duration > 0;
  setText(g_npTitle, title);
  setText(g_npArtist, artist);
  setGroupPill(group);
  setText(g_slTitle, title);
  setText(g_slArtist, artist);
  setText(g_slGroup, group);
  lv_obj_t* playIcon = lv_obj_get_child(g_npPlay, 0);
  const lv_image_dsc_t* want = playing ? &sonos_icon_pause_28 : &sonos_icon_play_28;
  if (lv_image_get_src(playIcon) != want) lv_image_set_src(playIcon, want);
  setIconColor(lv_obj_get_child(g_npShuffle, 0), mode.shuffle ? C_ON_PRIMARY : C_TEXT);
  lv_obj_set_style_bg_color(g_npShuffle, lv_color_hex(mode.shuffle ? C_BUTTON_ON : C_BUTTON), 0);
  bool repeat = mode.repeat != sonos::LoopMode::Off;
  setIconColor(lv_obj_get_child(g_npRepeat, 0), repeat ? C_ON_PRIMARY : C_TEXT);
  lv_obj_set_style_bg_color(g_npRepeat, lv_color_hex(repeat ? C_BUTTON_ON : C_BUTTON), 0);
  setHidden(g_npRepeatOne, mode.repeat != sonos::LoopMode::One);
  // A live station has no previous/next; without a duration there is no time bar.
  setEnabled(g_npPrev, queue);
  setEnabled(g_npNext, queue);
  setEnabled(g_npShuffle, queue);
  setEnabled(g_npRepeat, queue);
  setHidden(g_npSeek, !timed);
  setText(g_npDur, timed ? sonos::formatClock(duration) : String(""));
  if (timed && lv_slider_get_max_value(g_npSeek) != duration) lv_slider_set_range(g_npSeek, 0, duration);
}

/// Runs on by itself between two readings, so the bar does not jump.
static void updateProgress() {
  int pos, duration;
  bool playing, queue;
  {
    app::Lock lock;
    const app::State& s = app::state();
    duration = s.duration;
    playing = s.playing;
    queue = s.fromQueue;
    pos = s.position + (playing ? (int)((millis() - s.positionAt) / 1000) : 0);
  }
  if (duration <= 0) {
    setText(g_npPos, queue ? sonos::formatClock(pos) : String(playing ? "Live" : ""));
    return;
  }
  if (pos > duration) pos = duration;
  if (pos < 0) pos = 0;
  if (lv_obj_has_state(g_npSeek, LV_STATE_PRESSED)) return;
  setSlider(g_npSeek, pos);
  setText(g_npPos, sonos::formatClock(pos));
}

// ---------------------------------------------------------------------------
// Rooms
// ---------------------------------------------------------------------------

/// Tap a card: control that group and go to Now Playing.
static void onGroupOpen(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (i >= g_groupCards.size()) return;
  app::selectGroup(g_groupCards[i].uuid);
  showPage(Page::Now);
}

/// Tap the group icon: add or remove rooms.
static void onGroupEdit(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (i >= g_groupCards.size()) return;
  app::selectGroup(g_groupCards[i].uuid);
  showPage(Page::Groups);
}

static void showAlarms(bool open);

static void buildRooms(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Rooms, tr("Rooms"));
  g_kmCount = text(p, 98, 19, 80, &font_sans_12, C_MUTED);
  roundButton(p, 196, 8, 34, &sonos_icon_alarm_18, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 9,
              [](lv_event_t*) { showAlarms(true); });
  lv_obj_t* stop = headerPill(p, 108, C_CARD, true);
  instant(stop, C_HIGHEST, 11, [](lv_event_t*) { app::stopAll(); });
  lv_obj_center(text(stop, 0, 0, 0, &font_sans_12, C_TEXT, tr("Stop all")));
  g_kmList = scrollList(p, 12, 50, 348, 222);
  emptyNote(g_kmList, tr("Looking for speakers"));
}

/// One card per group, like the system view in the Sonos app.
static void updateRooms() {
  std::vector<app::Group> groups;
  int rooms;
  String title;
  bool playing;
  {
    app::Lock lock;
    const app::State& s = app::state();
    groups = s.groups;
    rooms = (int)s.rooms.size();
    title = s.title;
    playing = s.playing;
  }
  if (groups.empty()) return;
  bool rebuild = groups.size() != g_groupCards.size();
  for (size_t i = 0; !rebuild && i < groups.size(); i++) rebuild = g_groupCards[i].uuid != groups[i].uuid;
  if (rebuild) {
    lv_obj_clean(g_kmList);
    g_groupCards.clear();
    for (size_t i = 0; i < groups.size(); i++) {
      GroupCard c;
      c.uuid = groups[i].uuid;
      c.card = card(g_kmList, 0, (int)i * 70, 340, 62);
      tappable(c.card, C_HIGH, onGroupOpen, (intptr_t)i);
      c.icon = icon(c.card, &sonos_icon_rooms, C_MUTED);
      lv_obj_align(c.icon, LV_ALIGN_LEFT_MID, 12, 0);
      c.name = text(c.card, 48, 13, 228, &font_sans_14b, C_TEXT);
      c.status = text(c.card, 48, 34, 228, &font_sans_12, C_MUTED);
      roundButton(c.card, 288, 10, 40, &sonos_icon_group_add, C_BUTTON, C_BUTTON_DOWN, C_TEXT, -11, onGroupEdit, (intptr_t)i);
      g_groupCards.push_back(c);
    }
    box(g_kmList, 0, (int)groups.size() * 70, 1, 2);  // space at the bottom
  }
  for (size_t i = 0; i < groups.size(); i++) {
    GroupCard& c = g_groupCards[i];
    const app::Group& g = groups[i];
    bool plays = g.active ? playing : g.playing;
    const String& song = g.active ? title : g.title;
    setText(c.name, g.name);
    setText(c.status, plays ? joinDot(tr("Playing"), song) : String(tr("Not playing")));
    lv_obj_set_style_text_color(c.status, lv_color_hex(plays ? C_PRIMARY : C_MUTED), 0);
    const lv_image_dsc_t* want = g.count > 1 ? &sonos_icon_groups : &sonos_icon_rooms;
    if (lv_image_get_src(c.icon) != want) lv_image_set_src(c.icon, want);
    setIconColor(c.icon, g.active ? C_PRIMARY : C_MUTED);
    lv_obj_set_style_border_color(c.card, lv_color_hex(g.active ? C_PRIMARY : C_BORDER), 0);
  }
  setText(g_kmCount, trn(rooms, "1 room", "%s rooms"));
}

// ---------------------------------------------------------------------------
// Alarms
// ---------------------------------------------------------------------------

static const char* const kDayNames[7] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};

static void showAlarms(bool open) {
  g_waArmedAt = 0;
  g_waArmed = "";
  g_seenAlarms = 0;
  showPanel(g_waPanel, open);
  app::setPage(open ? Page::Alarms : g_page);
}

/// Days in plain language. Sonos counts from Sunday: ON_135 = Monday, Wednesday, Friday.
static String daysText(const String& recurrence) {
  if (recurrence == "DAILY") return tr("Every day");
  if (recurrence == "WEEKDAYS") return tr("Mo-Fr");
  if (recurrence == "WEEKENDS") return tr("Weekend");
  if (recurrence == "ONCE") return tr("Once");
  if (!recurrence.startsWith("ON_")) return recurrence;
  String days;
  auto has = [&](int i) { return i < 7 && recurrence.indexOf((char)('0' + (i + 1) % 7), 3) >= 0; };
  for (int i = 0; i < 7; i++) {
    if (!has(i)) continue;
    if (days.length() > 0) days += " ";
    days += tr(kDayNames[i]);
    if (!has(i + 1) || !has(i + 2)) continue;
    while (has(i + 1)) i++;  // three or more days in a row: Tu-Fr
    days += String("-") + tr(kDayNames[i]);
  }
  return days;
}

/// Chosen days in the notation of Sonos.
static String chosenDays() {
  int week = 0, weekend = 0;
  for (int i = 0; i < 7; i++) (i < 5 ? week : weekend) += g_nwDay[i] ? 1 : 0;
  if (week + weekend == 0) return "ONCE";
  if (week + weekend == 7) return "DAILY";
  if (week == 5 && weekend == 0) return "WEEKDAYS";
  if (week == 0 && weekend == 2) return "WEEKENDS";
  String out = "ON_";
  for (int d = 0; d < 7; d++) {
    if (g_nwDay[(d + 6) % 7]) out += String(d);
  }
  return out;
}

static String alarmAt(size_t i) {
  app::Lock lock;
  const std::vector<app::Alarm>& a = app::state().alarms;
  return i < a.size() ? a[i].id : String();
}

static void onAlarmToggle(lv_event_t* e) {
  String id = alarmAt((size_t)(intptr_t)lv_event_get_user_data(e));
  if (id.length() > 0) app::setAlarmEnabled(id, lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

/// Deleting asks for a second tap within 3 seconds.
static void onAlarmDelete(lv_event_t* e) {
  String id = alarmAt((size_t)(intptr_t)lv_event_get_user_data(e));
  if (id.length() == 0) return;
  if (g_waArmedAt != 0 && g_waArmed == id) {
    g_waArmedAt = 0;
    g_waArmed = "";
    app::deleteAlarm(id);
  } else {
    g_waArmed = id;
    g_waArmedAt = millis() | 1;
  }
  g_seenAlarms = 0;
}

static void updateAlarms() {
  std::vector<app::Alarm> alarms;
  std::vector<app::Room> rooms;
  bool loaded;
  {
    app::Lock lock;
    alarms = app::state().alarms;
    rooms = app::state().rooms;
    loaded = app::state().alarmsLoaded;
  }
  int scroll = lv_obj_get_scroll_y(g_waList);
  lv_obj_clean(g_waList);
  for (size_t i = 0; i < alarms.size(); i++) {
    const app::Alarm& a = alarms[i];
    String room = tr("Unknown room");
    for (size_t k = 0; k < rooms.size(); k++) {
      if (rooms[k].uuid == a.roomUuid) room = rooms[k].name;
    }
    bool waiting = a.id.length() == 0;
    bool armed = !waiting && g_waArmedAt != 0 && g_waArmed == a.id;
    bool on = a.enabled && !waiting;
    lv_obj_t* c = card(g_waList, 0, (int)i * 72, 340, 64, on ? C_CARD : C_LOW, on ? C_PRIMARY_DIM : C_BORDER);
    text(c, 12, 17, 66, &font_jost_22, on ? C_TEXT : C_MUTED, a.time.c_str());
    text(c, 82, 13, 142, &font_sans_12, on ? C_PRIMARY : C_MUTED, joinDot(daysText(a.recurrence), room).c_str());
    text(c, 82, 34, 142, &font_sans_12, armed ? C_ERROR : C_MUTED,
         (armed ? String(tr("Delete? Tap again"))
                : waiting ? String(tr("Setting...")) : joinDot(percent(a.volume), a.source)).c_str());
    if (waiting) continue;
    lv_obj_t* sw = toggle(c, 234, 19, 46, 25, onAlarmToggle, (intptr_t)i);
    setToggle(sw, a.enabled);
    roundButton(c, 294, 12, 38, &sonos_icon_delete_18, armed ? C_ERROR : C_BUTTON, C_BUTTON_DOWN,
                armed ? C_ON_PRIMARY : C_ERROR, -6, onAlarmDelete, (intptr_t)i);
  }
  if (alarms.empty()) {
    emptyNote(g_waList, tr(loaded ? "No alarms yet. Tap + to add one." : "Loading alarms"));
  } else {
    box(g_waList, 0, (int)alarms.size() * 72, 1, 2);
    lv_obj_update_layout(g_waList);
    lv_obj_scroll_to_y(g_waList, scroll, LV_ANIM_OFF);
  }
}

/// Shows the chosen values in the New alarm panel.
static void updateNewAlarm() {
  char buf[4];
  snprintf(buf, sizeof(buf), "%02d", g_nwH);
  setText(g_nwHour, buf);
  snprintf(buf, sizeof(buf), "%02d", g_nwM);
  setText(g_nwMinute, buf);
  for (int i = 0; i < 7; i++) {
    lv_obj_set_style_bg_color(g_nwDays[i], lv_color_hex(g_nwDay[i] ? C_PRIMARY : C_BUTTON), 0);
    lv_obj_set_style_text_color(g_nwDayText[i], lv_color_hex(g_nwDay[i] ? C_ON_PRIMARY : C_TEXT), 0);
  }
  setText(g_nwRepeat, tr(chosenDays() == "ONCE" ? "Once" : "Every week"));
  String room, music = tr("Sonos chime");
  bool found = false;
  {
    app::Lock lock;
    const app::State& s = app::state();
    for (size_t i = 0; i < s.rooms.size(); i++) {
      if (s.rooms[i].uuid == g_nwRoomUuid) room = s.rooms[i].name;
    }
    if (room.length() == 0) {
      // Nothing chosen yet: the room you control now.
      for (size_t i = 0; i < s.rooms.size(); i++) {
        if (!s.rooms[i].coordinator) continue;
        g_nwRoomUuid = s.rooms[i].uuid;
        room = s.rooms[i].name;
      }
    }
    for (size_t i = 0; i < s.music.size(); i++) {
      if (!s.music[i].playlist || s.music[i].id != g_nwMusicId) continue;
      music = s.music[i].title;
      found = true;
    }
  }
  if (!found) g_nwMusicId = "";
  setText(g_nwRoom, room);
  setText(g_nwMusic, music);
}

/// data: 0 = hour minus, 1 = hour plus, 2 = minutes minus, 3 = minutes plus.
static void onAlarmTime(lv_event_t* e) {
  int what = (int)(intptr_t)lv_event_get_user_data(e);
  int step = what % 2 == 0 ? -1 : 1;
  if (what < 2) g_nwH = (g_nwH + step + 24) % 24;
  else g_nwM = (g_nwM + step * 5 + 60) % 60;
  updateNewAlarm();
}

static void onAlarmDay(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  g_nwDay[i] = !g_nwDay[i];
  updateNewAlarm();
}

static void onPick(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (i < g_piChoices.size() && g_piTarget != nullptr) *g_piTarget = g_piChoices[i].id;
  updateNewAlarm();
  showPanel(g_piPanel, false);
}

/// Opens the picker; the choice ends up in target.
static void openPicker(const char* title, String* target) {
  g_piTarget = target;
  setText(g_piTitle, title);
  lv_obj_clean(g_piList);
  for (size_t i = 0; i < g_piChoices.size(); i++) {
    bool on = g_piChoices[i].id == *target;
    lv_obj_t* c = card(g_piList, 0, (int)i * 50, 340, 44, C_CARD, on ? C_PRIMARY : C_BORDER);
    tappable(c, C_HIGH, onPick, (intptr_t)i);
    text(c, 14, 12, 280, &font_sans_14b, C_TEXT, g_piChoices[i].name.c_str());
    if (on) lv_obj_align(icon(c, &sonos_icon_check_18, C_PRIMARY), LV_ALIGN_RIGHT_MID, -14, 0);
  }
  box(g_piList, 0, (int)g_piChoices.size() * 50, 1, 2);
  lv_obj_scroll_to_y(g_piList, 0, LV_ANIM_OFF);
  showPanel(g_piPanel, true);
}

static void onAlarmRoom(lv_event_t*) {
  g_piChoices.clear();
  {
    app::Lock lock;
    const app::State& s = app::state();
    for (size_t i = 0; i < s.rooms.size(); i++) g_piChoices.push_back({s.rooms[i].uuid, s.rooms[i].name});
  }
  openPicker(tr("Room"), &g_nwRoomUuid);
}

static void onAlarmMusic(lv_event_t*) {
  g_piChoices.clear();
  g_piChoices.push_back({"", tr("Sonos chime")});
  {
    app::Lock lock;
    const app::State& s = app::state();
    for (size_t i = 0; i < s.music.size(); i++) {
      if (s.music[i].playlist) g_piChoices.push_back({s.music[i].id, s.music[i].title});
    }
  }
  openPicker(tr("Music"), &g_nwMusicId);
}

static void onAlarmSave(lv_event_t*) {
  updateNewAlarm();  // room or playlist may have disappeared in the meantime
  if (g_nwRoomUuid.length() == 0) return;
  sonos::SonosAlarm a;
  char buf[12];
  snprintf(buf, sizeof(buf), "%02d:%02d:00", g_nwH, g_nwM);
  a.startTime = buf;
  a.recurrence = chosenDays();
  a.roomUuid = g_nwRoomUuid;
  a.volume = lv_slider_get_value(g_nwVol);
  if (g_nwMusicId.length() > 0) {
    app::Lock lock;
    const app::State& s = app::state();
    for (size_t i = 0; i < s.music.size(); i++) {
      if (!s.music[i].playlist || s.music[i].id != g_nwMusicId) continue;
      a.programUri = s.music[i].uri;
      a.programMetaData = sonos::savedQueueMetaData(s.music[i].id, s.music[i].title);
      a.playMode = "SHUFFLE_NOREPEAT";  // otherwise you wake up with the same song every day
    }
  }
  app::createAlarm(a);
  showPanel(g_nwPanel, false);
}

static void buildAlarms(lv_obj_t* screen) {
  g_waPanel = addPanel(screen, tr("Alarms"), [](lv_event_t*) { showAlarms(false); });
  roundButton(g_waPanel, 256, 9, 38, &sonos_icon_add, C_PRIMARY, 0xFB923C, C_ON_PRIMARY, 9, [](lv_event_t*) {
    updateNewAlarm();
    showPanel(g_nwPanel, true);
  });
  g_waList = scrollList(g_waPanel, 12, 58, 348, 214);

  g_nwPanel = addPanel(screen, tr("New alarm"), [](lv_event_t*) { showPanel(g_nwPanel, false); });
  // Hour and minutes
  lv_obj_t* c = card(g_nwPanel, 12, 54, 340, 52);
  lv_obj_t** values[2] = {&g_nwHour, &g_nwMinute};
  for (int i = 0; i < 2; i++) {
    int x = i * 176;
    for (int k = 0; k < 2; k++) {
      lv_obj_t* b = roundButton(c, x + (k == 0 ? 8 : 116), 6, 38, k == 0 ? &sonos_icon_remove : &sonos_icon_add,
                                C_BUTTON, C_BUTTON_DOWN, C_TEXT, 8, onAlarmTime, i * 2 + k);
      // Holding it down keeps going.
      lv_obj_add_event_cb(b, onAlarmTime, LV_EVENT_LONG_PRESSED_REPEAT, (void*)(intptr_t)(i * 2 + k));
    }
    *values[i] = text(c, x + 56, 10, 50, &font_jost_22, C_TEXT);
    lv_obj_set_style_text_align(*values[i], LV_TEXT_ALIGN_CENTER, 0);
  }
  text(c, 166, 9, 0, &font_jost_22, C_MUTED, ":");
  // Days; no day at all = once
  for (int i = 0; i < 7; i++) {
    g_nwDays[i] = fill(box(g_nwPanel, 12 + i * 49, 114, 45, 34), C_BUTTON, 17);
    instant(g_nwDays[i], C_BUTTON_DOWN, 2, onAlarmDay, i);
    g_nwDayText[i] = text(g_nwDays[i], 0, 0, 0, &font_sans_14b, C_TEXT, tr(kDayNames[i]));
    lv_obj_center(g_nwDayText[i]);
  }
  // Room and music
  const char* labels[2] = {tr("Room"), tr("Music")};
  lv_obj_t** picks[2] = {&g_nwRoom, &g_nwMusic};
  lv_event_cb_t opens[2] = {onAlarmRoom, onAlarmMusic};
  for (int i = 0; i < 2; i++) {
    c = card(g_nwPanel, 12 + i * 174, 156, 166, 50);
    instant(c, C_HIGHEST, 3, opens[i]);
    text(c, 12, 8, 0, &font_sans_12, C_MUTED, labels[i]);
    *picks[i] = text(c, 12, 25, 122, &font_sans_14b, C_TEXT);
    lv_obj_align(icon(c, &sonos_icon_arrow_down_18, C_MUTED), LV_ALIGN_RIGHT_MID, -10, 0);
  }
  // Volume and save
  c = card(g_nwPanel, 12, 214, 206, 48);
  lv_obj_align(icon(c, &sonos_icon_volume, C_MUTED), LV_ALIGN_LEFT_MID, 8, 0);
  g_nwVol = slider(c, 46, 19, 102, 1, 100, [](lv_event_t*) {
    setText(g_nwVolText, percent(lv_slider_get_value(g_nwVol)));
  });
  lv_slider_set_value(g_nwVol, 20, LV_ANIM_OFF);
  g_nwVolText = text(c, 160, 16, 38, &font_mono_12, C_PRIMARY, "20%");
  lv_obj_t* save = fill(box(g_nwPanel, 226, 214, 126, 48), C_PRIMARY, 12);
  instant(save, 0xFB923C, 4, onAlarmSave);
  lv_obj_t* l = text(save, 0, 8, 126, &font_sans_14b, C_ON_PRIMARY, tr("Set alarm"));
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  g_nwRepeat = text(save, 0, 26, 126, &font_sans_12, C_ON_PRIMARY);
  lv_obj_set_style_text_align(g_nwRepeat, LV_TEXT_ALIGN_CENTER, 0);

  g_piPanel = addPanel(screen, "", [](lv_event_t*) { showPanel(g_piPanel, false); });
  g_piTitle = lv_obj_get_child(g_piPanel, 0);
  g_piList = scrollList(g_piPanel, 12, 58, 348, 214);
}

// ---------------------------------------------------------------------------
// Volume
// ---------------------------------------------------------------------------

static void onRoomVolume(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target_obj(e);
  for (size_t i = 0; i < g_volCards.size(); i++) {
    if (g_volCards[i].slider == s) app::setRoomVolume(g_volCards[i].uuid, lv_slider_get_value(s));
  }
}

static void onRoomMute(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (i < g_volCards.size()) app::toggleRoomMute(g_volCards[i].uuid);
}

static void onVolumeStep(lv_event_t* e) {
  int now;
  {
    app::Lock lock;
    now = app::state().groupVolume;
  }
  app::setGroupVolume(now + (int)(intptr_t)lv_event_get_user_data(e));
}

static void buildVolume(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Volume, nullptr);
  lv_obj_t* c = card(p, 10, 10, 150, 252, C_CARD, C_PRIMARY_DIM);
  lv_obj_set_style_radius(c, 20, 0);
  text(c, 12, 14, 0, &font_sans_14b, C_TEXT, tr("Group"));
  g_voValue = text(c, 88, 11, 48, &font_jost_18, C_PRIMARY);
  lv_obj_set_style_text_align(g_voValue, LV_TEXT_ALIGN_RIGHT, 0);
  g_voGroup = text(c, 12, 38, 124, &font_sans_12, C_MUTED);
  lv_obj_set_height(g_voGroup, 5 * lv_font_get_line_height(&font_sans_12));
  g_voSlider = slider(c, 20, 144, 108, 0, 100, onGroupVolume);
  lv_obj_set_height(g_voSlider, 10);
  lv_obj_set_style_radius(g_voSlider, 5, LV_PART_MAIN);
  lv_obj_set_style_radius(g_voSlider, 5, LV_PART_INDICATOR);
  roundButton(c, 8, 200, 38, &sonos_icon_remove, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 10, onVolumeStep, -5);
  roundButton(c, 102, 200, 38, &sonos_icon_add, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 10, onVolumeStep, 5);
  g_voMute = fill(box(c, 52, 200, 44, 38), C_BUTTON, 19);
  instant(g_voMute, C_BUTTON_DOWN, 3, onMute);
  lv_obj_center(icon(g_voMute, &sonos_icon_volume, C_TEXT));
  g_voList = scrollList(p, 170, 10, 190, 262);
}

static void updateVolume() {
  std::vector<app::Room> rooms;
  int volume;
  bool muted;
  String group;
  {
    app::Lock lock;
    const app::State& s = app::state();
    rooms = s.rooms;
    volume = s.groupVolume;
    muted = s.groupMuted;
    group = s.groupName;
  }
  setText(g_voValue, percent(volume));
  setText(g_voGroup, group);
  setSlider(g_voSlider, volume);
  showMuted(g_voMute, muted);
  showMuted(g_npMute, muted);
  setSlider(g_npVol, volume);
  setText(g_npVolText, percent(volume));

  bool rebuild = rooms.size() != g_volCards.size();
  for (size_t i = 0; !rebuild && i < rooms.size(); i++) rebuild = g_volCards[i].uuid != rooms[i].uuid;
  if (rebuild) {
    lv_obj_clean(g_voList);
    g_volCards.clear();
    for (size_t i = 0; i < rooms.size(); i++) {
      VolumeCard c;
      c.uuid = rooms[i].uuid;
      c.card = card(g_voList, 0, (int)i * 65, 184, 57);
      text(c.card, 54, 9, 80, &font_sans_12, C_TEXT, rooms[i].name.c_str());
      c.value = text(c.card, 136, 9, 36, &font_mono_12, C_MUTED);
      lv_obj_set_style_text_align(c.value, LV_TEXT_ALIGN_RIGHT, 0);
      c.slider = slider(c.card, 64, 36, 100, 0, 100, onRoomVolume);
      lv_obj_set_ext_click_area(c.slider, 14);
      c.mute = roundButton(c.card, 8, 9, 38, &sonos_icon_volume, C_BUTTON, C_BUTTON_DOWN, C_TEXT, -6, onRoomMute, (intptr_t)i);
      g_volCards.push_back(c);
    }
    box(g_voList, 0, (int)rooms.size() * 65, 1, 2);
  }
  for (size_t i = 0; i < rooms.size(); i++) {
    VolumeCard& c = g_volCards[i];
    int v = rooms[i].volume < 0 ? 0 : rooms[i].volume;
    setSlider(c.slider, v);
    showMuted(c.mute, rooms[i].muted);
    setText(c.value, rooms[i].volume < 0 ? String("-") : percent(v));
    lv_obj_set_style_text_color(c.value, lv_color_hex(rooms[i].active ? C_PRIMARY : C_MUTED), 0);
    lv_obj_set_style_bg_color(c.card, lv_color_hex(rooms[i].active ? C_CARD : C_LOW), 0);
  }
}

// ---------------------------------------------------------------------------
// Music
// ---------------------------------------------------------------------------

static void onMusic(lv_event_t* e) {
  app::playMusic((int)(intptr_t)lv_event_get_user_data(e));
  showPage(Page::Now);
}

static void showNas();

static void buildMusic(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Music, tr("Music"));
  lv_obj_t* open = headerPill(p, 92, C_CARD, true);
  g_muNas = open;
  lv_obj_set_style_border_color(open, lv_color_hex(C_PRIMARY), 0);
  instant(open, C_HIGHEST, 11, [](lv_event_t*) { showNas(); });
  lv_obj_center(text(open, 0, 0, 0, &font_sans_12, C_PRIMARY, tr("My NAS")));
  lv_obj_t* pill = fill(box(p, 100, 11, 148, 28), C_CARD, 14);
  g_muPill = pill;
  border(pill, C_BORDER);
  g_muGroup = text(pill, 10, 6, 128, &font_sans_12, C_MUTED);
  lv_obj_set_style_text_align(g_muGroup, LV_TEXT_ALIGN_CENTER, 0);
  g_muList = scrollList(p, 12, 50, 348, 222);
  emptyNote(g_muList, tr("Loading favorites"));
}

static void updateMusic() {
  std::vector<app::MusicItem> items;
  bool loaded;
  {
    app::Lock lock;
    items = app::state().music;
    loaded = app::state().musicLoaded;
  }
  lv_obj_clean(g_muList);
  g_muArt.clear();
  g_muWishes.clear();
  for (size_t i = 0; i < items.size(); i++) {
    lv_obj_t* c = card(g_muList, (i % 2) * 175, (int)(i / 2) * 106, 165, 98);
    tappable(c, C_HIGH, onMusic, (intptr_t)i);
    g_muArt.push_back(artBox(c, 10, 26, kArtThumb, &sonos_icon_music));
    text(c, 64, 17, 92, &font_sans_12, C_PRIMARY, tr(items[i].type));
    // The title may take two lines.
    lv_obj_t* t = text(c, 64, 33, 92, &font_sans_14b, C_TEXT, items[i].title.c_str());
    int line = lv_font_get_line_height(&font_sans_14b);
    lv_point_t size;
    lv_text_get_size(&size, items[i].title.c_str(), &font_sans_14b, 0, 0, 92, LV_TEXT_FLAG_NONE);
    int lines = size.y > line ? 2 : 1;
    lv_obj_set_height(t, lines * line);
    text(c, 64, 35 + lines * line, 92, &font_sans_12, C_MUTED, items[i].sub.c_str());
    ArtWish w;
    w.url = items[i].art;
    w.size = kArtThumb;
    g_muWishes.push_back(w);
  }
  if (items.empty()) emptyNote(g_muList, tr(loaded ? "No favorites or playlists in Sonos" : "Loading favorites"));
  else box(g_muList, 0, (int)((items.size() + 1) / 2) * 106, 1, 4);
  g_seenArt = 0;
  applyThumbWishes();
}

// ---------------------------------------------------------------------------
// Music from the NAS
//
// Lists of up to 18,000 rows: only kNasPool rows exist, which get new content
// while scrolling.
// ---------------------------------------------------------------------------

static NasLevel& nasTop() { return g_naPath.back(); }

/// Fills a row with what is at position index in the list.
static void fillNasRow(NasRow& r, int index) {
  const NasLevel& top = nasTop();
  bool exists = top.list && index >= 0 && index < top.list->total;
  r.index = exists ? index : -1;
  setHidden(r.card, !exists);
  size_t slot = (size_t)(&r - g_naRows);
  g_naWishes[slot].url = "";
  g_naWishesDirty = true;
  if (!exists) return;
  lv_obj_set_y(r.card, index * kNasRow);
  const nas::Item* item = top.list->at(index);
  if (item == nullptr) {  // this piece is still on its way
    setText(r.title, "...");
    setText(r.sub, "");
    setHidden(r.button, true);
    showArt(r.image, nullptr);
    return;
  }
  String sub;
  const lv_image_dsc_t* symbol = &sonos_icon_music_18;
  bool search = top.where.startsWith("search:");
  switch (item->kind) {
    case nas::Kind::Category:
      symbol = item->id[2] == 'T' ? &sonos_icon_artist_18 : item->id[2] == 'B' ? &sonos_icon_album_18 : &sonos_icon_music_18;
      break;
    case nas::Kind::Artist:
      symbol = &sonos_icon_artist_18;
      sub = trn(item->count, "1 album", "%s albums");
      if (search) sub = joinDot(tr("Artist"), sub);
      break;
    case nas::Kind::Album:
      symbol = &sonos_icon_album_18;
      sub = trn(item->count, "1 track", "%s tracks");
      if (!top.where.startsWith("artist:")) sub = joinDot(item->artist, sub);
      if (search) sub = joinDot(tr("Album"), sub);
      if (item->art) g_naWishes[slot].url = nas::artUrl(item->id);
      break;
    case nas::Kind::Track:
      sub = top.where.startsWith("album:") ? String(item->artist) : joinDot(item->artist, item->album);
      break;
  }
  if (lv_image_get_src(r.symbol) != symbol) lv_image_set_src(r.symbol, symbol);
  setText(r.title, item->title[0] != 0 ? item->title : tr("Untitled"));
  setText(r.sub, sub);
  lv_obj_set_y(r.title, sub.length() > 0 ? 6 : 14);
  setHidden(r.button, item->kind == nas::Kind::Category);
  const lv_image_dsc_t* action = item->kind == nas::Kind::Track ? &sonos_icon_add : &sonos_icon_play_28;
  lv_obj_t* symbolOnButton = lv_obj_get_child(r.button, 0);
  if (lv_image_get_src(symbolOnButton) != action) lv_image_set_src(symbolOnButton, action);
  const String& url = g_naWishes[slot].url;
  showArt(r.image, url.length() > 0 ? artThumb(url, kArtSmall) : nullptr);
}

/// Puts the rows under the visible part. Only touches rows that change place, or
/// all of them with force.
static void layoutNas(bool force) {
  if (g_naPath.empty()) return;
  NasLevel& top = nasTop();
  int first = lv_obj_get_scroll_y(g_naList) / kNasRow;
  if (first < 0) first = 0;
  int total = top.list ? top.list->total : 0;
  bool missing = false;
  for (int i = first; i < first + kNasPool; i++) {
    NasRow& r = g_naRows[i % kNasPool];
    if (force || r.index != (i < total ? i : -1)) fillNasRow(r, i);
    if (i < total && top.list && top.list->at(i) == nullptr) missing = true;
  }
  if (!missing) return;
  int offset = first > 90 ? first - 90 : 0;
  // Only ask again when the piece on its way does not contain this.
  if (g_naAsked >= 0 && first >= g_naAsked && first + kNasPool <= g_naAsked + 200) return;
  g_naAsked = offset;
  nas::open(top.where, offset);
}

static void onNasScroll(lv_event_t*) {
  if (g_naPath.empty()) return;
  nasTop().scroll = lv_obj_get_scroll_y(g_naList);
  layoutNas(false);
}

/// Shows the top level: title, buttons and list.
static void renderNas(const String& error) {
  NasLevel& top = nasTop();
  bool container = top.where.startsWith("artist:") || top.where.startsWith("album:");
  int total = top.list ? top.list->total : 0;
  bool sorted = (top.where == "ART" || top.where == "ALB" || top.where == "ALL") && total > 30;
  setHidden(g_naBack, g_naPath.size() < 2);
  setHidden(g_naAz, !sorted);
  setHidden(g_naActions, !container);
  int x = g_naPath.size() < 2 ? 12 : 60;
  lv_obj_set_x(g_naTitle, x);
  lv_obj_set_width(g_naTitle, (sorted ? 206 : 256) - x);
  setText(g_naTitle, top.title);
  int y = container ? 98 : 56;
  lv_obj_set_y(g_naList, y);
  lv_obj_set_height(g_naList, kDisplayHeight - y);
  lv_obj_set_y(g_naSpace, total > 0 ? total * kNasRow - 1 : 0);
  bool failed = error.length() > 0;
  setHidden(g_naNote, total > 0);
  setHidden(g_naRetry, !failed || total > 0);
  setText(g_naNote, failed ? error + ".\n" + tr("Is the music server running?")
                           : top.list ? String(tr("Nothing found")) : String(tr("Loading...")));
  lv_obj_update_layout(g_naList);
  lv_obj_scroll_to_y(g_naList, top.scroll, LV_ANIM_OFF);
  layoutNas(true);
}

static void nasEnter(const String& where, const String& title) {
  NasLevel level;
  level.where = where;
  level.title = title;
  g_naPath.push_back(level);
  g_naAsked = 0;
  renderNas("");
  nas::open(where);
}

static void onNasBack(lv_event_t*) {
  if (g_naPath.size() < 2) return;
  g_naPath.pop_back();
  g_naAsked = -1;
  renderNas("");
  if (!nasTop().list) nas::open(nasTop().where);
}

static void showNas() {
  if (g_naPath.empty()) nasEnter("0", tr("My NAS"));
  showPanel(g_naPanel, true);
  g_naWishesDirty = true;
}

static void onNasRow(lv_event_t* e) {
  const NasRow& r = g_naRows[(intptr_t)lv_event_get_user_data(e)];
  nas::ListPtr list = nasTop().list;
  const nas::Item* item = list && r.index >= 0 ? list->at(r.index) : nullptr;
  if (item == nullptr) return;
  String id = item->id, title = item->title;
  switch (item->kind) {
    case nas::Kind::Category: nasEnter(id, title); break;
    case nas::Kind::Artist: nasEnter("artist:" + id, title); break;
    case nas::Kind::Album: nasEnter("album:" + id, title); break;
    case nas::Kind::Track:
      nas::playFrom(list, r.index);
      showPage(Page::Now);
      break;
  }
}

/// Button on the right: play an artist or album, add a track to the queue.
static void onNasButton(lv_event_t* e) {
  const NasRow& r = g_naRows[(intptr_t)lv_event_get_user_data(e)];
  nas::ListPtr list = nasTop().list;
  const nas::Item* item = list && r.index >= 0 ? list->at(r.index) : nullptr;
  if (item == nullptr) return;
  if (item->kind == nas::Kind::Track) {
    nas::queueOne(list, r.index);
    return;
  }
  nas::use(String(item->kind == nas::Kind::Artist ? "artist:" : "album:") + item->id, nas::Action::Play);
  showPage(Page::Now);
}

static void onNasAction(lv_event_t* e) {
  nas::Action action = (nas::Action)(intptr_t)lv_event_get_user_data(e);
  nas::use(nasTop().where, action);
  if (action != nas::Action::Queue) showPage(Page::Now);
}

static void onNasSearch(lv_event_t*) {
  askText(tr("Search artist, album or track"), "", 2, [](const String& value) {
    // A new search replaces the previous results.
    while (g_naPath.size() > 1) g_naPath.pop_back();
    nasEnter("search:" + value, value);
  });
}

static void onNasLetter(lv_event_t* e) {
  int letter = (int)(intptr_t)lv_event_get_user_data(e);
  showPanel(g_azPanel, false);
  NasLevel& top = nasTop();
  if (!top.list) return;
  if (top.where == "ALL") {
    nas::jump(letter);
    return;
  }
  int at = 0;
  while (at < top.list->count - 1 && nas::letterOf(top.list->items[at].title) < letter) at++;
  lv_obj_scroll_to_y(g_naList, at * kNasRow, LV_ANIM_OFF);
}

static void updateNas() {
  if (g_naPath.empty()) return;
  nas::Answer a = nas::answer();
  NasLevel& top = nasTop();
  if (a.where != top.where) return;  // browsed on in the meantime
  g_naAsked = -1;
  if (a.list) top.list = a.list;
  if (a.jump >= 0) top.scroll = a.jump * kNasRow;
  if (a.error.length() > 0 && top.list) uiToast(a.error);
  renderNas(a.error);
}

/// Without an address the My NAS button disappears and the room name moves over.
static void updateServerAddress() {
  String address = nas::address();
  setText(g_seServer, address.length() > 0 ? address : String(tr("Not set")));
  setHidden(g_muNas, address.length() == 0);
  lv_obj_set_x(g_muPill, address.length() > 0 ? 100 : 204);
}

static void askServer(lv_event_t*) {
  askText(tr("Music server address (empty = off)"), nas::address(), 0, [](const String& value) {
    nas::setAddress(value);
    updateServerAddress();
    g_naPath.clear();
    if (nas::address().length() == 0) setHidden(g_naPanel, true);
    else if (!lv_obj_is_hidden(g_naPanel)) nasEnter("0", tr("My NAS"));
  });
}

static void buildNas(lv_obj_t* screen) {
  g_naPanel = addPanel(screen, "", [](lv_event_t*) {
    showPanel(g_naPanel, false);
    applyThumbWishes();
  });
  g_naTitle = lv_obj_get_child(g_naPanel, 0);
  lv_obj_set_size(g_naTitle, 100, lv_font_get_line_height(&font_jost_22));
  lv_label_set_long_mode(g_naTitle, LV_LABEL_LONG_MODE_DOTS);
  g_naBack = roundButton(g_naPanel, 12, 9, 38, &sonos_icon_back, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 10, onNasBack);
  g_naAz = fill(box(g_naPanel, 214, 9, 38, 38), C_BUTTON, LV_RADIUS_CIRCLE);
  instant(g_naAz, C_BUTTON_DOWN, 5, [](lv_event_t*) { showPanel(g_azPanel, true); });
  lv_obj_center(text(g_naAz, 0, 0, 0, &font_sans_12, C_TEXT, "A-Z"));
  g_naSearch = roundButton(g_naPanel, 264, 9, 38, &sonos_icon_search, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 5, onNasSearch);

  g_naActions = box(g_naPanel, 12, 54, 340, 38);
  const char* const names[3] = {tr("Play"), "Shuffle", tr("Add to queue")};
  for (int i = 0; i < 3; i++) {
    lv_obj_t* b = fill(box(g_naActions, i * 116, 1, 108, 34), i == 0 ? C_PRIMARY : C_CARD, 17);
    if (i > 0) border(b, C_BORDER);
    instant(b, i == 0 ? 0xFB923C : C_HIGHEST, 3, onNasAction, i);
    lv_obj_center(text(b, 0, 0, 0, &font_sans_12, i == 0 ? C_ON_PRIMARY : C_TEXT, names[i]));
  }

  g_naList = scrollList(g_naPanel, 12, 56, 348, 216);
  lv_obj_add_event_cb(g_naList, onNasScroll, LV_EVENT_SCROLL, nullptr);
  g_naSpace = box(g_naList, 0, 0, 1, 1);
  for (int i = 0; i < kNasPool; i++) {
    NasRow& r = g_naRows[i];
    r.card = card(g_naList, 0, 0, 340, 48);
    tappable(r.card, C_HIGH, onNasRow, i);
    r.image = artBox(r.card, 4, 3, kArtSmall, &sonos_icon_music_18);
    r.symbol = lv_obj_get_child(lv_obj_get_parent(r.image), 0);
    r.title = text(r.card, 54, 6, 232, &font_sans_14b, C_TEXT);
    r.sub = text(r.card, 54, 26, 232, &font_sans_12, C_MUTED);
    r.button = roundButton(r.card, 294, 4, 38, &sonos_icon_add, C_BUTTON, C_BUTTON_DOWN, C_TEXT, -5, onNasButton, i);
    lv_obj_set_hidden(r.card, true);
    g_naWishes[i].size = kArtSmall;
  }
  g_naNote = text(g_naList, 0, 40, 340, &font_sans_14, C_MUTED);
  lv_label_set_long_mode(g_naNote, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_height(g_naNote, 60);
  lv_obj_set_style_text_align(g_naNote, LV_TEXT_ALIGN_CENTER, 0);
  g_naRetry = box(g_naList, 0, 110, 340, 48);
  for (int i = 0; i < 2; i++) {
    lv_obj_t* b = fill(box(g_naRetry, 26 + i * 148, 4, 140, 38), i == 0 ? C_PRIMARY : C_CARD, 19);
    if (i > 0) border(b, C_BORDER);
    if (i == 0) {
      tappable(b, 0xFB923C, [](lv_event_t*) {
        renderNas("");
        nas::open(nasTop().where);
      });
    } else {
      tappable(b, C_HIGHEST, askServer);
    }
    lv_obj_center(text(b, 0, 0, 0, &font_sans_12, i == 0 ? C_ON_PRIMARY : C_TEXT, tr(i == 0 ? "Try again" : "Change address")));
  }
  lv_obj_set_hidden(g_naRetry, true);

  g_azPanel = addPanel(screen, tr("Go to letter"), [](lv_event_t*) { showPanel(g_azPanel, false); });
  for (int i = 0; i < 27; i++) {
    char letter[2] = {i == 0 ? '#' : (char)('A' + i - 1), 0};
    lv_obj_t* b = card(g_azPanel, 12 + (i % 7) * 49, 58 + (i / 7) * 52, 45, 46);
    instant(b, C_PRIMARY, 2, onNasLetter, i);
    lv_obj_center(text(b, 0, 0, 0, &font_sans_14b, C_TEXT, letter));
  }
}

// ---------------------------------------------------------------------------
// Queue
// ---------------------------------------------------------------------------

static void onQueuePlay(lv_event_t* e) { app::queuePlay((int)(intptr_t)lv_event_get_user_data(e)); }
static void onQueueUp(lv_event_t* e) { app::queueMove((int)(intptr_t)lv_event_get_user_data(e), true); }
static void onQueueDown(lv_event_t* e) { app::queueMove((int)(intptr_t)lv_event_get_user_data(e), false); }
static void onQueueRemove(lv_event_t* e) { app::queueRemove((int)(intptr_t)lv_event_get_user_data(e)); }

static void disarmClear() {
  g_clearArmed = 0;
  setText(g_quClearText, tr("Clear"));
  lv_obj_set_style_text_color(g_quClearText, lv_color_hex(C_MUTED), 0);
}

/// Clearing asks for a second tap within 3 seconds; it cannot be undone.
static void onQueueClear(lv_event_t*) {
  if (g_clearArmed == 0) {
    g_clearArmed = millis() | 1;
    setText(g_quClearText, tr("Sure?"));
    lv_obj_set_style_text_color(g_quClearText, lv_color_hex(C_ERROR), 0);
    return;
  }
  disarmClear();
  app::queueClear();
}

static void buildQueue(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Queue, tr("Queue"));
  g_quCount = text(p, 100, 19, 140, &font_sans_12, C_MUTED);
  g_quClear = headerPill(p, 72, C_CARD, true);
  instant(g_quClear, C_HIGH, 11, onQueueClear);
  g_quClearText = text(g_quClear, 0, 0, 0, &font_sans_12, C_MUTED, tr("Clear"));
  lv_obj_center(g_quClearText);
  g_quList = scrollList(p, 12, 50, 348, 222);
  emptyNote(g_quList, tr("Loading queue"));
}

static void updateQueue() {
  std::vector<app::QueueItem> items;
  int total;
  bool loaded;
  {
    app::Lock lock;
    items = app::state().queue;
    total = app::state().queueTotal;
    loaded = app::state().queueLoaded;
  }
  int scroll = lv_obj_get_scroll_y(g_quList);
  lv_obj_clean(g_quList);
  g_quArt.clear();
  g_quWishes.clear();
  for (size_t i = 0; i < items.size(); i++) {
    const app::QueueItem& q = items[i];
    lv_obj_t* c = card(g_quList, 0, (int)i * 66, 340, 58, C_CARD, i == 0 ? C_PRIMARY_DIM : C_BORDER);
    tappable(c, C_HIGH, onQueuePlay, q.number);
    g_quArt.push_back(artBox(c, 10, 8, kArtSmall, &sonos_icon_music_18));
    text(c, 60, 11, 146, &font_sans_14b, C_TEXT, q.title.c_str());
    text(c, 60, 31, 146, &font_sans_12, i == 0 ? C_PRIMARY : C_MUTED,
         (i == 0 ? joinDot(tr("Next"), q.artist) : q.artist).c_str());
    lv_obj_t* up = roundButton(c, 214, 10, 38, &sonos_icon_arrow_up_18, C_BUTTON, C_BUTTON_DOWN, C_TEXT, -8, onQueueUp, q.number);
    lv_obj_t* down = roundButton(c, 256, 10, 38, &sonos_icon_arrow_down_18, C_BUTTON, C_BUTTON_DOWN, C_TEXT, -8, onQueueDown, q.number);
    roundButton(c, 298, 10, 38, &sonos_icon_delete_18, C_BUTTON, C_BUTTON_DOWN, C_ERROR, -8, onQueueRemove, q.number);
    // Gray but still tappable: otherwise the tap would start the track below.
    if (i == 0) lv_obj_set_style_opa(lv_obj_get_child(up, 0), LV_OPA_40, 0);
    if (i + 1 == items.size()) lv_obj_set_style_opa(lv_obj_get_child(down, 0), LV_OPA_40, 0);
    ArtWish w;
    w.url = q.art;
    w.size = kArtSmall;
    g_quWishes.push_back(w);
  }
  int end = (int)items.size() * 66;
  if (items.empty()) {
    emptyNote(g_quList, tr(loaded ? "Nothing up next" : "Loading queue"));
  } else if (total > (int)items.size()) {
    lv_obj_t* more = text(g_quList, 0, end + 4, 340, &font_sans_12, C_MUTED,
                          trf("and %s more", String(total - (int)items.size())).c_str());
    lv_obj_set_style_text_align(more, LV_TEXT_ALIGN_CENTER, 0);
    box(g_quList, 0, end + 22, 1, 6);
  } else {
    box(g_quList, 0, end, 1, 4);
  }
  lv_obj_update_layout(g_quList);
  if (!items.empty()) lv_obj_scroll_to_y(g_quList, scroll, LV_ANIM_OFF);
  setText(g_quCount, loaded ? trf("%s up next", String(total)) : String(""));
  g_seenArt = 0;
  applyThumbWishes();
}

// ---------------------------------------------------------------------------
// Groups
// ---------------------------------------------------------------------------

static bool isSelected(const String& uuid) {
  for (size_t i = 0; i < g_grSelection.size(); i++) {
    if (g_grSelection[i] == uuid) return true;
  }
  return false;
}

static void updateGroups();

/// Ticks or unticks a room. Nothing changes until Apply.
static void onRoomTile(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (i >= g_roomTiles.size()) return;
  const String& uuid = g_roomTiles[i].uuid;
  if (isSelected(uuid)) {
    for (size_t k = 0; k < g_grSelection.size(); k++) {
      if (g_grSelection[k] == uuid) {
        g_grSelection.erase(g_grSelection.begin() + k);
        break;
      }
    }
  } else {
    g_grSelection.push_back(uuid);
  }
  g_grEdited = true;
  updateGroups();
}

/// Quick choice: only sets the ticks.
static void onChip(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (i >= g_grTargets.size()) return;
  g_grSelection = g_grTargets[i];
  g_grEdited = true;
  updateGroups();
}

static void onApply(lv_event_t*) {
  if (g_grSelection.empty()) return;
  g_grEdited = false;
  app::setGroup(g_grSelection);
}

/// Splits the group in one tap; the music stays on the coordinator.
static void onSplit(lv_event_t*) {
  std::vector<String> alone;
  {
    app::Lock lock;
    const app::State& s = app::state();
    for (size_t i = 0; i < s.rooms.size(); i++) {
      if (s.rooms[i].coordinator) alone.push_back(s.rooms[i].uuid);
    }
  }
  if (alone.empty()) return;
  g_grEdited = false;
  g_grSelection = alone;
  app::setGroup(alone);
}

static bool isSelection(const std::vector<String>& target) {
  if (target.size() != g_grSelection.size()) return false;
  for (size_t i = 0; i < target.size(); i++) {
    if (!isSelected(target[i])) return false;
  }
  return true;
}

/// Position of the ticked rooms among the saved quick groups, or -1.
static int savedIndex() {
  for (size_t i = 0; i < g_saved.size(); i++) {
    if (isSelection(g_saved[i])) return (int)i;
  }
  return -1;
}

// Quick groups live in flash: one group per line, rooms separated by '|'.
static void loadSaved() {
  Preferences prefs;
  if (!prefs.begin("groepen", false)) return;
  String rest = prefs.getString("lijst", "");
  prefs.end();
  std::vector<String> target;
  String uuid;
  for (size_t i = 0; i < rest.length(); i++) {
    char ch = rest[i];
    if (ch != '|' && ch != '\n') {
      uuid += ch;
      continue;
    }
    if (uuid.length() > 0) target.push_back(uuid);
    uuid = "";
    if (ch != '\n') continue;
    if (!target.empty() && g_saved.size() < kMaxSaved) g_saved.push_back(target);
    target.clear();
  }
}

static void storeSaved() {
  String all;
  for (size_t i = 0; i < g_saved.size(); i++) {
    for (size_t k = 0; k < g_saved[i].size(); k++) all += (k > 0 ? "|" : "") + g_saved[i][k];
    all += "\n";
  }
  Preferences prefs;
  if (!prefs.begin("groepen", false)) return;
  prefs.putString("lijst", all);
  prefs.end();
}

/// Saves the ticked rooms as a quick group, or deletes the quick group that is
/// ticked now. Deleting asks for a second tap within 3 seconds.
static void onSave(lv_event_t*) {
  int at = savedIndex();
  if (at < 0) {
    if (g_saved.size() >= kMaxSaved) {
      uiToast(trf("There are already %s quick groups. Delete one first.", String((int)kMaxSaved)));
      return;
    }
    g_saved.push_back(g_grSelection);
  } else if (g_forgetArmed == 0) {
    g_forgetArmed = millis() | 1;
    updateGroups();
    return;
  } else {
    g_saved.erase(g_saved.begin() + at);
  }
  g_forgetArmed = 0;
  g_chipsStale = true;
  storeSaved();
  updateGroups();
}

static void buildGroups(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Groups, tr("Grouping"));
  g_grApply = headerPill(p, 96, C_PRIMARY, false);
  instant(g_grApply, 0xFB923C, 11, onApply);
  g_grApplyText = text(g_grApply, 0, 0, 0, &font_sans_12, C_ON_PRIMARY, tr("Apply"));
  lv_obj_center(g_grApplyText);
  g_grSplit = fill(box(p, 148, 11, 100, 28), C_CARD, 14);
  border(g_grSplit, C_BORDER);
  instant(g_grSplit, C_HIGHEST, 4, onSplit);
  g_grSplitText = text(g_grSplit, 0, 0, 0, &font_sans_12, C_TEXT, tr("Ungroup"));
  lv_obj_center(g_grSplitText);
  g_grHint = text(p, 12, 44, 340, &font_sans_12, C_MUTED);
  g_grChips = box(p, 12, 60, 348, 40);
  lv_obj_set_scrollable(g_grChips, true);
  lv_obj_set_scroll_dir(g_grChips, LV_DIR_HOR);
  lv_obj_set_scroll_elastic(g_grChips, false);
  lv_obj_set_scrollbar_mode(g_grChips, LV_SCROLLBAR_MODE_OFF);
  g_grSave = fill(box(p, 268, 65, 84, 28), C_CARD, 14);
  border(g_grSave, C_BORDER);
  instant(g_grSave, C_HIGHEST, 5, onSave);
  g_grSaveText = text(g_grSave, 0, 0, 0, &font_sans_12, C_TEXT, tr("Save"));
  lv_obj_center(g_grSaveText);
  g_grList = scrollList(p, 12, 104, 348, 168);
}

/// Quick choices: Everywhere and the saved groups.
static void buildChips(const std::vector<app::Room>& rooms) {
  lv_obj_clean(g_grChips);
  g_grTargets.clear();
  g_grChipObjs.clear();
  int x = 0;
  auto add = [&](const String& name, const std::vector<String>& target) {
    lv_point_t size;
    lv_text_get_size(&size, name.c_str(), &font_sans_12, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_t* c = fill(box(g_grChips, x, 5, size.x + 26, 28), C_CARD, 14);
    border(c, C_BORDER);
    tappable(c, C_HIGH, onChip, (intptr_t)g_grTargets.size());
    lv_obj_set_ext_click_area(c, 5);
    lv_obj_center(text(c, 0, 0, 0, &font_sans_12, C_TEXT, name.c_str()));
    g_grTargets.push_back(target);
    g_grChipObjs.push_back(c);
    x += size.x + 34;
  };
  std::vector<String> all;
  for (size_t i = 0; i < rooms.size(); i++) all.push_back(rooms[i].uuid);
  add(tr("Everywhere"), all);
  for (size_t i = 0; i < g_saved.size(); i++) {
    String name;
    size_t found = 0;
    for (size_t k = 0; k < rooms.size(); k++) {
      bool in = false;
      for (size_t j = 0; j < g_saved[i].size(); j++) in = in || g_saved[i][j] == rooms[k].uuid;
      if (!in) continue;
      name += (found > 0 ? " + " : "") + rooms[k].name;
      found++;
    }
    // When a speaker is off we hide the group for now.
    if (found == g_saved[i].size()) add(name, g_saved[i]);
  }
}

static void updateGroups() {
  std::vector<app::Room> rooms;
  std::vector<app::Group> groups;
  bool busy, tv, playing;
  {
    app::Lock lock;
    const app::State& s = app::state();
    rooms = s.rooms;
    groups = s.groups;
    busy = s.groupBusy;
    tv = s.tv;
    playing = s.playing;
  }
  String source;
  std::vector<String> active;
  for (size_t i = 0; i < rooms.size(); i++) {
    if (rooms[i].active) active.push_back(rooms[i].uuid);
    if (rooms[i].coordinator) source = rooms[i].name;
  }
  // Without ticks of your own we show the real group.
  if (!g_grEdited && !busy) g_grSelection = active;

  bool rebuild = rooms.size() != g_roomTiles.size();
  for (size_t i = 0; !rebuild && i < rooms.size(); i++) rebuild = g_roomTiles[i].uuid != rooms[i].uuid;
  static String chipsFor;
  String key = source + "|" + String((int)rooms.size());
  if (rebuild || g_chipsStale || key != chipsFor) {
    chipsFor = key;
    g_chipsStale = rooms.empty();
    if (!rooms.empty()) buildChips(rooms);
  }
  if (rebuild) {
    lv_obj_clean(g_grList);
    g_roomTiles.clear();
    for (size_t i = 0; i < rooms.size(); i++) {
      RoomTile t;
      t.uuid = rooms[i].uuid;
      t.card = card(g_grList, (int)(i % 2) * 174, (int)(i / 2) * 56, 166, 48);
      // When all rooms fit on the screen, a tile responds at first touch. When you
      // need to scroll, only on release.
      lv_obj_set_clickable(t.card, true);
      lv_obj_set_style_bg_color(t.card, lv_color_hex(C_HIGH), LV_STATE_PRESSED);
      lv_obj_add_event_cb(t.card, onRoomTile, rooms.size() <= 6 ? LV_EVENT_PRESSED : LV_EVENT_CLICKED,
                          (void*)(intptr_t)i);
      t.box = fill(box(t.card, 11, 11, 24, 24), C_CARD, LV_RADIUS_CIRCLE);
      lv_obj_set_style_border_width(t.box, 2, 0);
      t.check = icon(t.box, &sonos_icon_check_18, C_ON_PRIMARY);
      lv_obj_center(t.check);
      text(t.card, 46, 8, 112, &font_sans_14b, C_TEXT, rooms[i].name.c_str());
      t.status = text(t.card, 46, 27, 112, &font_sans_12, C_MUTED);
      g_roomTiles.push_back(t);
    }
    box(g_grList, 0, (int)((rooms.size() + 1) / 2) * 56, 1, 2);
    lv_obj_set_scrollable(g_grList, rooms.size() > 6);
  }

  bool different = g_grSelection.size() != active.size();
  for (size_t i = 0; i < rooms.size(); i++) {
    RoomTile& t = g_roomTiles[i];
    const app::Room& room = rooms[i];
    bool on = isSelected(room.uuid);
    different = different || on != room.active;
    setHidden(t.check, !on);
    lv_obj_set_style_bg_color(t.box, lv_color_hex(on ? C_PRIMARY : C_CARD), 0);
    lv_obj_set_style_border_color(t.box, lv_color_hex(on ? C_PRIMARY : 0x6B7280), 0);
    lv_obj_set_style_border_color(t.card, lv_color_hex(on ? C_PRIMARY_DIM : C_BORDER), 0);
    // What is this room doing now?
    String status = tr("On its own");
    if (room.active) {
      status = tr(active.size() > 1 ? "In this group" : "Being controlled");
    } else {
      for (size_t k = 0; k < groups.size(); k++) {
        if (groups[k].uuid != room.groupUuid) continue;
        if (groups[k].playing) status = tr("Other music");
        else if (groups[k].count > 1) status = tr("In another group");
      }
    }
    setText(t.status, status);
  }

  // The quick choice that is ticked now gets an orange border.
  bool known = false;
  int chosen = -1;
  for (size_t i = 0; i < g_grTargets.size(); i++) {
    bool on = isSelection(g_grTargets[i]);
    known = known || on;
    if (on) chosen = (int)i;
    lv_obj_set_style_border_color(g_grChipObjs[i], lv_color_hex(on ? C_PRIMARY : C_BORDER), 0);
  }
  bool forget = savedIndex() >= 0;
  if (!forget) g_forgetArmed = 0;
  bool canSave = !busy && (forget || (!known && g_grSelection.size() > 1));
  setHidden(g_grSave, !canSave);
  lv_obj_set_width(g_grChips, canSave ? 248 : 348);
  static lv_obj_t* inView = nullptr;
  lv_obj_t* want = chosen >= 0 ? g_grChipObjs[chosen] : nullptr;
  if (want != inView) {
    inView = want;
    if (want != nullptr) {
      lv_obj_update_layout(g_grChips);
      lv_obj_scroll_to_view(want, LV_ANIM_OFF);
    }
  }
  setText(g_grSaveText, tr(!forget ? "Save" : g_forgetArmed != 0 ? "Sure?" : "Delete"));
  lv_obj_set_style_text_color(g_grSaveText, lv_color_hex(g_forgetArmed != 0 ? C_ERROR : forget ? C_MUTED : C_PRIMARY), 0);
  lv_obj_set_style_border_color(g_grSave, lv_color_hex(forget ? C_BORDER : C_PRIMARY), 0);

  if (busy) {
    setText(g_grHint, tr("One moment, grouping the speakers"));
  } else if (g_grSelection.empty()) {
    setText(g_grHint, tr("Tick at least one room"));
  } else {
    String sourceUuid;
    for (size_t i = 0; i < rooms.size(); i++) {
      if (rooms[i].coordinator) sourceUuid = rooms[i].uuid;
    }
    if (isSelected(sourceUuid)) setText(g_grHint, trf(tv ? "TV sound from %s plays in the ticked rooms" : "Music from %s plays in the ticked rooms", source));
    else if (tv) setText(g_grHint, trf("New group; the TV in %s keeps playing", source));
    else if (playing) setText(g_grHint, trf("The music from %s moves to these rooms", source));
    else setText(g_grHint, trf("New group without %s", source));
  }
  lv_obj_set_style_text_color(g_grHint, lv_color_hex(busy ? C_PRIMARY : C_MUTED), 0);
  bool can = !busy && different && !g_grSelection.empty();
  lv_obj_set_clickable(g_grApply, can);
  lv_obj_set_style_bg_color(g_grApply, lv_color_hex(can ? C_PRIMARY : C_HIGH), 0);
  lv_obj_set_style_text_color(g_grApplyText, lv_color_hex(can ? C_ON_PRIMARY : 0x6B7280), 0);
  setText(g_grApplyText, tr(busy ? "Busy..." : "Apply"));
  // Ungrouping only makes sense when more than one room is playing.
  bool canSplit = !busy && active.size() > 1;
  lv_obj_set_clickable(g_grSplit, canSplit);
  lv_obj_set_style_border_color(g_grSplit, lv_color_hex(canSplit ? C_PRIMARY : C_BORDER), 0);
  lv_obj_set_style_text_color(g_grSplitText, lv_color_hex(canSplit ? C_PRIMARY : 0x6B7280), 0);
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

static void light(int percent) {
  if (g_light == percent) return;
  g_light = percent;
  setBacklight(percent);
}

static void saveSettings() {
  Preferences prefs;
  if (!prefs.begin("scherm", false)) return;
  prefs.putInt("licht", g_brightness);
  prefs.putBool("dim", g_autoDim);
  prefs.putBool("klok", g_saver);
  prefs.putInt("taal", (int)language());
  prefs.putInt("toetsen", g_layout);
  prefs.putInt("uit", g_offMinutes);
  prefs.end();
}

static void onBrightness(lv_event_t* e) {
  g_brightness = lv_slider_get_value(lv_event_get_target_obj(e));
  light(g_brightness);
  setText(g_seBrightText, percent(g_brightness));
  if (isRelease(e)) saveSettings();
}

static String signedText(int v) { return (v > 0 ? "+" : "") + String(v); }

static void onTone(lv_event_t* e) {
  bool send = isRelease(e);
  int bass = lv_slider_get_value(g_seBass);
  int treble = lv_slider_get_value(g_seTreble);
  setText(g_seBassText, signedText(bass));
  setText(g_seTrebleText, signedText(treble));
  if (!send) return;
  if (lv_event_get_target_obj(e) == g_seBass) app::setBass(bass);
  else app::setTreble(treble);
}

static void onNetwork(lv_event_t* e) {
  size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
  bool open;
  {
    app::Lock lock;
    const app::State& s = app::state();
    if (i >= s.networks.size() || s.wifiTrying.length() > 0) return;
    g_wiChosen = s.networks[i].name;
    open = s.networks[i].open;
  }
  if (open) {
    app::connectWifi(g_wiChosen, "");
    return;
  }
  // A wifi password has at least 8 characters.
  askText(trf("Password for %s", g_wiChosen), "", 8, [](const String& value) { app::connectWifi(g_wiChosen, value); });
}

static void updateWifi() {
  std::vector<app::Network> networks;
  String name, trying;
  bool online, scanning, scanned;
  {
    app::Lock lock;
    const app::State& s = app::state();
    networks = s.networks;
    name = s.wifiName;
    trying = s.wifiTrying;
    online = s.wifi;
    scanning = s.wifiScanning;
    scanned = s.wifiScanned;
  }
  if (trying.length() > 0) setText(g_wiStatus, trf("Connecting to %s", trying) + "...");
  else if (scanning) setText(g_wiStatus, tr("Looking for networks..."));
  else setText(g_wiStatus, online ? trf("Connected to %s", name) : String(tr("Not connected")));
  lv_obj_set_style_text_color(g_wiStatus, lv_color_hex(trying.length() > 0 || scanning ? C_PRIMARY : online ? C_OK : C_ERROR), 0);
  lv_obj_clean(g_wiList);
  for (size_t i = 0; i < networks.size(); i++) {
    const app::Network& n = networks[i];
    bool current = online && n.name == name;
    lv_obj_t* c = card(g_wiList, 0, (int)i * 52, 340, 46, C_CARD, current ? C_PRIMARY : C_BORDER);
    tappable(c, C_HIGH, onNetwork, (intptr_t)i);
    lv_obj_align(icon(c, &sonos_icon_wifi_18, current ? C_PRIMARY : C_MUTED), LV_ALIGN_LEFT_MID, 12, 0);
    text(c, 42, 6, 280, &font_sans_14b, C_TEXT, n.name.c_str());
    const char* strength = tr(n.signal > -60 ? "Strong signal" : n.signal > -72 ? "Good signal" : "Weak signal");
    text(c, 42, 25, 280, &font_sans_12, C_MUTED,
         joinDot(strength, tr(current ? "connected" : n.open ? "no password" : "")).c_str());
  }
  if (networks.empty()) emptyNote(g_wiList, tr(scanned && !scanning ? "No networks found" : "Looking for networks..."));
  else box(g_wiList, 0, (int)networks.size() * 52, 1, 2);
}

static void showWifi(bool open) {
  if (open) {
    app::scanWifi();
    g_seenWifi = 0;
  }
  showPanel(g_wiPanel, open);
}

static void buildWifi(lv_obj_t* screen) {
  g_wiPanel = addPanel(screen, "Wifi", [](lv_event_t*) { showWifi(false); });
  g_wiStatus = text(g_wiPanel, 12, 42, 240, &font_sans_12, C_MUTED);
  roundButton(g_wiPanel, 264, 9, 38, &sonos_icon_sync_18, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 5,
              [](lv_event_t*) { app::scanWifi(); });
  g_wiList = scrollList(g_wiPanel, 12, 64, 348, 208);
}

static void showOffMinutes() {
  setText(g_seOff, g_offMinutes > 0 ? trf("After %s min", String(g_offMinutes)) : String(tr("Never")));
}

/// Every tap gives the next time.
static void onOffMinutes(lv_event_t*) {
  const int n = sizeof(kOffMinutes) / sizeof(kOffMinutes[0]);
  int i = 0;
  while (i < n && kOffMinutes[i] != g_offMinutes) i++;
  g_offMinutes = kOffMinutes[(i + 1) % n];
  showOffMinutes();
  saveSettings();
}

static void onKeyboard(lv_event_t*) {
  g_layout = (g_layout + 1) % 3;
  setText(g_seKeyboard, kLayoutNames[g_layout]);
  saveSettings();
}

/// All screens are built at startup, so another language needs a restart. That
/// takes a few seconds.
static void onLanguage(lv_event_t*) {
  setLanguage((Language)(((int)language() + 1) % kLanguages));
  saveSettings();
  ESP.restart();
}

/// Only at the second tap: the music screen is gone for a while.
static void onUpdate(lv_event_t*) {
  if (g_updateArmed == 0) {
    g_updateArmed = millis() | 1;
    setText(g_seUpdate, tr("Tap again"));
    return;
  }
  update::start();
  uiToast(tr("The updater does not start"));
}

static void buildSettings(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Settings, tr("Settings"));
  lv_obj_t* list = scrollList(p, 12, 48, 348, 224);

  lv_obj_t* c = card(list, 0, 0, 340, 62);
  lv_obj_set_pos(icon(c, &sonos_icon_brightness_18, C_PRIMARY), 12, 11);
  text(c, 38, 11, 0, &font_sans_14b, C_TEXT, tr("Brightness"));
  g_seBrightText = text(c, 280, 13, 46, &font_mono_12, C_PRIMARY);
  lv_obj_set_style_text_align(g_seBrightText, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_t* s = slider(c, 18, 41, 302, 10, 100, onBrightness);
  lv_slider_set_value(s, g_brightness, LV_ANIM_OFF);
  setText(g_seBrightText, percent(g_brightness));

  c = card(list, 0, 72, 166, 54);
  text(c, 10, 11, 105, &font_sans_12, C_TEXT, tr("Auto dim"));
  text(c, 10, 28, 105, &font_sans_12, C_PRIMARY, trf("After %s sec", String(kDimAfterMs / 1000)).c_str());
  setToggle(toggle(c, 118, 16, 36, 20, [](lv_event_t* e) {
    g_autoDim = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    saveSettings();
  }), g_autoDim);
  c = card(list, 174, 72, 166, 54);
  text(c, 10, 11, 105, &font_sans_12, C_TEXT, tr("Screensaver"));
  text(c, 10, 28, 105, &font_sans_12, C_MUTED, tr("Clock + cover"));
  setToggle(toggle(c, 118, 16, 36, 20, [](lv_event_t* e) {
    g_saver = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    saveSettings();
  }), g_saver);

  c = card(list, 0, 136, 340, 44);
  tappable(c, C_HIGH, onOffMinutes);
  text(c, 10, 14, 190, &font_sans_12, C_TEXT, tr("Screen off without music"));
  g_seOff = text(c, 206, 14, 100, &font_sans_12, C_PRIMARY);
  lv_obj_set_style_text_align(g_seOff, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(icon(c, &sonos_icon_sync_18, C_MUTED), LV_ALIGN_RIGHT_MID, -10, 0);
  showOffMinutes();

  c = card(list, 0, 190, 166, 54, C_LOW);
  tappable(c, C_HIGH, [](lv_event_t*) { showWifi(true); });
  lv_obj_set_style_border_color(c, lv_color_hex(C_PRIMARY_DIM), 0);
  lv_obj_align(icon(c, &sonos_icon_arrow_down_18, C_MUTED), LV_ALIGN_RIGHT_MID, -6, 0);
  g_seWifi = icon(c, &sonos_icon_wifi_18, C_MUTED);
  lv_obj_align(g_seWifi, LV_ALIGN_LEFT_MID, 12, 0);
  lv_obj_t* wifiText = text(c, 40, 11, 98, &font_sans_12, C_TEXT, "Wifi");
  lv_obj_set_user_data(g_seWifi, wifiText);
  g_seIp = text(c, 40, 29, 100, &font_mono_12, C_MUTED);
  c = card(list, 174, 190, 166, 54, C_LOW);
  lv_obj_align(icon(c, &sonos_icon_groups_18, C_PRIMARY), LV_ALIGN_LEFT_MID, 12, 0);
  text(c, 40, 11, 115, &font_sans_12, C_TEXT, "Sonos");
  g_seSpeakers = text(c, 40, 28, 115, &font_sans_12, C_OK);

  // Sound settings of the speaker.
  const char* names[2] = {tr("Bass"), tr("Treble")};
  lv_obj_t** sliders[2] = {&g_seBass, &g_seTreble};
  lv_obj_t** values[2] = {&g_seBassText, &g_seTrebleText};
  for (int i = 0; i < 2; i++) {
    c = card(list, i * 174, 254, 166, 62);
    text(c, 11, 11, 105, &font_sans_12, C_TEXT, names[i]);
    *values[i] = text(c, 114, 11, 40, &font_mono_12, C_PRIMARY, "0");
    lv_obj_set_style_text_align(*values[i], LV_TEXT_ALIGN_RIGHT, 0);
    *sliders[i] = slider(c, 17, 41, 130, -10, 10, onTone);
    lv_slider_set_mode(*sliders[i], LV_SLIDER_MODE_SYMMETRICAL);
  }
  c = card(list, 0, 326, 340, 44);
  text(c, 11, 14, 0, &font_sans_12, C_TEXT, "Loudness");
  g_seLoud = toggle(c, 292, 11, 36, 20, [](lv_event_t* e) {
    app::setLoudness(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
  });
  c = card(list, 0, 380, 340, 44);
  tappable(c, C_HIGH, askServer);
  text(c, 11, 14, 0, &font_sans_12, C_TEXT, tr("Music server (NAS)"));
  g_seServer = text(c, 140, 15, 166, &font_mono_12, C_MUTED);
  lv_obj_set_style_text_align(g_seServer, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(icon(c, &sonos_icon_arrow_down_18, C_MUTED), LV_ALIGN_RIGHT_MID, -10, 0);
  updateServerAddress();
  // Language and keyboard: every tap gives the next choice.
  const char* choices[2] = {tr("Language"), tr("Keyboard")};
  lv_obj_t** shown[2] = {&g_seLanguage, &g_seKeyboard};
  lv_event_cb_t next[2] = {onLanguage, onKeyboard};
  for (int i = 0; i < 2; i++) {
    c = card(list, i * 174, 434, 166, 54);
    tappable(c, C_HIGH, next[i]);
    text(c, 11, 10, 130, &font_sans_12, C_MUTED, choices[i]);
    *shown[i] = text(c, 11, 28, 130, &font_sans_14b, C_TEXT);
    lv_obj_align(icon(c, &sonos_icon_sync_18, C_MUTED), LV_ALIGN_RIGHT_MID, -10, 0);
  }
  setText(g_seLanguage, languageName(language()));
  setText(g_seKeyboard, kLayoutNames[g_layout]);
  c = card(list, 0, 498, 340, 44);
  text(c, 11, 14, 0, &font_sans_12, C_TEXT, tr("Show touch point (test)"));
  toggle(c, 292, 11, 36, 20, [](lv_event_t* e) {
    g_showDot = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
  });
  int y = 552;
  if (update::available()) {
    c = card(list, 0, y, 340, 44);
    tappable(c, C_HIGH, onUpdate);
    text(c, 11, 14, 0, &font_sans_12, C_TEXT, tr("Update over wifi"));
    g_seUpdate = text(c, 140, 14, 166, &font_sans_12, C_PRIMARY);
    lv_obj_set_style_text_align(g_seUpdate, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(icon(c, &sonos_icon_arrow_down_18, C_MUTED), LV_ALIGN_RIGHT_MID, -10, 0);
    y += 54;
  }
  g_seVersion = text(list, 0, y, 340, &font_sans_12, C_MUTED);
  lv_obj_set_style_text_align(g_seVersion, LV_TEXT_ALIGN_CENTER, 0);
  text(p, 270, 19, 82, &font_sans_12, C_MUTED, trf("Version %s", VERSION).c_str());
  lv_obj_set_style_text_align(lv_obj_get_child(p, -1), LV_TEXT_ALIGN_RIGHT, 0);
  g_seFaults = text(list, 0, y + 20, 340, &font_sans_12, C_MUTED);
  lv_label_set_long_mode(g_seFaults, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_height(g_seFaults, LV_SIZE_CONTENT);
}

static void updateLink() {
  bool wifi, online;
  String ip, name;
  int rooms;
  {
    app::Lock lock;
    const app::State& s = app::state();
    wifi = s.wifi;
    online = s.wifi && s.sonos;
    ip = s.ip;
    name = s.wifiName;
    rooms = (int)s.rooms.size();
  }
  setIconColor(g_seWifi, wifi ? C_OK : C_ERROR);
  setText((lv_obj_t*)lv_obj_get_user_data(g_seWifi), wifi ? name : String(tr("No wifi")));
  setText(g_seIp, wifi ? ip : String("-"));
  setText(g_seSpeakers, online ? trn(rooms, "1 speaker online", "%s speakers online") : String(tr("Searching...")));
  lv_obj_set_style_text_color(g_seSpeakers, lv_color_hex(online ? C_OK : C_MUTED), 0);
}

static void updateSound() {
  sonos::Sound s;
  {
    app::Lock lock;
    s = app::state().sound;
  }
  setSlider(g_seBass, s.bass);
  setSlider(g_seTreble, s.treble);
  setText(g_seBassText, signedText(s.bass));
  setText(g_seTrebleText, signedText(s.treble));
  setToggle(g_seLoud, s.loudness);
}

// ---------------------------------------------------------------------------
// Lights
// ---------------------------------------------------------------------------

static void onLamp(lv_event_t* e) {
  const LampCard& c = g_lampCards[(size_t)(intptr_t)lv_event_get_user_data(e)];
  for (const lights::Lamp& l : lights::state().lamps) {
    if (l.id() == c.id) lights::setOn(c.id, !l.on);
  }
}

static void onLampDim(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target_obj(e);
  if (s == g_lcSlider) return lights::setBrightness(g_lcLamp, lv_slider_get_value(s));
  for (const LampCard& c : g_lampCards) {
    if (c.slider == s) lights::setBrightness(c.id, lv_slider_get_value(s));
  }
}

/// The three buttons of a shutter; data = card * 3 + button.
static void onLampMove(lv_event_t* e) {
  int data = (int)(intptr_t)lv_event_get_user_data(e);
  lights::moveCover(g_lampCards[data / 3].id, 1 - data % 3);
}

static void onLampSwatch(lv_event_t* e) {
  const LampCard& c = g_lampCards[(size_t)(intptr_t)lv_event_get_user_data(e)];
  g_lcLamp = c.id;
  setText(g_lcTitle, lv_label_get_text(c.name));
  g_seenLamps = 0;
  showPanel(g_lcPanel, true);
}

static lv_color_t hueColor(int hue) {
  return hue == lights::kNoHue ? lv_color_hex(0xFFF1DC) : lv_color_hsv_to_rgb(hue, 90, 100);
}

static void buildLampColour(lv_obj_t* screen) {
  g_lcPanel = addPanel(screen, "", [](lv_event_t*) { showPanel(g_lcPanel, false); });
  g_lcTitle = text(g_lcPanel, 12, 10, 290, &font_jost_22, C_TEXT);
  for (int i = 0; i < kHueCount; i++) {
    lv_obj_t* b = fill(box(g_lcPanel, 12 + i % 6 * 59, 62 + i / 6 * 62, 48, 48), 0, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(b, hueColor(kHues[i]), 0);
    lv_obj_set_style_outline_color(b, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_outline_pad(b, 2, 0);
    lv_obj_set_clickable(b, true);
    lv_obj_set_ext_click_area(b, 5);
    lv_obj_add_event_cb(b, [](lv_event_t* e) { lights::setHue(g_lcLamp, (int)(intptr_t)lv_event_get_user_data(e)); },
                        LV_EVENT_PRESSED, (void*)(intptr_t)kHues[i]);
    g_lcSwatches[i] = b;
  }
  text(g_lcPanel, 12, 200, 200, &font_sans_14, C_TEXT, tr("Light level"));
  g_lcValue = text(g_lcPanel, 280, 200, 72, &font_sans_14, C_MUTED);
  lv_obj_set_style_text_align(g_lcValue, LV_TEXT_ALIGN_RIGHT, 0);
  g_lcSlider = slider(g_lcPanel, 19, 238, 326, 1, 100, onLampDim);
}

static void updateLampColour(const lights::State& s) {
  for (const lights::Lamp& l : s.lamps) {
    if (l.id() != g_lcLamp) continue;
    for (int i = 0; i < kHueCount; i++) {
      bool chosen = l.on && l.online && kHues[i] == l.hue;
      lv_obj_set_style_outline_width(g_lcSwatches[i], chosen ? 3 : 0, 0);
    }
    setSlider(g_lcSlider, l.brightness);
    setText(g_lcValue, percent(l.brightness));
  }
}

// ---- Categories ----

/// Puts buttons next to each other and starts a new row when one no longer fits,
/// so none ever falls off the screen.
struct ChipFlow {
  lv_obj_t* parent;
  int width, pad, height, gap;
  int x = 0, y = 0;

  int bottom() const { return y + height; }

  void add(const String& label, bool chosen, lv_event_cb_t cb, intptr_t data) {
    lv_point_t size;
    lv_text_get_size(&size, label.c_str(), &font_sans_12, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = std::min((int)size.x + 2 * pad, width);
    if (x > 0 && x + w > width) {
      x = 0;
      y += height + gap;
    }
    lv_obj_t* c = fill(box(parent, x, y, w, height), chosen ? C_PRIMARY : C_CARD, height / 2);
    border(c, chosen ? C_PRIMARY : C_BORDER);
    tappable(c, chosen ? C_PRIMARY_DIM : C_HIGHEST, cb, data);
    // A very long name ends in dots.
    bool tooLong = w < size.x + 2 * pad;
    lv_obj_center(text(c, 0, 0, tooLong ? w - 2 * pad : 0, &font_sans_12, chosen ? C_ON_PRIMARY : C_TEXT, label.c_str()));
    x += w + gap;
  }
};

/// The categories in use, optionally with all fixed ones added.
static std::vector<String> lampGroups(const lights::State& s, bool all) {
  std::vector<String> groups;
  for (const char* g : kGroups) {
    bool used = std::any_of(s.lamps.begin(), s.lamps.end(), [&](const lights::Lamp& l) { return l.shown && l.group == g; });
    if (used || all) groups.push_back(g);
  }
  for (const lights::Lamp& l : s.lamps) {
    if (l.group.length() == 0 || !(l.shown || all)) continue;
    if (std::find(groups.begin(), groups.end(), l.group) == groups.end()) groups.push_back(l.group);
  }
  return groups;
}

static void onLampGroup(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  g_laGroup = i < 0 ? String() : g_laGroups[i];
  showPage(Page::Lights);  // closes a panel that is still open
  g_seenLamps = 0;
  lv_obj_scroll_to_y(g_laList, 0, LV_ANIM_OFF);
}

static void updateLampGroups(const lights::State& s) {
  g_laGroups = lampGroups(s, false);
  if (std::find(g_laGroups.begin(), g_laGroups.end(), g_laGroup) == g_laGroups.end()) g_laGroup = "";
  String key = g_laGroup;
  for (const String& g : g_laGroups) key += "\n" + g;
  if (key == g_laRoomsFor) return;
  g_laRoomsFor = key;
  setText(g_laTitle, g_laGroup.length() == 0 ? String(tr("Lights")) : String(tr(g_laGroup.c_str())));
  int scrolled = lv_obj_get_scroll_y(g_laRooms);
  lv_obj_clean(g_laRooms);
  for (int i = -1; i < (int)g_laGroups.size(); i++) {
    bool on = i < 0 ? g_laGroup.length() == 0 : g_laGroup == g_laGroups[i];
    lv_obj_t* b = box(g_laRooms, 0, (i + 1) * 34, kNavW - 9, 32);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_opa(b, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_NAV_ACTIVE), 0);
    tappable(b, C_HIGH, onLampGroup, i);
    text(b, 12, 8, kNavW - 29, &font_sans_12, on ? C_PRIMARY : C_TEXT, tr(i < 0 ? "Everything" : g_laGroups[i].c_str()));
  }
  lv_obj_update_layout(g_laRooms);
  lv_obj_scroll_to_y(g_laRooms, scrolled, LV_ANIM_OFF);
}

/// Column with the categories, on top of the usual menu.
static void buildLampRooms(lv_obj_t* screen) {
  g_laNav = fill(box(screen, 0, 0, kNavW, kDisplayHeight), C_LOW, 0);
  lv_obj_set_clickable(g_laNav, true);  // keeps touches away from the menu below
  lv_obj_set_style_border_width(g_laNav, 1, 0);
  lv_obj_set_style_border_side(g_laNav, LV_BORDER_SIDE_RIGHT, 0);
  lv_obj_set_style_border_color(g_laNav, lv_color_hex(C_BORDER), 0);
  lv_obj_t* back = fill(box(g_laNav, 4, 5, kNavW - 9, 36), C_CARD, 12);
  border(back, C_BORDER);
  instant(back, C_HIGHEST, 4, [](lv_event_t*) {
    showPage(Page::Now);
    lv_indev_wait_release(lv_indev_active());
  });
  lv_obj_align(icon(back, &sonos_icon_back, C_TEXT), LV_ALIGN_LEFT_MID, 3, 0);
  lv_obj_align(text(back, 0, 0, 0, &font_sans_12, C_TEXT, tr("Back")), LV_ALIGN_LEFT_MID, 32, 0);
  g_laRooms = scrollList(g_laNav, 4, 48, kNavW - 8, kDisplayHeight - 48);
}

// ---- Name and category of a device ----

static void newLampGroup(const String& value) {
  String name = value;
  name.trim();
  if (name.length() == 0) return;
  // "kitchen" is the same category as "Kitchen".
  for (const String& g : lampGroups(lights::state(), true)) {
    if (g.equalsIgnoreCase(name) || name.equalsIgnoreCase(tr(g.c_str()))) name = g;
  }
  lights::setGroup(g_lsChosen, name);
}

static void onLampDetailGroup(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i == (int)g_ldGroups.size()) return askText(tr("New category"), "", 1, newLampGroup);
  lights::setGroup(g_lsChosen, i < 0 ? String() : g_ldGroups[i]);
}

static void buildLampDetail(lv_obj_t* screen) {
  g_ldPanel = addPanel(screen, "", [](lv_event_t*) { showPanel(g_ldPanel, false); });
  g_ldTitle = text(g_ldPanel, 12, 10, 290, &font_jost_22, C_TEXT, tr("Device"));
  lv_obj_t* name = card(g_ldPanel, 12, 54, 340, 48);
  instant(name, C_HIGH, 0, [](lv_event_t*) {
    askText(tr("Name on the screen"), lv_label_get_text(g_ldName), 1,
            [](const String& value) { lights::setName(g_lsChosen, value); });
  });
  text(name, 12, 7, 200, &font_sans_12, C_MUTED, tr("Name (tap to change)"));
  g_ldName = text(name, 12, 23, 316, &font_sans_14b, C_TEXT);
  text(g_ldPanel, 12, 112, 300, &font_sans_12, C_MUTED, tr("Category"));
  g_ldChips = scrollList(g_ldPanel, 12, 132, 348, 140);
}

static void updateLampDetail(const lights::State& s) {
  for (const lights::Lamp& l : s.lamps) {
    if (l.id() != g_lsChosen) continue;
    setText(g_ldName, l.name);
    g_ldGroups = lampGroups(s, true);
    String key = l.group;
    for (const String& g : g_ldGroups) key += "\n" + g;
    if (key == g_ldChipsFor) return;
    g_ldChipsFor = key;
    lv_obj_clean(g_ldChips);
    ChipFlow flow{g_ldChips, 340, 12, 30, 8};
    int count = (int)g_ldGroups.size();
    for (int i = -1; i <= count; i++) {
      const char* name = tr(i < 0 ? "None" : i == count ? "+ New" : g_ldGroups[i].c_str());
      flow.add(name, i < 0 ? l.group.length() == 0 : i < count && l.group == g_ldGroups[i], onLampDetailGroup, i);
    }
    box(g_ldChips, 0, flow.bottom(), 1, 8);
    return;
  }
}

// ---- Linking Smart Life ----

static void showLifeSetup(bool open) {
  if (!open) smartlife::cancel();
  g_seenLamps = 0;
  showPanel(g_slPanel, open);
}

static void buildLifeSetup(lv_obj_t* screen) {
  g_slPanel = addPanel(screen, "Smart Life", [](lv_event_t*) { showLifeSetup(false); });
  g_slText = text(g_slPanel, 12, 48, 0, &font_sans_14, C_TEXT);
  g_slStart = fill(box(g_slPanel, 12, 226, 150, 38), C_PRIMARY, 19);
  instant(g_slStart, C_PRIMARY_DIM, 8, [](lv_event_t*) {
    askText(tr("User code from Smart Life"), "", 4, [](const String& value) { smartlife::pair(value); });
  });
  lv_obj_center(text(g_slStart, 0, 0, 0, &font_sans_14b, C_ON_PRIMARY, tr("Enter code")));
  // A QR code needs a white edge.
  g_slPaper = fill(box(g_slPanel, 12, 58, 204, 204), 0xFFFFFF, 8);
  g_slCode = lv_qrcode_create(g_slPaper);
  lv_qrcode_set_size(g_slCode, 180);
  lv_obj_center(g_slCode);
}

static void updateLifeSetup() {
  smartlife::State s = smartlife::state();
  bool scan = s.stage == smartlife::Stage::Scan;
  if (g_slStage == smartlife::Stage::Fetching && s.stage == smartlife::Stage::Idle && s.error.length() == 0) setHidden(g_slPanel, true);
  if (scan && g_slStage != s.stage) lv_qrcode_update(g_slCode, s.qr.c_str(), s.qr.length());
  g_slStage = s.stage;
  setHidden(g_slPaper, !scan);
  setHidden(g_slStart, s.stage != smartlife::Stage::Idle);
  String message;
  if (scan) {
    message = tr("Open the Smart\nLife app, tap +\nand choose Scan.\n\nThen confirm\nin the app.");
  } else if (s.stage == smartlife::Stage::Asking) {
    message = tr("Asking for a QR code...");
  } else if (s.stage == smartlife::Stage::Fetching) {
    message = tr("Fetching devices...");
    if (s.total > 0) message += "\n" + String(s.done) + " / " + String(s.total);
  } else {
    message = tr("1. Find your user code in the Smart Life app:\n    Me, gear, Account and Security.\n"
                 "2. Enter that code here.\n3. Scan the QR code that appears with the app.");
    if (s.error.length() > 0) message += "\n\n" + trf("Failed: %s", s.error);
    if (s.units > 0) {
      message += "\n\n" + trf("Devices: %s", String(s.units)) + ", " + trf("on your wifi: %s", String(s.located)) + ", " +
                 trf("answering: %s", String(s.answering));
      message += "\n" + trf("Announcements: %s", String(s.heard)) + ", " + trf("readable: %s", String(s.understood));
      if (s.trouble.length() > 0) message += "\n" + s.trouble;
    }
    if (s.viaHub > 0) message += "\n\n" + trf("Behind a Smart Life hub, does not work here: %s", String(s.viaHub));
  }
  setText(g_slText, message);
  if (lv_obj_get_x(g_slText) != (scan ? 230 : 12)) lv_obj_set_x(g_slText, scan ? 230 : 12);
}

static void showLampSetup(bool open) {
  // While something is missing, search once by itself; after that only when asked.
  lights::State s = lights::state();
  if (open && (s.lamps.empty() || (s.hub == lights::Hub::None && !s.searched))) lights::search();
  g_seenLamps = 0;
  showPanel(g_lsPanel, open);
}

static void buildLamps(lv_obj_t* screen) {
  lv_obj_t* p = addPage(screen, Page::Lights, nullptr);
  g_laTitle = text(p, 12, 10, 226, &font_jost_22, C_TEXT, tr("Lights"));
  buildLampRooms(screen);
  lv_obj_t* setup = headerPill(p, 108, C_CARD, true);
  instant(setup, C_HIGHEST, 11, [](lv_event_t*) { showLampSetup(true); });
  lv_obj_center(text(setup, 0, 0, 0, &font_sans_12, C_TEXT, tr("Choose lights")));
  g_laList = scrollList(p, 12, 50, 348, 222);
}

static void buildLampSetup(lv_obj_t* screen) {
  g_lsPanel = addPanel(screen, tr("Choose lights"), [](lv_event_t*) { showLampSetup(false); });
  g_lsStatus = text(g_lsPanel, 12, 42, 240, &font_sans_12, C_MUTED);
  roundButton(g_lsPanel, 264, 9, 38, &sonos_icon_sync_18, C_BUTTON, C_BUTTON_DOWN, C_TEXT, 5,
              [](lv_event_t*) { lights::search(); });
  lv_obj_t* life = fill(box(g_lsPanel, 171, 14, 82, 28), C_CARD, 14);
  border(life, C_BORDER);
  instant(life, C_HIGHEST, 6, [](lv_event_t*) { showLifeSetup(true); });
  lv_obj_center(text(life, 0, 0, 0, &font_sans_12, C_TEXT, "Smart Life"));
  g_lsList = scrollList(g_lsPanel, 12, 64, 348, 208);
  // Only visible while there is an iHost that is not linked yet.
  g_lsHub = card(g_lsPanel, 12, 64, 340, 48, C_LOW, C_PRIMARY_DIM);
  instant(g_lsHub, C_HIGH, 0, [](lv_event_t*) { lights::pairHub(); });
  g_lsHubName = text(g_lsHub, 12, 7, 316, &font_sans_14b, C_TEXT);
  g_lsHubStatus = text(g_lsHub, 12, 26, 316, &font_sans_12, C_PRIMARY);
}

/// Almost everything behind a plug or switch is a light.
static const lv_image_dsc_t* lampIcon(const lights::Lamp& l) {
  if (l.kind == lights::Kind::Sensor) return &sonos_icon_door;
  if (l.kind == lights::Kind::Cover) return &sonos_icon_shutter;
  String name = l.name;
  name.toLowerCase();
  bool printer = name.indexOf("printer") >= 0;
  return printer ? &sonos_icon_printer : &sonos_icon_lamp;
}

/// A normal device takes one cell; a shutter or dimmable light takes two, with the
/// controls in the second cell.
static const int kLampW = 109, kLampH = 64, kLampGap = 6;

static void rebuildLampCards(const std::vector<lights::Lamp>& lamps) {
  int scrolled = lv_obj_get_scroll_y(g_laList);
  lv_obj_clean(g_laList);
  g_lampCards.clear();
  std::vector<int> used;  // number of occupied cells out of three, per row
  for (size_t i = 0; i < lamps.size(); i++) {
    LampCard c;
    c.id = lamps[i].id();
    bool cover = lamps[i].kind == lights::Kind::Cover;
    bool colour = lamps[i].kind == lights::Kind::Colour;
    int cells = cover || lamps[i].dimmable() ? 2 : 1;
    size_t row = 0;
    while (row < used.size() && used[row] + cells > 3) row++;
    if (row == used.size()) used.push_back(0);
    c.card = card(g_laList, used[row] * (kLampW + kLampGap), (int)row * (kLampH + kLampGap),
                  cells * kLampW + (cells - 1) * kLampGap, kLampH);
    used[row] += cells;
    // A door sensor can only be read, a shutter has its own buttons.
    if (lamps[i].kind != lights::Kind::Sensor && !cover) tappable(c.card, C_HIGH, onLamp, (intptr_t)i);
    c.icon = icon(c.card, lampIcon(lamps[i]), C_MUTED);
    lv_obj_set_pos(c.icon, 8, 6);
    c.status = text(c.card, 34, 9, 67, &font_sans_12, C_MUTED);
    lv_obj_set_style_text_align(c.status, LV_TEXT_ALIGN_RIGHT, 0);
    c.name = text(c.card, 9, 31, 94, &font_sans_12, C_TEXT);
    lv_obj_set_height(c.name, 2 * lv_font_get_line_height(&font_sans_12));  // a long name gets two lines
    c.slider = c.swatch = nullptr;
    for (int m = 0; cover && m < 3; m++) {
      static const lv_image_dsc_t* const signs[3] = {&sonos_icon_up, &sonos_icon_stop, &sonos_icon_down};
      lv_obj_t* b = fill(box(c.card, 106 + m * 38, 10, 35, 42), C_BUTTON, 10);
      tappable(b, C_BUTTON_DOWN, onLampMove, (intptr_t)(i * 3 + m));
      c.moves[m] = icon(b, signs[m], C_TEXT);
      lv_obj_center(c.moves[m]);
    }
    if (colour) {
      c.swatch = fill(box(c.card, 108, 17, 28, 28), C_TEXT, LV_RADIUS_CIRCLE);
      lv_obj_set_style_border_width(c.swatch, 2, 0);
      lv_obj_set_style_border_color(c.swatch, lv_color_hex(C_BORDER), 0);
      tappable(c.swatch, C_TEXT, onLampSwatch, (intptr_t)i);
      lv_obj_set_ext_click_area(c.swatch, 6);
    }
    if (lamps[i].dimmable()) {
      c.slider = slider(c.card, colour ? 154 : 120, 27, colour ? 50 : 84, 1, 100, onLampDim);
      lv_obj_set_ext_click_area(c.slider, 12);
    }
    g_lampCards.push_back(c);
  }
  if (lamps.empty()) emptyNote(g_laList, tr("No lights yet.\nTap Choose lights."));
  else box(g_laList, 0, (int)used.size() * (kLampH + kLampGap), 1, 2);  // ruimte onderaan
  lv_obj_update_layout(g_laList);
  lv_obj_scroll_to_y(g_laList, scrolled, LV_ANIM_OFF);
}

static String lampStatus(const lights::Lamp& l) {
  if (!l.online) return tr("No answer");
  if (l.kind == lights::Kind::Sensor) return tr(l.on ? "Open" : "Closed");
  if (l.kind == lights::Kind::Cover) return tr(l.move > 0 ? "Up" : l.move < 0 ? "Down" : "Stopped");
  if (!l.on) return tr("Off");
  return l.dimmable() ? percent(l.brightness) : String(tr("On"));
}

static void updateLampCards(const lights::State& s) {
  std::vector<lights::Lamp> lamps;
  for (const lights::Lamp& l : s.lamps) {
    if (l.shown && (g_laGroup.length() == 0 || l.group == g_laGroup)) lamps.push_back(l);
  }
  bool rebuild = lamps.size() != g_lampCards.size() || lamps.empty();
  for (size_t i = 0; !rebuild && i < lamps.size(); i++) rebuild = g_lampCards[i].id != lamps[i].id();
  if (rebuild) rebuildLampCards(lamps);
  for (size_t i = 0; i < lamps.size(); i++) {
    const LampCard& c = g_lampCards[i];
    const lights::Lamp& l = lamps[i];
    // Another name can give another icon.
    if (lv_image_get_src(c.icon) != lampIcon(l)) lv_image_set_src(c.icon, lampIcon(l));
    if (l.kind == lights::Kind::Sensor) {
      // Open stands out with an orange border, but does not look like a light that is on.
      bool open = l.on && l.online;
      setText(c.name, l.name);
      setText(c.status, lampStatus(l));
      lv_obj_set_style_border_color(c.card, lv_color_hex(open ? C_PRIMARY : C_BORDER), 0);
      lv_obj_set_style_text_color(c.name, lv_color_hex(l.online ? C_TEXT : C_MUTED), 0);
      lv_obj_set_style_text_color(c.status, lv_color_hex(open ? C_PRIMARY : C_MUTED), 0);
      setIconColor(c.icon, open ? C_PRIMARY : C_MUTED);
      continue;
    }
    if (l.kind == lights::Kind::Cover) {
      setText(c.name, l.name);
      setText(c.status, lampStatus(l));
      lv_obj_set_style_text_color(c.name, lv_color_hex(l.online ? C_TEXT : C_MUTED), 0);
      for (int m = 0; m < 3; m++) setIconColor(c.moves[m], !l.online ? C_MUTED : m != 1 && l.move == 1 - m ? C_PRIMARY : C_TEXT);
      continue;
    }
    // Only the lamp lights up, not the whole button.
    bool on = l.on && l.online;
    setText(c.name, l.name);
    setText(c.status, lampStatus(l));
    lv_obj_set_style_text_color(c.name, lv_color_hex(l.online ? C_TEXT : C_MUTED), 0);
    setIconColor(c.icon, on ? C_PRIMARY : C_MUTED);
    if (c.swatch != nullptr) {
      lv_obj_set_style_bg_color(c.swatch, hueColor(l.hue), 0);
      lv_obj_set_style_bg_color(c.swatch, hueColor(l.hue), LV_STATE_PRESSED);
    }
    if (c.slider == nullptr) continue;
    setSlider(c.slider, l.brightness);
    lv_obj_set_style_bg_color(c.slider, lv_color_hex(on ? C_PRIMARY : C_MUTED), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(c.slider, lv_color_hex(on ? C_PRIMARY : C_MUTED), LV_PART_KNOB);
  }
}

static void onLampName(lv_event_t* e) {
  g_lsChosen = g_lampRows[(size_t)(intptr_t)lv_event_get_user_data(e)].id;
  g_seenLamps = 0;
  updateLampDetail(lights::state());
  showPanel(g_ldPanel, true);
}

static void onLampShown(lv_event_t* e) {
  const LampRow& r = g_lampRows[(size_t)(intptr_t)lv_event_get_user_data(e)];
  lights::setShown(r.id, lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

static void updateLampSetup(const lights::State& s) {
  String status = tr("Tap a device for name and category");
  if (s.searching) status = tr("Looking for devices...");
  else if (s.searched && s.locked > 0) status = tr("Shelly with a password: does not work here");
  else if (s.searched && s.old > 0) status = tr("First generation Shelly: does not work");
  else if (s.lamps.empty()) status = "";
  setText(g_lsStatus, status);
  lv_obj_set_style_text_color(g_lsStatus, lv_color_hex(s.searching ? C_PRIMARY : C_MUTED), 0);
  bool pairing = s.hub == lights::Hub::Pairing;
  bool hub = pairing || s.hub == lights::Hub::Found;
  if (lv_obj_is_hidden(g_lsHub) == hub) {
    setHidden(g_lsHub, !hub);
    lv_obj_set_y(g_lsList, hub ? 118 : 64);
    lv_obj_set_height(g_lsList, hub ? 154 : 208);
  }
  setText(g_lsHubName, tr(pairing ? "Tap Allow on the iHost" : "Link iHost"));
  setText(g_lsHubStatus, tr(pairing ? "Open ihost.local in your browser within 5 minutes" : "For your Sonoffs. Tap to start"));
  bool rebuild = s.lamps.size() != g_lampRows.size() || s.lamps.empty();
  for (size_t i = 0; !rebuild && i < s.lamps.size(); i++) rebuild = g_lampRows[i].id != s.lamps[i].id();
  if (rebuild) {
    lv_obj_clean(g_lsList);
    g_lampRows.clear();
    for (size_t i = 0; i < s.lamps.size(); i++) {
      LampRow r;
      r.id = s.lamps[i].id();
      lv_obj_t* c = card(g_lsList, 0, (int)i * 54, 340, 48);
      tappable(c, C_HIGH, onLampName, (intptr_t)i);
      r.name = text(c, 12, 7, 260, &font_sans_14b, C_TEXT);
      r.status = text(c, 12, 26, 260, &font_sans_12, C_MUTED);
      r.shown = toggle(c, 290, 13, 36, 20, onLampShown, (intptr_t)i);
      g_lampRows.push_back(r);
    }
    if (s.lamps.empty()) emptyNote(g_lsList, tr(s.searching ? "One moment" : "Nothing found"));
    else box(g_lsList, 0, (int)s.lamps.size() * 54, 1, 2);
  }
  for (size_t i = 0; i < s.lamps.size(); i++) {
    const LampRow& r = g_lampRows[i];
    const lights::Lamp& l = s.lamps[i];
    setText(r.name, l.name);
    String what = l.kind == lights::Kind::Sensor ? String(tr("door sensor"))
                  : l.kind == lights::Kind::Hub    ? String(tr("switch"))
                  : l.kind == lights::Kind::Socket ? String(tr("plug"))
                  : l.kind == lights::Kind::Cover  ? String(tr("shutter"))
                  : l.viaLife()                    ? String(tr("light"))
                                                   : trf("output %s", String(l.channel + 1));
    String now = lampStatus(l);
    now.toLowerCase();
    setText(r.status, joinDot(joinDot(l.group.length() > 0 ? String(tr(l.group.c_str())) : l.model, what), now));
    lv_obj_set_style_text_color(r.status, lv_color_hex(l.online && l.on ? C_PRIMARY : C_MUTED), 0);
    setToggle(r.shown, l.shown);
  }
}

static void updateLamps() {
  lights::State s = lights::state();
  updateLampGroups(s);
  updateLampCards(s);
  if (!lv_obj_is_hidden(g_lsPanel)) updateLampSetup(s);
  if (!lv_obj_is_hidden(g_ldPanel)) updateLampDetail(s);
  if (!lv_obj_is_hidden(g_lcPanel)) updateLampColour(s);
  updateLifeSetup();
}

// ---------------------------------------------------------------------------
// Screensaver
// ---------------------------------------------------------------------------

static void buildSleep(lv_obj_t* screen) {
  g_sleep = fill(box(screen, 0, 0, kDisplayWidth, kDisplayHeight), C_SLEEP, 0);
  lv_obj_set_hidden(g_sleep, true);
  lv_obj_set_pos(icon(g_sleep, &sonos_icon_moon_18, 0xCC6019), 20, 18);
  text(g_sleep, 43, 20, 0, &font_mono_12, 0x7F858F, joinDot(tr("Dimmed"), percent(kDimPercent)).c_str());
  g_slGroup = text(g_sleep, 240, 19, 220, &font_sans_12, 0x7F858F);
  lv_obj_set_style_text_align(g_slGroup, LV_TEXT_ALIGN_RIGHT, 0);
  g_slClock = text(g_sleep, 0, 66, 0, &font_jost_64, 0xDCDDDF, "--:--");
  lv_obj_set_width(g_slClock, kDisplayWidth);
  lv_obj_set_style_text_align(g_slClock, LV_TEXT_ALIGN_CENTER, 0);
  g_slDate = text(g_sleep, 0, 146, 0, &font_sans_14, 0x7F858F);
  lv_obj_set_width(g_slDate, kDisplayWidth);
  lv_obj_set_style_text_align(g_slDate, LV_TEXT_ALIGN_CENTER, 0);
  fill(box(g_sleep, 20, 202, 440, 1), 0x191B1F, 0);
  g_slArt = artBox(g_sleep, 20, 212, kArtSmall, &sonos_icon_music_18);
  g_slTitle = text(g_sleep, 70, 216, 260, &font_sans_12, 0xDCDDDF);
  g_slArtist = text(g_sleep, 70, 233, 260, &font_sans_12, 0x787D87);
  lv_obj_t* hint = text(g_sleep, 340, 225, 120, &font_sans_12, 0xD66516, tr("Tap to wake"));
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_RIGHT, 0);
}

static void updateClock() {
  static const char* days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char* months[] = {"January", "February", "March", "April", "May", "June", "July",
                                 "August", "September", "October", "November", "December"};
  time_t now = time(nullptr);
  {
    app::Lock lock;
    if (!app::state().clockReady) return;  // time zone not known yet
  }
  if (now < 1700000000) return;  // time not fetched yet
  struct tm t;
  localtime_r(&now, &t);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  setText(g_slClock, buf);
  setText(g_slDate, String(tr(days[t.tm_wday])) + " " + String(t.tm_mday) + " " + tr(months[t.tm_mon]));
}

static void sleepLight() {
  if (g_dark) light(0);
  else light(g_autoDim && kDimPercent < g_brightness ? kDimPercent : g_brightness);
}

static void sleepNow() {
  g_asleep = true;
  if (g_saver) {
    updateClock();
    setHidden(g_sleep, false);
    app::setPage(Page::Sleep);
  }
  sleepLight();
}

/// Turns the screen off when nothing plays and back on (dimmed) when music starts.
static void updateDark(uint32_t now) {
  bool music;
  {
    app::Lock lock;
    const app::State& s = app::state();
    music = s.playing && !s.tv;
  }
  if (music) g_musicAt = now;
  uint32_t wait = g_offMinutes * 60000U;
  bool dark = wait > 0 && now - g_musicAt > wait && lv_display_get_inactive_time(nullptr) > wait;
  if (dark == g_dark) return;
  g_dark = dark;
  if (dark && !g_asleep) sleepNow();
  else if (g_asleep) sleepLight();
}

static void wakeUp() {
  g_asleep = false;
  g_dark = false;
  setHidden(g_sleep, true);
  light(g_brightness);
  app::setPage(lv_obj_is_hidden(g_waPanel) ? g_page : Page::Alarms);
  lv_display_trigger_activity(nullptr);
}

bool uiFilterTouch(bool pressed) {
  if (!pressed) {
    g_swallow = false;
    return false;
  }
  if (g_asleep) {
    g_swallow = true;  // this touch does nothing until the finger is gone
    wakeUp();
  }
  return !g_swallow;
}

// ---------------------------------------------------------------------------
// Messages and refreshing
// ---------------------------------------------------------------------------

void uiToast(const String& message, bool good) {
  lv_obj_set_style_bg_color(g_toast, lv_color_hex(good ? 0x1F3528 : 0x3A2023), 0);
  lv_obj_set_style_border_color(g_toast, lv_color_hex(good ? C_OK : C_ERROR), 0);
  setText(g_toast, message);
  setHidden(g_toast, false);
  g_toastUntil = millis() + 3500;
}

static bool changed(uint32_t& seen, uint32_t now) {
  if (seen == now) return false;
  seen = now;
  return true;
}

static void updateArt() {
  const lv_image_dsc_t *large, *small;
  artMain(&large, &small);
  showArt(g_npArt, large);
  showArt(g_slArt, small);
  for (size_t i = 0; i < g_muArt.size(); i++) showArt(g_muArt[i], artThumb(g_muWishes[i].url, g_muWishes[i].size));
  for (int i = 0; i < kNasPool; i++) {
    const ArtWish& w = g_naWishes[i];
    if (w.url.length() > 0) showArt(g_naRows[i].image, artThumb(w.url, w.size));
  }
  for (size_t i = 0; i < g_quArt.size(); i++) showArt(g_quArt[i], artThumb(g_quWishes[i].url, g_quWishes[i].size));
}

/// Only updates what really changed, a bit at a time.
static void onTick(lv_timer_t*) {
  uint32_t now = millis();
  if (changed(g_seenLink, app::versions.link)) {
    updateLink();
    g_seenRooms = 0;
    g_seenWifi = 0;
  }
  if (changed(g_seenNow, app::versions.now)) {
    updateNow();
    updateRooms();
  }
  if (changed(g_seenRooms, app::versions.rooms)) {
    updateRooms();
    updateVolume();
    updateGroups();
    updateNow();
    app::Lock lock;
    setText(g_muGroup, app::state().groupName);
  }
  if (changed(g_seenVolume, app::versions.volume)) updateVolume();
  if (g_page == Page::Music && changed(g_seenMusic, app::versions.music)) updateMusic();
  // Do not rebuild while scrolling or pressing.
  bool busy = isMoving(g_quList) || lv_indev_get_state(lv_indev_get_next(nullptr)) == LV_INDEV_STATE_PRESSED;
  if (g_page == Page::Queue && !busy && changed(g_seenQueue, app::versions.queue)) updateQueue();
  if (g_waArmedAt != 0 && now - g_waArmedAt > 3000) {
    g_waArmedAt = 0;
    g_seenAlarms = 0;
  }
  if (!lv_obj_is_hidden(g_waPanel) && !isMoving(g_waList) &&
      lv_indev_get_state(lv_indev_get_next(nullptr)) != LV_INDEV_STATE_PRESSED &&
      changed(g_seenAlarms, app::versions.alarms))
    updateAlarms();
  if (g_page == Page::Lights && changed(g_seenLamps, lights::version)) updateLamps();
  if (g_slStage == smartlife::Stage::Scan && !lv_obj_is_hidden(g_slPanel)) {
    lv_display_trigger_activity(nullptr);  // do not dim while scanning
  }
  if (changed(g_seenWifi, app::versions.wifi)) updateWifi();
  static bool started = false;
  if (!started && now > 1500) {
    started = true;
    bool fresh;
    {
      app::Lock lock;
      fresh = app::state().wifiName.length() == 0;
    }
    if (fresh) {  // first start: choose the wifi right away
      showPage(Page::Settings);
      showWifi(true);
    }
  }
  if (changed(g_seenNas, nas::version)) updateNas();
  // Only ask for covers when the list stands still.
  if (g_naWishesDirty && !lv_obj_is_hidden(g_naPanel) && !isMoving(g_naList)) {
    g_naWishesDirty = false;
    applyThumbWishes();
  }
  if (changed(g_seenSound, app::versions.sound)) updateSound();
  if (changed(g_seenArt, artVersion())) updateArt();
  if (changed(g_seenMsg, app::versions.notice)) {
    String m;
    bool good;
    {
      app::Lock lock;
      m = app::state().notice;
      good = app::state().noticeGood;
    }
    uiToast(m, good);
  }
  lv_indev_t* indev = lv_indev_get_next(nullptr);
  bool down = g_showDot && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED;
  setHidden(g_dot, !down);
  if (down) {
    lv_point_t at;
    lv_indev_get_point(indev, &at);
    lv_obj_set_pos(g_dot, at.x - 6, at.y - 6);
  }
  updateProgress();
  updateTimer();
  static uint32_t seenFaults = 0;
  if (changed(seenFaults, faults::version)) setText(g_seFaults, faults::text().length() > 0 ? String(tr("Last problems:")) + "\n" + faults::text() : String());
  static uint32_t memoryAt = 0;
  if (g_page == Page::Settings && now - memoryAt > 2000) {
    memoryAt = now;
    setText(g_seVersion, joinDot(trf("Version %s", VERSION), trf("%s kB free", String((int)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024))) + " (min " + String((int)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024)) + ")"));
  }
  if (g_forgetArmed != 0 && now - g_forgetArmed > 3000) {
    g_forgetArmed = 0;
    updateGroups();
  }
  if (g_clearArmed != 0 && now - g_clearArmed > 3000) disarmClear();
  if (g_updateArmed != 0 && now - g_updateArmed > 3000) {
    g_updateArmed = 0;
    setText(g_seUpdate, "");
  }
  if (g_toastUntil != 0 && (int32_t)(now - g_toastUntil) > 0) {
    g_toastUntil = 0;
    setHidden(g_toast, true);
  }
  if (g_asleep) {
    if (g_saver) updateClock();
  } else if ((g_autoDim || g_saver) && lv_display_get_inactive_time(nullptr) > kDimAfterMs) {
    sleepNow();
  }
  updateDark(now);
}

void uiInit() {
  Serial.println(kMark);
  Preferences prefs;
  if (prefs.begin("scherm", false)) {
    g_brightness = constrain((int)prefs.getInt("licht", 75), 10, 100);
    g_autoDim = prefs.getBool("dim", true);
    g_saver = prefs.getBool("klok", true);
    setLanguage((Language)constrain((int)prefs.getInt("taal", 0), 0, kLanguages - 1));
    g_layout = constrain((int)prefs.getInt("toetsen", 0), 0, 2);
    g_offMinutes = constrain((int)prefs.getInt("uit", 2), 0, 30);
    prefs.end();
  }
  loadSaved();
  nas::loadSettings();
  lv_obj_t* screen = lv_screen_active();
  lv_obj_remove_style_all(screen);
  fill(screen, C_BG, 0);
  lv_obj_set_scrollable(screen, false);
  // A finger always trembles a bit: only 16 pixels count as scrolling.
  lv_indev_set_scroll_limit(lv_indev_get_next(nullptr), 16);
  lv_indev_add_event_cb(lv_indev_get_next(nullptr), onTouch, LV_EVENT_PRESSED, nullptr);
  lv_indev_add_event_cb(lv_indev_get_next(nullptr), onTouch, LV_EVENT_CLICKED, nullptr);
  buildNav(screen);
  buildNow(screen);
  buildRooms(screen);
  buildMusic(screen);
  buildQueue(screen);
  buildVolume(screen);
  buildGroups(screen);
  buildLamps(screen);
  buildSettings(screen);
  buildTimerPanel(screen);
  buildAlarms(screen);
  buildNas(screen);
  buildWifi(screen);
  buildLampSetup(screen);
  buildLampDetail(screen);
  buildLampColour(screen);
  buildLifeSetup(screen);
  buildKeyboard(screen);
  buildSleep(screen);

  g_toast = lv_label_create(screen);
  fill(g_toast, 0x3A2023, 12);
  border(g_toast, C_ERROR);
  lv_obj_set_style_text_font(g_toast, &font_sans_12, 0);
  lv_obj_set_style_text_color(g_toast, lv_color_hex(C_TEXT), 0);
  lv_obj_set_style_pad_hor(g_toast, 12, 0);
  lv_obj_set_style_pad_ver(g_toast, 7, 0);
  lv_obj_set_style_max_width(g_toast, 340, 0);
  lv_obj_align(g_toast, LV_ALIGN_BOTTOM_MID, kNavW / 2, -8);
  lv_obj_set_hidden(g_toast, true);

  g_dot = fill(box(lv_layer_top(), 0, 0, 12, 12), 0x4ADE80, LV_RADIUS_CIRCLE);
  lv_obj_set_hidden(g_dot, true);

  showPage(Page::Now);
  onTick(nullptr);
  lv_timer_create(onTick, 50, nullptr);
  lv_refr_now(nullptr);
  light(g_brightness);
}
