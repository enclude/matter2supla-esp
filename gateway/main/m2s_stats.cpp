// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_stats.h"

#include <esp_app_desc.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <stdio.h>
#include <string.h>

#include "m2s_board.h"
#include "m2s_web.h"

namespace m2s {

static const char* TAG = "m2s_stats";
static const char kNs[] = "m2s";
static const char kKeyEnabled[] = "stat_en";  // u8: 0 = wyłączone; brak klucza = włączone
static const char kKeyId[] = "stat_id";       // napis: 16 znaków szesnastkowych
#define M2S_PING_URL "https://matter2supla-esp.zjawa.tech/api/ping"
constexpr int64_t kMinIntervalUs = 20LL * 3600 * 1000000;

// Stan w RAM; zadanie zgłaszające (stos w PSRAM) czyta tylko stąd.
static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static bool g_enabled = false;
static char g_id[kStatsIdLen + 1] = {};
static char g_version[33] = {};
static const char* g_board = "";
static int64_t g_ok_us = 0, g_try_us = 0;  // 0 = jeszcze nie było
static int g_last_http = 0;

static bool valid_id(const char* s) {
  if (strlen(s) != kStatsIdLen) return false;
  for (; *s; s++)
    if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f'))) return false;
  return true;
}

// Nowy identyfikator wyłącznie z generatora losowego (po starcie Wi-Fi albo Bluetooth jest to generator sprzętowy).
static void make_id(char out[kStatsIdLen + 1]) {
  uint8_t raw[kStatsIdLen / 2];
  esp_fill_random(raw, sizeof(raw));
  for (size_t i = 0; i < sizeof(raw); i++) snprintf(out + 2 * i, 3, "%02x", raw[i]);
}

static void set_state(bool enabled, const char* id) {
  portENTER_CRITICAL(&g_mux);
  g_enabled = enabled;
  strlcpy(g_id, id, sizeof(g_id));
  g_ok_us = g_try_us = 0;
  g_last_http = 0;
  portEXIT_CRITICAL(&g_mux);
}

void stats_start() {
  // Wersja bez znaków spoza zbioru przyjmowanego przez serwer (i bez potrzeby ucieczki w JSON).
  const char* v = esp_app_get_description()->version;
  size_t n = 0;
  for (; *v && n < sizeof(g_version) - 1; v++)
    if ((*v >= '0' && *v <= '9') || (*v >= 'a' && *v <= 'z') || (*v >= 'A' && *v <= 'Z') || *v == '.' || *v == '-' || *v == '_' || *v == '+') g_version[n++] = *v;
  g_version[n] = 0;
  g_board = strncmp(m2s_board()->name, "XIAO", 4) == 0 ? "xiao" : "devkitc";

  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;  // bez NVS licznik zostaje wyłączony
  uint8_t en = 1;
  if (nvs_get_u8(h, kKeyEnabled, &en) != ESP_OK) en = 1;
  char id[kStatsIdLen + 1] = {};
  if (en) {
    size_t len = sizeof(id);
    if (nvs_get_str(h, kKeyId, id, &len) != ESP_OK || !valid_id(id)) {
      make_id(id);
      if (nvs_set_str(h, kKeyId, id) != ESP_OK || nvs_commit(h) != ESP_OK) id[0] = 0;  // bez trwałego identyfikatora nie zgłaszamy
    }
  }
  nvs_close(h);
  set_state(en != 0, id);
  ESP_LOGI(TAG, "licznik bramek: %s", en ? (id[0] ? "włączony" : "włączony, ale nie zapisano identyfikatora") : "wyłączony");
}

bool stats_set_enabled(bool on) {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  char id[kStatsIdLen + 1] = {};
  bool ok = nvs_set_u8(h, kKeyEnabled, on ? 1 : 0) == ESP_OK;
  if (ok && on) {
    // Włączenie przy włączonym liczniku zostawia dotychczasowy identyfikator.
    size_t len = sizeof(id);
    if (nvs_get_str(h, kKeyId, id, &len) != ESP_OK || !valid_id(id)) {
      make_id(id);
      ok = nvs_set_str(h, kKeyId, id) == ESP_OK;
    }
  } else if (ok) {
    const esp_err_t err = nvs_erase_key(h, kKeyId);
    ok = err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
  }
  ok = ok && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  if (!ok) return false;
  bool changed;
  portENTER_CRITICAL(&g_mux);
  changed = g_enabled != on || strcmp(g_id, id) != 0;
  portEXIT_CRITICAL(&g_mux);
  if (changed) set_state(on, id);
  ESP_LOGI(TAG, "licznik bramek: %s", on ? "włączony" : "wyłączony, identyfikator skasowany");
  return true;
}

void stats_status(StatsStatus* out) {
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&g_mux);
  out->enabled = g_enabled;
  memcpy(out->id, g_id, sizeof(out->id));
  out->has_ok = g_ok_us != 0;
  out->ok_ago_s = g_ok_us ? static_cast<uint32_t>((now - g_ok_us) / 1000000) : 0;
  out->has_try = g_try_us != 0;
  out->try_ago_s = g_try_us ? static_cast<uint32_t>((now - g_try_us) / 1000000) : 0;
  out->last_http = g_last_http;
  portEXIT_CRITICAL(&g_mux);
}

const char* stats_version() { return g_version; }
const char* stats_board() { return g_board; }

// Bieżący identyfikator, gdy zgłoszenie jest należne ("" = wyłączone albo za wcześnie).
static bool due(char id[kStatsIdLen + 1]) {
  const int64_t now = esp_timer_get_time();
  bool send;
  portENTER_CRITICAL(&g_mux);
  send = g_enabled && g_id[0] && (g_ok_us == 0 || now - g_ok_us >= kMinIntervalUs);
  memcpy(id, g_id, kStatsIdLen + 1);
  portEXIT_CRITICAL(&g_mux);
  return send;
}

void stats_ping() {
  char id[kStatsIdLen + 1];
  if (!due(id)) return;
  // Aktualizacja firmware ma pierwszeństwo (jak przy powiadomieniach): czekamy do 10 min, potem zgłoszenie przepada do następnej doby.
  for (int i = 0; i < 600 && web_update_busy(); i++) vTaskDelay(pdMS_TO_TICKS(1000));
  if (web_update_busy() || !due(id)) return;  // w czasie czekania opcja mogła zostać wyłączona

  char body[96];
  const int len = snprintf(body, sizeof(body), "{\"id\":\"%s\",\"v\":\"%s\",\"b\":\"%s\"}", id, g_version[0] ? g_version : "0", g_board);
  esp_http_client_config_t cfg = {};
  cfg.url = M2S_PING_URL;
  cfg.method = HTTP_METHOD_POST;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 8000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 512;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return;
  esp_http_client_set_header(c, "Content-Type", "application/json");
  esp_http_client_set_post_field(c, body, len);
  const int64_t t0 = esp_timer_get_time();
  const esp_err_t err = esp_http_client_perform(c);
  const int status = err == ESP_OK ? esp_http_client_get_status_code(c) : 0;
  esp_http_client_cleanup(c);
  const int64_t now = esp_timer_get_time();
  // Poziom informacyjny także przy porażce: usługa licznika może nie być jeszcze uruchomiona, a bramce nic to nie zmienia.
  ESP_LOGI(TAG, "zgłoszenie do licznika bramek: %s, HTTP %d, %lld ms", esp_err_to_name(err), status, (long long)((now - t0) / 1000));
  portENTER_CRITICAL(&g_mux);
  if (g_enabled && strcmp(g_id, id) == 0) {  // wynik dotyczy bieżącego identyfikatora
    g_try_us = now;
    g_last_http = status;
    if (status >= 200 && status < 300) g_ok_us = now;
  }
  portEXIT_CRITICAL(&g_mux);
}

}  // namespace m2s
