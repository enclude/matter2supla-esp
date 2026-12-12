// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_rules.h"

#include <atomic>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <string.h>

#include "m2s_notify.h"
#include "m2s_remote.h"
#include "m2s_supla.h"

namespace m2s {

static const char* TAG = "m2s_rules";
static const char kNs[] = "m2s";
static const char kKey[] = "rules";
constexpr int kStep = 10;           // krok akcji krokowych (jaśniej, ciemniej, biel) w procentach
constexpr uint32_t kPollMs = 50;
// Akcja, której nie dało się wykonać (urządzenie docelowe chwilowo niedostępne, np. tuż po restarcie bramki), jest ponawiana.
constexpr uint32_t kRetryEveryMs = 5000;
constexpr uint32_t kRetryForMs = 120000;

static SensorRule g_rules[kMaxSensorRules];
static int g_rule_count = 0;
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

struct Lock {
  Lock() { if (g_lock) xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { if (g_lock) xSemaphoreGive(g_lock); }
};

static bool save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  esp_err_t err = g_rule_count > 0 ? nvs_set_blob(h, kKey, g_rules, g_rule_count * sizeof(SensorRule)) : nvs_erase_key(h, kKey);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  return err == ESP_OK;
}

void rules_load() {
  g_lock = xSemaphoreCreateMutex();
  memset(g_prev, -1, sizeof(g_prev));
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t len = sizeof(g_rules);
  if (nvs_get_blob(h, kKey, g_rules, &len) == ESP_OK) g_rule_count = static_cast<int>(len / sizeof(SensorRule));
  nvs_close(h);
  if (g_rule_count > 0) ESP_LOGI(TAG, "reguły czujników: %d", g_rule_count);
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
  return e->kind == kKindLeak || e->kind == kKindMotion || e->kind == kKindContact || e->kind == kKindVirtual;
}

bool rules_available() {
  if (g_rule_count > 0) return true;
  for (int i = 0; i < registry_count(); i++)
    if (rule_source_allowed(i)) return true;
  return false;
}

const char* rule_event_name(uint8_t kind, uint8_t event) {
  const bool on = event == kSensorEvOn;
  if (event != kSensorEvOn && event != kSensorEvOff) return "-";
  if (kind == kKindLeak) return on ? "wykryto wodę" : "woda ustąpiła";
  if (kind == kKindMotion) return on ? "wykryto ruch" : "ruch ustał";
  if (kind == kKindContact) return on ? "zamknięto" : "otwarto";
  if (kind == kKindVirtual) return on ? "włączono" : "wyłączono";
  return "-";
}

const char* rule_state_name(uint8_t kind, uint8_t state) {
  if (kind == kKindLeak) return state ? "woda wykryta" : "bez wody";
  if (kind == kKindMotion) return state ? "ruch" : "brak ruchu";
  if (kind == kKindContact) return state ? "zamknięte" : "otwarte";
  if (kind == kKindVirtual) return state ? "włączony" : "wyłączony";
  return "-";
}

static bool is_virtual(int channel) {
  const Entry* e = registry_get(channel);
  return e && e->kind == kKindVirtual;
}

int rule_add(int src, uint8_t event, int dst, uint8_t action, int cond, uint8_t cond_state) {
  if (!rule_source_allowed(src) || (event != kSensorEvOn && event != kSensorEvOff) || !channel_action_allowed(dst, action)) return -1;
  // Przełącznik wirtualny nie steruje przełącznikiem wirtualnym: łańcuch reguł ma najwyżej jedno ogniwo, więc nie może się zapętlić.
  if (is_virtual(src) && is_virtual(dst)) return -1;
  if (cond >= 0 && (!rule_source_allowed(cond) || cond == src || cond == dst || cond_state > 1)) return -1;
  const uint8_t c = cond >= 0 ? static_cast<uint8_t>(cond + 1) : 0, cs = cond >= 0 ? cond_state : 0;
  Lock lock;
  if (g_rule_count >= kMaxSensorRules) return -1;
  for (int i = 0; i < g_rule_count; i++)
    if (g_rules[i].src == src && g_rules[i].event == event && g_rules[i].dst == dst && g_rules[i].action == action && g_rules[i].cond == c &&
        g_rules[i].cond_state == cs)
      return -1;
  const int index = g_rule_count;
  g_rules[index] = SensorRule{static_cast<uint8_t>(src), event, static_cast<int8_t>(dst), action, kRuleEnabled, c, cs, 0};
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
  if (n == g_rule_count) return;
  ESP_LOGI(TAG, "kanał %d usunięty: usunięto reguł: %d", channel, g_rule_count - n);
  g_rule_count = n;
  memset(g_pending, 0, sizeof(g_pending));
  g_test.store(-1);
  save();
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

void rules_tick(uint32_t now) {
  if (!g_lock || now - g_last_poll_ms < kPollMs) return;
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
