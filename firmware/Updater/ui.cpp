#include "ui.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "board.h"
#include "receiver.h"

LV_FONT_DECLARE(font_jost_64)
LV_FONT_DECLARE(font_jost_22)

// Same colors as RoomDeck itself.
static constexpr uint32_t C_PRIMARY = 0xF97316;
static constexpr uint32_t C_BG = 0x141518;
static constexpr uint32_t C_CARD = 0x212328;
static constexpr uint32_t C_HIGHEST = 0x343840;
static constexpr uint32_t C_TEXT = 0xF3F4F6;
static constexpr uint32_t C_MUTED = 0x9CA3AF;
static constexpr uint32_t C_BORDER = 0x2E3138;
static constexpr uint32_t C_BUTTON = 0x454B57;
static constexpr uint32_t C_BUTTON_DOWN = 0x646C7A;
static constexpr uint32_t C_ERROR = 0xF87171;
static constexpr uint32_t C_OK = 0x4ADE80;

using board::say;

static lv_obj_t *g_main, *g_help, *g_address, *g_bar, *g_error, *g_button;

static lv_obj_t* text(lv_obj_t* parent, int y, const lv_font_t* font, uint32_t color) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_width(l, 424);
  lv_obj_set_pos(l, 0, y);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_label_set_text(l, "");
  return l;
}

static void setText(lv_obj_t* l, const std::string& t) {
  if (strcmp(lv_label_get_text(l), t.c_str()) != 0) lv_label_set_text(l, t.c_str());
}

static void show(lv_obj_t* o, bool visible) {
  if (lv_obj_is_hidden(o) == visible) lv_obj_set_hidden(o, !visible);
}

static void refresh(lv_timer_t*) {
  using receiver::Step;
  receiver::Status s = receiver::status();
  bool busy = s.step == Step::Receiving || s.step == Step::Writing;
  std::string main, help, address;
  uint32_t color = C_TEXT;
  const lv_font_t* font = &font_jost_22;
  switch (s.step) {
    case Step::NoWifi:
      main = say("No wifi set up", "Geen wifi ingesteld");
      help = say("Choose your network in RoomDeck first, or use the USB cable.",
                 "Kies eerst je netwerk in RoomDeck, of gebruik de USB-kabel.");
      break;
    case Step::Connecting:
      main = say("Connecting to wifi...", "Verbinden met wifi...");
      help = s.wifi;
      break;
    case Step::Ready:
      main = s.code;
      font = &font_jost_64;
      color = C_PRIMARY;
      help = say("Start upload_wifi.bat on your computer and type this code.", "Start upload_wifi.bat op je pc en typ deze code.");
      address = std::string(say("Address: ", "Adres: ")) + s.address;
      break;
    case Step::Receiving:
      main = std::string(say("Receiving: ", "Ontvangen: ")) + std::to_string(s.percent) + "%";
      help = say("Nothing changes on the board yet.", "Er verandert nog niets op het bord.");
      break;
    case Step::Writing:
      main = say("Saving version ", "Versie ") + s.version + say(": ", " opslaan: ") + std::to_string(s.percent) + "%";
      help = say("Keep the power on.", "Laat de stroom aan.");
      break;
    case Step::Done:
      main = say("Installed: version ", "Klaar: versie ") + s.version;
      help = say("RoomDeck starts now.", "RoomDeck start nu op.");
      color = C_OK;
      break;
  }
  lv_obj_set_style_text_font(g_main, font, 0);
  lv_obj_set_style_text_color(g_main, lv_color_hex(color), 0);
  lv_obj_set_y(g_main, s.step == Step::Ready ? 18 : 34);
  setText(g_main, main);
  setText(g_help, help);
  setText(g_address, address);
  show(g_bar, busy);
  lv_bar_set_value(g_bar, s.percent, LV_ANIM_OFF);
  setText(g_error, s.error.empty() && !busy && s.step != Step::Done ? board::reason() : s.error);
  show(g_button, !busy && s.step != Step::Done);
}

void uiInit() {
  lv_obj_t* screen = lv_screen_active();
  lv_obj_remove_style_all(screen);
  lv_obj_set_style_bg_color(screen, lv_color_hex(C_BG), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  lv_obj_set_scrollable(screen, false);

  lv_obj_t* title = lv_label_create(screen);
  lv_obj_set_pos(title, 16, 12);
  lv_obj_set_style_text_font(title, &font_jost_22, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(C_TEXT), 0);
  lv_label_set_text(title, say("Update over wifi", "Bijwerken via wifi"));

  lv_obj_t* card = lv_obj_create(screen);
  lv_obj_remove_style_all(card);
  lv_obj_set_pos(card, 16, 48);
  lv_obj_set_size(card, 448, 144);
  lv_obj_set_scrollable(card, false);
  lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, lv_color_hex(C_BORDER), 0);
  lv_obj_set_style_pad_hor(card, 11, 0);

  g_main = text(card, 8, &font_jost_22, C_TEXT);
  g_help = text(card, 86, &font_sans_14, C_TEXT);
  g_address = text(card, 112, &font_sans_14, C_MUTED);
  g_bar = lv_bar_create(card);
  lv_obj_remove_style_all(g_bar);
  lv_obj_set_pos(g_bar, 32, 72);
  lv_obj_set_size(g_bar, 360, 6);
  for (lv_part_t part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
    lv_obj_set_style_bg_color(g_bar, lv_color_hex(part == LV_PART_MAIN ? C_HIGHEST : C_PRIMARY), part);
    lv_obj_set_style_bg_opa(g_bar, LV_OPA_COVER, part);
    lv_obj_set_style_radius(g_bar, 3, part);
  }

  g_error = text(screen, 200, &font_sans_14, C_ERROR);
  lv_obj_set_x(g_error, 28);

  g_button = lv_obj_create(screen);
  lv_obj_remove_style_all(g_button);
  lv_obj_set_pos(g_button, 150, 226);
  lv_obj_set_size(g_button, 180, 36);
  lv_obj_set_style_bg_color(g_button, lv_color_hex(C_BUTTON), 0);
  lv_obj_set_style_bg_color(g_button, lv_color_hex(C_BUTTON_DOWN), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(g_button, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(g_button, 18, 0);
  lv_obj_set_clickable(g_button, true);
  lv_obj_set_ext_click_area(g_button, 8);
  lv_obj_add_event_cb(g_button, [](lv_event_t*) { receiver::back(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* l = lv_label_create(g_button);
  lv_obj_set_style_text_font(l, &font_sans_14, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(C_TEXT), 0);
  lv_label_set_text(l, say("Back to RoomDeck", "Terug naar RoomDeck"));
  lv_obj_center(l);

  lv_timer_create(refresh, 100, nullptr);
  refresh(nullptr);
}

bool uiFilterTouch(bool pressed) { return pressed; }
