/* SPDX-License-Identifier: MIT */

#include "display_profile.h"
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#define DISPLAY_WIDTH DT_PROP(DT_CHOSEN(zephyr_display), width)
#define DISPLAY_HEIGHT DT_PROP(DT_CHOSEN(zephyr_display), height)

const struct sweep_display_component_size sweep_display_component_sizes[SWEEP_COMPONENT_COUNT] = {
    [SWEEP_COMPONENT_OUTPUT] = {42, 24}, [SWEEP_COMPONENT_BATTERY] = {64, 32},
    [SWEEP_COMPONENT_SPLIT] = {72, 16}, [SWEEP_COMPONENT_LAYER] = {64, 16},
    [SWEEP_COMPONENT_LOGO] = {100, 30}, [SWEEP_COMPONENT_TITLE] = {128, 16},
    [SWEEP_COMPONENT_CODEX] = {152, 12}, [SWEEP_COMPONENT_TRACKPAD] = {152, 12},
    [SWEEP_COMPONENT_MODIFIERS] = {83, 23}, [SWEEP_COMPONENT_WPM] = {68, 16},
};

uint16_t sweep_display_components(void) {
  return BIT(SWEEP_COMPONENT_LOGO) | BIT(SWEEP_COMPONENT_TITLE) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_OUTPUT_STATUS) ? BIT(SWEEP_COMPONENT_OUTPUT) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_BATTERY_STATUS) ? BIT(SWEEP_COMPONENT_BATTERY) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_PERIPHERAL_STATUS) ? BIT(SWEEP_COMPONENT_SPLIT) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_LAYER_STATUS) ? BIT(SWEEP_COMPONENT_LAYER) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_CODEX_STATUS) ? BIT(SWEEP_COMPONENT_CODEX) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_TRACKPAD_STATUS) ? BIT(SWEEP_COMPONENT_TRACKPAD) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_INDICATORS_STATUS) ? BIT(SWEEP_COMPONENT_MODIFIERS) : 0) |
         (IS_ENABLED(CONFIG_CUSTOM_WIDGET_WPM_STATUS) ? BIT(SWEEP_COMPONENT_WPM) : 0);
}

struct sweep_display_rect sweep_display_component_rect(uint8_t component, uint8_t position) {
  const struct sweep_display_component_size size = sweep_display_component_sizes[component];
  const unsigned row = (position - 1) / SWEEP_LAYOUT_COLUMNS;
  const unsigned column = (position - 1) % SWEEP_LAYOUT_COLUMNS;
  const int16_t x = (DISPLAY_WIDTH - size.width) * column / (SWEEP_LAYOUT_COLUMNS - 1);
  const int16_t y = MIN((int)row * SWEEP_LAYOUT_STEP, DISPLAY_HEIGHT - size.height);
  return (struct sweep_display_rect){x, y, size.width, size.height};
}

static bool overlaps(struct sweep_display_rect a, struct sweep_display_rect b) {
  return a.x < b.x + b.width && b.x < a.x + a.width &&
         a.y < b.y + b.height && b.y < a.y + a.height;
}

/* Version, count, then entries: type, rotation, x/y (signed LE16),
 * rendered width/height, UTF-8 length, UTF-8, and packed MSB-first rows. */
bool sweep_display_decorations_decode(const uint8_t *data, size_t size,
                                      struct sweep_display_decoration *items, uint8_t *count) {
  *count = 0;
  if (!size) return true;
  if (size < 2 || data[0] != 1 || !data[1] || data[1] > SWEEP_DECORATIONS_MAX_COUNT) return false;
  const uint8_t expected = data[1];
  const uint8_t *end = data + size;
  data += 2;
  for (unsigned i = 0; i < expected; i++) {
    if (end - data < 9 || data[0] > 1 || data[1] > 3) return false;
    const uint8_t width = data[6];
    const uint8_t height = data[7];
    const uint8_t text_size = data[8];
    const size_t pixels = DIV_ROUND_UP(width, 8) * height;
    if (!pixels || pixels > SWEEP_DECORATION_BITMAP_BYTES ||
        text_size > SWEEP_DISPLAY_TITLE_MAX || (data[0] == 0) != (text_size > 0) ||
        end - data < 9 + text_size + pixels || memchr(data + 9, 0, text_size)) return false;
    items[i] = (struct sweep_display_decoration){
        .bounds = {(int16_t)sys_get_le16(data + 2), (int16_t)sys_get_le16(data + 4), width, height},
        .pixels = data + 9 + text_size, .pixel_bytes = pixels};
    data += 9 + text_size + pixels;
  }
  if (data != end) return false;
  *count = expected;
  return true;
}

void sweep_display_decoration_conflicts(const struct sweep_display_theme *theme,
                                        const struct sweep_display_decoration *items, uint8_t count,
                                        uint16_t *components, uint8_t *overlap, uint8_t *outside) {
  for (unsigned i = 0; i < count; i++) {
    const struct sweep_display_rect rect = items[i].bounds;
    if (rect.x < 0 || rect.y < 0 || rect.x + rect.width > DISPLAY_WIDTH ||
        rect.y + rect.height > DISPLAY_HEIGHT) {
      *outside |= BIT(i);
    }
    for (unsigned j = 0; j < i; j++) {
      if (overlaps(rect, items[j].bounds)) *overlap |= BIT(i) | BIT(j);
    }
    for (unsigned j = 0; j < SWEEP_COMPONENT_COUNT; j++) {
      if (theme->positions[j] &&
          overlaps(rect, sweep_display_component_rect(j, theme->positions[j]))) {
        *overlap |= BIT(i);
        *components |= BIT(j);
      }
    }
  }
}

uint16_t sweep_display_layout_conflicts(const uint8_t positions[SWEEP_COMPONENT_COUNT]) {
  uint16_t invalid = 0;
  for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
    if (!positions[i]) continue;
    const struct sweep_display_component_size size = sweep_display_component_sizes[i];
    if (positions[i] > SWEEP_LAYOUT_ROWS * SWEEP_LAYOUT_COLUMNS ||
        size.width > DISPLAY_WIDTH || size.height > DISPLAY_HEIGHT) {
      invalid |= BIT(i);
      continue;
    }
    const struct sweep_display_rect rect = sweep_display_component_rect(i, positions[i]);
    for (unsigned j = 0; j < i; j++) {
      if (positions[j] && positions[j] <= SWEEP_LAYOUT_ROWS * SWEEP_LAYOUT_COLUMNS &&
          overlaps(rect, sweep_display_component_rect(j, positions[j]))) {
        invalid |= BIT(i) | BIT(j);
      }
    }
  }
  return invalid;
}

void sweep_display_layout_seed(const struct sweep_display_content *content, uint8_t *positions) {
#define SLOT(row, column) (1 + (row) * SWEEP_LAYOUT_COLUMNS + (column))
  const bool minimal = content->profile.preset == SWEEP_DISPLAY_MINIMAL;
  const uint16_t supported = sweep_display_components();
  positions[SWEEP_COMPONENT_OUTPUT] = SLOT(0, 0);
  positions[SWEEP_COMPONENT_BATTERY] = SLOT(0, 2);
  positions[SWEEP_COMPONENT_SPLIT] = SLOT(minimal ? 6 : 4, 1);
  positions[SWEEP_COMPONENT_LAYER] = minimal ? SLOT(4, 1) : SLOT(9, 0);
  positions[SWEEP_COMPONENT_LOGO] = content->profile.widgets & SWEEP_DISPLAY_LOGO ? SLOT(2, 1) : 0;
  positions[SWEEP_COMPONENT_TITLE] = !minimal || content->title_size ? SLOT(minimal ? 7 : 6, 1) : 0;
  positions[SWEEP_COMPONENT_CODEX] = minimal ? 0 : SLOT(7, 1);
  positions[SWEEP_COMPONENT_TRACKPAD] = minimal || (supported & BIT(SWEEP_COMPONENT_CODEX)) ? 0 : SLOT(7, 1);
  positions[SWEEP_COMPONENT_MODIFIERS] = SLOT(9, 2);
  positions[SWEEP_COMPONENT_WPM] = content->profile.widgets & SWEEP_DISPLAY_WPM ? SLOT(5, 0) : 0;
  for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
    if (!(supported & BIT(i))) positions[i] = 0;
  }
#undef SLOT
}
