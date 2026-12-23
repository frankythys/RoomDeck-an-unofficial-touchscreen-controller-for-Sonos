// Album covers: downloaded and shrunk in a separate task on core 0.
#pragma once

#include <Arduino.h>
#include <lvgl.h>
#include <vector>

constexpr int kArtMain = 112;   // cover on Now Playing
constexpr int kArtSmall = 40;   // cover on the screensaver and in the queue
constexpr int kArtThumb = 44;   // cover on Music

struct ArtWish {
  String url;
  int size = 0;
};

/// Reserves the memory and starts the task.
void artBegin();

/// Asks for the cover of the current track. Empty = no cover.
void artSetMain(const String& url);

/// Replaces the list of wanted small covers, most important first.
void artSetThumbs(const std::vector<ArtWish>& wishes);

// ---- Only from the screen task ----

/// Goes up when a cover appears or disappears.
uint32_t artVersion();

/// Prepares the latest cover. Both are nullptr when there is none.
void artMain(const lv_image_dsc_t** large, const lv_image_dsc_t** small);

/// Small cover, or nullptr as long as it is not there.
const lv_image_dsc_t* artThumb(const String& url, int size);
