/* SPDX-License-Identifier: MIT */

#pragma once

#include <zephyr/bluetooth/gatt.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#define SWEEP_DISPLAY_FRAME_SUPPORTED \
  (IS_ENABLED(CONFIG_LV_COLOR_DEPTH_1) && !IS_ENABLED(CONFIG_LV_Z_FLUSH_THREAD))

#define SWEEP_FRAME_WIDTH DT_PROP(DT_CHOSEN(zephyr_display), width)
#define SWEEP_FRAME_HEIGHT DT_PROP(DT_CHOSEN(zephyr_display), height)
#define SWEEP_FRAME_STRIDE DIV_ROUND_UP(SWEEP_FRAME_WIDTH, 8)
#define SWEEP_FRAME_BYTES (SWEEP_FRAME_STRIDE * SWEEP_FRAME_HEIGHT)
#define SWEEP_FRAME_LAST_BYTE_MASK (0xffu << ((8 - SWEEP_FRAME_WIDTH % 8) % 8))
#define SWEEP_FRAME_PAGE_BYTES 384
#define SWEEP_FRAME_PAGES DIV_ROUND_UP(SWEEP_FRAME_BYTES, SWEEP_FRAME_PAGE_BYTES)
#define SWEEP_FRAME_RESPONSE_BYTES (10 + SWEEP_FRAME_PAGE_BYTES)

size_t sweep_display_frame_page(uint8_t *response, const uint8_t *pixels,
                                uint32_t generation, uint8_t page);

void sweep_display_frame_init(void);
void sweep_display_frame_disconnected(struct bt_conn *conn);
ssize_t sweep_display_frame_read(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                 void *buf, uint16_t len, uint16_t offset);
ssize_t sweep_display_frame_select(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                   const void *buf, uint16_t len, uint16_t offset, uint8_t flags);
