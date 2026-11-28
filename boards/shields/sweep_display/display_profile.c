/* SPDX-License-Identifier: MIT */

#include "display_profile.h"
#include "display_frame.h"

#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/display.h>
#include <zmk/studio/core.h>

#define DISPLAY_UUID(suffix) BT_UUID_128_ENCODE(0x08fd4a2e, 0x33ab, 0x4c69, 0xb829, suffix)
#define CONTENT_VERSION 2
#define SUPPORTED_PRESETS (BIT(SWEEP_DISPLAY_DEFAULT) | BIT(SWEEP_DISPLAY_MINIMAL))
#define SUPPORTED_WIDGETS \
  (SWEEP_DISPLAY_LOGO | (IS_ENABLED(CONFIG_CUSTOM_WIDGET_WPM_STATUS) ? SWEEP_DISPLAY_WPM : 0))
#define PROFILE_SETTINGS_KEY "nxtkb/display/profile"

enum content_operation { CONTENT_BEGIN, CONTENT_APPEND, CONTENT_APPLY };
BUILD_ASSERT(sizeof(struct sweep_display_content) == 429);
BUILD_ASSERT(SWEEP_THEME_LAYOUT_SIZE == 439);

K_MUTEX_DEFINE(content_lock);
static struct sweep_display_theme current = {
    .content = {.version = CONTENT_VERSION, .profile = {.widgets = SUPPORTED_WIDGETS}}};
static size_t current_size = sizeof(current.content);
static struct sweep_display_content staged;
static struct bt_conn *writer;
static size_t received;
static uint32_t profile_revision;

void sweep_display_profile_apply(void) {
  k_mutex_lock(&content_lock, K_FOREVER);
  sweep_display_set_theme(&current, current_size);
  k_mutex_unlock(&content_lock);
}

struct sweep_display_profile sweep_display_profile_get(void) {
  k_mutex_lock(&content_lock, K_FOREVER);
  struct sweep_display_profile profile = current.content.profile;
  k_mutex_unlock(&content_lock);
  return profile;
}

static bool valid_profile(struct sweep_display_profile profile) {
  return profile.preset <= SWEEP_DISPLAY_MINIMAL && (profile.widgets & ~SUPPORTED_WIDGETS) == 0;
}

static bool valid_content(const struct sweep_display_content *content) {
  return content->version == CONTENT_VERSION && valid_profile(content->profile) &&
         content->title_size <= sizeof(content->title) && content->custom_logo <= 1 &&
         !memchr(content->title, '\0', content->title_size);
}

static bool valid_saved_decorations(size_t size) {
  const uint16_t supported = sweep_display_components();
  for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
    if (current.positions[i] && !(supported & BIT(i))) return false;
  }
  struct sweep_display_decoration items[SWEEP_DECORATIONS_MAX_COUNT];
  uint8_t count, overlap = 0, outside = 0;
  uint16_t components = 0;
  if (!sweep_display_decorations_decode(current.decorations, size - SWEEP_THEME_LAYOUT_SIZE, items, &count)) return false;
  sweep_display_decoration_conflicts(&current, items, count, &components, &overlap, &outside);
  return !overlap && !outside;
}

static int restore_profile(const char *name, size_t len, settings_read_cb read, void *arg) {
  if (name != NULL) {
    return -ENOENT;
  }
  // The original record contained only protocol version, preset and widget mask.
  if (len == 3) {
    uint8_t data[3];
    if (read(arg, data, sizeof(data)) == sizeof(data) && data[0] == 1) {
      const struct sweep_display_profile profile = {data[1], data[2]};
      if (valid_profile(profile)) {
        current.content.profile = profile;
        return 0;
      }
    }
  } else if (len == sizeof(staged) || len >= SWEEP_THEME_LAYOUT_SIZE) {
    const struct sweep_display_content previous = current.content;
    const size_t read_size = len <= sizeof(current) ? len : SWEEP_THEME_LAYOUT_SIZE;
    if (read(arg, &current, read_size) == read_size && valid_content(&current.content)) {
      current_size = sizeof(staged);
      if (read_size >= SWEEP_THEME_LAYOUT_SIZE && !sweep_display_layout_conflicts(current.positions)) {
        current_size = SWEEP_THEME_LAYOUT_SIZE;
        if (len == read_size && len > SWEEP_THEME_LAYOUT_SIZE && valid_saved_decorations(len)) {
          current_size = len;
        }
      }
      return 0;
    }
    current.content = previous;
  }
  return -EINVAL;
}

SETTINGS_STATIC_HANDLER_DEFINE(sweep_display_profile, PROFILE_SETTINGS_KEY, NULL,
                               restore_profile, NULL, NULL);

static void apply_profile_work(struct k_work *work) {
  ARG_UNUSED(work);
  sweep_display_profile_apply();
}
K_WORK_DEFINE(profile_work, apply_profile_work);

static int persist_theme(const struct sweep_display_theme *layout, size_t size) {
  if (settings_save_one(PROFILE_SETTINGS_KEY, layout, size) != 0) {
    return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
  }
  if (layout != &current) memcpy(&current, layout, size);
  current_size = size;
  profile_revision++;
  if (zmk_display_is_initialized()) {
    k_work_submit_to_queue(zmk_display_work_q(), &profile_work);
  }
  return 0;
}

static int persist_content(const struct sweep_display_content *content) {
  const struct sweep_display_content previous = current.content;
  const bool preserve = content->profile.preset == previous.profile.preset &&
                        content->profile.widgets == previous.profile.widgets;
  current.content = *content;
  const int result = persist_theme(&current, preserve ? current_size : sizeof(current.content));
  if (result) current.content = previous;
  return result;
}

static ssize_t read_profile(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                            void *buf, uint16_t len, uint16_t offset) {
  const struct sweep_display_profile profile = sweep_display_profile_get();
  uint8_t data[] = {1, 1, 0, 0, 0, 0, SUPPORTED_PRESETS, SUPPORTED_WIDGETS,
                    profile.preset, profile.widgets};
  sys_put_le16(DT_PROP(DT_CHOSEN(zephyr_display), width), &data[2]);
  sys_put_le16(DT_PROP(DT_CHOSEN(zephyr_display), height), &data[4]);
  return bt_gatt_attr_read(conn, attr, buf, len, offset, data, sizeof(data));
}

static ssize_t read_content(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                            void *buf, uint16_t len, uint16_t offset) {
  k_mutex_lock(&content_lock, K_FOREVER);
  ssize_t result = bt_gatt_attr_read(conn, attr, buf, len, offset, &current.content, sizeof(current.content));
  k_mutex_unlock(&content_lock);
  return result;
}

static bool display_unlocked(void) {
  return zmk_studio_core_get_lock_state() == ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED;
}

static ssize_t write_profile(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                             const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
  ARG_UNUSED(conn);
  ARG_UNUSED(attr);
  ARG_UNUSED(flags);
  if (offset != 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
  if (len != 3) return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
  if (!display_unlocked()) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
  const uint8_t *data = buf;
  const struct sweep_display_profile profile = {data[1], data[2]};
  if (data[0] != 1 || !valid_profile(profile)) return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
  k_mutex_lock(&content_lock, K_FOREVER);
  int result = len;
  if (current_size > SWEEP_THEME_LAYOUT_SIZE || writer) {
    result = BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
  } else if (profile.preset != current.content.profile.preset || profile.widgets != current.content.profile.widgets) {
    staged = current.content;
    staged.profile = profile;
    const int err = persist_content(&staged);
    if (err) result = err;
  }
  k_mutex_unlock(&content_lock);
  return result;
}

static void discard_upload(void) {
  if (writer) bt_conn_unref(writer);
  writer = NULL;
  received = 0;
}

static int handle_content(struct bt_conn *conn, const uint8_t *data, uint16_t len) {
  if (current_size > SWEEP_THEME_LAYOUT_SIZE) {
    if (writer == conn) discard_upload();
    return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
  }
  if (data[0] == CONTENT_BEGIN && len == 1) {
    if (writer && writer != conn) return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
    discard_upload();
    writer = bt_conn_ref(conn);
    return 0;
  }
  if (writer != conn) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
  if (data[0] == CONTENT_APPEND && len > 1 && received + len - 1 <= sizeof(staged)) {
    memcpy((uint8_t *)&staged + received, data + 1, len - 1);
    received += len - 1;
    return 0;
  }
  int result = BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
  if (data[0] == CONTENT_APPLY && len == 1 && received == sizeof(staged) && valid_content(&staged)) {
    result = memcmp(&current.content, &staged, sizeof(staged)) == 0 ? 0 : persist_content(&staged);
  }
  discard_upload();
  return result;
}

static ssize_t write_content(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                             const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
  ARG_UNUSED(attr);
  ARG_UNUSED(flags);
  if (offset != 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
  if (len == 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
  if (!display_unlocked()) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
  k_mutex_lock(&content_lock, K_FOREVER);
  const int err = handle_content(conn, buf, len);
  k_mutex_unlock(&content_lock);
  return err ? err : len;
}

#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_THEME_PREVIEW)
enum theme_command {
  THEME_BEGIN, THEME_APPEND, THEME_RENDER, THEME_PAGE, THEME_COMMIT,
  THEME_BEGIN_DECORATIONS,
};
enum theme_result {
  THEME_UPLOADING, THEME_RENDERING, THEME_READY, THEME_UNSUPPORTED, THEME_INVALID, THEME_ERROR, THEME_OVERLAP,
};

static struct {
  struct bt_conn *owner;
  struct sweep_display_theme draft;
  size_t received;
  int64_t deadline;
  enum theme_result result;
  uint32_t ticket;
  uint32_t base_revision;
  uint8_t unsupported;
  bool unsupported_preset;
  bool custom;
  bool understands_decorations;
  uint16_t component_issues;
  uint8_t decoration_overlap;
  uint8_t decoration_outside;
  int16_t page;
} theme;
static uint8_t theme_frame[SWEEP_FRAME_BYTES];
static uint8_t theme_response[SWEEP_FRAME_RESPONSE_BYTES];
static uint32_t last_theme_ticket;

static void discard_theme(void) {
  if (theme.owner != NULL) bt_conn_unref(theme.owner);
  theme.owner = NULL;
}

static void render_theme(struct k_work *work) {
  ARG_UNUSED(work);
  k_mutex_lock(&content_lock, K_FOREVER);
  if (theme.owner != NULL && theme.result == THEME_RENDERING) {
    theme.result = theme.base_revision == profile_revision &&
                           sweep_display_render_theme(&theme.draft, theme.received, &current, current_size, theme_frame)
                       ? THEME_READY : THEME_ERROR;
  }
  k_mutex_unlock(&content_lock);
}
K_WORK_DEFINE(theme_work, render_theme);

static enum theme_result validate_draft(void) {
  const struct sweep_display_theme *draft = &theme.draft;
  if ((!theme.custom && theme.received != sizeof(draft->content)) ||
      draft->content.version != CONTENT_VERSION) return THEME_INVALID;
  theme.unsupported = draft->content.profile.widgets & ~SUPPORTED_WIDGETS;
  theme.unsupported_preset = draft->content.profile.preset > SWEEP_DISPLAY_MINIMAL;
  if (theme.custom) {
    const uint16_t supported = sweep_display_components();
    for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
      if (draft->positions[i] && !(supported & BIT(i))) theme.component_issues |= BIT(i);
    }
  }
  if (theme.unsupported || theme.unsupported_preset || theme.component_issues) return THEME_UNSUPPORTED;
  if (!valid_content(&draft->content)) return THEME_INVALID;
  if (theme.custom && (theme.component_issues = sweep_display_layout_conflicts(draft->positions))) {
    return THEME_OVERLAP;
  }
  if (theme.received > SWEEP_THEME_LAYOUT_SIZE) {
    struct sweep_display_decoration items[SWEEP_DECORATIONS_MAX_COUNT];
    uint8_t count;
    if (!sweep_display_decorations_decode(draft->decorations, theme.received - SWEEP_THEME_LAYOUT_SIZE,
                                          items, &count)) return THEME_INVALID;
    sweep_display_decoration_conflicts(draft, items, count, &theme.component_issues,
                                       &theme.decoration_overlap, &theme.decoration_outside);
    if (theme.decoration_overlap || theme.decoration_outside) return THEME_OVERLAP;
  }
  return zmk_display_is_initialized() ? THEME_RENDERING : THEME_ERROR;
}

static int handle_theme(struct bt_conn *conn, const uint8_t *data, uint16_t len) {
  if (theme.owner != NULL && k_uptime_get() >= theme.deadline) discard_theme();
  if ((data[0] == THEME_BEGIN || data[0] == THEME_BEGIN_DECORATIONS) && len == 1) {
    if (theme.owner != NULL && theme.owner != conn)
      return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
    if (theme.owner == NULL) theme.owner = bt_conn_ref(conn);
    theme.received = 0;
    theme.deadline = k_uptime_get() + 120000;
    theme.result = THEME_UPLOADING;
    theme.unsupported = 0;
    theme.custom = false;
    theme.understands_decorations = data[0] == THEME_BEGIN_DECORATIONS;
    theme.component_issues = 0;
    theme.decoration_overlap = 0;
    theme.decoration_outside = 0;
    theme.unsupported_preset = false;
    theme.page = -1;
    if (++last_theme_ticket == 0) last_theme_ticket = 1;
    theme.ticket = last_theme_ticket;
    return 0;
  }
  if (theme.owner != conn) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);

  switch (data[0]) {
  case THEME_APPEND:
    if (theme.result == THEME_UPLOADING && len > 1 &&
        theme.received + len - 1 <= sizeof(theme.draft)) {
      memcpy((uint8_t *)&theme.draft + theme.received, data + 1, len - 1);
      theme.received += len - 1;
      return 0;
    }
    break;
  case THEME_RENDER:
    if (len != 1 || theme.result != THEME_UPLOADING) break;
    theme.custom = theme.received >= SWEEP_THEME_LAYOUT_SIZE;
    theme.result = validate_draft();
    if (theme.result == THEME_RENDERING) {
      theme.base_revision = profile_revision;
      if (k_work_submit_to_queue(zmk_display_work_q(), &theme_work) < 0)
        theme.result = THEME_ERROR;
    }
    return 0;
  case THEME_PAGE:
    if (len == 2 && theme.result == THEME_READY && data[1] < SWEEP_FRAME_PAGES) {
      theme.page = data[1];
      return 0;
    }
    break;
  case THEME_COMMIT:
    if (!display_unlocked()) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if (current_size > SWEEP_THEME_LAYOUT_SIZE && !theme.understands_decorations &&
        theme.received <= SWEEP_THEME_LAYOUT_SIZE) return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    if (len == 5 && theme.result == THEME_READY && sys_get_le32(data + 1) == theme.ticket &&
        theme.base_revision == profile_revision) {
      const size_t size = theme.received;
      const int result = current_size == size && memcmp(&current, &theme.draft, size) == 0
                             ? 0 : persist_theme(&theme.draft, size);
      if (!result) discard_theme();
      return result;
    }
    break;
  }
  return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
}

static ssize_t write_theme(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                          const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
  ARG_UNUSED(attr);
  ARG_UNUSED(flags);
  if (offset != 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
  if (len == 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
  k_mutex_lock(&content_lock, K_FOREVER);
  const int result = handle_theme(conn, buf, len);
  k_mutex_unlock(&content_lock);
  return result ? result : len;
}

static ssize_t read_layout(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                           void *buf, uint16_t len, uint16_t offset) {
  uint8_t data[7 + 3 * SWEEP_COMPONENT_COUNT] = {1, SWEEP_LAYOUT_ROWS, SWEEP_LAYOUT_COLUMNS};
  sys_put_le16(sweep_display_components(), data + 3);
  k_mutex_lock(&content_lock, K_FOREVER);
  data[5] = current_size >= SWEEP_THEME_LAYOUT_SIZE;
  if (data[5]) {
    memcpy(data + 6, current.positions, SWEEP_COMPONENT_COUNT);
  } else {
    sweep_display_layout_seed(&current.content, data + 6);
  }
  k_mutex_unlock(&content_lock);
  for (unsigned i = 0; i < SWEEP_COMPONENT_COUNT; i++) {
    data[6 + SWEEP_COMPONENT_COUNT + i] = sweep_display_component_sizes[i].width;
    data[6 + 2 * SWEEP_COMPONENT_COUNT + i] = sweep_display_component_sizes[i].height;
  }
  data[sizeof(data) - 1] = SWEEP_LAYOUT_STEP;
  return bt_gatt_attr_read(conn, attr, buf, len, offset, data, sizeof(data));
}

static ssize_t read_theme(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                         void *buf, uint16_t len, uint16_t offset) {
  k_mutex_lock(&content_lock, K_FOREVER);
  ssize_t result = BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
  if (theme.owner == conn && k_uptime_get() < theme.deadline) {
    size_t size;
    if (theme.page >= 0) {
      size = sweep_display_frame_page(theme_response, theme_frame, theme.ticket, theme.page);
    } else {
      theme_response[0] = 1;
      theme_response[1] = theme.result;
      theme_response[2] = theme.unsupported;
      theme_response[3] = theme.unsupported_preset;
      sys_put_le32(theme.ticket, &theme_response[4]);
      size = 8;
      if (theme.custom) {
        sys_put_le16(theme.component_issues, theme_response + size);
        size += 2;
      }
      if (theme.received > SWEEP_THEME_LAYOUT_SIZE) {
        theme_response[size++] = theme.decoration_overlap;
        theme_response[size++] = theme.decoration_outside;
      }
    }
    result = bt_gatt_attr_read(conn, attr, buf, len, offset, theme_response, size);
  }
  k_mutex_unlock(&content_lock);
  return result;
}

static ssize_t read_theme_layout(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                void *buf, uint16_t len, uint16_t offset) {
  uint8_t data[5 + SWEEP_COMPONENT_COUNT] = {1};
  k_mutex_lock(&content_lock, K_FOREVER);
  if (theme.owner != conn || theme.result != THEME_READY || k_uptime_get() >= theme.deadline ||
      theme.base_revision != profile_revision) {
    k_mutex_unlock(&content_lock);
    return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
  }
  sys_put_le32(theme.ticket, data + 1);
  if (theme.custom) {
    memcpy(data + 5, theme.draft.positions, SWEEP_COMPONENT_COUNT);
  } else {
    sweep_display_layout_seed(&theme.draft.content, data + 5);
  }
  k_mutex_unlock(&content_lock);
  return bt_gatt_attr_read(conn, attr, buf, len, offset, data, sizeof(data));
}

#define DECORATION_HEADER_SIZE 11
static struct bt_conn *decoration_reader;
static uint32_t decoration_revision;
static uint8_t decoration_page;
static uint8_t decoration_response[DECORATION_HEADER_SIZE + SWEEP_FRAME_PAGE_BYTES];

static size_t decoration_size(void) {
  return current_size > SWEEP_THEME_LAYOUT_SIZE ? current_size - SWEEP_THEME_LAYOUT_SIZE : 0;
}

static ssize_t select_decorations(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                  const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
  ARG_UNUSED(attr);
  ARG_UNUSED(flags);
  if (offset != 0) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
  if (len != 1) return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
  const uint8_t page = *(const uint8_t *)buf;
  k_mutex_lock(&content_lock, K_FOREVER);
  ssize_t result = len;
  if (page == 0) {
    if (decoration_reader != conn) {
      if (decoration_reader) bt_conn_unref(decoration_reader);
      decoration_reader = bt_conn_ref(conn);
    }
    decoration_revision = profile_revision;
  } else if (decoration_reader != conn || decoration_revision != profile_revision ||
             page * SWEEP_FRAME_PAGE_BYTES >= decoration_size()) {
    result = BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
  }
  if (result == len) decoration_page = page;
  k_mutex_unlock(&content_lock);
  return result;
}

static ssize_t read_decorations(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                               void *buf, uint16_t len, uint16_t offset) {
  k_mutex_lock(&content_lock, K_FOREVER);
  ssize_t result = BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
  if (decoration_reader == conn && decoration_revision == profile_revision) {
    const size_t size = decoration_size();
    const size_t start = decoration_page * SWEEP_FRAME_PAGE_BYTES;
    const size_t count = MIN(SWEEP_FRAME_PAGE_BYTES, size - start);
    decoration_response[0] = 2; /* Clients may explicitly replace a theme that has decorations. */
    decoration_response[1] = decoration_page;
    decoration_response[2] = SWEEP_DECORATIONS_MAX_COUNT;
    sys_put_le16(SWEEP_DECORATION_BITMAP_BYTES, decoration_response + 3);
    sys_put_le16(size, decoration_response + 5);
    sys_put_le32(decoration_revision, decoration_response + 7);
    memcpy(decoration_response + DECORATION_HEADER_SIZE, current.decorations + start, count);
    result = bt_gatt_attr_read(conn, attr, buf, len, offset, decoration_response,
                               DECORATION_HEADER_SIZE + count);
  }
  k_mutex_unlock(&content_lock);
  return result;
}
#endif

static void display_disconnected(struct bt_conn *conn, uint8_t reason) {
  ARG_UNUSED(reason);
  k_mutex_lock(&content_lock, K_FOREVER);
  if (writer == conn) discard_upload();
#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_THEME_PREVIEW)
  if (theme.owner == conn) discard_theme();
  if (decoration_reader == conn) {
    bt_conn_unref(decoration_reader);
    decoration_reader = NULL;
  }
#endif
  k_mutex_unlock(&content_lock);
#if SWEEP_DISPLAY_FRAME_SUPPORTED
  sweep_display_frame_disconnected(conn);
#endif
}
BT_CONN_CB_DEFINE(sweep_display_conn_callbacks) = {.disconnected = display_disconnected};

K_SEM_DEFINE(status_ready, 0, 1);
static uint8_t status_bytes[SWEEP_DISPLAY_STATUS_BYTES];
static uint8_t status_size;

static void capture_status(struct k_work *work) {
  ARG_UNUSED(work);
  status_size = sweep_display_capture_status(status_bytes);
  k_sem_give(&status_ready);
}
K_WORK_DEFINE(status_work, capture_status);

static ssize_t read_status(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                           void *buf, uint16_t len, uint16_t offset) {
  if (offset == 0) {
    if (!zmk_display_is_initialized() || k_work_busy_get(&status_work)) {
      return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    }
    k_sem_reset(&status_ready);
    if (k_work_submit_to_queue(zmk_display_work_q(), &status_work) < 0 ||
        k_sem_take(&status_ready, K_MSEC(750)) < 0) {
      return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    }
  }
  return bt_gatt_attr_read(conn, attr, buf, len, offset, status_bytes, status_size);
}

#define PROFILE_PERMISSIONS (BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT)
#define PROFILE_PROPERTIES (BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE)
BT_GATT_SERVICE_DEFINE(
    sweep_display_profile_service,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f7229))),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f722a)),
                           PROFILE_PROPERTIES, PROFILE_PERMISSIONS, read_profile, write_profile, NULL),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f722b)),
                           PROFILE_PROPERTIES, PROFILE_PERMISSIONS, read_content, write_content, NULL),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f722c)),
                           BT_GATT_CHRC_READ, BT_GATT_PERM_READ_ENCRYPT, read_status, NULL, NULL)
#if SWEEP_DISPLAY_FRAME_SUPPORTED
    , BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f722d)),
                             PROFILE_PROPERTIES, PROFILE_PERMISSIONS,
                             sweep_display_frame_read, sweep_display_frame_select, NULL)
#endif
#if IS_ENABLED(CONFIG_SWEEP_DISPLAY_THEME_PREVIEW)
    , BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f722e)),
                             PROFILE_PROPERTIES, PROFILE_PERMISSIONS, read_theme, write_theme, NULL)
    , BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f722f)),
                             BT_GATT_CHRC_READ, BT_GATT_PERM_READ_ENCRYPT, read_layout, NULL, NULL)
    , BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f7230)),
                             BT_GATT_CHRC_READ, BT_GATT_PERM_READ_ENCRYPT, read_theme_layout, NULL, NULL)
    , BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(DISPLAY_UUID(0xb7b9f44f7231)),
                             PROFILE_PROPERTIES, PROFILE_PERMISSIONS, read_decorations, select_decorations, NULL)
#endif
    );
