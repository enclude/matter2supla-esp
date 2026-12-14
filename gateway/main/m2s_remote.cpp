// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_remote.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <nvs.h>
#include <stdio.h>
#include <string.h>

#include "m2s_matter.h"
#include "m2s_notify.h"
#include "m2s_supla.h"

namespace m2s {

static const char* TAG = "m2s_remote";
static const char kNs[] = "m2s";
static const char kKey[] = "remotes";

// Zdarzenia klastra Switch (0x003B).
constexpr uint8_t kEvInitialPress = 1, kEvLongPress = 2, kEvShortRelease = 3, kEvLongRelease = 4, kEvMultiOngoing = 5, kEvMultiComplete = 6;
constexpr int kButtonStep = 10;       // procent na jedno naciśnięcie / powtórzenie przy przytrzymaniu
constexpr int kWheelStep = 4;         // procent na ząbek pokrętła
constexpr uint32_t kHoldRepeatMs = 400;
constexpr uint32_t kHoldLimitMs = 10000;
constexpr uint32_t kSubscribeEveryMs = 30000;
constexpr uint32_t kPressPendingMs = 1500;  // tyle najwyżej czeka wciśnięcie pokrętła na rozstrzygnięcie (koniec serii albo obrót)
constexpr uint32_t kRotationIdleMs = 3000;  // po takiej przerwie licznik ząbków zaczyna się od nowa (zgubione zakończenie serii)

static Remote g_remotes[kMaxRemotes];
static int g_remote_count = 0;
// Blokada rejestru i stanu: zadanie SUPLA (wykonanie gestów), serwer WWW i zadanie parowania. Wątek stosu Matter jej nie bierze
// (tylko wkłada zgłoszenia do kolejki), bo zadanie SUPLA trzyma ją podczas wysyłania komend, które czekają na blokadę stosu.
static SemaphoreHandle_t g_lock = nullptr;
static QueueHandle_t g_queue = nullptr;

struct Msg {
  uint8_t type;  // 0 = zdarzenie Switch, 1 = online, 2 = bateria
  uint8_t event;
  uint8_t count;
  int8_t value;
  uint16_t endpoint;
  uint64_t node;
};

struct State {
  int battery = -1;
  bool online = false;
  int last_gesture = -1;
  uint32_t last_ms = 0;
  bool fired[kMaxRemoteEps] = {};
  bool early[kMaxRemoteEps] = {};       // „krótko” wykonane przez obrót: resztę serii naciśnięć pomijamy
  uint32_t pend_ms[kMaxRemoteEps] = {};  // wciśnięcie czeka na koniec serii (0 = nie czeka)
  uint8_t rot_base[kMaxRemoteEps] = {};  // ząbki już wykonane w bieżącej serii obrotu
  uint32_t rot_ms[kMaxRemoteEps] = {};
};
static State g_state[kMaxRemotes];
static struct {
  bool active = false;
  int remote = 0, gesture = 0;
  uint32_t start_ms = 0, last_ms = 0;
} g_hold;
static uint32_t g_last_subscribe_ms = 0;
static bool g_subscribe_now = true;

struct Lock {
  Lock() { if (g_lock) xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { if (g_lock) xSemaphoreGive(g_lock); }
};

const char* action_name(uint8_t action) {
  switch (action) {
    case kActOn: return "włącz";
    case kActOff: return "wyłącz";
    case kActToggle: return "przełącz";
    case kActBrighter: return "jaśniej";
    case kActDimmer: return "ciemniej";
    case kActFull: return "jasność 100%";
    case kActWarmer: return "biel cieplej";
    case kActColder: return "biel zimniej";
    case kActWhiteNext: return "biel: następna";
    case kActIdentify: return "lokalizuj";
    default: return "brak";
  }
}

bool action_is_step(uint8_t action) { return action == kActBrighter || action == kActDimmer || action == kActWarmer || action == kActColder; }

static bool save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  esp_err_t err = g_remote_count > 0 ? nvs_set_blob(h, kKey, g_remotes, g_remote_count * sizeof(Remote)) : nvs_erase_key(h, kKey);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  return err == ESP_OK;
}

void remotes_load() {
  g_lock = xSemaphoreCreateMutex();
  g_queue = xQueueCreate(24, sizeof(Msg));
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t len = sizeof(g_remotes);
  if (nvs_get_blob(h, kKey, g_remotes, &len) == ESP_OK) g_remote_count = static_cast<int>(len / sizeof(Remote));
  nvs_close(h);
  if (g_remote_count > 0) ESP_LOGI(TAG, "piloty: %d", g_remote_count);
}

int remote_count() { return g_remote_count; }
const Remote* remote_get(int index) { return (index >= 0 && index < g_remote_count) ? &g_remotes[index] : nullptr; }

int remote_gesture_count(uint8_t type) { return type == kRemoteDual ? 6 : (type == kRemoteWheel ? 15 : 0); }

void remote_gesture_name(uint8_t type, int gesture, char* buf, size_t size) {
  static const char* const kPress[3] = {"krótko", "podwójnie", "przytrzymanie"};
  if (type == kRemoteDual && gesture >= 0 && gesture < 6) {
    snprintf(buf, size, "%s %s", gesture < 3 ? "I" : "O", kPress[gesture % 3]);
  } else if (type == kRemoteWheel && gesture >= 0 && gesture < 15) {
    static const char* const kWheel[5] = {"obrót w prawo", "obrót w lewo", "wciśnięcie", "wciśnięcie podwójnie", "przytrzymanie"};
    snprintf(buf, size, "Kanał %d: %s", gesture / 5 + 1, kWheel[gesture % 5]);
  } else {
    snprintf(buf, size, "-");
  }
}

bool remote_has_node(uint64_t node) {
  if (node == 0) return false;
  for (int i = 0; i < g_remote_count; i++)
    if (g_remotes[i].node == node) return true;
  return false;
}

int remote_add(uint64_t node, const uint8_t* eps, int ep_count) {
  const uint8_t type = ep_count == 2 ? kRemoteDual : (ep_count == 9 ? kRemoteWheel : 0);
  if (type == 0 || node == 0) return -1;
  Lock lock;
  for (int i = 0; i < g_remote_count; i++)
    if (g_remotes[i].node == node) return i;
  if (g_remote_count >= kMaxRemotes) return -1;
  const int index = g_remote_count;
  Remote& r = g_remotes[index];
  memset(&r, 0, sizeof(r));
  r.node = node;
  r.type = type;
  r.ep_count = static_cast<uint8_t>(ep_count);
  for (int i = 0; i < ep_count; i++) r.eps[i] = eps[i];
  for (int i = 0; i < kMaxRemoteRules; i++) r.rule[i] = RemoteRule{-1, kActNone};
  g_state[index] = State();
  g_remote_count++;
  if (!save()) {
    g_remote_count--;
    return -1;
  }
  g_subscribe_now = true;
  ESP_LOGI(TAG, "dodano pilota: węzeł %llu, %s", (unsigned long long)node, type == kRemoteDual ? "przycisk podwójny" : "pokrętło");
  return index;
}

bool remote_set_rules(int index, const RemoteRule* rules, int count) {
  Lock lock;
  if (index < 0 || index >= g_remote_count) return false;
  Remote& r = g_remotes[index];
  const int n = remote_gesture_count(r.type);
  for (int g = 0; g < n; g++) {
    RemoteRule rule = g < count ? rules[g] : RemoteRule{-1, kActNone};
    if (rule.channel < 0 || rule.action == kActNone || !channel_action_allowed(rule.channel, rule.action)) rule = RemoteRule{-1, kActNone};
    r.rule[g] = rule;
  }
  if (g_hold.active && g_hold.remote == index) g_hold.active = false;
  return save();
}

bool remote_set_name(int index, const char* name) {
  Lock lock;
  if (index < 0 || index >= g_remote_count) return false;
  clean_name(name, g_remotes[index].name, sizeof(g_remotes[index].name));
  return save();
}

bool remote_copy(int to, int from) {
  Lock lock;
  if (to < 0 || to >= g_remote_count || from < 0 || from >= g_remote_count || to == from) return false;
  Remote& dst = g_remotes[to];
  const Remote& src = g_remotes[from];
  if (dst.type != src.type) return false;
  const Remote before = dst;
  memcpy(dst.rule, src.rule, sizeof(dst.rule));
  if (!dst.name[0]) memcpy(dst.name, src.name, sizeof(dst.name));
  if (g_hold.active && g_hold.remote == to) g_hold.active = false;
  if (!save()) {
    dst = before;
    return false;
  }
  ESP_LOGI(TAG, "skopiowano akcje pilota %d do pilota %d", from, to);
  return true;
}

int remote_replace_node(uint64_t old_node, uint64_t new_node, const uint8_t* eps, int ep_count) {
  const uint8_t type = ep_count == 2 ? kRemoteDual : (ep_count == 9 ? kRemoteWheel : 0);
  if (type == 0 || old_node == 0 || new_node == 0 || old_node == new_node) return -1;
  int index = -1;
  {
    Lock lock;
    for (int i = 0; i < g_remote_count && index < 0; i++)
      if (g_remotes[i].node == old_node) index = i;
    if (index < 0 || g_remotes[index].type != type) return -1;
    for (int i = 0; i < g_remote_count; i++)
      if (g_remotes[i].node == new_node) return -1;  // nowy węzeł już jest pilotem
    Remote& r = g_remotes[index];
    const Remote before = r;
    r.node = new_node;
    r.ep_count = static_cast<uint8_t>(ep_count);
    memset(r.eps, 0, sizeof(r.eps));
    for (int i = 0; i < ep_count; i++) r.eps[i] = eps[i];
    g_state[index] = State();
    g_hold.active = false;
    if (!save()) {
      r = before;
      return -1;
    }
    g_subscribe_now = true;
  }
  matter_unsubscribe(old_node);
  ESP_LOGI(TAG, "pilot %d: węzeł %llu zastąpił węzeł %llu (akcje bez zmian)", index, (unsigned long long)new_node, (unsigned long long)old_node);
  return index;
}

bool remote_remove(int index) {
  uint64_t node = 0;
  {
    Lock lock;
    if (index < 0 || index >= g_remote_count) return false;
    node = g_remotes[index].node;
    for (int i = index; i + 1 < g_remote_count; i++) {
      g_remotes[i] = g_remotes[i + 1];
      g_state[i] = g_state[i + 1];
    }
    g_remote_count--;
    g_state[g_remote_count] = State();
    g_hold.active = false;
    if (!save()) return false;
  }
  matter_unsubscribe(node);
  spare_add(node);
  ESP_LOGI(TAG, "usunięto pilota: węzeł %llu (na liście zapasowych)", (unsigned long long)node);
  return true;
}

int remote_battery(int index) { return (index >= 0 && index < g_remote_count) ? g_state[index].battery : -1; }
bool remote_online(int index) { return index >= 0 && index < g_remote_count && g_state[index].online; }
int remote_last_gesture(int index, uint32_t* seconds_ago) {
  if (index < 0 || index >= g_remote_count || g_state[index].last_gesture < 0) return -1;
  *seconds_ago = (static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS) - g_state[index].last_ms) / 1000;
  return g_state[index].last_gesture;
}

// ---- zgłoszenia z wątku stosu Matter: tylko do kolejki ------------------------------------------------------------------------

static void post(const Msg& m) {
  if (g_queue && xQueueSend(g_queue, &m, 0) != pdTRUE) ESP_LOGW(TAG, "kolejka zdarzeń pełna");
}
void remote_on_switch(uint64_t node, uint16_t endpoint, uint8_t event, uint8_t count) { post(Msg{0, event, count, 0, endpoint, node}); }
void remote_on_online(uint64_t node, bool online) {
  if (remote_has_node(node)) post(Msg{1, 0, 0, static_cast<int8_t>(online ? 1 : 0), 0, node});
}
void remote_on_battery(uint64_t node, int percent) {
  if (remote_has_node(node)) post(Msg{2, 0, 0, static_cast<int8_t>(percent), 0, node});
}

// ---- wykonanie gestów (zadanie SUPLA, z blokadą) ---------------------------------------------------------------------------------

static bool has_rule(const Remote& r, int gesture) { return r.rule[gesture].channel >= 0 && r.rule[gesture].action != kActNone; }

static void note(int ri, int gesture, uint32_t now) {
  notify_on_gesture(g_remotes[ri].node, gesture);  // tylko wpis do kolejki; odstęp między powiadomieniami pilnuje m2s_notify
  g_state[ri].last_gesture = gesture;
  g_state[ri].last_ms = now;
}

// first: początek gestu (akcje jednorazowe wykonują się tylko wtedy); amount: wielkość kroku w procentach dla akcji krokowych.
static void fire(int ri, int gesture, int amount, bool first) {
  const RemoteRule rule = g_remotes[ri].rule[gesture];
  if (rule.channel < 0 || rule.action == kActNone) return;
  if (!first && !action_is_step(rule.action)) return;
  const bool ok = channel_run_action(rule.channel, rule.action, amount);
  ESP_LOGI(TAG, "pilot %d gest %d -> kanał %d: %s%s", ri, gesture, rule.channel, action_name(rule.action), ok ? "" : " (niewykonane)");
}

// Przycisk (także wciśnięcie pokrętła): gesty base = krótko, base+1 = podwójnie, base+2 = przytrzymanie.
static void handle_button(int ri, int epi, int base, const Msg& m, uint32_t now) {
  const Remote& r = g_remotes[ri];
  State& s = g_state[ri];
  switch (m.event) {
    case kEvInitialPress:
      s.fired[epi] = false;
      s.early[epi] = false;
      s.pend_ms[epi] = now ? now : 1;
      // Bez reguł na podwójne naciśnięcie i przytrzymanie nie ma na co czekać: akcja od razu przy naciśnięciu.
      if (!has_rule(r, base + 1) && !has_rule(r, base + 2)) {
        fire(ri, base, kButtonStep, true);
        s.fired[epi] = true;
      }
      break;
    case kEvShortRelease:
      // Pilot potrafi zgłosić zwolnienie bez naciśnięcia na tym endpoincie (naciśnięcie poszło na inny kanał pokrętła).
      if (!s.fired[epi] && s.pend_ms[epi] == 0) s.pend_ms[epi] = now ? now : 1;
      if (!s.fired[epi] && !has_rule(r, base + 1)) {
        fire(ri, base, kButtonStep, true);
        s.fired[epi] = true;
      }
      break;
    case kEvLongPress:
      s.pend_ms[epi] = 0;
      note(ri, base + 2, now);
      if (s.fired[epi]) break;  // akcja „krótko” poszła już przy naciśnięciu
      fire(ri, base + 2, kButtonStep, true);
      if (has_rule(r, base + 2) && action_is_step(r.rule[base + 2].action)) {
        g_hold.active = true;
        g_hold.remote = ri;
        g_hold.gesture = base + 2;
        g_hold.start_ms = g_hold.last_ms = now;
      }
      break;
    case kEvLongRelease:
      if (g_hold.active && g_hold.remote == ri && g_hold.gesture == base + 2) g_hold.active = false;
      break;
    case kEvMultiComplete:
      s.pend_ms[epi] = 0;
      if (s.early[epi]) {  // rozstrzygnięte wcześniej przez obrót pokrętła
        s.early[epi] = s.fired[epi] = false;
        break;
      }
      if (m.count == 1) {
        note(ri, base, now);
        if (!s.fired[epi]) fire(ri, base, kButtonStep, true);
      } else if (m.count == 2) {
        note(ri, base + 1, now);
        fire(ri, base + 1, kButtonStep, true);
      }  // 0 = przepełnienie licznika (więcej naciśnięć niż obsługuje pilot): pomijamy
      s.fired[epi] = false;
      break;
    default:
      break;
  }
}

// Obrót pokrętła: każdy ząbek to „naciśnięcie”. Pilot zgłasza je paczkami (naciśnięcie, licznik, zwolnienie), a licznik narasta
// przez całą serię, także między paczkami, i zeruje się dopiero po jej zakończeniu. Pierwszy ząbek paczki wykonujemy od razu,
// resztę z różnicy licznika.
static void handle_rotation(int ri, int epi, int gesture, const Msg& m, uint32_t now) {
  State& s = g_state[ri];
  if (now - s.rot_ms[epi] > kRotationIdleMs) s.rot_base[epi] = 0;
  s.rot_ms[epi] = now;
  if (m.event == kEvInitialPress) {
    // Wciśnięcie tego samego kanału pokrętła czeka jeszcze na „podwójnie”: obrót je rozstrzyga jako „krótko”, żeby jego akcja
    // (np. przełącz) wykonała się przed zmianą jasności, a nie pół sekundy po niej.
    const int pe = (epi / 3) * 3 + 2, pbase = (epi / 3) * 5 + 2;
    if (pe < g_remotes[ri].ep_count && s.pend_ms[pe] != 0 && !s.fired[pe] && now - s.pend_ms[pe] < kPressPendingMs) {
      note(ri, pbase, now);
      fire(ri, pbase, kButtonStep, true);
      s.fired[pe] = s.early[pe] = true;
    }
    s.pend_ms[pe < kMaxRemoteEps ? pe : epi] = 0;
    if (s.rot_base[epi] < 255) s.rot_base[epi]++;
    note(ri, gesture, now);
    fire(ri, gesture, kWheelStep, true);
  } else if (m.event == kEvMultiOngoing || m.event == kEvMultiComplete) {
    if (m.count > s.rot_base[epi]) fire(ri, gesture, (m.count - s.rot_base[epi]) * kWheelStep, false);
    s.rot_base[epi] = m.event == kEvMultiComplete ? 0 : m.count;
  }
}

static void handle_switch(const Msg& m, uint32_t now) {
  for (int ri = 0; ri < g_remote_count; ri++) {
    const Remote& r = g_remotes[ri];
    if (r.node != m.node) continue;
    for (int epi = 0; epi < r.ep_count; epi++) {
      if (r.eps[epi] != m.endpoint) continue;
      if (r.type == kRemoteDual) {
        handle_button(ri, epi, epi * 3, m, now);
      } else if (epi % 3 == 2) {
        handle_button(ri, epi, (epi / 3) * 5 + 2, m, now);
      } else {
        handle_rotation(ri, epi, (epi / 3) * 5 + epi % 3, m, now);
      }
      return;
    }
  }
}

void remotes_tick(uint32_t now) {
  if (!g_queue) return;
  uint64_t subscribe[kMaxRemotes];
  int subscribe_count = 0;
  {
    Lock lock;
    Msg m;
    while (xQueueReceive(g_queue, &m, 0) == pdTRUE) {
      if (m.type == 0) {
        handle_switch(m, now);
        continue;
      }
      for (int i = 0; i < g_remote_count; i++) {
        if (g_remotes[i].node != m.node) continue;
        if (m.type == 1) g_state[i].online = m.value != 0;
        if (m.type == 2) g_state[i].battery = m.value;
      }
    }
    if (g_hold.active) {
      if (now - g_hold.start_ms > kHoldLimitMs || g_hold.remote >= g_remote_count) {
        g_hold.active = false;
      } else if (now - g_hold.last_ms >= kHoldRepeatMs) {
        g_hold.last_ms = now;
        fire(g_hold.remote, g_hold.gesture, kButtonStep, false);
      }
    }
    if (g_subscribe_now || now - g_last_subscribe_ms > kSubscribeEveryMs) {
      g_subscribe_now = false;
      g_last_subscribe_ms = now;
      for (int i = 0; i < g_remote_count; i++)
        if (!g_state[i].online) subscribe[subscribe_count++] = g_remotes[i].node;
    }
  }
  // Subskrypcje poza blokadą (biorą blokadę stosu Matter); ponawiane co 30 s, dopóki pilot nie odpowie.
  for (int i = 0; i < subscribe_count; i++) matter_subscribe_remote(subscribe[i]);
}

}  // namespace m2s
