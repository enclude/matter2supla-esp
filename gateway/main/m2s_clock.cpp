// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_clock.h"

#include <atomic>
#include <esp_log.h>
#include <esp_netif_sntp.h>
#include <esp_sntp.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/time.h>
#include <supla/clock/clock.h>

namespace m2s {

static const char* TAG = "m2s_clock";
const char kTimeZone[] = "CET-1CEST,M3.5.0,M10.5.0/3";
constexpr time_t kValidAfter = 1700000000;  // listopad 2023: wcześniejszy czas = zegar nieustawiony (start od 1970)

enum : uint8_t { kSourceNone = 0, kSourceNtp = 1, kSourceSupla = 2 };
static std::atomic<uint8_t> g_source{kSourceNone};

static void on_sntp_sync(struct timeval*) {
  if (g_source.exchange(kSourceNtp) != kSourceNtp) ESP_LOGI(TAG, "zegar ustawiony z NTP");
}

// Zegar supla-device (bez niego SuplaDevice.begin() tworzy domyślny): po połączeniu z serwerem SUPLA, potem co 5 minut, pobiera czas
// lokalny konta użytkownika i ustawia nim zegar systemowy. Domyślna wersja liczy go przez mktime z tm_isdst = 0, czyli latem z błędem
// godziny (a bez ustawionej strefy czasowej o 1-2 h), i nadpisywała w ten sposób czas z NTP. Tu: czas z NTP (UTC, dokładny) ma
// pierwszeństwo, a czas z serwera SUPLA ustawia zegar tylko wtedy, gdy NTP jeszcze nie odpowiedział (np. własny serwer SUPLA w sieci
// lokalnej bez dostępu do internetu). Zakłada, że strefa konta SUPLA jest taka sama jak strefa bramki.
class M2sClock : public Supla::Clock {
 public:
  void parseLocaltimeFromServer(TSDC_UserLocalTimeResult* result) override {
    isClockReady = true;
    if (g_source.load() == kSourceNtp) return;
    struct tm t = {};
    t.tm_year = result->year - 1900;
    t.tm_mon = result->month - 1;
    t.tm_mday = result->day;
    t.tm_hour = result->hour;
    t.tm_min = result->min;
    t.tm_sec = result->sec;
    t.tm_isdst = -1;  // czas letni rozstrzyga strefa bramki
    const time_t v = mktime(&t);
    if (v < kValidAfter) return;
    struct timeval tv = {v, 0};
    settimeofday(&tv, nullptr);
    localtime = v;
    if (g_source.exchange(kSourceSupla) == kSourceNone) ESP_LOGI(TAG, "zegar ustawiony z serwera SUPLA (NTP jeszcze nie odpowiedział)");
  }
};

void clock_start() {
  setenv("TZ", kTimeZone, 1);
  tzset();
  if (!esp_sntp_enabled()) {
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    sntp.start = true;
    sntp.sync_cb = on_sntp_sync;
    if (esp_netif_sntp_init(&sntp) != ESP_OK) ESP_LOGW(TAG, "nie uruchomiono SNTP");
  }
  static M2sClock* clock = nullptr;
  if (!clock) clock = new M2sClock();
}

bool clock_local(struct tm* out) {
  const time_t t = time(nullptr);
  if (t < kValidAfter) return false;
  return localtime_r(&t, out) != nullptr;
}

const char* clock_source() {
  switch (g_source.load()) {
    case kSourceNtp: return "NTP";
    case kSourceSupla: return "serwer SUPLA";
    default: return time(nullptr) >= kValidAfter ? "zegar sprzed restartu" : nullptr;
  }
}

}  // namespace m2s
