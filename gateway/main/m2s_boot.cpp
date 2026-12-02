// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_boot.h"
#include "m2s_log.h"

#include <esp_netif.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_wifi.h>
#include <stdio.h>
#include <stdlib.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <string.h>

namespace m2s {

static const char kNs[] = "m2s";
static const char kKey[] = "bootlog2";
static const char kOldKey[] = "bootlog";  // wpisy 4-bajtowe sprzed dopisania szczegółów Wi-Fi
static volatile bool g_dirty = false;
static BootRecord g_hist[kBootHistory];  // [0] = bieżący start
static int g_count = 0;

const char* reset_reason_name(uint8_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "włączenie zasilania";
    case ESP_RST_SW: return "restart programowy";
    case ESP_RST_PANIC: return "błąd oprogramowania";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "spadek napięcia zasilania";
    case ESP_RST_EXT: case ESP_RST_USB: case ESP_RST_JTAG: return "reset zewnętrzny (przycisk, USB)";
    default: return "inna";
  }
}

const char* wifi_reason_name(uint8_t reason) {
  switch (reason) {
    case 2: return "wygasło uwierzytelnienie";
    case 3: case 8: return "rozłączenie na żądanie";
    case 4: return "brak aktywności";
    case 15: case 204: return "nieudana wymiana kluczy (hasło albo słaby sygnał)";
    case 200: return "utracony sygnał routera";
    case 201: return "nie znaleziono sieci";
    case 202: return "odrzucone uwierzytelnienie";
    case 203: return "odrzucone przyłączenie";
    case 205: return "nieudane połączenie";
    default: return "inny";
  }
}

void boot_note_wifi_disconnect(uint8_t reason, int8_t rssi) {
  if (g_count == 0) return;
  if (g_hist[0].disc_count < 255) g_hist[0].disc_count++;
  g_hist[0].disc_reason = reason;
  g_hist[0].disc_rssi = rssi;
  g_dirty = true;
}

static void save() {
  g_dirty = false;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kKey, g_hist, g_count * sizeof(BootRecord)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

static bool has_ip() {
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t ip = {};
  if (!sta || esp_netif_get_ip_info(sta, &ip) != ESP_OK || ip.ip.addr == 0) return false;
  wifi_ap_record_t ap = {};
  if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK && ap.rssi != g_hist[0].rssi) {
    g_hist[0].rssi = ap.rssi;
    g_dirty = true;
  }
  return true;
}

static const char kFailKey[] = "bootfail";
static const char* volatile g_stage = "start";

void boot_stage(const char* stage) { g_stage = stage; }
constexpr size_t kFailHead = 3000, kFailTail = 5000;

// Bez Wi-Fi nie ma jak podejrzeć dziennika, więc jego początek i koniec trafiają do NVS (do odczytu po następnym starcie).
static void save_log(const char* key, const char* header) {
  const size_t cap = log_capacity();
  char* buf = static_cast<char*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
  char* out = static_cast<char*>(heap_caps_malloc(kFailHead + kFailTail + 96, MALLOC_CAP_SPIRAM));
  if (buf && out) {
    const size_t n = log_copy(buf, cap);
    size_t o = snprintf(out, 96, "%s", header);
    if (n <= kFailHead + kFailTail) {
      memcpy(out + o, buf, n);
      o += n;
    } else {
      memcpy(out + o, buf, kFailHead);
      o += kFailHead;
      o += snprintf(out + o, 32, "\n[...]\n");
      memcpy(out + o, buf + n - kFailTail, kFailTail);
      o += kFailTail;
    }
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) == ESP_OK) {
      if (nvs_set_blob(h, key, out, o) == ESP_OK) nvs_commit(h);
      nvs_close(h);
    }
  }
  free(buf);
  free(out);
}

static void save_fail_log(uint16_t mark) {
  char header[96];
  snprintf(header, sizeof(header), "[zapis po %u s pracy bez Wi-Fi, etap startu: %s]\n", (unsigned)mark, g_stage);
  save_log(kFailKey, header);
}

// Restart programowy (esp_restart): dziennik sprzed restartu, żeby dało się ustalić, kto i dlaczego zrestartował bramkę.
static void save_restart_log() {
  char header[96];
  snprintf(header, sizeof(header), "[zapis przy restarcie programowym po %lu s pracy]\n", (unsigned long)(esp_log_timestamp() / 1000));
  save_log("rstlog", header);
}

size_t boot_restart_log(char* out, size_t max) {
  nvs_handle_t h;
  size_t len = max;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_blob(h, "rstlog", out, &len) != ESP_OK) len = 0;
  nvs_close(h);
  return len;
}

size_t boot_fail_log(char* out, size_t max) {
  nvs_handle_t h;
  size_t len = max;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_blob(h, kFailKey, out, &len) != ESP_OK) len = 0;
  nvs_close(h);
  return len;
}

// Kilka zapisów na start (zużycie flasha pomijalne): po każdym progu aktualizuje czas pracy i to, czy jest Wi-Fi.
static void boot_task(void*) {
  static const uint16_t kMarks[] = {10, 20, 30, 60, 120, 300};
  uint32_t done = 0;
  for (uint16_t mark : kMarks) {
    vTaskDelay(pdMS_TO_TICKS((mark - done) * 1000));
    done = mark;
    g_hist[0].uptime_s = mark;
    if (has_ip()) g_hist[0].wifi = 1;
    save();
    if (!g_hist[0].wifi && mark >= 30) save_fail_log(mark);
  }
  // Dalej tylko pierwsze uzyskanie adresu IP (np. router wstał później) i znacznik długiej pracy po godzinie.
  for (int i = 0; i < 330; i++) {
    vTaskDelay(pdMS_TO_TICKS(10000));
    const bool ip = has_ip();
    if (!g_hist[0].wifi && ip) {
      g_hist[0].wifi = 1;
      save();
    }
    // Rozłączenia i zmiany sygnału zapisujemy najwyżej raz na minutę.
    if (g_dirty && i % 6 == 0) save();
  }
  g_hist[0].uptime_s = 65535;
  if (has_ip()) g_hist[0].wifi = 1;
  save();
  vTaskDelete(nullptr);
}

void boot_log_start() {
  BootRecord old[kBootHistory] = {};
  int n = 0;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) == ESP_OK) {
    size_t len = sizeof(old);
    if (nvs_get_blob(h, kKey, old, &len) == ESP_OK) {
      n = static_cast<int>(len / sizeof(BootRecord));
    } else {
      uint8_t raw[kBootHistory * 4];
      len = sizeof(raw);
      if (nvs_get_blob(h, kOldKey, raw, &len) == ESP_OK) {
        n = static_cast<int>(len / 4);
        for (int i = 0; i < n; i++) memcpy(&old[i], raw + i * 4, 4);
      }
    }
    nvs_close(h);
  }
  g_hist[0] = BootRecord{};
  g_hist[0].reason = static_cast<uint8_t>(esp_reset_reason());
  g_count = 1;
  for (int i = 0; i < n && g_count < kBootHistory; i++) g_hist[g_count++] = old[i];
  save();
  xTaskCreate(boot_task, "m2s_boot", 3072, nullptr, 2, nullptr);
  esp_register_shutdown_handler(save_restart_log);
}

int boot_history(BootRecord* out, int max) {
  const int n = g_count < max ? g_count : max;
  memcpy(out, g_hist, n * sizeof(BootRecord));
  return n;
}

}  // namespace m2s
