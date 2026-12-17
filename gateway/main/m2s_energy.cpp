// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_energy.h"

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "m2s_clock.h"
#include "m2s_level.h"
#include "m2s_supla.h"

namespace m2s {

namespace {

constexpr int kPowerSlots = 288;      // 24 h po 5 min
constexpr int kEnergySlots = 168;     // 7 dni po 1 h
constexpr uint32_t kSampleMs = 10000;  // odczyt co 10 s
constexpr uint32_t kPowerStepS = 300;
constexpr uint32_t kEnergyStepS = 3600;
constexpr int32_t kNone = INT32_MIN;
// Przyrost energii między odczytami większy niż 5 kWh (10 s) to nie pobór, tylko np. zmiana licznika w urządzeniu: pomijany.
constexpr int64_t kMaxStepMWh = 5000000;

// Historia jednego licznika. Przedział bieżący (otwarty) jest w historii od razu: średnia i suma liczone na bieżąco.
struct History {
  int32_t power[kPowerSlots];    // średnia moc w mW
  int32_t energy[kEnergySlots];  // energia pobrana w mWh
  int64_t power_sum;             // suma odczytów mocy w bieżącym przedziale 5 min (mW)
  uint32_t power_n;
  int64_t energy_sum;            // energia w bieżącej godzinie (mWh)
  bool energy_has;
  bool prev_ok;
  int64_t prev_mWh;              // poprzedni odczyt licznika energii
};

// Pierścienie wspólne dla wszystkich liczników: indeks bieżącego przedziału, liczba przedziałów z danymi i początek każdego przedziału
// (sekundy od startu bramki). Przedziały są wyrównane do zegara (pełne 5 min i pełne godziny), gdy zegar jest ustawiony.
struct Ring {
  int head = -1;
  int count = 0;
  int key = -1;  // numer przedziału z zegara (minuta/5 albo godzina); -1 = bez zegara
};

History* g_hist[kMaxEntries] = {};
Ring g_power, g_energy;
uint32_t* g_power_start = nullptr;   // [kPowerSlots]
uint32_t* g_energy_start = nullptr;  // [kEnergySlots]
uint32_t g_last_sample = 0;
bool g_sampled = false;

uint32_t uptime_s() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000); }

bool is_meter(int i) {
  const Entry* e = registry_get(i);
  return e && e->kind == kKindMeter && !(e->flags & kEntryDetached);
}

// Otwiera nowy przedział, gdy minął krok albo zmienił się numer przedziału z zegara. true = otwarto nowy (wartości do wyczyszczenia).
bool ring_step(Ring& r, uint32_t* start, int slots, uint32_t step_s, int key, uint32_t now_s) {
  const bool next = r.head < 0 || (key >= 0 && r.key >= 0 ? key != r.key : now_s - start[r.head] >= step_s);
  if (!next) return false;
  r.head = (r.head + 1) % slots;
  if (r.count < slots) r.count++;
  start[r.head] = now_s;
  r.key = key;
  return true;
}

History* history(int i) {
  if (g_hist[i]) return g_hist[i];
  auto* h = static_cast<History*>(heap_caps_calloc(1, sizeof(History), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!h) return nullptr;
  for (int k = 0; k < kPowerSlots; k++) h->power[k] = kNone;
  for (int k = 0; k < kEnergySlots; k++) h->energy[k] = kNone;
  g_hist[i] = h;
  return h;
}

}  // namespace

bool energy_has_meters() {
  for (int i = 0; i < registry_count(); i++)
    if (is_meter(i)) return true;
  return false;
}

void energy_tick(uint32_t now_ms) {
  if (g_sampled && now_ms - g_last_sample < kSampleMs) return;
  g_sampled = true;
  g_last_sample = now_ms;
  if (!g_power_start) {
    g_power_start = static_cast<uint32_t*>(heap_caps_calloc(kPowerSlots, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    g_energy_start = static_cast<uint32_t*>(heap_caps_calloc(kEnergySlots, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_power_start || !g_energy_start) return;
  }
  if (!energy_has_meters()) return;
  const uint32_t now_s = uptime_s();
  struct tm t = {};
  const bool clock = clock_local(&t);
  const bool new_power = ring_step(g_power, g_power_start, kPowerSlots, kPowerStepS, clock ? t.tm_hour * 12 + t.tm_min / 5 : -1, now_s);
  const bool new_energy = ring_step(g_energy, g_energy_start, kEnergySlots, kEnergyStepS, clock ? t.tm_yday * 24 + t.tm_hour : -1, now_s);
  for (int i = 0; i < registry_count() && i < kMaxEntries; i++) {
    if (!is_meter(i)) continue;
    History* h = history(i);
    if (!h) continue;
    if (new_power) {
      h->power[g_power.head] = kNone;
      h->power_sum = 0;
      h->power_n = 0;
    }
    if (new_energy) {
      h->energy[g_energy.head] = kNone;
      h->energy_sum = 0;
      h->energy_has = false;
    }
    int32_t centi = 0;
    if (channel_measure(i, kMeasurePower, &centi)) {
      h->power_sum += static_cast<int64_t>(centi) * 10;  // setne W -> mW
      h->power_n++;
      h->power[g_power.head] = static_cast<int32_t>(h->power_sum / h->power_n);
    }
    int64_t mWh = 0;
    if (channel_energy(i, &mWh)) {
      if (h->prev_ok && mWh >= h->prev_mWh && mWh - h->prev_mWh <= kMaxStepMWh) {
        h->energy_sum += mWh - h->prev_mWh;
        h->energy_has = true;
      }
      // Pierwszy odczyt w godzinie bez przyrostu też jest daną (zero), a nie brakiem.
      if (h->prev_ok) h->energy_has = true;
      h->prev_ok = true;
      h->prev_mWh = mWh;
      if (h->energy_has) h->energy[g_energy.head] = h->energy_sum > INT32_MAX ? INT32_MAX : static_cast<int32_t>(h->energy_sum);
    }
  }
}

namespace {

// Bufor wyjściowy: kilkaset liczb jako jeden kawałek odpowiedzi zamiast setek małych.
struct Writer {
  void (*out)(void*, const char*);
  void* ctx;
  char buf[1024];
  size_t len;
  void put(const char* s) {
    const size_t n = strlen(s);
    if (len + n >= sizeof(buf)) flush();
    if (n >= sizeof(buf)) {
      out(ctx, s);
      return;
    }
    memcpy(buf + len, s, n);
    len += n;
    buf[len] = 0;
  }
  void flush() {
    if (len) out(ctx, buf);
    len = 0;
    buf[0] = 0;
  }
};

// Liczba albo null; scale = dzielnik (np. mW -> 0,1 W: 100), zaokrąglenie do najbliższej.
void put_value(Writer& w, int32_t v, int32_t scale, bool comma) {
  char b[16];
  if (v == kNone) snprintf(b, sizeof(b), comma ? ",null" : "null");
  else snprintf(b, sizeof(b), comma ? ",%ld" : "%ld", static_cast<long>((v >= 0 ? v + scale / 2 : v - scale / 2) / scale));
  w.put(b);
}

void put_string(Writer& w, const char* s) {
  char b[8];
  w.put("\"");
  for (; *s; s++) {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (c == '"' || c == '\\') { b[0] = '\\'; b[1] = static_cast<char>(c); b[2] = 0; }
    else if (c < 0x20) snprintf(b, sizeof(b), "\\u%04x", c);
    else { b[0] = static_cast<char>(c); b[1] = 0; }
    w.put(b);
  }
  w.put("\"");
}

// Kolejne przedziały pierścienia od najstarszego: f(indeks w tablicy).
template <typename F>
void for_ring(const Ring& r, int slots, F f) {
  for (int k = 0; k < r.count; k++) f((r.head - r.count + 1 + k + slots) % slots, k > 0);
}

}  // namespace

// {"up": sekundy od startu, "t": czas uniksowy teraz (0 = zegar nieustawiony), "ps"/"es": krok przedziałów w s,
//  "pt"/"et": początki przedziałów (sekundy od startu, od najstarszego; ostatni jest bieżący, niezamknięty),
//  "m": [{"ch": kanał, "n": nazwa, "w": moc teraz w 0,1 W, "wh": licznik energii w Wh, "p": średnia moc w 0,1 W, "e": energia w 0,1 Wh}]}
void energy_json(void (*out)(void* ctx, const char* text), void* ctx) {
  static Writer w;  // statyczny: mały stos serwera WWW (strony obsługuje jedno zadanie)
  w.out = out;
  w.ctx = ctx;
  w.len = 0;
  char b[96];
  struct tm t = {};
  snprintf(b, sizeof(b), "{\"up\":%lu,\"t\":%lld,\"ps\":%lu,\"es\":%lu,\"pt\":[", static_cast<unsigned long>(uptime_s()),
           clock_local(&t) ? static_cast<long long>(time(nullptr)) : 0LL, static_cast<unsigned long>(kPowerStepS),
           static_cast<unsigned long>(kEnergyStepS));
  w.put(b);
  if (g_power_start) for_ring(g_power, kPowerSlots, [&](int k, bool comma) {
      snprintf(b, sizeof(b), comma ? ",%lu" : "%lu", static_cast<unsigned long>(g_power_start[k]));
      w.put(b);
    });
  w.put("],\"et\":[");
  if (g_energy_start) for_ring(g_energy, kEnergySlots, [&](int k, bool comma) {
      snprintf(b, sizeof(b), comma ? ",%lu" : "%lu", static_cast<unsigned long>(g_energy_start[k]));
      w.put(b);
    });
  w.put("],\"m\":[");
  bool first = true;
  for (int i = 0; i < registry_count() && i < kMaxEntries; i++) {
    if (!is_meter(i)) continue;
    snprintf(b, sizeof(b), "%s{\"ch\":%d,\"n\":", first ? "" : ",", i);
    w.put(b);
    first = false;
    // Licznik gniazdka bez własnej nazwy: nazwa przekaźnika tego samego urządzenia (kanał wyżej).
    const char* name = channel_name(i);
    // Tylko kanał nieodłączony i nieusunięty (nagrobek ma węzeł 0, ale jego nazwa nie jest już nazwą przekaźnika).
    const Entry* prev = i > 0 ? registry_get(i - 1) : nullptr;
    if (!name[0] && prev && !(prev->flags & kEntryDetached) && prev->node == registry_get(i)->node) name = channel_name(i - 1);
    put_string(w, name);
    int32_t centi = 0;
    int64_t mWh = 0;
    w.put(",\"w\":");
    put_value(w, channel_measure(i, kMeasurePower, &centi) ? centi : kNone, 10, false);
    w.put(",\"wh\":");
    put_value(w, channel_energy(i, &mWh) && mWh / 1000 < INT32_MAX ? static_cast<int32_t>(mWh / 1000) : kNone, 1, false);
    w.put(",\"p\":[");
    const History* h = g_hist[i];
    for_ring(g_power, kPowerSlots, [&](int k, bool comma) { put_value(w, h ? h->power[k] : kNone, 100, comma); });
    w.put("],\"e\":[");
    for_ring(g_energy, kEnergySlots, [&](int k, bool comma) { put_value(w, h ? h->energy[k] : kNone, 100, comma); });
    w.put("]}");
  }
  w.put("]}");
  w.flush();
}

}  // namespace m2s
