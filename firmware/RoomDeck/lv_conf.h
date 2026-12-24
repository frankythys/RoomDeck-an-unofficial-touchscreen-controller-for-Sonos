/* lv_conf.h for LVGL 9.6.1 (RGB565, own fonts in the sketch folder).
   Arduino only finds this file in the libraries folder: copy it there. */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565

/* Fixed block in fast internal RAM. initLvgl() adds PSRAM to it. */
#define LV_USE_STDLIB_MALLOC LV_STDLIB_BUILTIN
#define LV_MEM_SIZE (80 * 1024U)

/* Refresh every 16 ms instead of the default 33 ms. */
#define LV_DEF_REFR_PERIOD 16

/* Only the default font of LVGL; the rest is in font_*.c. */
#define LV_FONT_MONTSERRAT_14 1
#define LV_USE_FONT_PLACEHOLDER 0

#define LV_USE_LOG 0

/* Arduino compiles everything for size; for drawing, speed matters. */
#if defined(ESP_PLATFORM) && !defined(__ASSEMBLER__)
#pragma GCC optimize("O2")
#endif

/* For signing in to Smart Life. */
#define LV_USE_QRCODE 1

#endif /* LV_CONF_H */
