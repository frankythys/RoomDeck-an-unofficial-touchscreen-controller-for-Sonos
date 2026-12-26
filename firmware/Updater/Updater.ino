// RoomDeck updater: a small separate program on the board that receives new firmware
// over wifi. It has its own part of the memory: if an update fails, the board starts
// in here by itself and you can try again.
// Made by Franky Thys, https://shapecode.be
//
//   kern 1  loop()       screen and touch
//   kern 0  "receiver"   wifi and receiving the file
#include <Arduino.h>
#include <lvgl.h>

#include "board.h"
#include "display_init.h"
#include "receiver.h"
#include "touch_init.h"
#include "ui.h"

SET_LOOP_TASK_STACK_SIZE(16 * 1024);

void setup() {
  Serial.begin(115200);
  Serial.println("Updater started");
  if (psramFound()) heap_caps_malloc_extmem_enable(256);
  board::begin();
  if (!initDisplay()) {
    while (true) delay(1000);
  }
  initTouch();
  if (!initLvgl()) {
    setBacklight(100);
    displayGfx()->println("LVGL failed");
    while (true) delay(1000);
  }
  uiInit();
  lv_refr_now(nullptr);
  setBacklight(75);
  receiver::begin();
}

void loop() {
  uint32_t wait = lv_timer_handler();
  delay(wait > 5 ? 5 : (wait == 0 ? 1 : wait));
}
