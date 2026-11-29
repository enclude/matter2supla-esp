// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_auth.h"

#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha256.h>
#include <nvs.h>
#include <string.h>

static const char* TAG = "m2s_auth";
static const char* kNs = "m2s";
static const int kIterations = 1000;

namespace {
uint8_t g_salt[16];
uint8_t g_hash[32];
bool g_set = false;
int g_failures = 0;
int64_t g_locked_until_us = 0;

void derive(const uint8_t* salt, const char* password, uint8_t* out) {
  uint8_t buf[32 + 16 + 72];
  size_t plen = strnlen(password, 72);
  memcpy(buf, salt, 16);
  memcpy(buf + 16, password, plen);
  mbedtls_sha256(buf, 16 + plen, out, 0);
  for (int i = 1; i < kIterations; i++) {
    memcpy(buf, out, 32);
    memcpy(buf + 32, salt, 16);
    memcpy(buf + 48, password, plen);
    mbedtls_sha256(buf, 48 + plen, out, 0);
  }
}

bool equal(const uint8_t* a, const uint8_t* b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
  return d == 0;
}
}  // namespace

namespace m2s {

void auth_init() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t ls = sizeof(g_salt), lh = sizeof(g_hash);
  g_set = nvs_get_blob(h, "pwsalt", g_salt, &ls) == ESP_OK && ls == sizeof(g_salt) &&
          nvs_get_blob(h, "pwhash", g_hash, &lh) == ESP_OK && lh == sizeof(g_hash);
  nvs_close(h);
}

bool auth_has_password() { return g_set; }

bool auth_set_password(const char* password) {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok;
  if (password == nullptr || password[0] == 0) {
    nvs_erase_key(h, "pwsalt");
    nvs_erase_key(h, "pwhash");
    ok = nvs_commit(h) == ESP_OK;
    if (ok) g_set = false;
  } else {
    if (strlen(password) < 8 || strlen(password) > 64) {
      nvs_close(h);
      return false;
    }
    uint8_t salt[16], hash[32];
    esp_fill_random(salt, sizeof(salt));
    derive(salt, password, hash);
    ok = nvs_set_blob(h, "pwsalt", salt, sizeof(salt)) == ESP_OK && nvs_set_blob(h, "pwhash", hash, sizeof(hash)) == ESP_OK &&
         nvs_commit(h) == ESP_OK;
    if (ok) {
      memcpy(g_salt, salt, sizeof(salt));
      memcpy(g_hash, hash, sizeof(hash));
      g_set = true;
    }
  }
  nvs_close(h);
  g_failures = 0;
  g_locked_until_us = 0;
  return ok;
}

}  // namespace m2s

// Wołane z validateHost() w serwerze WWW supla-device (patrz patches/supla-web-server-auth.py), przed każdym handlerem.
bool m2s_http_authorized(httpd_req_t* req) {
  if (!m2s::auth_has_password()) {
    // Pierwsze uruchomienie: do czasu ustawienia hasła panel prowadzi wyłącznie na stronę /haslo.
    if (strcmp(req->uri, "/haslo") == 0) return true;
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/haslo");
    httpd_resp_send(req, nullptr, 0);
    return false;
  }
  const int64_t now = esp_timer_get_time();
  bool ok = false;
  if (now >= g_locked_until_us) {
    char hdr[160] = {};
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK && strncmp(hdr, "Basic ", 6) == 0) {
      unsigned char dec[100] = {};
      size_t olen = 0;
      if (mbedtls_base64_decode(dec, sizeof(dec) - 1, &olen, reinterpret_cast<const unsigned char*>(hdr + 6), strlen(hdr + 6)) == 0) {
        dec[olen] = 0;
        char* colon = strchr(reinterpret_cast<char*>(dec), ':');
        if (colon != nullptr && strncmp(reinterpret_cast<char*>(dec), "admin", colon - reinterpret_cast<char*>(dec)) == 0 &&
            colon - reinterpret_cast<char*>(dec) == 5) {
          uint8_t hash[32];
          derive(g_salt, colon + 1, hash);
          ok = equal(hash, g_hash, sizeof(hash));
        }
      }
      if (!ok) {
        // Blokada po 5 nieudanych próbach (zła nazwa lub hasło): 60 s.
        if (++g_failures >= 5) {
          g_failures = 0;
          g_locked_until_us = now + 60LL * 1000000;
          ESP_LOGW(TAG, "zbyt wiele błędnych haseł, blokada logowania na 60 s");
        }
      }
    }
  }
  if (ok) {
    g_failures = 0;
    return true;
  }
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"Matter2Supla (uzytkownik: admin)\"");
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_send(req, now < g_locked_until_us ? "Zbyt wiele prob. Odczekaj minute." : "Wymagane logowanie.", HTTPD_RESP_USE_STRLEN);
  return false;
}
