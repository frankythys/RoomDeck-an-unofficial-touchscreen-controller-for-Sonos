// The one screen of the updater.
#pragma once

void uiInit();

/// display_init.cpp asks this from every program; here LVGL may see every touch.
bool uiFilterTouch(bool pressed);
