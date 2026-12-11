// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_rescue.h"

#include "m2s_board.h"
#include "m2s_boot.h"
#include "m2s_network.h"

#include <atomic>
#include <esp_app_desc.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdio.h>
#include <supla/network/web_server.h>

namespace m2s {

static const char* TAG = "m2s_rescue";

// Ponowienie startu po tylu sekundach bez żadnego żądania do strony (otwarta strona odsuwa restart, żeby nie znikała w trakcie czytania).
constexpr int64_t kRetryS = 300;
static std::atomic<int64_t> g_deadline_s{0};
static std::atomic<bool> g_retry_now{false};

static int64_t now_s() { return esp_timer_get_time() / 1000000; }

static const char kPageHead[] =
    "<!doctype html><html lang=pl><head><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
    "<title>Matter2Supla: radio Thread nie odpowiada</title><style>"
    "body{font-family:Helvetica,Arial,sans-serif;background:#a30000;color:#fff;margin:0;padding:20px 10px}"
    "main{max-width:640px;margin:0 auto;background:#fff;color:#222;border-radius:8px;padding:16px 20px}"
    "h1{font-size:1.3em;color:#a30000}table{border-collapse:collapse;margin:8px 0}td,th{border:1px solid #ccc;padding:4px 8px;text-align:left}"
    "button{font-size:1em;padding:10px 16px;border:0;border-radius:6px;background:#00d151;color:#fff}.muted{color:#666;font-size:.9em}"
    "</style></head><body><main><h1>Radio Thread nie odpowiada</h1>"
    "<p>Bramka (ESP32-S3) nie dostała odpowiedzi od układu radia Thread (ESP32-C5 albo C6) i pracuje w trybie ratunkowym: "
    "panel, SUPLA i urządzenia Matter nie działają, dopóki radio nie odpowie.</p>"
    "<p><b>Sprawdź:</b></p><ol>"
    "<li>Linie danych są skrzyżowane (TX bramki do RX radia, RX bramki do TX radia):"
    "<table><tr><th>Bramka ESP32-S3</th><th>ESP32-C5</th><th>ESP32-C6</th></tr>";

// Wiersze tabeli z pinami bramki zależą od płytki (m2s_board.cpp) i są wstawiane między kPageHead a kPageChecks.
static const char kPageChecks[] =
    "<tr><td>GND</td><td>GND</td><td>GND</td></tr></table></li>"
    "<li>Masa (GND) obu płytek jest połączona, a radio ma zasilanie.</li>"
    "<li>Na układzie radia jest wgrany firmware radia (krok 1 na stronie wgrywania), a nie firmware bramki.</li>"
    "</ol>";

static esp_err_t page_get(httpd_req_t* req) {
  g_deadline_s = now_s() + kRetryS;
  char tail[512];
  snprintf(tail, sizeof(tail),
           "<form method=post action=/ponow><button>Spróbuj ponownie teraz</button></form>"
           "<p class=muted>Bramka sama ponowi start po %d min bez otwierania tej strony. Po poprawieniu połączenia zwykły panel "
           "pojawi się pod tym samym adresem. Firmware %s, praca od %lld s.</p></main></body></html>",
           (int)(kRetryS / 60), esp_app_get_description()->version, (long long)now_s());
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const m2s_board_t* board = m2s_board();
  char pins[256];
  snprintf(pins, sizeof(pins),
           "<tr><td>%s</td><td>GPIO12 (RX)</td><td>GPIO23 (RX)</td></tr><tr><td>%s</td><td>GPIO11 (TX)</td><td>GPIO22 (TX)</td></tr>",
           board->tx_label, board->rx_label);
  httpd_resp_sendstr_chunk(req, kPageHead);
  httpd_resp_sendstr_chunk(req, pins);
  httpd_resp_sendstr_chunk(req, kPageChecks);
  httpd_resp_sendstr_chunk(req, tail);
  return httpd_resp_sendstr_chunk(req, nullptr);
}

// Ikona karty przeglądarki: ta sama tablica, którą wysyła panel (podmieniona łatką patches/supla-web-favicon.py).
static esp_err_t favicon_get(httpd_req_t* req) {
  httpd_resp_set_type(req, "image/x-icon");
  httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
  return httpd_resp_send(req, reinterpret_cast<const char*>(Supla::favico), sizeof(Supla::favico));
}

static esp_err_t retry_post(httpd_req_t* req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_sendstr(req, "<!doctype html><meta charset=utf-8><meta http-equiv=refresh content=\"15;url=/\">"
                          "<p>Bramka restartuje się. Strona odświeży się sama; jeśli nie, połącz się ponownie z siecią bramki.</p>");
  g_retry_now = true;
  return ESP_OK;
}

void rescue_run(void (*before_restart)()) {
  boot_stage("tryb ratunkowy (radio Thread nie odpowiada)");
  ESP_LOGE(TAG, "tryb ratunkowy: radio Thread nie odpowiada; strona pod 192.168.4.1, ponowienie startu po %d s", (int)kRetryS);
  ap_start();
  httpd_handle_t server = nullptr;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  cfg.lru_purge_enable = true;
  if (httpd_start(&server, &cfg) == ESP_OK) {
    static const httpd_uri_t retry = {.uri = "/ponow", .method = HTTP_POST, .handler = retry_post, .user_ctx = nullptr};
    static const httpd_uri_t page = {.uri = "/*", .method = HTTP_GET, .handler = page_get, .user_ctx = nullptr};
    static const httpd_uri_t icon = {.uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_get, .user_ctx = nullptr};
    httpd_register_uri_handler(server, &retry);
    httpd_register_uri_handler(server, &icon);
    httpd_register_uri_handler(server, &page);
  } else {
    ESP_LOGE(TAG, "nie udało się uruchomić strony ratunkowej");
  }
  g_deadline_s = now_s() + kRetryS;
  while (!g_retry_now && now_s() < g_deadline_s) vTaskDelay(pdMS_TO_TICKS(500));
  ESP_LOGW(TAG, "ponowienie startu (%s)", g_retry_now ? "przycisk na stronie" : "upłynął czas");
  vTaskDelay(pdMS_TO_TICKS(1000));  // odpowiedź na żądanie przycisku zdąży wyjść
  if (before_restart) before_restart();
  vTaskDelay(pdMS_TO_TICKS(500));
  esp_restart();
  for (;;) vTaskDelay(portMAX_DELAY);
}

}  // namespace m2s
