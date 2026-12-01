// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_log.h"

#include <driver/usb_serial_jtag.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <lib/support/logging/CHIPLogging.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace m2s {

constexpr size_t kSize = 48 * 1024;  // w PSRAM
constexpr size_t kLine = 200;        // dłuższe wpisy są obcinane (bufor na stosie zadania, które loguje)

static char* g_buf = nullptr;
static size_t g_head = 0;  // miejsce następnego zapisu
static bool g_wrapped = false;
static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t g_prev = nullptr;

// Wpisy, których jest najwięcej i które zapchałyby dziennik w kilkanaście sekund (każdy pakiet Matter, skanowanie Bluetooth).
// Ostrzeżenia i błędy zostają zawsze.
static bool noisy(const char* line) {
  if (line[0] == 'E' || line[0] == 'W') return false;
  static const char* const kSkip[] = {"chip[EM]", "chip[DMG]", "chip[IM]", "chip[TOO]", "chip[DL]", "chip[DIS]", "NimBLE", "BLE Scanner", "OPENTHREAD", "read_command",
                                      "wifi:"};
  for (const char* s : kSkip)
    if (strstr(line, s)) return true;
  return false;
}

static void store(const char* fmt, va_list args);

static int capture(const char* fmt, va_list args) {
  // Najpierw zapis do pamięci, dopiero potem konsola: gdyby wypisywanie na konsolę utknęło, wpis i tak zostaje w dzienniku.
  va_list copy;
  va_copy(copy, args);
  store(fmt, copy);
  va_end(copy);
  // Konsola jest na porcie USB układu. Bez komputera po drugiej stronie (zasilacz, powerbank) nikt nie odbiera danych i wypisywanie
  // blokowało start bramki, więc wtedy wpis trafia tylko do dziennika w pamięci.
  if (!usb_serial_jtag_is_connected()) return 0;
  return g_prev ? g_prev(fmt, args) : vprintf(fmt, args);
}

static void store(const char* fmt, va_list args) {
  if (!g_buf || xPortInIsrContext()) return;
  char line[kLine];
  int n = vsnprintf(line, sizeof(line), fmt, args);
  if (n <= 0) return;
  if (n >= static_cast<int>(sizeof(line))) {
    n = sizeof(line) - 1;
    if (strchr(fmt, '\n')) line[n - 1] = '\n';
  }
  // Stos Matter wypisuje jeden wpis w kilku kawałkach (nagłówek, treść, koniec linii), więc składamy pełną linię i dopiero ją oceniamy.
  static char pending[256];
  static size_t pending_len = 0;
  portENTER_CRITICAL(&g_mux);
  for (int i = 0; i < n; i++) {
    if (pending_len < sizeof(pending) - 2) pending[pending_len++] = line[i];
    if (line[i] != '\n') continue;
    if (pending[pending_len - 1] != '\n') pending[pending_len++] = '\n';
    pending[pending_len] = 0;
    if (pending_len > 1 && !noisy(pending)) {
      for (size_t k = 0; k < pending_len; k++) {
        g_buf[g_head++] = pending[k];
        if (g_head == kSize) {
          g_head = 0;
          g_wrapped = true;
        }
      }
    }
    pending_len = 0;
  }
  portEXIT_CRITICAL(&g_mux);
}

// Stos Matter wypisuje nagłówek wpisu i koniec linii przez printf, a przez log ESP-IDF tylko treść, więc w przechwyconym logu jego wpisy
// nie miałyby poziomu ani nazwy modułu. Przejmujemy wypisywanie: cały wpis idzie jedną linią w formacie ESP-IDF.
static void chip_log(const char* module, uint8_t category, const char* msg, va_list args) {
  char body[kLine];
  vsnprintf(body, sizeof(body), msg, args);
  const bool error = category == chip::Logging::kLogCategory_Error;
  const bool detail = category == chip::Logging::kLogCategory_Detail;
  esp_log_write(error ? ESP_LOG_ERROR : (detail ? ESP_LOG_DEBUG : ESP_LOG_INFO), "chip", "%c (%lu) chip[%s]: %s\n", error ? 'E' : (detail ? 'D' : 'I'),
                static_cast<unsigned long>(esp_log_timestamp()), module, body);
}

void log_capture_start() {
  if (g_buf) return;
  g_buf = static_cast<char*>(heap_caps_malloc(kSize, MALLOC_CAP_SPIRAM));
  if (!g_buf) return;
  g_prev = esp_log_set_vprintf(capture);
  chip::Logging::SetLogRedirectCallback(chip_log);
}

size_t log_capacity() { return kSize; }

size_t log_copy(char* out, size_t max) {
  if (!g_buf || max == 0) return 0;
  portENTER_CRITICAL(&g_mux);
  const size_t head = g_head;
  const bool wrapped = g_wrapped;
  portEXIT_CRITICAL(&g_mux);
  // Kopiowanie poza sekcją krytyczną: wpis dopisany w trakcie może dać urwaną linię na styku, co w podglądzie nie szkodzi.
  size_t n = 0;
  if (wrapped) {
    size_t start = head;
    while (start < kSize && g_buf[start] != '\n') start++;  // zacznij od pełnej linii
    for (size_t i = start + 1; i < kSize && n < max; i++) out[n++] = g_buf[i];
  }
  for (size_t i = 0; i < head && n < max; i++) out[n++] = g_buf[i];
  return n;
}

}  // namespace m2s
