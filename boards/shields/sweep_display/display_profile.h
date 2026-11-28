/* SPDX-License-Identifier: MIT */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum sweep_display_preset {
  SWEEP_DISPLAY_DEFAULT,
  SWEEP_DISPLAY_MINIMAL,
};

enum sweep_display_widget {
  SWEEP_DISPLAY_LOGO = 1,
  SWEEP_DISPLAY_WPM = 2,
};

struct sweep_display_profile {
  uint8_t preset;
  uint8_t widgets;
};

#define SWEEP_DISPLAY_TITLE_MAX 48
#define SWEEP_DISPLAY_TITLE_WIDTH 128
#define SWEEP_DISPLAY_TITLE_HEIGHT 16
#define SWEEP_DISPLAY_LOGO_SIZE 30
#define SWEEP_DISPLAY_LOGO_BYTES 120
#define SWEEP_DISPLAY_TITLE_BYTES 256
#define SWEEP_DISPLAY_STATUS_BYTES 82

struct sweep_display_content {
  uint8_t version;
  struct sweep_display_profile profile;
  uint8_t title_size;
  uint8_t custom_logo;
  uint8_t title[SWEEP_DISPLAY_TITLE_MAX];
  uint8_t title_pixels[SWEEP_DISPLAY_TITLE_BYTES];
  uint8_t logo_pixels[SWEEP_DISPLAY_LOGO_BYTES];
};

/* Component indices and anchor encoding are part of layout protocol v1. */
enum sweep_display_component {
  SWEEP_COMPONENT_OUTPUT, SWEEP_COMPONENT_BATTERY, SWEEP_COMPONENT_SPLIT,
  SWEEP_COMPONENT_LAYER, SWEEP_COMPONENT_LOGO, SWEEP_COMPONENT_TITLE,
  SWEEP_COMPONENT_CODEX, SWEEP_COMPONENT_TRACKPAD, SWEEP_COMPONENT_MODIFIERS,
  SWEEP_COMPONENT_WPM, SWEEP_COMPONENT_COUNT,
};

#define SWEEP_LAYOUT_ROWS 10
#define SWEEP_LAYOUT_COLUMNS 3
#define SWEEP_LAYOUT_STEP 16
#define SWEEP_DECORATIONS_MAX_COUNT CONFIG_SWEEP_DISPLAY_DECORATION_COUNT
#define SWEEP_DECORATION_BITMAP_BYTES 320
#define SWEEP_DECORATIONS_MAX_BYTES \
  (2 + SWEEP_DECORATIONS_MAX_COUNT * (9 + SWEEP_DISPLAY_TITLE_MAX + SWEEP_DECORATION_BITMAP_BYTES))

struct sweep_display_theme {
  struct sweep_display_content content;
  uint8_t positions[SWEEP_COMPONENT_COUNT]; /* 0 hides; 1 + row * 3 + column. */
  uint8_t decorations[SWEEP_DECORATIONS_MAX_BYTES];
};

#define SWEEP_THEME_LAYOUT_SIZE offsetof(struct sweep_display_theme, decorations)

struct sweep_display_component_size { uint8_t width, height; };
struct sweep_display_rect { int16_t x, y; uint8_t width, height; };
struct sweep_display_decoration {
  struct sweep_display_rect bounds;
  const uint8_t *pixels;
  size_t pixel_bytes;
};
bool sweep_display_decorations_decode(const uint8_t *data, size_t size,
                                      struct sweep_display_decoration *items, uint8_t *count);
void sweep_display_decoration_conflicts(const struct sweep_display_theme *theme,
                                        const struct sweep_display_decoration *items, uint8_t count,
                                        uint16_t *components, uint8_t *overlap, uint8_t *outside);
extern const struct sweep_display_component_size sweep_display_component_sizes[SWEEP_COMPONENT_COUNT];
uint16_t sweep_display_components(void);
struct sweep_display_rect sweep_display_component_rect(uint8_t component, uint8_t position);
uint16_t sweep_display_layout_conflicts(const uint8_t positions[SWEEP_COMPONENT_COUNT]);
void sweep_display_layout_seed(const struct sweep_display_content *content, uint8_t *positions);

struct sweep_display_profile sweep_display_profile_get(void);
void sweep_display_profile_apply(void);
void sweep_display_set_theme(const struct sweep_display_theme *theme, size_t size);
bool sweep_display_render_theme(const struct sweep_display_theme *candidate, size_t candidate_size,
                                const struct sweep_display_theme *active, size_t active_size, uint8_t *pixels);
uint8_t sweep_display_capture_status(uint8_t data[SWEEP_DISPLAY_STATUS_BYTES]);
