/* SPDX-License-Identifier: MIT */

#include "display_frame.h"

#include <lvgl.h>
#include <string.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>

#define FRAME_WIDTH SWEEP_FRAME_WIDTH
#define FRAME_HEIGHT SWEEP_FRAME_HEIGHT
BUILD_ASSERT(FRAME_WIDTH <= 512 && FRAME_HEIGHT <= 512 && SWEEP_FRAME_PAGES <= 256);

/* Zephyr's monochrome flush converts the buffer in place before sending it to the panel. */
void lvgl_flush_cb_mono(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);

static uint8_t working[SWEEP_FRAME_BYTES];
static bool complete = true;
K_MUTEX_DEFINE(frame_lock);
static uint8_t presented[SWEEP_FRAME_BYTES];
static uint32_t generation;

/* A transfer keeps one frame stable while the display continues refreshing. */
static struct bt_conn *reader;
static uint8_t frozen[SWEEP_FRAME_BYTES];
static uint32_t frozen_generation;
static uint8_t response[SWEEP_FRAME_RESPONSE_BYTES];
static size_t response_size;

static void capture_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
  const bool last = lv_display_flush_is_last(display);
  const int width = lv_area_get_width(area);
  const bool right_edge = area->x2 == FRAME_WIDTH - 1;
  if (area->x1 < 0 || area->y1 < 0 || area->x2 >= FRAME_WIDTH ||
      area->y2 >= FRAME_HEIGHT || area->x1 % 8 != 0 || (width % 8 != 0 && !right_edge)) {
    complete = false;
  } else {
    const size_t source_stride = lv_draw_buf_width_to_stride(width, LV_COLOR_FORMAT_I1);
    const uint8_t *source = pixels + 8; /* LVGL's two-entry BGRA palette. */
    for (int y = area->y1; y <= area->y2; y++, source += source_stride) {
      uint8_t *dest = working + y * SWEEP_FRAME_STRIDE + area->x1 / 8;
      const size_t bytes = DIV_ROUND_UP(width, 8);
      for (size_t x = 0; x < bytes; x++) {
        dest[x] = ~source[x]; /* Wire format uses 1 for black. */
      }
      if (right_edge) dest[bytes - 1] &= SWEEP_FRAME_LAST_BYTE_MASK;
    }
  }

  lvgl_flush_cb_mono(display, area, pixels);
  if (last) {
    if (complete) {
      k_mutex_lock(&frame_lock, K_FOREVER);
      memcpy(presented, working, sizeof(presented));
      if (++generation == 0) generation = 1;
      k_mutex_unlock(&frame_lock);
    }
    complete = true;
  }
}

void sweep_display_frame_init(void) {
  lv_display_t *display = lv_display_get_default();
  if (display && lv_display_get_color_format(display) == LV_COLOR_FORMAT_I1 &&
      lv_display_get_horizontal_resolution(display) == FRAME_WIDTH &&
      lv_display_get_vertical_resolution(display) == FRAME_HEIGHT) {
    lv_display_set_flush_cb(display, capture_flush);
  }
}

static void clear_reader(void) {
  if (reader) bt_conn_unref(reader);
  reader = NULL;
}

void sweep_display_frame_disconnected(struct bt_conn *conn) {
  k_mutex_lock(&frame_lock, K_FOREVER);
  if (reader == conn) clear_reader();
  k_mutex_unlock(&frame_lock);
}

ssize_t sweep_display_frame_read(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                 void *buf, uint16_t len, uint16_t offset) {
  k_mutex_lock(&frame_lock, K_FOREVER);
  const ssize_t result = reader == conn
      ? bt_gatt_attr_read(conn, attr, buf, len, offset, response, response_size)
      : BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
  k_mutex_unlock(&frame_lock);
  return result;
}

size_t sweep_display_frame_page(uint8_t *response, const uint8_t *pixels,
                                uint32_t generation, uint8_t page) {
  const size_t start = page * SWEEP_FRAME_PAGE_BYTES;
  const size_t count = MIN(SWEEP_FRAME_PAGE_BYTES, SWEEP_FRAME_BYTES - start);
  response[0] = 1;
  response[1] = page;
  sys_put_le16(FRAME_WIDTH, response + 2);
  sys_put_le16(FRAME_HEIGHT, response + 4);
  sys_put_le32(generation, response + 6);
  memcpy(response + 10, pixels + start, count);
  return 10 + count;
}

ssize_t sweep_display_frame_select(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                   const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
  ARG_UNUSED(attr);
  ARG_UNUSED(flags);
  if (offset != 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
  if (len != 1) return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
  const uint8_t page = *(const uint8_t *)buf;
  if (page >= SWEEP_FRAME_PAGES) return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);

  k_mutex_lock(&frame_lock, K_FOREVER);
  ssize_t result;
  if (generation == 0 || (page != 0 && reader != conn)) {
    result = BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
  } else {
    if (page == 0) {
      if (reader != conn) {
        clear_reader();
        reader = bt_conn_ref(conn);
      }
      frozen_generation = generation;
      memcpy(frozen, presented, sizeof(frozen));
    }
    response_size = sweep_display_frame_page(response, frozen, frozen_generation, page);
    result = len;
  }
  k_mutex_unlock(&frame_lock);
  return result;
}
