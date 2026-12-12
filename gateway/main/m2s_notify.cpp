// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_notify.h"

#include <ctype.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m2s_boot.h"
#include "m2s_matter.h"
#include "m2s_remote.h"
#include "m2s_rules.h"
#include "m2s_supla.h"
#include "m2s_web.h"

namespace m2s {

static const char* TAG = "m2s_push";
static const char kNs[] = "m2s";
static const char kKeyCfg[] = "push";
static const char kKeyRules[] = "pushr";
static const char kKeyVersion[] = "pushv";
static const char kUrl[] = "https://api.pushover.net/1/messages.json";
static const char kTitle[] = "Matter2Supla";

constexpr int kQueueLen = 8;
constexpr int kMaxNodes = 96;
constexpr uint32_t kRuleGapMs = 60 * 1000;          // najmniejszy odstęp między powiadomieniami tej samej reguły
constexpr int kHourLimit = 60;                      // najwyżej tyle wiadomości na godzinę
constexpr uint32_t kHourMs = 60 * 60 * 1000;
constexpr uint32_t kTickMs = 5000;
constexpr uint32_t kQuietAfterBootMs = 5 * 60 * 1000;  // po starcie urządzenia dopiero się łączą: bez zgłoszeń „niedostępne”
constexpr int kBatteryRearm = 10;                   // ponowne zgłoszenie baterii dopiero po wzroście o tyle punktów ponad próg
constexpr uint32_t kWaitIpMs = 120 * 1000;
constexpr size_t kBodySize = 1400;
constexpr size_t kReplySize = 512;

struct Msg {
  char text[200];
  int8_t priority;
  bool test;  // próba z panelu: wysyłana także wtedy, gdy Pushover odrzucił wcześniej dane konta
};

struct NodeState {
  uint64_t node;
  uint32_t since_ms;       // od kiedy w obecnym stanie
  bool online;
  bool offline_reported;   // wysłano „niedostępne”: po powrocie wyślij „znów dostępne”
  int8_t battery;          // -1 = nieznana
  bool battery_reported;
};

static NotifyConfig g_cfg = {};
static NotifyRule* g_rules = nullptr;
static int g_rule_count = 0;
static uint32_t g_rule_last_ms[kMaxNotifyRules] = {};
static bool g_rule_fired[kMaxNotifyRules] = {};
static int8_t g_level_state[kMaxNotifyRules];  // progi: -1 = brak punktu odniesienia, 0 = w normie, 1 = próg przekroczony
static NodeState* g_nodes = nullptr;
static int g_node_count = 0;
static SemaphoreHandle_t g_lock = nullptr;
static QueueHandle_t g_queue = nullptr;
static NotifyStatus g_status = {};
static uint32_t g_last_send_ms = 0;
static uint32_t g_sent_ms[kHourLimit] = {};  // czasy ostatnich wiadomości (limit godzinowy)
static int g_sent_pos = 0;
static int g_sent_count = 0;
static uint32_t g_skipped = 0;               // pominięte przez limit godzinowy (do zbiorczej informacji)
static uint32_t g_last_tick_ms = 0;
static bool g_crash_pending = false;
static uint8_t g_crash_reason = 0;
static char g_update_pending[24] = {};
static char g_update_reported[24] = {};

struct Lock {
  Lock() { if (g_lock) xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { if (g_lock) xSemaphoreGive(g_lock); }
};

static uint32_t now_ms() { return static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS); }

// ---- zapis ---------------------------------------------------------------------------------------------------------------

static bool save_blob(const char* key, const void* data, size_t len) {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  esp_err_t err = len > 0 ? nvs_set_blob(h, key, data, len) : nvs_erase_key(h, key);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  return err == ESP_OK;
}
static bool save_cfg() { return save_blob(kKeyCfg, &g_cfg, sizeof(g_cfg)); }
static bool save_rules() { return save_blob(kKeyRules, g_rules, g_rule_count * sizeof(NotifyRule)); }

// ---- opisy ---------------------------------------------------------------------------------------------------------------

const char* notify_measure_name(int what) {
  switch (what) {
    case kSensorTemperature: return "temperatura";
    case kSensorHumidity: return "wilgotność";
    case kSensorCo2: return "CO2";
    case kSensorPm25: return "pył PM2.5";
    default: return "-";
  }
}

const char* notify_measure_unit(int what) {
  switch (what) {
    case kSensorTemperature: return "°C";
    case kSensorHumidity: return "%";
    case kSensorCo2: return "ppm";
    case kSensorPm25: return "µg/m³";
    default: return "";
  }
}

// Histereza progu w setnych częściach jednostki: po przekroczeniu reguła uzbraja się ponownie dopiero po powrocie o tyle za próg.
static int32_t hysteresis(int what) {
  switch (what) {
    case kSensorTemperature: return 50;
    case kSensorHumidity: return 200;
    case kSensorCo2: return 5000;
    default: return 200;
  }
}

bool notify_level_allowed(int channel, int what) {
  const Entry* e = registry_get(channel);
  if (!e || (e->flags & kEntryDetached)) return false;
  if (what == kSensorTemperature) return e->kind == kKindClimate || e->kind == kKindThermo;
  if (what == kSensorHumidity) return e->kind == kKindClimate;
  if (what == kSensorCo2) return e->kind == kKindCo2;
  if (what == kSensorPm25) return e->kind == kKindPm25;
  return false;
}

static void chan_label(int ch, char* buf, size_t size) {
  const Entry* e = registry_get(ch);
  const char* name = channel_name(ch);
  if (name[0]) snprintf(buf, size, "%s", name);
  else snprintf(buf, size, "Kanał %d (%s)", ch, e ? kind_name(e->kind) : "brak");
}

static int remote_index(uint64_t node) {
  for (int i = 0; i < remote_count(); i++)
    if (remote_get(i) && remote_get(i)->node == node) return i;
  return -1;
}

static void remote_label(uint64_t node, char* buf, size_t size) {
  const int i = remote_index(node);
  const Remote* r = remote_get(i);
  if (r && r->name[0]) snprintf(buf, size, "%s", r->name);
  else if (r) snprintf(buf, size, "Pilot %d", i + 1);
  else snprintf(buf, size, "pilot usunięty");
}

// Nazwa urządzenia (węzła) do wiadomości: nazwa pierwszego kanału, grupy, w której jest żarówka, albo pilota.
static void node_label(uint64_t node, char* buf, size_t size) {
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && e->node == node && !(e->flags & kEntryDetached) && e->kind != kKindLightGroup && e->kind != kKindRgbLightGroup) {
      chan_label(i, buf, size);
      return;
    }
  }
  if (remote_index(node) >= 0) {
    remote_label(node, buf, size);
    return;
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++) {
      if (grp->m[k].node != node) continue;
      snprintf(buf, size, "żarówka %d w grupie %d", k + 1, g + 1);
      return;
    }
  }
  snprintf(buf, size, "węzeł %llu", (unsigned long long)node);
}

static void format_centi(int32_t v, int what, char* buf, size_t size) {
  const bool whole = what == kSensorCo2 || what == kSensorHumidity;
  if (whole) snprintf(buf, size, "%ld %s", (long)((v + (v >= 0 ? 50 : -50)) / 100), notify_measure_unit(what));
  else snprintf(buf, size, "%s%ld,%ld %s", v < 0 ? "-" : "", (long)(labs(v) / 100), (long)((labs(v) % 100) / 10), notify_measure_unit(what));
}

void notify_rule_describe(const NotifyRule& r, char* buf, size_t size) {
  char label[160];
  if (r.type == kNotifySensor) {
    const Entry* e = registry_get(r.src);
    chan_label(r.src, label, sizeof(label));
    snprintf(buf, size, "%s: %s", label, rule_event_name(e ? e->kind : 0, r.event));
  } else if (r.type == kNotifyRemote) {
    const Remote* rem = remote_get(remote_index(r.node));
    char g[64] = "-";
    if (rem) remote_gesture_name(rem->type, r.event, g, sizeof(g));
    remote_label(r.node, label, sizeof(label));
    snprintf(buf, size, "%s: %s", label, g);
  } else if (r.type == kNotifyLevel) {
    char lv[32];
    format_centi(r.level, r.what, lv, sizeof(lv));
    chan_label(r.src, label, sizeof(label));
    snprintf(buf, size, "%s: %s %s %s", label, notify_measure_name(r.what), r.event == kLevelAbove ? "powyżej" : "poniżej", lv);
  } else {
    snprintf(buf, size, "-");
  }
}

static bool rule_source_ok(const NotifyRule& r) {
  if (r.type == kNotifySensor) return rule_source_allowed(r.src) && (r.event == kSensorEvOn || r.event == kSensorEvOff);
  if (r.type == kNotifyRemote) {
    const Remote* rem = remote_get(remote_index(r.node));
    return rem && r.event < remote_gesture_count(rem->type);
  }
  if (r.type == kNotifyLevel) return notify_level_allowed(r.src, r.what) && (r.event == kLevelAbove || r.event == kLevelBelow);
  return false;
}

// ---- konfiguracja --------------------------------------------------------------------------------------------------------

static bool key_ok(const char* s) {
  if (strlen(s) != 30) return false;
  for (const char* p = s; *p; p++)
    if (!isalnum(static_cast<unsigned char>(*p))) return false;
  return true;
}

static bool device_ok(const char* s) {
  if (strlen(s) > 25) return false;
  for (const char* p = s; *p; p++)
    if (!isalnum(static_cast<unsigned char>(*p)) && *p != '_' && *p != '-') return false;
  return true;
}

void notify_get_config(NotifyConfig* out) {
  Lock lock;
  *out = g_cfg;
}

bool notify_configured() { return g_cfg.token[0] && g_cfg.user[0]; }

bool notify_set_account(const char* token, const char* user, const char* device) {
  if ((token && !key_ok(token)) || (user && !key_ok(user)) || (device && !device_ok(device))) return false;
  Lock lock;
  const NotifyConfig before = g_cfg;
  if (token) snprintf(g_cfg.token, sizeof(g_cfg.token), "%s", token);
  if (user) snprintf(g_cfg.user, sizeof(g_cfg.user), "%s", user);
  if (device) snprintf(g_cfg.device, sizeof(g_cfg.device), "%s", device);
  if (!save_cfg()) {
    g_cfg = before;
    return false;
  }
  g_status.blocked = false;
  return true;
}

bool notify_clear_account() {
  Lock lock;
  memset(g_cfg.token, 0, sizeof(g_cfg.token));
  memset(g_cfg.user, 0, sizeof(g_cfg.user));
  memset(g_cfg.device, 0, sizeof(g_cfg.device));
  g_status.blocked = false;
  return save_cfg();
}

bool notify_set_options(bool enabled, uint8_t events, int offline_min, int battery_pct) {
  if (offline_min < 1 || offline_min > 240 || battery_pct < 1 || battery_pct > 90) return false;
  Lock lock;
  const NotifyConfig before = g_cfg;
  g_cfg.enabled = enabled ? 1 : 0;
  g_cfg.events = events;
  g_cfg.offline_min = static_cast<uint8_t>(offline_min);
  g_cfg.battery_pct = static_cast<uint8_t>(battery_pct);
  if (!save_cfg()) {
    g_cfg = before;
    return false;
  }
  return true;
}

void notify_status(NotifyStatus* out) {
  Lock lock;
  *out = g_status;
  out->queued = g_queue ? static_cast<int>(uxQueueMessagesWaiting(g_queue)) : 0;
  out->last_ago_s = (now_ms() - g_last_send_ms) / 1000;
}

// ---- reguły --------------------------------------------------------------------------------------------------------------

int notify_rule_count() { return g_rule_count; }

bool notify_rule_get(int index, NotifyRule* out) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  *out = g_rules[index];
  return true;
}

int notify_rule_add(const NotifyRule& in) {
  if (!g_rules || !rule_source_ok(in) || in.priority < -1 || in.priority > 2) return -1;
  NotifyRule r = {};
  r.type = in.type;
  r.src = in.type == kNotifyRemote ? 0 : in.src;
  r.event = in.event;
  r.what = in.type == kNotifyLevel ? in.what : 0;
  r.level = in.type == kNotifyLevel ? in.level : 0;
  r.node = in.type == kNotifyRemote ? in.node : 0;
  r.priority = in.priority;
  r.flags = kNotifyRuleEnabled;
  clean_name(in.text, r.text, sizeof(r.text));
  Lock lock;
  if (g_rule_count >= kMaxNotifyRules) return -1;
  for (int i = 0; i < g_rule_count; i++) {
    const NotifyRule& o = g_rules[i];
    if (o.type == r.type && o.src == r.src && o.event == r.event && o.what == r.what && o.level == r.level && o.node == r.node) return -1;
  }
  const int index = g_rule_count;
  g_rules[index] = r;
  g_rule_fired[index] = false;
  g_level_state[index] = -1;
  g_rule_count++;
  if (!save_rules()) {
    g_rule_count--;
    return -1;
  }
  return index;
}

bool notify_rule_remove(int index) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  for (int i = index; i + 1 < g_rule_count; i++) {
    g_rules[i] = g_rules[i + 1];
    g_rule_fired[i] = g_rule_fired[i + 1];
    g_rule_last_ms[i] = g_rule_last_ms[i + 1];
    g_level_state[i] = g_level_state[i + 1];
  }
  g_rule_count--;
  return save_rules();
}

bool notify_rule_set_enabled(int index, bool enabled) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  if (enabled) g_rules[index].flags |= kNotifyRuleEnabled; else g_rules[index].flags &= static_cast<uint8_t>(~kNotifyRuleEnabled);
  g_level_state[index] = -1;  // próg: po włączeniu bieżąca wartość jest tylko punktem odniesienia
  return save_rules();
}

bool notify_rule_active(int index) {
  NotifyRule r;
  return notify_rule_get(index, &r) && (r.flags & kNotifyRuleEnabled) && rule_source_ok(r);
}

// ---- kolejka -------------------------------------------------------------------------------------------------------------

static bool enqueue(const char* text, int priority, bool test) {
  if (!g_queue) return false;
  Msg m = {};
  snprintf(m.text, sizeof(m.text), "%s", text);
  m.priority = static_cast<int8_t>(priority);
  m.test = test;
  if (xQueueSend(g_queue, &m, 0) == pdTRUE) {
    ESP_LOGI(TAG, "do wysłania (priorytet %d%s): %s", priority, test ? ", próba" : "", text);
    return true;
  }
  Lock lock;
  g_status.dropped++;
  ESP_LOGW(TAG, "kolejka powiadomień pełna: wiadomość pominięta");
  return false;
}

// Zdarzenie do wysłania: sprawdza włącznik, dane konta i limit godzinowy. Wołać bez blokady.
static bool emit(const char* text, int priority) {
  uint32_t skipped = 0;
  {
    Lock lock;
    if (!g_cfg.enabled || !g_cfg.token[0] || !g_cfg.user[0]) return false;
    const uint32_t now = now_ms();
    if (g_sent_count >= kHourLimit && now - g_sent_ms[g_sent_pos] < kHourMs) {  // g_sent_pos wskazuje najstarszy wpis
      g_skipped++;
      g_status.dropped++;
      if (g_skipped == 1) ESP_LOGW(TAG, "limit %d powiadomień na godzinę: kolejne są pomijane", kHourLimit);
      return false;
    }
    g_sent_ms[g_sent_pos] = now;
    g_sent_pos = (g_sent_pos + 1) % kHourLimit;
    if (g_sent_count < kHourLimit) g_sent_count++;
    skipped = g_skipped;
    g_skipped = 0;
  }
  if (skipped > 0) {
    char info[120];
    snprintf(info, sizeof(info), "Pominięto powiadomień: %u (limit %d na godzinę).", (unsigned)skipped, kHourLimit);
    enqueue(info, 0, false);
  }
  return enqueue(text, priority, false);
}

// Odstęp między powiadomieniami tej samej reguły. Wołać pod blokadą.
static bool rule_gap_ok(int index, uint32_t now) {
  if (g_rule_fired[index] && now - g_rule_last_ms[index] < kRuleGapMs) return false;
  g_rule_fired[index] = true;
  g_rule_last_ms[index] = now;
  return true;
}

bool notify_test(int index) {
  if (!notify_configured()) return false;
  char text[200];
  if (index < 0) {
    snprintf(text, sizeof(text), "Wiadomość próbna z bramki Matter2Supla.");
    return enqueue(text, 0, true);
  }
  NotifyRule r;
  if (!notify_rule_get(index, &r)) return false;
  char desc[190];
  notify_rule_describe(r, desc, sizeof(desc));
  snprintf(text, sizeof(text), "%.150s (próba)", r.text[0] ? r.text : desc);
  return enqueue(text, r.priority, true);
}

// ---- zgłoszenia ----------------------------------------------------------------------------------------------------------

void notify_on_sensor(int channel, uint8_t event) {
  if (!g_rules) return;
  struct Todo { char text[200]; int8_t priority; } todo[4];
  int n = 0;
  {
    Lock lock;
    const uint32_t now = now_ms();
    for (int i = 0; i < g_rule_count && n < 4; i++) {
      const NotifyRule& r = g_rules[i];
      if (r.type != kNotifySensor || r.src != channel || r.event != event || !(r.flags & kNotifyRuleEnabled) || !rule_source_ok(r)) continue;
      if (!rule_gap_ok(i, now)) continue;
      if (r.text[0]) snprintf(todo[n].text, sizeof(todo[n].text), "%s", r.text);
      else notify_rule_describe(r, todo[n].text, sizeof(todo[n].text));
      todo[n++].priority = r.priority;
    }
  }
  for (int i = 0; i < n; i++) emit(todo[i].text, todo[i].priority);
}

void notify_on_gesture(uint64_t node, int gesture) {
  if (!g_rules) return;
  struct Todo { char text[200]; int8_t priority; } todo[2];
  int n = 0;
  {
    Lock lock;
    const uint32_t now = now_ms();
    for (int i = 0; i < g_rule_count && n < 2; i++) {
      const NotifyRule& r = g_rules[i];
      if (r.type != kNotifyRemote || r.node != node || r.event != gesture || !(r.flags & kNotifyRuleEnabled)) continue;
      if (!rule_gap_ok(i, now)) continue;
      if (r.text[0]) snprintf(todo[n].text, sizeof(todo[n].text), "%s", r.text);
      else notify_rule_describe(r, todo[n].text, sizeof(todo[n].text));
      todo[n++].priority = r.priority;
    }
  }
  for (int i = 0; i < n; i++) emit(todo[i].text, todo[i].priority);
}

// Wpis węzła w tablicy stanu; dopisuje brakujący. Wołać pod blokadą.
static NodeState* node_state(uint64_t node, uint32_t now) {
  if (!g_nodes || node == 0) return nullptr;
  for (int i = 0; i < g_node_count; i++)
    if (g_nodes[i].node == node) return &g_nodes[i];
  if (g_node_count >= kMaxNodes) return nullptr;
  NodeState& s = g_nodes[g_node_count++];
  s = NodeState{node, now, false, false, -1, false};
  return &s;
}

void notify_on_online(uint64_t node, bool online) {
  Lock lock;
  const uint32_t now = now_ms();
  NodeState* s = node_state(node, now);
  if (!s || s->online == online) return;
  s->online = online;
  s->since_ms = now;
}

void notify_on_battery(uint64_t node, int percent) {
  if (percent < 0 || percent > 100) return;
  Lock lock;
  NodeState* s = node_state(node, now_ms());
  if (s) s->battery = static_cast<int8_t>(percent);
}

void notify_on_update(const char* version) {
  Lock lock;
  snprintf(g_update_pending, sizeof(g_update_pending), "%s", version ? version : "");
}

// ---- okresowo (zadanie SUPLA) --------------------------------------------------------------------------------------------

static void tick_levels() {
  struct Todo { char text[200]; int8_t priority; } todo[4];
  int n = 0;
  {
    Lock lock;
    const uint32_t now = now_ms();
    for (int i = 0; i < g_rule_count && n < 4; i++) {
      const NotifyRule& r = g_rules[i];
      if (r.type != kNotifyLevel || !(r.flags & kNotifyRuleEnabled)) continue;
      int32_t v = 0;
      if (!channel_measure(r.src, r.what, &v)) continue;  // offline albo brak danych: stan reguły bez zmian
      const bool above = r.event == kLevelAbove;
      const bool beyond = above ? v > r.level : v < r.level;
      const bool back = above ? v < r.level - hysteresis(r.what) : v > r.level + hysteresis(r.what);
      if (g_level_state[i] < 0) {
        g_level_state[i] = beyond ? 1 : 0;  // pierwsza wartość po starcie albo po włączeniu reguły: punkt odniesienia
      } else if (g_level_state[i] == 0 && beyond) {
        g_level_state[i] = 1;
        if (!rule_gap_ok(i, now)) continue;
        char value[32], label[120];
        format_centi(v, r.what, value, sizeof(value));
        if (r.text[0]) {
          snprintf(todo[n].text, sizeof(todo[n].text), "%s (%s)", r.text, value);
        } else {
          chan_label(r.src, label, sizeof(label));
          char lv[32];
          format_centi(r.level, r.what, lv, sizeof(lv));
          snprintf(todo[n].text, sizeof(todo[n].text), "%s: %s %s (%s %s)", label, notify_measure_name(r.what), value, above ? "powyżej" : "poniżej", lv);
        }
        todo[n++].priority = r.priority;
      } else if (g_level_state[i] == 1 && back) {
        g_level_state[i] = 0;
      }
    }
  }
  for (int i = 0; i < n; i++) emit(todo[i].text, todo[i].priority);
}

// Dopisuje do tablicy stanu węzły, o których stos Matter jeszcze nic nie zgłosił (np. urządzenie wyłączone od startu bramki).
static void seed_nodes(uint32_t now) {
  Lock lock;
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && e->node != 0 && !(e->flags & kEntryDetached) && e->kind != kKindLightGroup && e->kind != kKindRgbLightGroup) node_state(e->node, now);
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++) node_state(grp->m[k].node, now);
  }
  for (int r = 0; r < remote_count(); r++)
    if (remote_get(r)) node_state(remote_get(r)->node, now);
}

static void append_name(char* list, size_t size, uint64_t node, int* shown, int* more) {
  char label[120];
  node_label(node, label, sizeof(label));
  const size_t len = strlen(list);
  if (len + strlen(label) + 4 < size) {
    snprintf(list + len, size - len, "%s%s", len ? ", " : "", label);
    (*shown)++;
  } else {
    (*more)++;
  }
}

static void tick_nodes(uint32_t now) {
  NotifyConfig cfg;
  notify_get_config(&cfg);
  seed_nodes(now);
  char gone[150] = "", back[150] = "", low[150] = "";
  int gone_n = 0, gone_more = 0, back_n = 0, back_more = 0, low_n = 0, low_more = 0;
  {
    Lock lock;
    for (int i = 0; i < g_node_count; i++) {
      NodeState& s = g_nodes[i];
      const bool used = node_in_use(s.node);
      if (!used) {  // urządzenie odłączone albo usunięte: bez zgłoszeń, stan od nowa
        s.offline_reported = s.battery_reported = false;
        continue;
      }
      if (cfg.events & kNotifyEvOffline) {
        if (!s.online && !s.offline_reported && now > kQuietAfterBootMs && now - s.since_ms >= cfg.offline_min * 60000u) {
          s.offline_reported = true;
          append_name(gone, sizeof(gone), s.node, &gone_n, &gone_more);
        } else if (s.online && s.offline_reported) {
          s.offline_reported = false;
          append_name(back, sizeof(back), s.node, &back_n, &back_more);
        }
      } else {
        s.offline_reported = false;
      }
      if ((cfg.events & kNotifyEvBattery) && s.battery >= 0) {
        if (!s.battery_reported && s.battery <= cfg.battery_pct) {
          s.battery_reported = true;
          char label[120], item[140];
          node_label(s.node, label, sizeof(label));
          snprintf(item, sizeof(item), "%.100s (%d%%)", label, s.battery);
          const size_t len = strlen(low);
          if (len + strlen(item) + 4 < sizeof(low)) {
            snprintf(low + len, sizeof(low) - len, "%s%s", len ? ", " : "", item);
            low_n++;
          } else {
            low_more++;
          }
        } else if (s.battery_reported && s.battery >= cfg.battery_pct + kBatteryRearm) {
          s.battery_reported = false;
        }
      }
    }
  }
  char text[200], extra[24];
  if (gone_n + gone_more > 0) {
    snprintf(extra, sizeof(extra), gone_more ? " i %d innych" : "", gone_more);
    snprintf(text, sizeof(text), gone_n + gone_more == 1 ? "Urządzenie niedostępne od %u min: %s%s" : "Urządzenia niedostępne od %u min: %s%s",
             (unsigned)cfg.offline_min, gone, extra);
    emit(text, 0);
  }
  if (back_n + back_more > 0) {
    snprintf(extra, sizeof(extra), back_more ? " i %d innych" : "", back_more);
    snprintf(text, sizeof(text), back_n + back_more == 1 ? "Urządzenie znów dostępne: %s%s" : "Urządzenia znów dostępne: %s%s", back, extra);
    emit(text, -1);
  }
  if (low_n + low_more > 0) {
    snprintf(extra, sizeof(extra), low_more ? " i %d innych" : "", low_more);
    snprintf(text, sizeof(text), "Słaba bateria: %s%s", low, extra);
    emit(text, 0);
  }
}

void notify_tick(uint32_t now) {
  if (!g_rules || now - g_last_tick_ms < kTickMs) return;
  g_last_tick_ms = now;
  NotifyConfig cfg;
  notify_get_config(&cfg);
  tick_levels();
  tick_nodes(now);
  if (g_crash_pending) {
    g_crash_pending = false;
    if (cfg.events & kNotifyEvCrash) {
      char text[160];
      snprintf(text, sizeof(text), "Bramka uruchomiła się ponownie po awarii: %s.", reset_reason_name(g_crash_reason));
      emit(text, 0);
    }
  }
  char version[24] = "";
  {
    Lock lock;
    if (g_update_pending[0] && strcmp(g_update_pending, g_update_reported) != 0) {
      snprintf(version, sizeof(version), "%s", g_update_pending);
      snprintf(g_update_reported, sizeof(g_update_reported), "%s", g_update_pending);
    }
    g_update_pending[0] = 0;
  }
  if (version[0]) {
    // Zapamiętana także wtedy, gdy powiadomienia są wyłączone: po ich włączeniu nie przychodzi zaległa informacja o starej wersji.
    save_blob(kKeyVersion, version, strlen(version) + 1);
    if (cfg.events & kNotifyEvUpdate) {
      char text[160];
      snprintf(text, sizeof(text), "Dostępna nowa wersja firmware bramki: %s. Aktualizacja w panelu, zakładka Aktualizacja.", version);
      emit(text, -1);
    }
  }
}

// ---- wysyłanie (zadanie ze stosem w PSRAM: bez operacji na flash) ----------------------------------------------------------

static bool has_ip() {
  esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t ip = {};
  return netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr != 0;
}

static size_t url_encode(char* out, size_t size, const char* s) {
  static const char kHex[] = "0123456789ABCDEF";
  size_t n = 0;
  for (; *s && n + 4 < size; s++) {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out[n++] = static_cast<char>(c);
    } else {
      out[n++] = '%';
      out[n++] = kHex[c >> 4];
      out[n++] = kHex[c & 15];
    }
  }
  out[n] = 0;
  return n;
}

static size_t add_field(char* body, size_t size, size_t n, const char* name, const char* value) {
  if (n + strlen(name) + 3 >= size) return n;
  n += snprintf(body + n, size - n, "%s%s=", n ? "&" : "", name);
  return n + url_encode(body + n, size - n, value);
}

struct Reply {
  char* buf;
  size_t len;
};

static esp_err_t http_event(esp_http_client_event_t* evt) {
  if (evt->event_id == HTTP_EVENT_ON_DATA && evt->user_data && evt->data_len > 0) {
    Reply* r = static_cast<Reply*>(evt->user_data);
    const size_t room = kReplySize - 1 - r->len;
    const size_t n = static_cast<size_t>(evt->data_len) < room ? static_cast<size_t>(evt->data_len) : room;
    memcpy(r->buf + r->len, evt->data, n);
    r->len += n;
    r->buf[r->len] = 0;
  }
  return ESP_OK;
}

// Pierwszy komunikat z pola "errors" odpowiedzi Pushover (np. „application token is invalid”).
static void reply_error(const char* reply, char* out, size_t size) {
  out[0] = 0;
  const char* e = strstr(reply, "\"errors\"");
  const char* q = e ? strchr(e + 8, '[') : nullptr;
  q = q ? strchr(q, '"') : nullptr;
  if (!q) return;
  q++;
  size_t n = 0;
  while (q[n] && q[n] != '"' && n + 1 < size) n++;
  memcpy(out, q, n);
  out[n] = 0;
}

// Zwraca kod HTTP (0 = błąd połączenia).
static int post_message(const NotifyConfig& cfg, const Msg& m, char* body, char* reply, char* error, size_t error_size) {
  size_t n = 0;
  char prio[8];
  snprintf(prio, sizeof(prio), "%d", m.priority);
  n = add_field(body, kBodySize, n, "token", cfg.token);
  n = add_field(body, kBodySize, n, "user", cfg.user);
  if (cfg.device[0]) n = add_field(body, kBodySize, n, "device", cfg.device);
  n = add_field(body, kBodySize, n, "title", kTitle);
  n = add_field(body, kBodySize, n, "priority", prio);
  if (m.priority == 2) {  // alarmowy: Pushover powtarza co minutę przez pół godziny albo do potwierdzenia
    n = add_field(body, kBodySize, n, "retry", "60");
    n = add_field(body, kBodySize, n, "expire", "1800");
  }
  n = add_field(body, kBodySize, n, "message", m.text);

  Reply r = {reply, 0};
  reply[0] = 0;
  esp_http_client_config_t http = {};
  http.url = kUrl;
  http.method = HTTP_METHOD_POST;
  http.crt_bundle_attach = esp_crt_bundle_attach;
  http.timeout_ms = 10000;
  http.buffer_size = 2048;
  http.buffer_size_tx = 1024;
  http.event_handler = http_event;
  http.user_data = &r;
  esp_http_client_handle_t c = esp_http_client_init(&http);
  if (!c) {
    snprintf(error, error_size, "brak pamięci na połączenie");
    return 0;
  }
  esp_http_client_set_header(c, "Content-Type", "application/x-www-form-urlencoded");
  esp_http_client_set_post_field(c, body, static_cast<int>(n));
  const esp_err_t err = esp_http_client_perform(c);
  const int status = err == ESP_OK ? esp_http_client_get_status_code(c) : 0;
  esp_http_client_cleanup(c);
  memset(body, 0, kBodySize);  // klucze konta nie zostają w buforze
  error[0] = 0;
  if (err != ESP_OK) snprintf(error, error_size, "błąd połączenia: %s", esp_err_to_name(err));
  else if (status != 200) {
    char why[80];
    reply_error(reply, why, sizeof(why));
    snprintf(error, error_size, "Pushover: HTTP %d%s%s", status, why[0] ? ", " : "", why);
  }
  return status;
}

static void push_task(void*) {
  char* body = static_cast<char*>(heap_caps_malloc(kBodySize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  char* reply = static_cast<char*>(heap_caps_malloc(kReplySize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  Msg m;
  while (true) {
    if (!body || !reply || xQueueReceive(g_queue, &m, portMAX_DELAY) != pdTRUE) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    NotifyConfig cfg;
    bool blocked;
    {
      Lock lock;
      cfg = g_cfg;
      blocked = g_status.blocked;
    }
    char error[100] = "";
    int status = 0;
    if (!cfg.token[0] || !cfg.user[0] || (blocked && !m.test)) {
      Lock lock;
      g_status.dropped++;
      continue;
    }
    g_status.sending = true;
    // Aktualizacja firmware ma pierwszeństwo (drugie połączenie TLS i zapis flash naraz to niepotrzebne ryzyko).
    for (int i = 0; i < 600 && web_update_busy(); i++) vTaskDelay(pdMS_TO_TICKS(1000));
    for (uint32_t waited = 0; !has_ip() && waited < kWaitIpMs; waited += 1000) vTaskDelay(pdMS_TO_TICKS(1000));
    static const uint32_t kRetryMs[] = {5000, 30000};
    for (int attempt = 0; attempt < 3; attempt++) {
      status = post_message(cfg, m, body, reply, error, sizeof(error));
      if (status == 200 || (status >= 400 && status < 500)) break;  // 4xx: ponawianie nic nie da (złe dane albo limit konta)
      ESP_LOGW(TAG, "wysyłka nieudana (%s)%s", error, attempt < 2 ? ", ponawiam" : ", wiadomość porzucona");
      if (attempt < 2) vTaskDelay(pdMS_TO_TICKS(kRetryMs[attempt]));
    }
    memset(&cfg, 0, sizeof(cfg));
    Lock lock;
    g_status.sending = false;
    g_status.has_last = true;
    g_status.last_ok = status == 200;
    g_status.last_http = status;
    g_last_send_ms = now_ms();
    snprintf(g_status.last_error, sizeof(g_status.last_error), "%s", error);
    if (status == 200) {
      g_status.sent++;
      g_status.blocked = false;
      ESP_LOGI(TAG, "powiadomienie wysłane (priorytet %d)", m.priority);
    } else {
      g_status.failed++;
      if (status >= 400 && status < 500) {
        g_status.blocked = true;
        ESP_LOGW(TAG, "%s: wysyłka wstrzymana do poprawienia danych konta albo udanej próby", error);
      }
    }
  }
}

void notify_start() {
  g_lock = xSemaphoreCreateMutex();
  memset(g_level_state, -1, sizeof(g_level_state));
  g_cfg.offline_min = 30;
  g_cfg.battery_pct = 15;
  g_cfg.events = kNotifyEvOffline | kNotifyEvBattery | kNotifyEvCrash | kNotifyEvUpdate;
  g_rules = static_cast<NotifyRule*>(heap_caps_calloc(kMaxNotifyRules, sizeof(NotifyRule), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_nodes = static_cast<NodeState*>(heap_caps_calloc(kMaxNodes, sizeof(NodeState), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  uint8_t* storage = static_cast<uint8_t*>(heap_caps_malloc(kQueueLen * sizeof(Msg), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  static StaticQueue_t queue_buf;
  if (!g_rules || !g_nodes || !storage) {
    ESP_LOGE(TAG, "brak pamięci: powiadomienia wyłączone");
    g_rules = nullptr;
    return;
  }
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) == ESP_OK) {
    NotifyConfig cfg = {};
    size_t len = sizeof(cfg);
    if (nvs_get_blob(h, kKeyCfg, &cfg, &len) == ESP_OK && len == sizeof(cfg)) {
      cfg.token[sizeof(cfg.token) - 1] = cfg.user[sizeof(cfg.user) - 1] = cfg.device[sizeof(cfg.device) - 1] = 0;
      g_cfg = cfg;
    }
    len = kMaxNotifyRules * sizeof(NotifyRule);
    if (nvs_get_blob(h, kKeyRules, g_rules, &len) == ESP_OK) g_rule_count = static_cast<int>(len / sizeof(NotifyRule));
    len = sizeof(g_update_reported);
    if (nvs_get_blob(h, kKeyVersion, g_update_reported, &len) != ESP_OK) g_update_reported[0] = 0;
    g_update_reported[sizeof(g_update_reported) - 1] = 0;
    nvs_close(h);
  }
  for (int i = 0; i < g_rule_count; i++) g_rules[i].text[sizeof(g_rules[i].text) - 1] = 0;
  const esp_reset_reason_t reason = esp_reset_reason();
  g_crash_reason = static_cast<uint8_t>(reason);
  g_crash_pending = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT;
  g_queue = xQueueCreateStatic(kQueueLen, sizeof(Msg), storage, &queue_buf);
  // Stos w PSRAM: zadanie robi tylko zapytania HTTPS i nie dotyka flash (operacja na flash ze stosem w PSRAM kończy się błędem).
  xTaskCreateWithCaps(push_task, "m2s_push", 8192, nullptr, 3, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  ESP_LOGI(TAG, "powiadomienia: %s, reguł %d", !notify_configured() ? "brak danych konta" : (g_cfg.enabled ? "włączone" : "wyłączone"), g_rule_count);
}

}  // namespace m2s
