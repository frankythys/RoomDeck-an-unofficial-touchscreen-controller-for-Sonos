#pragma once

#include <lvgl.h>

// Icons for LVGL 9.6.1 - 24x24, or 18/22/28 as in the name, A8 (only transparency, no color).
// Set the color yourself. Without a color LVGL draws them black.

// Puts the icon on an lv_image object and gives it a color.
static inline void sonos_icon_set(lv_obj_t *img, const lv_image_dsc_t *icoon, lv_color_t kleur)
{
    lv_image_set_src(img, icoon);
    lv_obj_set_style_image_recolor(img, kleur, 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
}

extern const lv_image_dsc_t sonos_icon_add;
extern const lv_image_dsc_t sonos_icon_airplay;
extern const lv_image_dsc_t sonos_icon_alarm_18;
extern const lv_image_dsc_t sonos_icon_album_18;
extern const lv_image_dsc_t sonos_icon_arrow_down;
extern const lv_image_dsc_t sonos_icon_arrow_down_18;
extern const lv_image_dsc_t sonos_icon_arrow_up;
extern const lv_image_dsc_t sonos_icon_arrow_up_18;
extern const lv_image_dsc_t sonos_icon_artist_18;
extern const lv_image_dsc_t sonos_icon_back;
extern const lv_image_dsc_t sonos_icon_bathroom;
extern const lv_image_dsc_t sonos_icon_bedroom;
extern const lv_image_dsc_t sonos_icon_bluetooth;
extern const lv_image_dsc_t sonos_icon_brightness;
extern const lv_image_dsc_t sonos_icon_brightness_18;
extern const lv_image_dsc_t sonos_icon_check;
extern const lv_image_dsc_t sonos_icon_check_18;
extern const lv_image_dsc_t sonos_icon_close;
extern const lv_image_dsc_t sonos_icon_delete;
extern const lv_image_dsc_t sonos_icon_delete_18;
extern const lv_image_dsc_t sonos_icon_door;
extern const lv_image_dsc_t sonos_icon_favorites;
extern const lv_image_dsc_t sonos_icon_group_add;
extern const lv_image_dsc_t sonos_icon_groups;
extern const lv_image_dsc_t sonos_icon_groups_18;
extern const lv_image_dsc_t sonos_icon_groups_22;
extern const lv_image_dsc_t sonos_icon_history;
extern const lv_image_dsc_t sonos_icon_home;
extern const lv_image_dsc_t sonos_icon_info;
extern const lv_image_dsc_t sonos_icon_kitchen;
extern const lv_image_dsc_t sonos_icon_lamp;
extern const lv_image_dsc_t sonos_icon_lamp_22;
extern const lv_image_dsc_t sonos_icon_library;
extern const lv_image_dsc_t sonos_icon_library_22;
extern const lv_image_dsc_t sonos_icon_link;
extern const lv_image_dsc_t sonos_icon_link_18;
extern const lv_image_dsc_t sonos_icon_menu;
extern const lv_image_dsc_t sonos_icon_moon;
extern const lv_image_dsc_t sonos_icon_moon_18;
extern const lv_image_dsc_t sonos_icon_more;
extern const lv_image_dsc_t sonos_icon_music;
extern const lv_image_dsc_t sonos_icon_music_18;
extern const lv_image_dsc_t sonos_icon_mute;
extern const lv_image_dsc_t sonos_icon_next;
extern const lv_image_dsc_t sonos_icon_now_playing;
extern const lv_image_dsc_t sonos_icon_now_playing_22;
extern const lv_image_dsc_t sonos_icon_pause_28;
extern const lv_image_dsc_t sonos_icon_play_28;
extern const lv_image_dsc_t sonos_icon_playlist;
extern const lv_image_dsc_t sonos_icon_power;
extern const lv_image_dsc_t sonos_icon_previous;
extern const lv_image_dsc_t sonos_icon_queue;
extern const lv_image_dsc_t sonos_icon_queue_22;
extern const lv_image_dsc_t sonos_icon_recent;
extern const lv_image_dsc_t sonos_icon_remove;
extern const lv_image_dsc_t sonos_icon_repeat;
extern const lv_image_dsc_t sonos_icon_rooms;
extern const lv_image_dsc_t sonos_icon_rooms_22;
extern const lv_image_dsc_t sonos_icon_search;
extern const lv_image_dsc_t sonos_icon_settings;
extern const lv_image_dsc_t sonos_icon_settings_22;
extern const lv_image_dsc_t sonos_icon_shuffle;
extern const lv_image_dsc_t sonos_icon_speaker_group;
extern const lv_image_dsc_t sonos_icon_speaker_group_18;
extern const lv_image_dsc_t sonos_icon_stop;
extern const lv_image_dsc_t sonos_icon_sync;
extern const lv_image_dsc_t sonos_icon_sync_18;
extern const lv_image_dsc_t sonos_icon_unlink;
extern const lv_image_dsc_t sonos_icon_unlink_18;
extern const lv_image_dsc_t sonos_icon_printer;
extern const lv_image_dsc_t sonos_icon_shutter;
extern const lv_image_dsc_t sonos_icon_up;
extern const lv_image_dsc_t sonos_icon_down;
extern const lv_image_dsc_t sonos_icon_volume;
extern const lv_image_dsc_t sonos_icon_volume_22;
extern const lv_image_dsc_t sonos_icon_volume_high;
extern const lv_image_dsc_t sonos_icon_volume_low;
extern const lv_image_dsc_t sonos_icon_volume_low_18;
extern const lv_image_dsc_t sonos_icon_volume_medium;
extern const lv_image_dsc_t sonos_icon_volume_mute;
extern const lv_image_dsc_t sonos_icon_volume_off;
extern const lv_image_dsc_t sonos_icon_wifi;
extern const lv_image_dsc_t sonos_icon_wifi_18;
