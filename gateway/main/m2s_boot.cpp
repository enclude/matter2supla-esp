// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_boot.h"

#include <esp_netif.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <string.h>

namespace m2s {

static const char kNs[] = "m2s";
static const char kKey[] = "bootlog";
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

static void save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kKey, g_hist, g_count * sizeof(BootRecord)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

static bool has_ip() {
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t ip = {};
  return sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr != 0;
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
  }
  // Dalej tylko pierwsze uzyskanie adresu IP (np. router wstał później) i znacznik długiej pracy po godzinie.
  for (int i = 0; i < 330; i++) {
    vTaskDelay(pdMS_TO_TICKS(10000));
    if (!g_hist[0].wifi && has_ip()) {
      g_hist[0].wifi = 1;
      save();
    }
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
    if (nvs_get_blob(h, kKey, old, &len) == ESP_OK) n = static_cast<int>(len / sizeof(BootRecord));
    nvs_close(h);
  }
  g_hist[0] = BootRecord{static_cast<uint8_t>(esp_reset_reason()), 0, 0};
  g_count = 1;
  for (int i = 0; i < n && g_count < kBootHistory; i++) g_hist[g_count++] = old[i];
  save();
  xTaskCreate(boot_task, "m2s_boot", 3072, nullptr, 2, nullptr);
}

int boot_history(BootRecord* out, int max) {
  const int n = g_count < max ? g_count : max;
  memcpy(out, g_hist, n * sizeof(BootRecord));
  return n;
}

}  // namespace m2s
