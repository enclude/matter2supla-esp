// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_rules.h"

#include <atomic>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <string.h>

#include "m2s_clock.h"
#include "m2s_notify.h"
#include "m2s_remote.h"
#include "m2s_supla.h"

namespace m2s {

static const char* TAG = "m2s_rules";
static const char kNs[] = "m2s";
static const char kKey[] = "rules";
static const char kLevelKey[] = "lrules";
// Okna godzinowe: osobne bloby z rekordami RuleWindow (8 B). Reguła wskazuje swój rekord numerem + 1 (SensorRule::window,
// LevelRule::window), więc przestawianie i usuwanie reguł (także w edytorze kopii zapasowej) nie rozjeżdża okien. Rekord, którego
// żadna reguła nie wskazuje, jest wolny; zapis zeruje wolne rekordy i obcina blob za ostatnim używanym.
static const char kWinKey[] = "rwin";
static const char kLevelWinKey[] = "lwin";
constexpr int kStep = 10;           // krok akcji krokowych (jaśniej, ciemniej, biel) w procentach
constexpr uint32_t kPollMs = 50;
// Akcja, której nie dało się wykonać (urządzenie docelowe chwilowo niedostępne, np. tuż po restarcie bramki), jest ponawiana.
constexpr uint32_t kRetryEveryMs = 5000;
constexpr uint32_t kRetryForMs = 120000;
constexpr uint32_t kLevelPollMs = 1000;  // progi pomiarów: sprawdzane co sekundę

static_assert(sizeof(SensorRule) == 8, "SensorRule jest zapisywana w NVS");
static_assert(kMaxLevelRules <= kMaxSensorRules, "tablica used w save_windows");
static SensorRule g_rules[kMaxSensorRules];
static int g_rule_count = 0;
static RuleWindow g_rwin[kMaxSensorRules];  // okna reguł czujników (rekordy bloba "rwin")
static int g_rwin_n = 0;                    // liczba rekordów w blobie
static RuleWindow g_lwin[kMaxLevelRules];   // okna reguł progowych (blob "lwin")
static int g_lwin_n = 0;
static uint32_t g_fired_ms[kMaxSensorRules] = {};
static bool g_fired[kMaxSensorRules] = {};
// Blokada rejestru reguł: zadanie SUPLA, serwer WWW i konsola. Akcje wykonujemy poza nią.
static SemaphoreHandle_t g_lock = nullptr;
static std::atomic<int> g_test{-1};
// Ostatni znany stan każdego czujnika (-1 = jeszcze nieznany). Pierwsza wartość po starcie (także odtworzona z pamięci) jest tylko
// punktem odniesienia i nie wywołuje akcji: restart bramki nie może sam z siebie przełączać urządzeń.
static int8_t g_prev[kMaxEntries];
struct Pending {
  bool active;
  uint8_t src;
  int8_t dst;
  uint8_t action;
  uint32_t start_ms, next_ms;
};
static Pending g_pending[kMaxSensorRules] = {};  // indeks = numer reguły
static uint32_t g_last_poll_ms = 0;

// Reguły progowe: osobna lista i osobny blob NVS (SensorRule nie ma miejsca na próg). Tablice w PSRAM.
static_assert(sizeof(LevelRule) == 16, "LevelRule jest zapisywana w NVS");
struct LevelRuntime {  // stan reguły progowej, tylko w RAM
  LevelState st;
  bool fired, pending;  // fired: akcja wykonana co najmniej raz; pending: akcja czeka na urządzenie docelowe
  uint32_t fired_ms, pending_start_ms, pending_next_ms;
};
static LevelRule* g_lrules = nullptr;
static LevelRuntime* g_lrt = nullptr;
static int g_lrule_count = 0;
static std::atomic<int> g_ltest{-1};
static uint32_t g_level_poll_ms = 0;

struct Lock {
  Lock() { if (g_lock) xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { if (g_lock) xSemaphoreGive(g_lock); }
};

// ---- okna godzinowe (wspólne dla obu list) ---------------------------------------------------------------------------------

// Okno wskazane przez regułę (ref = numer rekordu + 1). false = reguła bez okna. Numer poza blobem: okno z days = 0 (uszkodzone).
static bool window_lookup(uint8_t ref, const RuleWindow* table, int n, RuleWindow* out) {
  if (ref == 0) return false;
  *out = ref <= n ? table[ref - 1] : RuleWindow{};
  return true;
}

// Okno do porównań duplikatów: zera = bez okna.
static RuleWindow window_key(uint8_t ref, const RuleWindow* table, int n) {
  RuleWindow w = {};
  window_lookup(ref, table, n, &w);
  return w;
}

static bool same_window(const RuleWindow& a, const RuleWindow& b) { return a.from == b.from && a.to == b.to && a.days == b.days; }

static RuleWindow window_clean(const RuleWindow& w) {
  RuleWindow c = {};
  c.from = w.from;
  c.to = w.to;
  c.days = w.days;
  return c;
}

// Pierwszy rekord okna, którego nie wskazuje żadna reguła (poza regułą skip). -1 = brak (nie zdarza się: rekordów jest tyle co reguł).
template <typename R>
static int window_free_slot(const R* rules, int count, int skip, int max) {
  for (int slot = 0; slot < max; slot++) {
    bool used = false;
    for (int i = 0; i < count && !used; i++) used = i != skip && rules[i].window == slot + 1;
    if (!used) return slot;
  }
  return -1;
}

// Zapis bloba okien w otwartym uchwycie (bez commit): wolne rekordy zerowane, blob obcięty za ostatnim używanym, pusty = skasowany.
template <typename R>
static esp_err_t save_windows(nvs_handle_t h, const char* key, const R* rules, int count, RuleWindow* table, int max, int* n) {
  bool used[kMaxSensorRules] = {};
  int need = 0;
  for (int i = 0; i < count; i++) {
    const int ref = rules[i].window;
    if (ref < 1 || ref > max) continue;
    used[ref - 1] = true;
    if (ref > need) need = ref;
  }
  for (int i = 0; i < max; i++)
    if (!used[i]) table[i] = RuleWindow{};
  *n = need;
  const esp_err_t err = need > 0 ? nvs_set_blob(h, key, table, need * sizeof(RuleWindow)) : nvs_erase_key(h, key);
  return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
}

int window_allows_now(const RuleWindow* win) {
  if (!win) return 1;
  if (!window_valid(*win)) return -1;
  struct tm t = {};
  if (!clock_local(&t)) return -1;
  return window_contains(*win, (t.tm_wday + 6) % 7, t.tm_hour * 60 + t.tm_min) ? 1 : 0;
}

// Okno reguły dopuszcza ją teraz (wołane pod blokadą w chwili zdarzenia). Reguła bez okna: zawsze.
static bool rule_window_open(uint8_t ref, const RuleWindow* table, int n, const char* what, int index) {
  RuleWindow w;
  if (!window_lookup(ref, table, n, &w)) return true;
  const int ok = window_allows_now(&w);
  if (ok == 1) return true;
  ESP_LOGI(TAG, "%s %d: %s", what, index, ok == 0 ? "poza oknem godzinowym" : (window_valid(w) ? "zegar bramki nieustawiony (okno godzinowe)" : "okno godzinowe uszkodzone"));
  return false;
}

// Reguły i ich okna zapisywane razem, jednym commit.
static bool save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  esp_err_t err = save_windows(h, kWinKey, g_rules, g_rule_count, g_rwin, kMaxSensorRules, &g_rwin_n);
  if (err == ESP_OK) err = g_rule_count > 0 ? nvs_set_blob(h, kKey, g_rules, g_rule_count * sizeof(SensorRule)) : nvs_erase_key(h, kKey);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  return err == ESP_OK;
}

static bool save_levels() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  esp_err_t err = save_windows(h, kLevelWinKey, g_lrules, g_lrule_count, g_lwin, kMaxLevelRules, &g_lwin_n);
  if (err == ESP_OK) err = g_lrule_count > 0 ? nvs_set_blob(h, kLevelKey, g_lrules, g_lrule_count * sizeof(LevelRule)) : nvs_erase_key(h, kLevelKey);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  return err == ESP_OK;
}

void rules_load() {
  g_lock = xSemaphoreCreateMutex();
  memset(g_prev, -1, sizeof(g_prev));
  g_lrules = static_cast<LevelRule*>(heap_caps_calloc(kMaxLevelRules, sizeof(LevelRule), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_lrt = static_cast<LevelRuntime*>(heap_caps_calloc(kMaxLevelRules, sizeof(LevelRuntime), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_lrules || !g_lrt) {
    ESP_LOGE(TAG, "brak pamięci: reguły progowe wyłączone");
    g_lrules = nullptr;
  }
  for (int i = 0; g_lrules && i < kMaxLevelRules; i++) g_lrt[i].st.state = kLevelUnknown;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t len = sizeof(g_rules);
  if (nvs_get_blob(h, kKey, g_rules, &len) == ESP_OK) g_rule_count = static_cast<int>(len / sizeof(SensorRule));
  len = kMaxLevelRules * sizeof(LevelRule);
  if (g_lrules && nvs_get_blob(h, kLevelKey, g_lrules, &len) == ESP_OK) g_lrule_count = static_cast<int>(len / sizeof(LevelRule));
  len = sizeof(g_rwin);
  if (nvs_get_blob(h, kWinKey, g_rwin, &len) == ESP_OK) g_rwin_n = static_cast<int>(len / sizeof(RuleWindow));
  len = sizeof(g_lwin);
  if (nvs_get_blob(h, kLevelWinKey, g_lwin, &len) == ESP_OK) g_lwin_n = static_cast<int>(len / sizeof(RuleWindow));
  nvs_close(h);
  if (g_rule_count > 0 || g_lrule_count > 0)
    ESP_LOGI(TAG, "reguły czujników: %d, reguły progowe: %d, okna godzinowe: %d + %d", g_rule_count, g_lrule_count, g_rwin_n, g_lwin_n);
}

int rule_count() { return g_rule_count; }

bool rule_get(int index, SensorRule* out) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  *out = g_rules[index];
  return true;
}

bool rule_source_allowed(int channel) {
  const Entry* e = registry_get(channel);
  if (!e || (e->flags & kEntryDetached)) return false;
  return e->kind == kKindLeak || e->kind == kKindMotion || e->kind == kKindContact || is_virtual_kind(e->kind);
}

bool rules_available() {
  if (g_rule_count > 0 || g_lrule_count > 0) return true;
  for (int i = 0; i < registry_count(); i++)
    if (rule_source_allowed(i) || measure_source(i)) return true;
  return false;
}

const char* rule_event_name(uint8_t kind, uint8_t event) {
  const bool on = event == kSensorEvOn;
  if (event != kSensorEvOn && event != kSensorEvOff) return "-";
  if (kind == kKindLeak) return on ? "wykryto wodę" : "woda ustąpiła";
  if (kind == kKindMotion) return on ? "wykryto ruch" : "ruch ustał";
  if (kind == kKindContact) return on ? "zamknięto" : "otwarto";
  if (is_virtual_kind(kind)) return on ? "włączono" : "wyłączono";
  return "-";
}

const char* rule_state_name(uint8_t kind, uint8_t state) {
  if (kind == kKindLeak) return state ? "woda wykryta" : "bez wody";
  if (kind == kKindMotion) return state ? "ruch" : "brak ruchu";
  if (kind == kKindContact) return state ? "zamknięte" : "otwarte";
  if (kind == kKindVirtual || kind == kKindVirtualDimmer) return state ? "włączony" : "wyłączony";
  if (kind == kKindVirtualLight || kind == kKindVirtualRgb) return state ? "włączona" : "wyłączona";
  return "-";
}

static bool is_virtual(int channel) {
  const Entry* e = registry_get(channel);
  return e && is_virtual_kind(e->kind);
}

static bool same_rule(const SensorRule& a, const SensorRule& b) {
  return a.src == b.src && a.event == b.event && a.dst == b.dst && a.action == b.action && a.cond == b.cond && a.cond_state == b.cond_state;
}

int rule_add(int src, uint8_t event, int dst, uint8_t action, int cond, uint8_t cond_state, const RuleWindow* win) {
  if (!rule_source_allowed(src) || (event != kSensorEvOn && event != kSensorEvOff) || !channel_action_allowed(dst, action)) return -1;
  // Kanał wirtualny (przełącznik albo światło) nie steruje kanałem wirtualnym: łańcuch reguł ma najwyżej jedno ogniwo, więc nie może się zapętlić.
  if (is_virtual(src) && is_virtual(dst)) return -1;
  if (cond >= 0 && (!rule_source_allowed(cond) || cond == src || cond == dst || cond_state > 1)) return -1;
  if (win && !window_valid(*win)) return -1;
  const uint8_t c = cond >= 0 ? static_cast<uint8_t>(cond + 1) : 0, cs = cond >= 0 ? cond_state : 0;
  const RuleWindow wk = win ? window_clean(*win) : RuleWindow{};
  SensorRule rule = {static_cast<uint8_t>(src), event, static_cast<int8_t>(dst), action, kRuleEnabled, c, cs, 0};
  Lock lock;
  if (g_rule_count >= kMaxSensorRules) return -1;
  for (int i = 0; i < g_rule_count; i++)
    if (same_rule(g_rules[i], rule) && same_window(window_key(g_rules[i].window, g_rwin, g_rwin_n), wk)) return -1;
  if (win) {
    const int slot = window_free_slot(g_rules, g_rule_count, -1, kMaxSensorRules);
    if (slot < 0) return -1;
    g_rwin[slot] = wk;
    rule.window = static_cast<uint8_t>(slot + 1);
  }
  const int index = g_rule_count;
  g_rules[index] = rule;
  g_fired[index] = false;
  g_rule_count++;
  if (!save()) {
    g_rule_count--;
    return -1;
  }
  return index;
}

bool rule_remove(int index) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  for (int i = index; i + 1 < g_rule_count; i++) {
    g_rules[i] = g_rules[i + 1];
    g_fired[i] = g_fired[i + 1];
    g_fired_ms[i] = g_fired_ms[i + 1];
  }
  memset(g_pending, 0, sizeof(g_pending));  // numery reguł się przesunęły
  g_rule_count--;
  g_test.store(-1);
  return save();
}

bool rule_window(int index, RuleWindow* out) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  return window_lookup(g_rules[index].window, g_rwin, g_rwin_n, out);
}

bool rule_set_window(int index, const RuleWindow* win) {
  if (win && !window_valid(*win)) return false;
  const RuleWindow wk = win ? window_clean(*win) : RuleWindow{};
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  SensorRule& r = g_rules[index];
  for (int i = 0; i < g_rule_count; i++)
    if (i != index && same_rule(g_rules[i], r) && same_window(window_key(g_rules[i].window, g_rwin, g_rwin_n), wk)) return false;
  if (!win) {
    r.window = 0;
  } else {
    const int slot = r.window >= 1 && r.window <= kMaxSensorRules ? r.window - 1 : window_free_slot(g_rules, g_rule_count, index, kMaxSensorRules);
    if (slot < 0) return false;
    g_rwin[slot] = wk;
    r.window = static_cast<uint8_t>(slot + 1);
  }
  return save();
}

bool rule_set_enabled(int index, bool enabled) {
  Lock lock;
  if (index < 0 || index >= g_rule_count) return false;
  if (enabled) g_rules[index].flags |= kRuleEnabled; else g_rules[index].flags &= static_cast<uint8_t>(~kRuleEnabled);
  if (!enabled) g_pending[index].active = false;
  return save();
}

static bool usable(const SensorRule& r) {
  return rule_source_allowed(r.src) && channel_action_allowed(r.dst, r.action) && (r.cond == 0 || rule_source_allowed(r.cond - 1));
}

void rules_forget_channel(int channel) {
  Lock lock;
  int n = 0;
  for (int i = 0; i < g_rule_count; i++) {
    const SensorRule& r = g_rules[i];
    if (r.src == channel || r.dst == channel || (r.cond != 0 && r.cond - 1 == channel)) continue;
    g_rules[n] = r;
    g_fired[n] = g_fired[i];
    g_fired_ms[n] = g_fired_ms[i];
    n++;
  }
  if (n != g_rule_count) {
    ESP_LOGI(TAG, "kanał %d usunięty: usunięto reguł: %d", channel, g_rule_count - n);
    g_rule_count = n;
    memset(g_pending, 0, sizeof(g_pending));
    g_test.store(-1);
    save();
  }
  n = 0;
  for (int i = 0; i < g_lrule_count; i++) {
    const LevelRule& r = g_lrules[i];
    if (r.src == channel || r.dst == channel || (r.cond != 0 && r.cond - 1 == channel)) continue;
    g_lrules[n] = r;
    g_lrt[n] = g_lrt[i];
    n++;
  }
  if (n != g_lrule_count) {
    ESP_LOGI(TAG, "kanał %d usunięty: usunięto reguł progowych: %d", channel, g_lrule_count - n);
    g_lrule_count = n;
    g_ltest.store(-1);
    save_levels();
  }
}

bool rule_active(int index) {
  SensorRule r;
  return rule_get(index, &r) && (r.flags & kRuleEnabled) && usable(r);
}

bool rule_last_fired(int index, uint32_t* seconds_ago) {
  Lock lock;
  if (index < 0 || index >= g_rule_count || !g_fired[index]) return false;
  *seconds_ago = (static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS) - g_fired_ms[index]) / 1000;
  return true;
}

bool rule_pending(int index) {
  Lock lock;
  return index >= 0 && index < g_rule_count && g_pending[index].active;
}

bool rule_test(int index) {
  if (index < 0 || index >= g_rule_count) return false;
  g_test.store(index);
  return true;
}

// ---- reguły progowe --------------------------------------------------------------------------------------------------------

int level_rule_count() { return g_lrule_count; }

bool level_rule_get(int index, LevelRule* out) {
  Lock lock;
  if (index < 0 || index >= g_lrule_count) return false;
  *out = g_lrules[index];
  return true;
}

static bool same_level_rule(const LevelRule& a, const LevelRule& b) {
  return memcmp(&a, &b, offsetof(LevelRule, flags)) == 0 && a.cond == b.cond && a.cond_state == b.cond_state;
}

static bool level_usable(const LevelRule& r) {
  return measure_allowed(r.src, r.what) && channel_action_allowed(r.dst, r.action) && (r.cond == 0 || rule_source_allowed(r.cond - 1));
}

int level_rule_add(int src, int what, uint8_t dir, int32_t level, int minutes, int dst, uint8_t action, int cond, uint8_t cond_state,
                   const RuleWindow* win) {
  if (!g_lrules || !measure_allowed(src, what) || !level_valid(what, dir, level, minutes) || !channel_action_allowed(dst, action)) return -1;
  if (win && !window_valid(*win)) return -1;
  const RuleWindow wk = win ? window_clean(*win) : RuleWindow{};
  if (cond >= 0 && (!rule_source_allowed(cond) || cond == dst || cond_state > 1)) return -1;
  LevelRule r = {};
  r.src = static_cast<uint8_t>(src);
  r.what = static_cast<uint8_t>(what);
  r.dir = dir;
  r.minutes = static_cast<uint8_t>(minutes);
  r.level = level;
  r.dst = static_cast<int8_t>(dst);
  r.action = action;
  r.flags = kRuleEnabled;
  r.cond = cond >= 0 ? static_cast<uint8_t>(cond + 1) : 0;
  r.cond_state = cond >= 0 ? cond_state : 0;
  Lock lock;
  if (g_lrule_count >= kMaxLevelRules) return -1;
  for (int i = 0; i < g_lrule_count; i++)
    if (same_level_rule(g_lrules[i], r) && same_window(window_key(g_lrules[i].window, g_lwin, g_lwin_n), wk)) return -1;
  if (win) {
    const int slot = window_free_slot(g_lrules, g_lrule_count, -1, kMaxLevelRules);
    if (slot < 0) return -1;
    g_lwin[slot] = wk;
    r.window = static_cast<uint8_t>(slot + 1);
  }
  const int index = g_lrule_count;
  g_lrules[index] = r;
  g_lrt[index] = LevelRuntime{};
  g_lrt[index].st.state = kLevelUnknown;  // bieżąca wartość będzie punktem odniesienia
  g_lrule_count++;
  if (!save_levels()) {
    g_lrule_count--;
    return -1;
  }
  return index;
}

bool level_rule_remove(int index) {
  Lock lock;
  if (index < 0 || index >= g_lrule_count) return false;
  for (int i = index; i + 1 < g_lrule_count; i++) {
    g_lrules[i] = g_lrules[i + 1];
    g_lrt[i] = g_lrt[i + 1];
  }
  g_lrule_count--;
  g_ltest.store(-1);
  return save_levels();
}

bool level_rule_window(int index, RuleWindow* out) {
  Lock lock;
  if (index < 0 || index >= g_lrule_count) return false;
  return window_lookup(g_lrules[index].window, g_lwin, g_lwin_n, out);
}

bool level_rule_set_window(int index, const RuleWindow* win) {
  if (win && !window_valid(*win)) return false;
  const RuleWindow wk = win ? window_clean(*win) : RuleWindow{};
  Lock lock;
  if (index < 0 || index >= g_lrule_count) return false;
  LevelRule& r = g_lrules[index];
  for (int i = 0; i < g_lrule_count; i++)
    if (i != index && same_level_rule(g_lrules[i], r) && same_window(window_key(g_lrules[i].window, g_lwin, g_lwin_n), wk)) return false;
  if (!win) {
    r.window = 0;
  } else {
    const int slot = r.window >= 1 && r.window <= kMaxLevelRules ? r.window - 1 : window_free_slot(g_lrules, g_lrule_count, index, kMaxLevelRules);
    if (slot < 0) return false;
    g_lwin[slot] = wk;
    r.window = static_cast<uint8_t>(slot + 1);
  }
  return save_levels();
}

bool level_rule_set_enabled(int index, bool enabled) {
  Lock lock;
  if (index < 0 || index >= g_lrule_count) return false;
  if (enabled) g_lrules[index].flags |= kRuleEnabled; else g_lrules[index].flags &= static_cast<uint8_t>(~kRuleEnabled);
  g_lrt[index].st.state = kLevelUnknown;
  g_lrt[index].pending = false;
  return save_levels();
}

bool level_rule_active(int index) {
  LevelRule r;
  return level_rule_get(index, &r) && (r.flags & kRuleEnabled) && level_usable(r);
}

bool level_rule_last_fired(int index, uint32_t* seconds_ago) {
  Lock lock;
  if (index < 0 || index >= g_lrule_count || !g_lrt[index].fired) return false;
  *seconds_ago = (static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS) - g_lrt[index].fired_ms) / 1000;
  return true;
}

bool level_rule_pending(int index) {
  Lock lock;
  return index >= 0 && index < g_lrule_count && g_lrt[index].pending;
}

bool level_rule_timing(int index, uint32_t* seconds_left) {
  Lock lock;
  if (index < 0 || index >= g_lrule_count || g_lrt[index].st.state != kLevelTiming) return false;
  const uint32_t total = g_lrules[index].minutes * 60000u, done = static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS) - g_lrt[index].st.since_ms;
  *seconds_left = done < total ? (total - done) / 1000 : 0;
  return true;
}

bool level_rule_test(int index) {
  if (index < 0 || index >= g_lrule_count) return false;
  g_ltest.store(index);
  return true;
}

static void level_rules_tick(uint32_t now) {
  if (!g_lrules || now - g_level_poll_ms < kLevelPollMs) return;
  g_level_poll_ms = now;
  // Jak w regułach czujników: akcje zbierane pod blokadą, wykonywane po jej zwolnieniu. Najwyżej jedna akcja na regułę plus próba.
  struct Todo { int8_t rule; int8_t dst; uint8_t action; bool retry; bool test; };
  Todo todo[kMaxLevelRules + 1];
  int n = 0;
  {
    Lock lock;
    const int test = g_ltest.exchange(-1);
    if (test >= 0 && test < g_lrule_count && channel_action_allowed(g_lrules[test].dst, g_lrules[test].action))
      todo[n++] = Todo{static_cast<int8_t>(test), g_lrules[test].dst, g_lrules[test].action, false, true};
    for (int i = 0; i < g_lrule_count; i++) {
      const LevelRule& r = g_lrules[i];
      LevelRuntime& rt = g_lrt[i];
      if (!(r.flags & kRuleEnabled) || !level_usable(r)) {  // wyłączona albo bez kanału: po powrocie zaczyna od punktu odniesienia
        rt.st.state = kLevelUnknown;
        rt.pending = false;
        continue;
      }
      int32_t v = 0;
      const bool valid = channel_measure(r.src, r.what, &v);
      const int8_t before = rt.st.state;
      const bool fire = level_step(&rt.st, valid, v, r.what, r.dir, r.level, r.minutes, now);
      // Wartość wróciła za histerezę: akcja czekająca po poprzednim przekroczeniu jest już nieaktualna.
      if (before == kLevelFired && rt.st.state != kLevelFired) rt.pending = false;
      if (fire) {
        char value[32], desc[96];
        measure_format(v, r.what, value, sizeof(value));
        level_describe(r.what, r.dir, r.level, r.minutes, desc, sizeof(desc));
        ESP_LOGI(TAG, "kanał %d: %s (teraz %s)", r.src, desc, value);
        rt.pending = false;
        // Warunek sprawdzany w chwili zadziałania (po upływie czasu trwania); niespełniony = reguła czeka na następne przejście przez próg.
        if (r.cond != 0 && channel_binary_value(r.cond - 1) != r.cond_state) {
          ESP_LOGI(TAG, "reguła progowa %d: warunek niespełniony (kanał %d)", i, r.cond - 1);
          continue;
        }
        // Okno godzinowe: też w chwili zadziałania. Poza oknem (albo przy nieustawionym zegarze) akcja przepada, jak przy warunku.
        if (!rule_window_open(r.window, g_lwin, g_lwin_n, "reguła progowa", i)) continue;
        todo[n++] = Todo{static_cast<int8_t>(i), r.dst, r.action, false, false};
      } else if (rt.pending) {
        if (now - rt.pending_start_ms > kRetryForMs) {
          rt.pending = false;
          ESP_LOGW(TAG, "reguła progowa %d -> kanał %d: %s porzucone (urządzenie niedostępne przez 2 min)", i, r.dst, action_name(r.action));
        } else if (static_cast<int32_t>(now - rt.pending_next_ms) >= 0) {
          todo[n++] = Todo{static_cast<int8_t>(i), r.dst, r.action, true, false};
        }
      }
    }
  }
  for (int i = 0; i < n; i++) {
    const Todo& t = todo[i];
    const bool ok = channel_run_action(t.dst, t.action, kStep);
    ESP_LOGI(TAG, "reguła progowa %d -> kanał %d: %s%s%s", t.rule, t.dst, action_name(t.action), t.retry ? " (ponowienie)" : "",
             ok ? "" : (t.test ? " (niewykonane)" : " (niewykonane, ponawiam do 2 min)"));
    Lock lock;
    if (t.rule >= g_lrule_count) continue;
    LevelRuntime& rt = g_lrt[t.rule];
    if (ok) {
      rt.fired = true;
      rt.fired_ms = now;
      if (!t.test) rt.pending = false;
    } else if (!t.test) {
      if (!t.retry) {
        rt.pending = true;
        rt.pending_start_ms = now;
      }
      rt.pending_next_ms = now + kRetryEveryMs;
    }
  }
}

void rules_tick(uint32_t now) {
  if (!g_lock) return;
  level_rules_tick(now);
  if (now - g_last_poll_ms < kPollMs) return;
  g_last_poll_ms = now;
  // Akcje do wykonania zbieramy pod blokadą, a wykonujemy po jej zwolnieniu (wysyłanie komend czeka na blokadę stosu Matter).
  struct Todo { int8_t dst; uint8_t action; int8_t rule; uint8_t src; bool retry; bool test; };
  Todo todo[kMaxSensorRules + 1];
  int n = 0;
  struct Changed { uint8_t ch, event; } changed[8];
  int changed_n = 0;
  {
    Lock lock;
    const int test = g_test.exchange(-1);
    if (test >= 0 && test < g_rule_count && usable(g_rules[test]))
      todo[n++] = Todo{g_rules[test].dst, g_rules[test].action, static_cast<int8_t>(test), g_rules[test].src, false, true};
    const int channels = registry_count();
    for (int ch = 0; ch < channels && ch < kMaxEntries; ch++) {
      if (!rule_source_allowed(ch)) {
        g_prev[ch] = -1;
        continue;
      }
      const int v = channel_binary_value(ch);
      if (v < 0 || v == g_prev[ch]) continue;
      const bool first = g_prev[ch] < 0;
      g_prev[ch] = static_cast<int8_t>(v);
      if (first) continue;
      const uint8_t event = v ? kSensorEvOn : kSensorEvOff;
      ESP_LOGI(TAG, "kanał %d: %s", ch, rule_event_name(registry_get(ch)->kind, event));
      if (changed_n < 8) changed[changed_n++] = Changed{static_cast<uint8_t>(ch), event};
      // Stan czujnika się zmienił: akcje czekające po poprzedniej zmianie tego czujnika są już nieaktualne.
      for (int i = 0; i < g_rule_count; i++)
        if (g_pending[i].active && g_pending[i].src == ch) g_pending[i].active = false;
      for (int i = 0; i < g_rule_count && n < kMaxSensorRules; i++) {
        const SensorRule& r = g_rules[i];
        if (r.src != ch || r.event != event || !(r.flags & kRuleEnabled) || !usable(r)) continue;
        // Warunek sprawdzany w chwili zdarzenia; kanał warunku bez danych (np. czujnik tuż po starcie) = warunek niespełniony.
        if (r.cond != 0 && channel_binary_value(r.cond - 1) != r.cond_state) {
          ESP_LOGI(TAG, "reguła %d: warunek niespełniony (kanał %d)", i, r.cond - 1);
          continue;
        }
        // Okno godzinowe ogranicza chwilę zdarzenia: zdarzenie poza oknem (albo przy nieustawionym zegarze) jest pomijane, nie odkładane.
        if (!rule_window_open(r.window, g_rwin, g_rwin_n, "reguła", i)) continue;
        todo[n++] = Todo{r.dst, r.action, static_cast<int8_t>(i), r.src, false, false};
      }
    }
    // Ponowienia: tylko reguły, których nie ma już na liście do wykonania.
    for (int i = 0; i < g_rule_count && n < kMaxSensorRules; i++) {
      Pending& p = g_pending[i];
      if (!p.active) continue;
      bool listed = false;
      for (int k = 0; k < n; k++) listed = listed || (todo[k].rule == i && !todo[k].test);
      if (listed) {
        p.active = false;
      } else if (now - p.start_ms > kRetryForMs) {
        p.active = false;
        ESP_LOGW(TAG, "reguła %d -> kanał %d: %s porzucone (urządzenie niedostępne przez 2 min)", i, p.dst, action_name(p.action));
      } else if (static_cast<int32_t>(now - p.next_ms) >= 0) {
        todo[n++] = Todo{p.dst, p.action, static_cast<int8_t>(i), p.src, true, false};
      }
    }
  }
  for (int i = 0; i < changed_n; i++) notify_on_sensor(changed[i].ch, changed[i].event);  // powiadomienia: tylko wpis do kolejki
  for (int i = 0; i < n; i++) {
    const Todo& t = todo[i];
    const bool ok = channel_run_action(t.dst, t.action, kStep);
    ESP_LOGI(TAG, "reguła %d -> kanał %d: %s%s%s", t.rule, t.dst, action_name(t.action), t.retry ? " (ponowienie)" : "",
             ok ? "" : (t.test ? " (niewykonane)" : " (niewykonane, ponawiam do 2 min)"));
    Lock lock;
    if (t.rule >= g_rule_count) continue;
    if (ok) {
      g_fired[t.rule] = true;
      g_fired_ms[t.rule] = now;
      if (!t.test) g_pending[t.rule].active = false;
    } else if (!t.test) {
      Pending& p = g_pending[t.rule];
      if (!t.retry) p = Pending{true, t.src, t.dst, t.action, now, 0};
      p.next_ms = now + kRetryEveryMs;
    }
  }
}

}  // namespace m2s
