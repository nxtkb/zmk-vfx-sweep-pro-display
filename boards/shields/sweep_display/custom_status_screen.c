/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include "custom_status_screen.h"

#include <zephyr/logging/log.h>

#include "widgets/battery_status.h"
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_AUX_STATUS_LAYOUT)
#include "widgets/aux_status_layout.h"
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_CODEX_STATUS)
#include "widgets/codex_status.h"
#endif
#include "widgets/hid_indicators_status.h"
#include "widgets/kbd_name.h"
#include "widgets/layer_status.h"
#include "widgets/logo.h"
#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_PROFILE)
#include "display_frame.h"
#include "display_profile.h"
#include <stdio.h>
#include <string.h>
#include <zmk/ble.h>
#include <zmk/endpoints.h>
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
#include <zmk/usb.h>
#endif
#endif
#include "widgets/output_status.h"
#include "widgets/peripheral_status.h"
#include "widgets/trackpad_status.h"
#include "widgets/wpm_status.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

LV_FONT_DECLARE(lv_custom_symbol);

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_BATTERY_STATUS)
static struct zmk_widget_battery_status battery_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_OUTPUT_STATUS)
static struct zmk_widget_output_status output_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_PERIPHERAL_STATUS)
static struct zmk_widget_peripheral_status peripheral_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS)
static struct zmk_widget_layer_status layer_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_CODEX_STATUS)
static struct zmk_widget_codex_status codex_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_TRACKPAD_STATUS)
static struct zmk_widget_trackpad_status trackpad_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_WPM_STATUS)
static struct zmk_widget_wpm_status wpm_status_widget;
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_INDICATORS_STATUS)
static struct zmk_widget_hid_indicators_status indicators_status_widget;
#endif

static struct zmk_widget_logo logo_widget;
static struct zmk_widget_kbd_name kbd_name_widget;
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_AUX_STATUS_LAYOUT)
static struct zmk_widget_aux_status_layout aux_status_layout;
#endif

static void set_epaper_screen_style(lv_obj_t *obj) {
  lv_obj_set_style_bg_color(obj, lv_color_white(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_text_color(obj, lv_color_black(), LV_PART_MAIN);
  lv_obj_set_style_text_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(obj, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
}

static bool is_epaper_fill_bar(lv_obj_t *obj) {
  return lv_obj_get_child_count(obj) == 0 && lv_obj_get_width(obj) >= 8 &&
         lv_obj_get_height(obj) <= 2;
}

static void set_epaper_widget_style(lv_obj_t *obj) {
  if (is_epaper_fill_bar(obj)) {
    lv_obj_set_style_bg_color(obj, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
  } else {
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN);
  }
  lv_obj_set_style_text_color(obj, lv_color_black(), LV_PART_MAIN);
  lv_obj_set_style_text_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(obj, 0, LV_PART_MAIN);

  uint32_t child_count = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < child_count; i++) {
    set_epaper_widget_style(lv_obj_get_child(obj, i));
  }
}

#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_PROFILE)
static lv_obj_t *custom_title;
static struct {
  lv_obj_t *obj;
  lv_image_dsc_t image;
  LV_ATTRIBUTE_MEM_ALIGN uint8_t data[8 + SWEEP_DECORATION_BITMAP_BYTES];
} decorations[SWEEP_DECORATIONS_MAX_COUNT];
/* LVGL I1 uses an eight-byte BGRA palette, then MSB-first rows. */
static LV_ATTRIBUTE_MEM_ALIGN uint8_t logo_pixels[8 + SWEEP_DISPLAY_LOGO_BYTES] = {
    255, 255, 255, 255, 0, 0, 0, 255};
static LV_ATTRIBUTE_MEM_ALIGN uint8_t title_pixels[8 + SWEEP_DISPLAY_TITLE_BYTES] = {
    255, 255, 255, 255, 0, 0, 0, 255};
static const lv_image_dsc_t custom_logo_image = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I1,
               .w = SWEEP_DISPLAY_LOGO_SIZE, .h = SWEEP_DISPLAY_LOGO_SIZE, .stride = 4},
    .data_size = sizeof(logo_pixels), .data = logo_pixels,
};
static const lv_image_dsc_t custom_title_image = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I1,
               .w = SWEEP_DISPLAY_TITLE_WIDTH, .h = SWEEP_DISPLAY_TITLE_HEIGHT, .stride = 16},
    .data_size = sizeof(title_pixels), .data = title_pixels,
};

static void set_hidden(lv_obj_t *widget, bool hidden) {
  if (hidden) {
    lv_obj_add_flag(widget, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(widget, LV_OBJ_FLAG_HIDDEN);
  }
}

static lv_obj_t *component_object(unsigned component, bool custom_text) {
  switch (component) {
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_OUTPUT_STATUS)
  case SWEEP_COMPONENT_OUTPUT: return zmk_widget_output_status_obj(&output_status_widget);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_BATTERY_STATUS)
  case SWEEP_COMPONENT_BATTERY: return zmk_widget_battery_status_obj(&battery_status_widget);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_PERIPHERAL_STATUS)
  case SWEEP_COMPONENT_SPLIT: return zmk_widget_peripheral_status_obj(&peripheral_status_widget);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS)
  case SWEEP_COMPONENT_LAYER: return zmk_widget_layer_status_obj(&layer_status_widget);
#endif
  case SWEEP_COMPONENT_LOGO: return zmk_widget_logo_obj(&logo_widget);
  case SWEEP_COMPONENT_TITLE: return custom_text ? custom_title : zmk_widget_kbd_name_obj(&kbd_name_widget);
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_CODEX_STATUS)
  case SWEEP_COMPONENT_CODEX: return zmk_widget_codex_status_obj(&codex_status_widget);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_TRACKPAD_STATUS)
  case SWEEP_COMPONENT_TRACKPAD: return zmk_widget_trackpad_status_obj(&trackpad_status_widget);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_INDICATORS_STATUS)
  case SWEEP_COMPONENT_MODIFIERS: return zmk_widget_hid_indicators_status_obj(&indicators_status_widget);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_WPM_STATUS)
  case SWEEP_COMPONENT_WPM: return zmk_widget_wpm_status_obj(&wpm_status_widget);
#endif
  default: return NULL;
  }
}

static bool sized_label(unsigned component) {
  return component == SWEEP_COMPONENT_LAYER || component == SWEEP_COMPONENT_SPLIT ||
         component == SWEEP_COMPONENT_WPM || component == SWEEP_COMPONENT_TITLE ||
         component == SWEEP_COMPONENT_BATTERY;
}

static void set_component_sizes(bool custom) {
  for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
    lv_obj_t *obj = component_object(i, false);
    if (obj == NULL) continue;
    if (sized_label(i)) {
      const struct sweep_display_component_size size = sweep_display_component_sizes[i];
      lv_label_set_long_mode(obj, custom ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_WRAP);
      lv_obj_set_size(obj, custom ? size.width : LV_SIZE_CONTENT,
                     custom ? size.height : LV_SIZE_CONTENT);
      if (custom && i != SWEEP_COMPONENT_BATTERY)
        lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
      else if (i != SWEEP_COMPONENT_BATTERY)
        lv_obj_remove_local_style_prop(obj, LV_STYLE_TEXT_ALIGN, LV_PART_MAIN);
    }
  }
  lv_obj_set_width(zmk_widget_logo_obj(&logo_widget),
                   custom ? sweep_display_component_sizes[SWEEP_COMPONENT_LOGO].width : lv_pct(100));
}

static void set_decorations(const struct sweep_display_theme *theme, size_t size) {
  struct sweep_display_decoration items[SWEEP_DECORATIONS_MAX_COUNT];
  uint8_t count = 0;
  if (size > SWEEP_THEME_LAYOUT_SIZE) {
    sweep_display_decorations_decode(theme->decorations, size - SWEEP_THEME_LAYOUT_SIZE, items, &count);
  }
  for (unsigned i = 0; i < ARRAY_SIZE(decorations); i++) {
    if (i >= count) {
      if (decorations[i].obj) set_hidden(decorations[i].obj, true);
      continue;
    }
    const struct sweep_display_decoration *item = &items[i];
    const struct sweep_display_rect bounds = item->bounds;
    if (!decorations[i].obj) {
      decorations[i].obj = lv_image_create(lv_obj_get_parent(custom_title));
      static const uint8_t palette[] = {255, 255, 255, 255, 0, 0, 0, 255};
      memcpy(decorations[i].data, palette, sizeof(palette));
    }
    lv_image_cache_drop(&decorations[i].image);
    decorations[i].image = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I1,
                   .w = bounds.width, .h = bounds.height, .stride = DIV_ROUND_UP(bounds.width, 8)},
        .data_size = 8 + item->pixel_bytes, .data = decorations[i].data};
    memcpy(decorations[i].data + 8, item->pixels, item->pixel_bytes);
    lv_image_set_src(decorations[i].obj, &decorations[i].image);
    lv_obj_align(decorations[i].obj, LV_ALIGN_TOP_LEFT, bounds.x, bounds.y);
    set_hidden(decorations[i].obj, false);
    lv_obj_invalidate(decorations[i].obj);
  }
}

void sweep_display_set_theme(const struct sweep_display_theme *theme, size_t size) {
  static bool sized_for_custom;
  const bool custom = size >= SWEEP_THEME_LAYOUT_SIZE;
  const struct sweep_display_content *content = &theme->content;
  const struct sweep_display_profile profile = content->profile;
  const bool minimal = profile.preset == SWEEP_DISPLAY_MINIMAL;

  if (content->custom_logo) {
    memcpy(logo_pixels + 8, content->logo_pixels, sizeof(content->logo_pixels));
    lv_image_cache_drop(&custom_logo_image);
  }
  zmk_widget_logo_set_custom(&logo_widget, content->custom_logo ? &custom_logo_image : NULL);
  if (content->title_size) {
    memcpy(title_pixels + 8, content->title_pixels, sizeof(content->title_pixels));
    lv_image_cache_drop(&custom_title_image);
    lv_obj_align(custom_title, LV_ALIGN_TOP_MID, 0, minimal ? 121 : 96);
    lv_obj_invalidate(custom_title);
  }
  if (custom != sized_for_custom) {
    set_component_sizes(custom);
    sized_for_custom = custom;
  }
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_AUX_STATUS_LAYOUT)
  aux_status_layout.manual = custom;
#endif
  set_decorations(theme, size);
  if (custom) {
    set_hidden(component_object(SWEEP_COMPONENT_TITLE, false), content->title_size != 0);
    set_hidden(custom_title, content->title_size == 0);
    for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
      lv_obj_t *obj = component_object(i, content->title_size != 0);
      if (obj == NULL) continue;
      const uint8_t position = theme->positions[i];
      set_hidden(obj, !position);
      if (position) {
        const struct sweep_display_rect rect = sweep_display_component_rect(i, position);
        lv_obj_align(obj, LV_ALIGN_TOP_LEFT, rect.x, rect.y);
      }
    }
    return;
  }
  set_hidden(custom_title, content->title_size == 0);
  set_hidden(zmk_widget_logo_obj(&logo_widget), !(profile.widgets & SWEEP_DISPLAY_LOGO));
  lv_obj_align(zmk_widget_logo_obj(&logo_widget), LV_ALIGN_TOP_MID, 0, 34);
  set_hidden(zmk_widget_kbd_name_obj(&kbd_name_widget), minimal || content->title_size != 0);
  lv_obj_align(zmk_widget_kbd_name_obj(&kbd_name_widget), LV_ALIGN_TOP_MID, 0, 96);
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_OUTPUT_STATUS)
  set_hidden(component_object(SWEEP_COMPONENT_OUTPUT, false), false);
  lv_obj_align(component_object(SWEEP_COMPONENT_OUTPUT, false), LV_ALIGN_TOP_LEFT, 0, 0);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_BATTERY_STATUS)
  set_hidden(component_object(SWEEP_COMPONENT_BATTERY, false), false);
  lv_obj_align(component_object(SWEEP_COMPONENT_BATTERY, false), LV_ALIGN_TOP_RIGHT, 0, 0);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_INDICATORS_STATUS)
  set_hidden(component_object(SWEEP_COMPONENT_MODIFIERS, false), false);
  lv_obj_align(component_object(SWEEP_COMPONENT_MODIFIERS, false), LV_ALIGN_BOTTOM_RIGHT, 0, 0);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_WPM_STATUS)
  set_hidden(zmk_widget_wpm_status_obj(&wpm_status_widget), !(profile.widgets & SWEEP_DISPLAY_WPM));
  lv_obj_align(zmk_widget_wpm_status_obj(&wpm_status_widget), LV_ALIGN_BOTTOM_LEFT, 0,
               IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS) ? -14 : 0);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS)
  set_hidden(zmk_widget_layer_status_obj(&layer_status_widget), false);
  lv_obj_align(zmk_widget_layer_status_obj(&layer_status_widget),
               minimal ? LV_ALIGN_CENTER : LV_ALIGN_BOTTOM_LEFT, 0, 0);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_PERIPHERAL_STATUS)
  set_hidden(zmk_widget_peripheral_status_obj(&peripheral_status_widget), false);
  lv_obj_align(zmk_widget_peripheral_status_obj(&peripheral_status_widget),
               LV_ALIGN_TOP_MID, 0, minimal ? 104 : 70);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_AUX_STATUS_LAYOUT)
  aux_status_layout.hidden = minimal;
  zmk_widget_aux_status_layout_refresh(&aux_status_layout);
#endif
}

#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_THEME_PREVIEW)
bool sweep_display_render_theme(const struct sweep_display_theme *candidate, size_t candidate_size,
                                const struct sweep_display_theme *active, size_t active_size, uint8_t *pixels) {
  lv_obj_t *screen = lv_obj_get_parent(custom_title);
  lv_display_t *display = lv_obj_get_display(screen);
  lv_draw_buf_t buffer;
  static LV_ATTRIBUTE_MEM_ALIGN uint8_t storage[
      LV_DRAW_BUF_SIZE(SWEEP_FRAME_WIDTH, SWEEP_FRAME_HEIGHT, LV_COLOR_FORMAT_I1)];
  if (lv_draw_buf_init(&buffer, SWEEP_FRAME_WIDTH, SWEEP_FRAME_HEIGHT, LV_COLOR_FORMAT_I1,
                       LV_STRIDE_AUTO, storage, sizeof(storage)) != LV_RESULT_OK) {
    return false;
  }

  /* Runs on the same display queue as the refresh timer. Restore before
   * enabling physical display invalidation again. */
  lv_display_enable_invalidation(display, false);
  sweep_display_set_theme(candidate, candidate_size);
  const lv_result_t result = lv_snapshot_take_to_draw_buf(screen, LV_COLOR_FORMAT_I1, &buffer);
  sweep_display_set_theme(active, active_size);
  lv_obj_update_layout(screen);
  lv_display_enable_invalidation(display, true);

  if (result != LV_RESULT_OK || buffer.header.w != SWEEP_FRAME_WIDTH ||
      buffer.header.h != SWEEP_FRAME_HEIGHT) {
    return false;
  }
  for (size_t y = 0; y < SWEEP_FRAME_HEIGHT; y++) {
    const uint8_t *row = buffer.data + 8 + buffer.header.stride * y;
    uint8_t *dest = pixels + y * SWEEP_FRAME_STRIDE;
    for (size_t x = 0; x < SWEEP_FRAME_STRIDE; x++) {
      dest[x] = ~row[x];
    }
    dest[SWEEP_FRAME_STRIDE - 1] &= SWEEP_FRAME_LAST_BYTE_MASK;
  }
  return true;
}
#endif

static uint8_t append_status_text(uint8_t *buffer, const char *text, size_t limit) {
  size_t len = strnlen(text, limit);
  if (len == limit) {
    while (len && ((uint8_t)text[len] & 0xc0) == 0x80) len--;
  }
  memcpy(buffer, text, len);
  return len;
}

uint8_t sweep_display_capture_status(uint8_t data[SWEEP_DISPLAY_STATUS_BYTES]) {
  /* Version, flags, BLE slot, two batteries, USB power bits, modifier bits,
   * three byte lengths, then layer, Codex and trackpad text. */
  memset(data, 0, 10);
  data[0] = 1;
  data[2] = zmk_ble_active_profile_index() + 1;
  data[3] = data[4] = UINT8_MAX;
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
  if (zmk_usb_is_powered()) data[1] |= BIT(0);
#endif
  if (zmk_endpoint_get_selected().transport == ZMK_TRANSPORT_USB) data[1] |= BIT(1);
  if (!zmk_ble_active_profile_is_open()) data[1] |= BIT(2);
  if (zmk_ble_active_profile_is_connected()) data[1] |= BIT(3);
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_PERIPHERAL_STATUS)
  data[1] |= BIT(4);
  if (peripheral_status_widget.preview_connected) data[1] |= BIT(5);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_BATTERY_STATUS)
  data[3] = battery_status_widget.preview_levels[0];
  data[4] = battery_status_widget.preview_levels[1];
  data[5] = battery_status_widget.preview_usb;
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_INDICATORS_STATUS)
  data[1] |= BIT(6);
  data[6] = indicators_status_widget.last_active_mask;
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS)
  data[7] = append_status_text(data + 10, lv_label_get_text(layer_status_widget.obj), 18);
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_CODEX_STATUS)
  if (aux_status_layout.show_codex) {
    data[8] = append_status_text(data + 10 + data[7], lv_label_get_text(codex_status_widget.label), 24);
  }
#endif
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_TRACKPAD_STATUS)
  if (aux_status_layout.show_trackpad) {
    char text[31];
    snprintf(text, sizeof(text), "%s %s %s", lv_label_get_text(trackpad_status_widget.mode_label),
             lv_label_get_text(trackpad_status_widget.pointer_speed_label),
             lv_label_get_text(trackpad_status_widget.scroll_speed_label));
    data[9] = append_status_text(data + 10 + data[7] + data[8], text, 30);
  }
#endif
  return 10 + data[7] + data[8] + data[9];
}
#endif

lv_obj_t *zmk_display_status_screen() {
  lv_obj_t *screen;
  screen = lv_obj_create(NULL);

  set_epaper_screen_style(screen);
#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_AUX_STATUS_LAYOUT)
  zmk_widget_aux_status_layout_init(&aux_status_layout);
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_OUTPUT_STATUS)
  zmk_widget_output_status_init(&output_status_widget, screen);
  set_epaper_widget_style(zmk_widget_output_status_obj(&output_status_widget));
  lv_obj_set_style_text_font(
      zmk_widget_output_status_obj(&output_status_widget), &lv_custom_symbol,
      LV_PART_MAIN);
  lv_obj_align(zmk_widget_output_status_obj(&output_status_widget),
               LV_ALIGN_TOP_LEFT, 0, 0);
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_BATTERY_STATUS)
  zmk_widget_battery_status_init(&battery_status_widget, screen);
  set_epaper_widget_style(
      zmk_widget_battery_status_obj(&battery_status_widget));
  lv_obj_align(zmk_widget_battery_status_obj(&battery_status_widget),
               LV_ALIGN_TOP_RIGHT, 0, 0);
#endif

  zmk_widget_logo_init(&logo_widget, screen);
  set_epaper_widget_style(zmk_widget_logo_obj(&logo_widget));
  lv_obj_align(zmk_widget_logo_obj(&logo_widget), LV_ALIGN_TOP_MID, 0, 34);

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_PERIPHERAL_STATUS)
  zmk_widget_peripheral_status_init(&peripheral_status_widget, screen);
  set_epaper_widget_style(
      zmk_widget_peripheral_status_obj(&peripheral_status_widget));
  lv_obj_set_style_text_font(
      zmk_widget_peripheral_status_obj(&peripheral_status_widget),
      &lv_custom_symbol, LV_PART_MAIN);
  lv_obj_align(zmk_widget_peripheral_status_obj(&peripheral_status_widget),
               LV_ALIGN_TOP_MID, 0, 70);
#endif

  zmk_widget_kbd_name_init(&kbd_name_widget, screen);
  set_epaper_widget_style(zmk_widget_kbd_name_obj(&kbd_name_widget));
  lv_obj_align(zmk_widget_kbd_name_obj(&kbd_name_widget), LV_ALIGN_TOP_MID, 0,
               96);

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_TRACKPAD_STATUS)
  zmk_widget_trackpad_status_init(&trackpad_status_widget, screen);
  set_epaper_widget_style(
      zmk_widget_trackpad_status_obj(&trackpad_status_widget));
  zmk_widget_aux_status_layout_register(
      &aux_status_layout, ZMK_AUX_STATUS_COMPONENT_TRACKPAD,
      zmk_widget_trackpad_status_obj(&trackpad_status_widget));
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_CODEX_STATUS)
  zmk_widget_codex_status_init(&codex_status_widget, screen);
  zmk_widget_aux_status_layout_register(
      &aux_status_layout, ZMK_AUX_STATUS_COMPONENT_CODEX,
      zmk_widget_codex_status_obj(&codex_status_widget));
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS)
  zmk_widget_layer_status_init(&layer_status_widget, screen);
  set_epaper_widget_style(zmk_widget_layer_status_obj(&layer_status_widget));
  lv_obj_align(zmk_widget_layer_status_obj(&layer_status_widget),
               LV_ALIGN_BOTTOM_LEFT, 0, 0);
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_WPM_STATUS)
  zmk_widget_wpm_status_init(&wpm_status_widget, screen);
  set_epaper_widget_style(zmk_widget_wpm_status_obj(&wpm_status_widget));
  lv_obj_align(zmk_widget_wpm_status_obj(&wpm_status_widget),
               LV_ALIGN_BOTTOM_LEFT, 0,
               IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS) ? -14 : 0);
#endif

#if IS_ENABLED(CONFIG_CUSTOM_WIDGET_INDICATORS_STATUS)
  zmk_widget_hid_indicators_status_init(&indicators_status_widget, screen);
  set_epaper_widget_style(
      zmk_widget_hid_indicators_status_obj(&indicators_status_widget));
  lv_obj_align(zmk_widget_hid_indicators_status_obj(&indicators_status_widget),
               LV_ALIGN_BOTTOM_RIGHT, 0, 0);
#endif

#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_PROFILE)
#if SWEEP_DISPLAY_FRAME_SUPPORTED
  sweep_display_frame_init();
#endif
  custom_title = lv_image_create(screen);
  lv_image_set_src(custom_title, &custom_title_image);
  sweep_display_profile_apply();
#elif IS_ENABLED(CONFIG_CUSTOM_WIDGET_AUX_STATUS_LAYOUT)
  zmk_widget_aux_status_layout_refresh(&aux_status_layout);
#endif
  return screen;
}
