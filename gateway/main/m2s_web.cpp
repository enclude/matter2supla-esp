// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_web.h"

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_https_ota.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_ota_ops.h>
#include <mbedtls/base64.h>
#include <esp_core_dump.h>
#include <esp_flash.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <openthread/link.h>
#include <openthread/thread.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <supla/network/html_element.h>
#include <supla/network/web_sender.h>

#include "m2s_addr.h"
#include "m2s_auth.h"
#include "m2s_backup.h"
#include "m2s_board.h"
#include "m2s_boot.h"
#include "m2s_chdel.h"
#include "m2s_clock.h"
#include "m2s_devinfo.h"
#include "m2s_mem.h"
#include "m2s_log.h"
#include "m2s_dump.h"
#include "m2s_energy.h"
#include "m2s_map.h"
#include "m2s_matter.h"
#include "m2s_notify.h"
#include "m2s_brdiag.h"
#include "m2s_ota.h"
#include "m2s_pair.h"
#include "m2s_remote.h"
#include "m2s_rules.h"
#include "m2s_stats.h"
#include "m2s_supla.h"

extern const uint8_t jsqr_gz_start[] asm("_binary_jsqr_js_gz_start");
extern const uint8_t jsqr_gz_end[] asm("_binary_jsqr_js_gz_end");

namespace m2s {

static const char* TAG = "m2s_web";

// Aktualizacje z wydań GitHuba (stałe adresy "latest/download" przekierowują na najnowsze wydanie, bez limitów API).
#define M2S_RELEASE_BASE "https://github.com/enclude/matter2supla-esp/releases/latest/download/"
#define OTA_DEFAULT_URL M2S_RELEASE_BASE "gateway-esp32s3-app.bin"
#define VERSION_URL M2S_RELEASE_BASE "version.json"

// ---- sprawdzanie dostępnej wersji (GitHub Releases) -------------------------------------------------------------------------
static char g_latest[24] = {};         // najnowsza wersja z version.json ("" = nie sprawdzono)
static volatile int g_check_state = 0; // 0 nie sprawdzano, 1 w toku, 2 sprawdzono, 3 błąd, 4 brak wydania (HTTP 404)
static char g_check_error[80] = {};    // przyczyna błędu sprawdzania (dla panelu)
static volatile bool g_check_busy = false;

static const char* current_version() { return esp_app_get_description()->version; }

// Wersje X.Y.Z (z opcjonalnym "v"); budowa rozwojowa (skrót commita, np. "1fdb3db-grp") jest uznawana za starszą od każdej wydanej.
// Skrót zaczynający się cyfrą nie może być brany za wersję 1.x, więc wymagamy pełnego X.Y.Z, po którym jest koniec napisu albo "-".
static bool parse_version(const char* s, int v[3]) {
  if (*s == 'v') s++;
  for (int i = 0; i < 3; i++) {
    if (*s < '0' || *s > '9') return false;
    v[i] = atoi(s);
    while (*s >= '0' && *s <= '9') s++;
    if (i < 2) {
      if (*s != '.') return false;
      s++;
    }
  }
  return *s == 0 || *s == '-';
}
static bool version_newer(const char* latest, const char* current) {
  int a[3], b[3];
  if (!parse_version(latest, a)) return false;
  if (!parse_version(current, b)) return true;
  for (int i = 0; i < 3; i++)
    if (a[i] != b[i]) return a[i] > b[i];
  return false;
}
static bool update_available() { return g_latest[0] && version_newer(g_latest, current_version()); }

static esp_err_t version_http_event(esp_http_client_event_t* evt) {
  if (evt->event_id == HTTP_EVENT_ON_DATA && evt->user_data && evt->data_len > 0) {
    char* buf = static_cast<char*>(evt->user_data);
    const size_t have = strlen(buf);
    const size_t room = 511 - have;
    const size_t n = static_cast<size_t>(evt->data_len) < room ? static_cast<size_t>(evt->data_len) : room;
    memcpy(buf + have, evt->data, n);
    buf[have + n] = 0;
  }
  return ESP_OK;
}

static void check_update_now() {
  if (g_check_busy) return;
  g_check_busy = true;
  g_check_state = 1;
  g_check_error[0] = 0;
  char* body = static_cast<char*>(heap_caps_calloc(1, 512, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  bool ok = false;
  if (body) {
    esp_http_client_config_t cfg = {};
    cfg.url = VERSION_URL;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 15000;
    // GitHub wysyła długie nagłówki (np. Content-Security-Policy); domyślny bufor 512 B jest dla nich za mały.
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 1024;
    cfg.event_handler = version_http_event;
    cfg.user_data = body;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c) {
      const int64_t t0 = esp_timer_get_time();
      const esp_err_t err = esp_http_client_perform(c);
      const int status = err == ESP_OK ? esp_http_client_get_status_code(c) : 0;
      ESP_LOGI(TAG, "sprawdzanie wersji: %s, HTTP %d, %lld ms", esp_err_to_name(err), status, (long long)((esp_timer_get_time() - t0) / 1000));
      if (err != ESP_OK) snprintf(g_check_error, sizeof(g_check_error), "błąd połączenia: %s", esp_err_to_name(err));
      else if (status != 200) snprintf(g_check_error, sizeof(g_check_error), "GitHub odpowiedział HTTP %d", status);
      if (status == 404) {
        g_check_state = 4;
      } else if (status == 200) {
        const char* k = strstr(body, "\"version\"");
        const char* q = k ? strchr(k + 9, '"') : nullptr;  // pierwszy cudzysłów po kluczu: początek wartości
        if (q) {
          q++;
          size_t n = 0;
          while (q[n] && q[n] != '"' && n < sizeof(g_latest) - 1) n++;
          if (n > 0) { memcpy(g_latest, q, n); g_latest[n] = 0; ok = true; }
        }
        if (ok && update_available()) notify_on_update(g_latest);  // powiadomienie raz na wersję (pilnuje m2s_notify)
        if (!ok) snprintf(g_check_error, sizeof(g_check_error), "plik version.json bez pola version");
      }
      esp_http_client_cleanup(c);
    }
    heap_caps_free(body);
  }
  if (g_check_state != 4) g_check_state = ok ? 2 : 3;
  g_check_busy = false;
}

// Raz na dobę (pierwszy raz 10 min po starcie) sprawdza, czy jest nowsze wydanie. Tylko informuje, nic nie instaluje.
// W tym samym cyklu idzie zgłoszenie do licznika bramek (m2s_stats; ręczne "Sprawdź dostępną wersję" go nie wysyła) i sprawdzenie
// wersji firmware urządzeń w rejestrze DCL (m2s_ota; tylko przy sparowanym dostawcy OTA, bez niego nic nie wysyła).
static void update_check_task(void*) {
  vTaskDelay(pdMS_TO_TICKS(10 * 60 * 1000));
  while (true) {
    check_update_now();
    stats_ping();
    ota_dcl_check();  // wersje firmware urządzeń w rejestrze DCL (m2s_ota; tylko przy dostawcy OTA, wynik w RAM)
    vTaskDelay(pdMS_TO_TICKS(24 * 60 * 60 * 1000));
  }
}

static void check_task_once(void*) {
  check_update_now();
  vTaskDelete(nullptr);
}


// Nagłówek strony w dwóch częściach: między nimi trafia tytuł karty przeglądarki (send_page_start).
static const char kHeadTitle[] =
    "<!doctype html><html lang=pl><head><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\"><title>Matter2Supla: ";
static const char kHead[] =
    "</title><style>"
    "body{font-family:Helvetica,Arial,sans-serif;background:#00d151;color:#fff;margin:0;padding:20px 10px}"
    "main{max-width:820px;margin:0 auto}h1{font-weight:300;font-size:26px;margin:6px 0 12px}"
    ".box{background:#fff;color:#000;border-radius:10px;padding:8px 14px;margin:12px 0;box-shadow:0 5px 6px rgba(0,0,0,.3)}"
    "table{width:100%;border-collapse:collapse;font-size:14px}td,th{padding:6px 4px;border-bottom:1px solid #eee;text-align:left}"
    "input,select{width:100%;padding:6px;border:1px solid #ccc;border-radius:6px;font:inherit;box-sizing:border-box}"
    "button,a.b{display:block;background:#000;color:#fff;text-align:center;border:0;border-radius:10px;padding:10px;margin:10px 0;"
    "text-decoration:none;cursor:pointer;font-size:16px;width:100%;box-sizing:border-box}"
    ".ok{color:#0a7a2f}.err{color:#a30000}.muted{color:#666;font-size:12px}"
    ".sw{display:inline-block;width:14px;height:14px;border-radius:50%;border:1px solid #888;vertical-align:middle;margin-right:6px}"
    "tr.sub td{background:#fafafa;font-size:13px}tr.sub td:nth-child(2){padding-left:22px}"
    "td form{margin:0}button.s{display:inline-block;width:auto;margin:0;padding:4px 8px;font-size:12px;border-radius:6px}"
    ".row{display:flex;gap:8px}.row button,.row a.b{margin:6px 0}"
    // Wiersz pól zawijany: pole nie jest węższe niż 280 px, więc podpowiedź (placeholder) mieści się w całości; na wąskim
    // ekranie pola stają jedno pod drugim.
    ".row.w{flex-wrap:wrap}.row.w>*{flex:1 1 280px}"
    // Nawigacja: te same pozycje w tej samej kolejności na każdej stronie, bieżąca strona wyróżniona (biała).
    "nav.row{flex-wrap:wrap;gap:6px}nav.row a.b{flex:1 1 auto;width:auto;margin:0;font-size:14px;padding:8px 12px;background:rgba(0,0,0,.4);white-space:nowrap}"
    "nav.row a.b:hover{background:rgba(0,0,0,.6)}nav.row a.b.cur{background:#fff;color:#00571f;font-weight:bold}"
    "a:focus-visible,button:focus-visible,input:focus-visible,select:focus-visible,summary:focus-visible{outline:3px solid #0b57d0;outline-offset:2px}"
    "p.sum{margin:0 0 6px;font-size:13px;color:#444}p.sum b.off{font-weight:normal}"
    "a.s{display:inline-block;background:#000;color:#fff;text-decoration:none;padding:4px 8px;font-size:12px;border-radius:6px;white-space:nowrap}"
    "a.s.s2{background:#fff;color:#000;border:1px solid #000}"
    "small{color:#666;font-size:12px}.off{color:#a30000}.warn{color:#b36b00}tr.dead td{color:#999}"
    "details summary{cursor:pointer;padding:6px 0}button:disabled{opacity:.6}"
    // Przyciski akcji w jednej linii; "Zamień w grupę" (zmiana nieodwracalna) jako przycisk drugorzędny z obrysem.
    ".act{display:flex;gap:6px;justify-content:flex-end;align-items:center}.act button{white-space:nowrap}"
    "button.s2{background:#fff;color:#000;border:1px solid #000}p.foot{color:#fff;font-size:12px;text-align:center}"
    "input[type=checkbox]{width:auto;margin:0 4px 0 0;vertical-align:middle}label.cb{display:inline-block;margin:2px 12px 2px 0;white-space:nowrap}"
    // Suwak (pole wyboru w postaci przełącznika).
    "input.tg{-webkit-appearance:none;appearance:none;width:38px;height:20px;border:0;border-radius:10px;background:#999;padding:0;margin:0 8px 0 0;"
    "position:relative;cursor:pointer}input.tg:before{content:\"\";position:absolute;left:2px;top:2px;width:16px;height:16px;border-radius:50%;"
    "background:#fff;transition:left .15s}input.tg:checked{background:#0a7a2f}input.tg:checked:before{left:20px}"
    "form.nm{display:flex;gap:6px;align-items:center}form.nm input{flex:1;min-width:0;padding:4px 6px}"
    // Telefon: wiersz tabeli kanałów jako karta (numer | nazwa nad stanem | przyciski).
    "@media(max-width:600px){body{padding:12px 6px}.box{padding:8px 10px}table.ch,table.ch tbody{display:block}table.ch tr.h{display:none}"
    "table.ch tr{display:grid;grid-template-columns:minmax(22px,auto) 1fr auto;column-gap:8px;padding:6px 0;border-bottom:1px solid #eee}"
    "table.ch td{border:0;padding:1px 0}table.ch td:nth-child(1){grid-row:1/3}table.ch td:nth-child(3){grid-column:2;grid-row:2}"
    "table.ch td:nth-child(4){grid-column:3;grid-row:1/3;align-self:center}table.ch td:only-child{grid-column:1/-1}"
    "table.ch tr.sub{background:#fafafa}table.ch tr.sub td{background:none}table.ch tr.sub td:nth-child(3){padding-left:22px}"
    ".act{flex-direction:column;align-items:stretch;gap:4px}.act button{width:100%}"
    // Większe cele dotyku i pola 16 px (iOS nie powiększa wtedy strony po wejściu w pole).
    "button.s,a.s{padding:8px 10px;font-size:13px}input,select{font-size:16px}h1{font-size:22px}}</style>";

static Supla::EspIdfWebServer* g_server = nullptr;

// Pusty fragment kończy odpowiedź chunked (przeglądarka uznaje stronę za kompletną), więc puste napisy pomijamy.
static void send(httpd_req_t* req, const char* s) {
  if (s && s[0]) httpd_resp_sendstr_chunk(req, s);
}

static bool actions_visible();
static void send_chdel_banner(httpd_req_t* req);

// Początek strony: nagłówek z tytułem karty, opcjonalne dodatki do <head>, nagłówek h1 i wspólna nawigacja z wyróżnioną bieżącą
// stroną (cur = adres strony albo nullptr; nav = false dla strony bez nawigacji, np. ustawiania pierwszego hasła).
static void send_page_start(httpd_req_t* req, const char* title, const char* cur, const char* extra_head = nullptr, bool nav = true) {
  static const struct { const char* uri; const char* label; } kNav[] = {
      {"/matter", "Urządzenia"}, {"/akcje", "Akcje"},  {"/powiadomienia", "Powiadomienia"}, {"/mapa", "Mapa"},   {"/logi", "Logi"},        {"/zaawansowane", "Zaawansowane"},
      {"/kopia", "Kopia"},       {"/ota", "Aktualizacja"}, {"/haslo", "Hasło"}, {"/", "SUPLA i Wi-Fi"},
  };
  send(req, kHeadTitle);
  send(req, title);
  send(req, kHead);
  send(req, extra_head);
  send(req, "</head><body><main><h1>Matter2Supla: ");
  send(req, title);
  send(req, "</h1>");
  if (!nav) return;
  send(req, "<nav class=row>");
  for (const auto& n : kNav) {
    // Akcje lokalne: dopiero gdy jest sparowany pilot albo czujnik.
    const bool is_cur = cur && strcmp(cur, n.uri) == 0;
    if (strcmp(n.uri, "/akcje") == 0 && !actions_visible() && !is_cur) continue;
    send(req, is_cur ? "<a class=\"b cur\" aria-current=page href=\"" : "<a class=b href=\"");
    send(req, n.uri);
    send(req, "\">");
    send(req, n.label);
    send(req, "</a>");
  }
  send(req, "</nav>");
  if (supla_identity_missing()) {
    send(req, "<div class=box><p class=err><b>Brak GUID albo AuthKey bramki w konfiguracji SUPLA.</b> Bramka ma zapisane konto SUPLA, więc "
              "nie tworzy nowej tożsamości (w SUPLA Cloud byłaby nowym urządzeniem, bez reakcji, powiadomień i scen) i nie łączy się "
              "z serwerem. Odtwórz kopię zapasową na stronie <a href=\"/kopia\">Kopia</a>.</p></div>");
  }
  send_chdel_banner(req);
}

// Formularze POST na stronach własnych muszą zawierać token CSRF serwera supla-device (pole "csrf").
static void send_csrf(httpd_req_t* req) {
  const char* token = g_server ? g_server->getCsrfToken() : nullptr;
  if (token == nullptr) return;
  send(req, "<input type=hidden name=csrf value=\"");
  send(req, token);
  send(req, "\">");
}

// Ucieczka znaków HTML dla tekstów pochodzących z urządzeń lub z formularza.
static void send_escaped(httpd_req_t* req, const char* s) {
  char buf[8];
  for (; *s; s++) {
    switch (*s) {
      case '<': send(req, "&lt;"); break;
      case '>': send(req, "&gt;"); break;
      case '&': send(req, "&amp;"); break;
      case '"': send(req, "&quot;"); break;
      default: buf[0] = *s; buf[1] = 0; send(req, buf);
    }
  }
}

// Ucieczka HTML do bufora (np. lokalna nazwa kanału w opisie składanym przez snprintf).
static void escape_to(char* out, size_t size, const char* s) {
  size_t n = 0;
  for (; *s && n + 7 < size; s++) {
    const char* r = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : nullptr;
    if (r) {
      n += snprintf(out + n, size - n, "%s", r);
    } else {
      out[n++] = *s;
    }
  }
  out[n] = 0;
}

// Marka i model węzła (BasicInformation) jako mała szara linia pod numerem węzła; nic, gdy brak danych. Bufory statyczne (mały stos
// serwera WWW; strony obsługuje jedno zadanie).
static void send_devinfo(httpd_req_t* req, uint64_t node) {
  static char text[96], esc[160], b[200];
  devinfo_text(node, text, sizeof(text));
  if (!text[0]) return;
  escape_to(esc, sizeof(esc), text);
  snprintf(b, sizeof(b), "<br><small>%s</small>", esc);
  send(req, b);
}

// Marka i model węzła w tej samej małej linii co szczegóły kanału (karta na stronie /matter); skip = kanał bez urządzenia.
static void send_devinfo_inline(httpd_req_t* req, uint64_t node, bool skip) {
  static char text[96], esc[160];
  if (skip || node == 0) return;
  devinfo_text(node, text, sizeof(text));
  if (!text[0]) return;
  escape_to(esc, sizeof(esc), text);
  send(req, "<br>");
  send(req, esc);
}

// Kanał grupy świateł (numer kanału SUPLA) albo -1.
static int group_channel(int group) {
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && (e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup) && e->endpoint == group) return i;
  }
  return -1;
}

// jsQR 1.4.0 (Apache-2.0, plik web/jsqr.js.gz) do odczytu kodu QR ze zdjęcia w przeglądarce.
static esp_err_t jsqr_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/javascript");
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
  return httpd_resp_send(req, reinterpret_cast<const char*>(jsqr_gz_start), jsqr_gz_end - jsqr_gz_start);
}


// Dopisek przy węźle, który nie zarejestrował się w SRP i jest osiągany z zapamiętanego adresu.
static const char* fallback_note(uint64_t node) { return addr_is_fallback(node) ? ", adres zapamiętany (brak rejestracji SRP)" : ""; }


// Kółko w kolorze, jaki świeci żarówka (color < 0: nic).
static void send_swatch(httpd_req_t* req, int32_t color) {
  if (color < 0) return;
  char b[64];
  snprintf(b, sizeof(b), "<span class=sw style=\"background:#%06X\"></span>", (unsigned)color & 0xFFFFFF);
  send(req, b);
}

// Przycisk „Lokalizuj”: urządzenie sygnalizuje się (Identify) przez 10 s. Skrypt strony wysyła formularz w tle (pole js=1,
// odpowiedź 204 bez przeładowania strony); bez JavaScriptu działa zwykły POST z przekierowaniem.
static void send_locate(httpd_req_t* req, int channel, int member, bool online) {
  if (!online) {
    send(req, "<button class=s disabled title=\"urządzenie jest offline\">Lokalizuj</button>");
    return;
  }
  char b[160];
  send(req, "<form method=post class=loc>");
  send_csrf(req);
  snprintf(b, sizeof(b), "<input type=hidden name=action value=identify><input type=hidden name=ch value=%d><input type=hidden name=m value=%d>", channel, member);
  send(req, b);
  send(req, "<button class=s>Lokalizuj</button></form>");
}

// 1 żarówka, 2-4 żarówki, 5 żarówek (także 12-14 żarówek).
static const char* bulbs_word(unsigned n) {
  if (n == 1) return "żarówka";
  if (n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14)) return "żarówki";
  return "żarówek";
}

// 0 online, 1 część grupy offline, 2 offline (na podstawie opisu stanu z entry_describe / entry_member_info).
static int state_level(const char* desc) {
  const char* p = strstr(desc, " online)");  // grupa: "... (a/b online)"
  if (p) {
    while (p > desc && *p != '(') p--;
    unsigned a = 0, b = 0;
    if (sscanf(p, "(%u/%u", &a, &b) == 2 && a < b) return a == 0 ? 2 : 1;
    return 0;
  }
  return strstr(desc, "offline") ? 2 : 0;
}

static void send_state(httpd_req_t* req, const char* desc, int32_t color, int level) {
  send(req, level == 2 ? "<td class=off>" : (level == 1 ? "<td class=warn>" : "<td>"));
  if (level != 2) send_swatch(req, color);
  send_escaped(req, desc);
  send(req, "</td>");
}

// ---------------------------------------------------------------------------------------------------------------- /matter

// Wygląd strony /matter: lista kanałów (tabela; jeden kanał = tbody z wierszem głównym i wierszami pod nim) z kontrolkami, filtry,
// wykresy zużycia energii. Na telefonie wiersz kanału zawija się: numer, nazwa i przełącznik w pierwszej linii, stan i przyciski niżej.
static const char kMatterCss[] =
    "<style>"
    ".flt{display:flex;flex-wrap:wrap;gap:6px;margin:2px 0 8px}.flt button,.seg button{display:inline-block;width:auto;margin:0;padding:5px 11px;"
    "font-size:13px;border-radius:14px;background:#eee;color:#222}.flt button span{margin-left:6px;color:#666;font-size:12px}"
    ".flt button.on,.seg button.on{background:#000;color:#fff}.flt button.on span{color:#ccc}.flt button.fo{color:#a30000}"
    "table.chl{margin-bottom:6px}table.chl th{font-size:12px;color:#666;font-weight:normal}table.chl td{border:0;vertical-align:middle}"
    "tbody.cd{border-bottom:1px solid #e8e8e8}tbody.cd[hidden]{display:none!important}tbody.cd:hover{background:#fafafa}"
    "tbody.o2 td,tbody.o2 .tt b{color:#888}tbody.o2 .st.off{color:#a30000}"
    "td.n{width:30px;padding-right:0}.nr{display:inline-block;min-width:24px;height:24px;line-height:24px;border-radius:12px;background:#e6f6eb;"
    "color:#00571f;font-size:12px;text-align:center;font-weight:bold;padding:0 4px;box-sizing:border-box}tr.sub .nr{background:#f0f0f0;color:#555}"
    "td.tt{width:36%}td.tt b{display:block;overflow-wrap:anywhere}td.tt small{display:block;overflow-wrap:anywhere}td.ac{width:1%;white-space:nowrap}"
    "td.tc{width:54px;text-align:right}tr.sub td{padding-top:0}tr.r2 td{padding-top:0}"
    "button.tgl{display:inline-block;width:48px;height:28px;border-radius:14px;background:#aaa;margin:0;padding:0;position:relative;vertical-align:middle}"
    "button.tgl:before{content:\"\";position:absolute;left:4px;top:4px;width:20px;height:20px;border-radius:50%;background:#fff;transition:left .15s}"
    "button.tgl[aria-checked=true]{background:#0a7a2f}button.tgl[aria-checked=true]:before{left:24px}button.tgl[data-u]{background:#ccc}"
    ".ctls{display:flex;flex-wrap:wrap;align-items:center;gap:2px 20px}.ctls form.sl{flex:1 1 240px;max-width:380px}"
    "form.sl label{display:flex;align-items:center;gap:8px;font-size:13px;color:#444}form.sl span{flex:none;min-width:58px}"
    "form.sl output{width:52px;text-align:right;flex:none;font-variant-numeric:tabular-nums}"
    "input[type=range]{flex:1;min-width:0;padding:0;border:0;margin:0;height:28px;accent-color:#0a7a2f}input.wt{accent-color:#b36b00}input.dm{accent-color:#888}"
    ".cv{display:flex;gap:6px}.cv button{width:auto;padding:5px 10px}"
    "table.chl details summary{font-size:13px;padding:2px 0}ul.mb{list-style:none;padding:0;margin:2px 0 4px}"
    "ul.mb li{display:flex;gap:10px;align-items:center;font-size:13px;padding:3px 0;border-top:1px solid #f0f0f0}ul.mb li .mn{width:36%;flex:none}"
    "ul.mb li>span:nth-child(2){flex:1}"
    "details.box>summary{list-style:none;display:flex;align-items:center;gap:8px}details.box>summary::-webkit-details-marker{display:none}"
    "details.box>summary h3{margin:6px 0;flex:1}details.box>summary:after{content:\"\\25BC\";font-size:12px;color:#666}"
    "details.box[open]>summary:after{content:\"\\25B2\"}"
    ".seg{display:flex;flex-wrap:wrap;gap:6px;margin:0 0 8px}.em{border-top:1px solid #eee;padding:10px 0 4px}.em h4{margin:0;font-size:15px}"
    ".em .kp{margin:2px 0 6px;font-size:13px;color:#444}.chart{position:relative}.chart svg{display:block}"
    ".tip{position:absolute;pointer-events:none;background:#222;color:#fff;font-size:12px;padding:3px 7px;border-radius:5px;white-space:nowrap;"
    "transform:translate(-50%,-115%)}"
    "@media(max-width:600px){table.chl,table.chl tbody{display:block}table.chl thead{display:none}"
    "table.chl tr{display:flex;flex-wrap:wrap;align-items:center;column-gap:8px;row-gap:2px;padding:4px 0}table.chl td{padding:1px 0;width:auto}"
    "tr.r1 td.n{flex:0 0 30px}tr.r1 td.tt{flex:1 1 calc(100% - 100px);min-width:0;width:auto;order:1}tr.r1 td.tc{flex:none;width:auto;order:2}"
    "tr.r1 td.st{flex:1 1 140px;min-width:0;margin-left:38px;order:3}tr.r1 td.ac{flex:none;margin-left:auto;width:auto;order:4}td.ac .act:empty{display:none}"
    ".act{flex-direction:row;align-items:center;justify-content:flex-end;flex-wrap:wrap}.act button{width:auto}"
    "tr.r2 td:first-child{display:none}tr.r2 td{flex:1 1 100%;padding-left:38px}.ctls form.sl{max-width:none}ul.mb li .mn{width:auto;flex:1}}"
    "</style>";

// Skrypt listy kanałów: „Lokalizuj” i kontrolki w tle (obsługa na dokumencie, bo lista jest podmieniana), filtry (zapamiętane
// w przeglądarce) i odświeżanie listy co 10 s bez przeładowania strony (zostaje przewinięcie, filtr i rozwinięte grupy). Lista nie
// jest podmieniana, gdy karta jest niewidoczna, trwa polecenie albo „Lokalizuj”, albo użytkownik ma fokus w liście (np. przesuwa
// suwak). Po poleceniu lista odświeża się po 1,5 s (raport stanu z urządzenia). Po błędzie (np. restart bramki) pod listą pojawia się
// informacja o braku połączenia, a po powrocie bramki strona wczytuje się od nowa (nowy token formularzy).
static const char kMatterScript[] =
    "<script>window.mb=0;(function(){var lost=0,tm=0,F=localStorage.getItem('m2sf')||'*';function $(i){return document.getElementById(i)}"
    "function send(f){var d=new URLSearchParams(new FormData(f));d.append('js','1');return fetch('/matter',{method:'POST',body:d});}"
    "function note(t){var n=$('cn');if(!n){if(!t)return;n=document.createElement('p');n.id='cn';n.className='err';"
    "var c=$('chs');c.parentNode.insertBefore(n,c.nextSibling);}n.textContent=t;n.style.display=t?'':'none';}"
    "document.addEventListener('submit',function(e){var f=e.target;if(!f.classList)return;"
    "if(f.classList.contains('ctl')){e.preventDefault();ctl(f);return;}"
    "if(!f.classList.contains('loc'))return;e.preventDefault();"
    "var b=f.querySelector('button');b.disabled=true;b.textContent='...';mb++;"
    "send(f).then(function(r){b.textContent=r.status==204?'Miga (10 s)':'Bez odpowiedzi';})"
    ".catch(function(){b.textContent='Błąd połączenia';}).then(function(){setTimeout(function(){b.disabled=false;b.textContent='Lokalizuj';b.blur();mb--;},10000);});});"
    "function ctl(f){var b=f.querySelector('button.tgl'),c=f.closest('.cd'),l=f.querySelector('input.lv'),d=-1;"
    "if(b){d=b.getAttribute('aria-checked')=='true';b.setAttribute('aria-checked',d?'false':'true');b.removeAttribute('data-u');}else if(l)d=0;"
    "if(c&&d!==-1)c.querySelectorAll('input.lv').forEach(function(i){i.classList.toggle('dm',!!d)});"
    "mb++;send(f).then(function(r){if(r.status!=204)throw 0;note('');}).catch(function(){note('Polecenie nie zostało przyjęte (kanał offline albo brak połączenia z bramką).');})"
    ".then(function(){mb--;var a=document.activeElement;if(a&&f.contains(a))a.blur();clearTimeout(tm);tm=setTimeout(rf,1500);});}"
    "function out(i){var o=i.parentNode.querySelector('output');if(o)o.textContent=i.classList.contains('wt')?Math.round(1e6/(454-Math.floor(i.value*301/100)))+' K':i.value+'%';}"
    "document.addEventListener('input',function(e){var i=e.target;if(i.type=='range'&&i.form&&i.form.classList.contains('ctl'))out(i);});"
    "document.addEventListener('change',function(e){var i=e.target;if(i.type=='range'&&i.form&&i.form.classList.contains('ctl'))ctl(i.form);});"
    "document.addEventListener('click',function(e){var b=e.target.closest&&e.target.closest('#flt button');if(!b)return;F=b.getAttribute('data-f');"
    "try{localStorage.setItem('m2sf',F)}catch(x){}af();b.blur();});"
    "function af(){var c=$('chs');if(!c)return;var fl=$('flt'),n=0;if(fl&&!fl.querySelector('[data-f=\"'+F+'\"]'))F='*';"
    "c.querySelectorAll('.cd').forEach(function(d){var s=F=='*'||(F=='o'?d.classList.contains('o2'):d.getAttribute('data-k')==F);d.hidden=!s;if(s)n++;});"
    "if(fl)fl.querySelectorAll('button').forEach(function(b){var on=b.getAttribute('data-f')==F;b.classList.toggle('on',on);b.setAttribute('aria-pressed',on);});"
    "var fe=$('fe');if(fe)fe.hidden=n>0;}"
    "function rf(){var c=$('chs'),a=document.activeElement;if(document.visibilityState!='visible'||mb||!c||(a&&c.contains(a)))return;"
    "fetch('/matter?t=1').then(function(r){if(!r.ok)throw 0;return r.text()}).then(function(h){if(lost){location.reload();return}"
    "if(mb)return;a=document.activeElement;if(a&&c.contains(a))return;var t=document.createElement('div');t.innerHTML=h;var op=[];"
    "c.querySelectorAll('details[open]').forEach(function(d){op.push(d.id)});"
    "var n=t.querySelector('#chs'),f=t.querySelector('#ft'),o=$('ft');if(n){c.replaceWith(n);op.forEach(function(i){var d=$(i);if(d)d.open=true});af();}"
    "if(f&&o)o.replaceWith(f);})"
    ".catch(function(){lost=1;note('Brak połączenia z bramką (restart albo zanik sieci). Stany poniżej mogą być nieaktualne; ponawiam co 10 s.');});}"
    "af();setInterval(rf,10000);"
    "})();</script>";

// Wykresy zużycia energii (dane z /energia.json, odświeżane co minutę): średnia moc z 24 h (linia), energia w kolejnych godzinach
// (ostatnie 24 h) albo dniach (słupki). Czas przedziałów liczy przeglądarka z czasu pracy bramki, więc działa także bez zegara bramki.
// Najechanie (albo dotknięcie) wykresu pokazuje wartość przedziału.
static const char kEnergyScript[] =
    "<script>(function(){var E=document.getElementById('ens'),V=localStorage.getItem('m2sv')||'p',J=null;"
    "function fx(v,d){return v.toFixed(d).replace('.',',')}function z(n){return('0'+n).slice(-2)}"
    "function hm(t){var d=new Date(t*1000);return z(d.getHours())+':'+z(d.getMinutes())}"
    "function dm(t){var d=new Date(t*1000);return d.getDate()+'.'+z(d.getMonth()+1)}"
    "function wd(t){return['nd','pn','wt','śr','cz','pt','sb'][new Date(t*1000).getDay()]}"
    // st = krok osi: liczba miejsc po przecinku wystarczająca, żeby etykiety osi się różniły (0,25 W, a nie 0,3 W).
    "function dg(v,st){return st?(st<0.1?2:st<1?(st*10%1?2:1):st%1?1:0):(v<10?1:0)}"
    "function W(v,st){return(st?st>=250:v>=1000)?fx(v/1000,dg(v/1000,st&&st/1000))+' kW':fx(v,dg(v,st))+' W'}"
    "function Wh(v,st){return(st?st>=250:v>=1000)?fx(v/1000,st?dg(v/1000,st/1000):v>=10000?1:2)+' kWh':fx(v,dg(v,st))+' Wh'}"
    "function nice(m){if(!(m>0))return 1;var p=Math.pow(10,Math.floor(Math.log(m)/Math.LN10)),r=m/p;return(r<=1?1:r<=2?2:r<=2.5?2.5:r<=5?5:10)*p}"
    // Przedziały: {t: początek, e: koniec, v: wartość albo null}.
    "function slots(st,val,div,now){var a=[];for(var i=0;i<st.length;i++){var t=now-(J.up-st[i]),e=i+1<st.length?now-(J.up-st[i+1]):now;"
    "a.push({t:t,e:e,v:val[i]==null?null:val[i]/div})}return a}"
    "function days(h){var m={},a=[];h.forEach(function(p){var d=new Date(p.t*1000);d.setHours(0,0,0,0);var k=d.getTime()/1000;"
    "if(!m[k]){m[k]={t:k,e:k+86400,v:null};a.push(m[k])}if(p.v!=null)m[k].v=(m[k].v||0)+p.v});return a.slice(-7)}"
    "function draw(box,P,bar,fmt,lab,tip){box.innerHTML='';var w=box.clientWidth||600,H=170,L=52,R=8,T=10,B=24,iw=w-L-R,ih=H-T-B;"
    "if(!P.length||!P.some(function(p){return p.v!=null})){box.innerHTML='<p class=muted>Brak danych w tym okresie.</p>';return}"
    "var mx=0;P.forEach(function(p){if(p.v>mx)mx=p.v});var top=nice(mx*1.08),t0=P[0].t,t1=P[P.length-1].e;"
    "function sx(t){return L+(t-t0)/(t1-t0||1)*iw}function sy(v){return T+ih-v/top*ih}"
    "var s='<svg width='+w+' height='+H+' role=img aria-label=\"'+lab+'\">',g,x,y;"
    "for(g=0;g<=4;g++){y=sy(top*g/4);s+='<line x1='+L+' x2='+(w-R)+' y1='+y+' y2='+y+' stroke='+(g?'#ececec':'#bbb')+' />'"
    "+'<text x='+(L-6)+' y='+(y+4)+' text-anchor=end font-size=11 fill=#666>'+fmt(top*g/4,top/4)+'</text>'}"
    "if(bar&&P.length<=8){P.forEach(function(p){s+='<text x='+(sx(p.t)+sx(p.e))/2+' y='+(H-6)+' text-anchor=middle font-size=11 fill=#666>'+wd(p.t)+' '+dm(p.t)+'</text>'})}"
    "else{var sp=t1-t0,st=sp>30*3600?6:sp>12*3600?3:sp>4*3600?1:0.5,d=new Date(t0*1000);d.setMinutes(0,0,0);"
    "for(var k=d.getTime()/1000;k<=t1;k+=1800){var hd=new Date(k*1000),q=hd.getHours()+hd.getMinutes()/60;if(k<t0||q%st)continue;x=sx(k);"
    "if(x<L+14||x>w-R-14)continue;s+='<line x1='+x+' x2='+x+' y1='+(T+ih)+' y2='+(T+ih+4)+' stroke=#bbb />'"
    "+'<text x='+x+' y='+(H-6)+' text-anchor=middle font-size=11 fill=#666>'+hm(k)+'</text>'}}"
    "if(bar){P.forEach(function(p){if(p.v==null||p.v<=0)return;var a=sx(p.t)+1,b=sx(p.e)-1,bw=Math.max(1,b-a),yy=sy(p.v),r=Math.min(4,bw/2,T+ih-yy);"
    "s+='<path fill=#257de0 d=\"M'+a+' '+(T+ih)+'V'+(yy+r)+'Q'+a+' '+yy+' '+(a+r)+' '+yy+'H'+(a+bw-r)+'Q'+(a+bw)+' '+yy+' '+(a+bw)+' '+(yy+r)+'V'+(T+ih)+'Z\"/>'})}"
    "else{var ln='',ar='',dots='',seg=[];P.forEach(function(p,i){if(p.v==null){seg=[];return}x=(sx(p.t)+sx(p.e))/2;y=sy(p.v);"
    "if(!seg.length){ln+='M'+x+' '+y;ar+='M'+x+' '+(T+ih)+'L'+x+' '+y}else{ln+='L'+x+' '+y;ar+='L'+x+' '+y}seg.push(x);"
    "var nx=P[i+1];if(!nx||nx.v==null){ar+='L'+x+' '+(T+ih)+'Z';if(seg.length==1)dots+='<circle cx='+x+' cy='+y+' r=3 fill=#257de0 />'}});"
    "s+='<path d=\"'+ar+'\" fill=#257de0 fill-opacity=.12 /><path d=\"'+ln+'\" fill=none stroke=#257de0 stroke-width=2 stroke-linejoin=round />'+dots}"
    "s+='<line class=cx y1='+T+' y2='+(T+ih)+' stroke=#999 stroke-dasharray=3,3 visibility=hidden /><circle class=cd2 r=4 fill=#257de0 stroke=#fff stroke-width=2 visibility=hidden />'"
    "+'</svg><div class=tip hidden></div>';box.innerHTML=s;"
    "var sv=box.querySelector('svg'),tp=box.querySelector('.tip'),cx=sv.querySelector('.cx'),cc=sv.querySelector('.cd2');"
    "function mv(ev){var r=sv.getBoundingClientRect(),px=(ev.touches?ev.touches[0].clientX:ev.clientX)-r.left,t=t0+(px-L)/iw*(t1-t0),p=null;"
    "P.forEach(function(q){if(t>=q.t&&t<q.e)p=q});if(!p){hide();return}x=(sx(p.t)+sx(p.e))/2;y=p.v==null?T+ih:sy(p.v);"
    "cx.setAttribute('x1',x);cx.setAttribute('x2',x);cx.setAttribute('visibility','visible');"
    "if(p.v!=null&&!bar){cc.setAttribute('cx',x);cc.setAttribute('cy',y);cc.setAttribute('visibility','visible')}else cc.setAttribute('visibility','hidden');"
    "tp.hidden=false;tp.textContent=tip(p);tp.style.left=Math.max(60,Math.min(w-60,x))+'px';tp.style.top=Math.max(y,24)+'px'}"
    "function hide(){tp.hidden=true;cx.setAttribute('visibility','hidden');cc.setAttribute('visibility','hidden')}"
    "sv.addEventListener('mousemove',mv);sv.addEventListener('touchstart',mv,{passive:true});sv.addEventListener('touchmove',mv,{passive:true});"
    "sv.addEventListener('mouseleave',hide)}"
    "function render(){document.querySelectorAll('#eseg button').forEach(function(b){var on=b.getAttribute('data-v')==V;b.classList.toggle('on',on);b.setAttribute('aria-pressed',on)});"
    "if(!J){return}if(!J.m.length){E.innerHTML='<p class=muted>Brak liczników energii.</p>';return}"
    "var now=J.t||Date.now()/1000,today=new Date();today.setHours(0,0,0,0);today=today.getTime()/1000;"
    "if(E.querySelectorAll('.em').length!=J.m.length){E.innerHTML='';J.m.forEach(function(m){var d=document.createElement('div');d.className='em';d.id='e'+m.ch;"
    "d.innerHTML='<h4></h4><p class=kp></p><div class=chart></div>';E.appendChild(d)})}"
    "J.m.forEach(function(m,i){var d=E.children[i];d.id='e'+m.ch;var P=slots(J.pt,m.p,10,now),Hh=slots(J.et,m.e,10,now),td=0,hd=0;"
    "Hh.forEach(function(p){if(p.v!=null&&p.t>=today){td+=p.v;hd=1}});"
    "d.querySelector('h4').textContent=(m.n||'Licznik energii')+' · kanał '+m.ch;"
    "d.querySelector('.kp').innerHTML='Teraz <b>'+(m.w==null?'–':W(m.w/10))+'</b> · dziś <b>'+(hd?Wh(td):'–')+'</b> · licznik urządzenia <b>'+(m.wh==null?'–':Wh(m.wh))+'</b>';"
    "var c=d.querySelector('.chart');"
    "if(V=='p')draw(c,P,0,W,'Średnia moc co 5 minut, ostatnie 24 godziny',function(p){return hm(p.t)+'–'+hm(p.e)+' · '+(p.v==null?'brak danych':W(p.v))});"
    "else if(V=='h')draw(c,Hh.slice(-24),1,Wh,'Energia w kolejnych godzinach, ostatnie 24 godziny',function(p){return hm(p.t)+'–'+hm(p.e)+' · '+(p.v==null?'brak danych':Wh(p.v))});"
    "else draw(c,days(Hh),1,Wh,'Energia w kolejnych dniach',function(p){return wd(p.t)+' '+dm(p.t)+' · '+(p.v==null?'brak danych':Wh(p.v))})})}"
    "function load(){if(document.visibilityState!='visible')return;fetch('/energia.json').then(function(r){if(!r.ok)throw 0;return r.json()})"
    ".then(function(j){J=j;render()}).catch(function(){if(!J)E.innerHTML='<p class=err>Nie udało się pobrać historii zużycia.</p>'})}"
    "document.getElementById('eseg').addEventListener('click',function(e){var b=e.target.closest('button');if(!b)return;V=b.getAttribute('data-v');"
    "try{localStorage.setItem('m2sv',V)}catch(x){}render()});"
    "var rt=0;window.addEventListener('resize',function(){clearTimeout(rt);rt=setTimeout(render,200)});"
    "document.addEventListener('visibilitychange',load);load();setInterval(load,60000);"
    "})();</script>";

// Formularz parowania: grupy tylko dla żarówek (i tylko pasującego rodzaju), sprawdzenie i ujednolicenie kodu przed wysłaniem.
static const char kPairScript[] =
    "<script>(function(){function $(i){return document.getElementById(i)}var f=$('pf'),p=$('prof'),g=$('grp'),c=$('code'),m=$('qrmsg');"
    "function upd(){if(!g)return;var v=p.value,ok=v=='auto'||v=='light'||v=='rgb';$('gp').style.display=ok?'':'none';if(!ok)g.value='-1';"
    "for(var i=0;i<g.options.length;i++){var o=g.options[i],k=o.getAttribute('data-k');o.hidden=o.disabled=!!k&&((v=='light'&&k!='w')||(v=='rgb'&&k!='c'));}"
    "if(g.options[g.selectedIndex].disabled)g.value='-1';}"
    "function nm(){var n=$('np');if(n)n.style.display=p.value=='none'||(g&&g.value!='-1')?'none':''}"
    "p.onchange=function(){upd();nm()};if(g)g.onchange=nm;upd();nm();"
    "f.onsubmit=function(e){var v=c.value.trim();if(/^mt:/i.test(v))v=v.replace(/\\s/g,'').toUpperCase();else v=v.replace(/[\\s-]/g,'');c.value=v;"
    "if(!/^MT:/.test(v)&&!/^(\\d{11}|\\d{21})$/.test(v)){e.preventDefault();m.className='err';"
    "m.textContent='Kod musi zaczynać się od MT: albo mieć 11 cyfr (myślniki i spacje można wpisać, zostaną pominięte).';c.focus();return;}"
    "var b=$('pb');b.disabled=true;b.textContent='Rozpoczynam parowanie...';};"
    // Zdjęcie bez HTTPS: <input capture> otwiera aparat telefonu (getUserMedia wymaga HTTPS).
    // jsQR słabo znajduje mały kod na dużym zdjęciu, a szary nadruk na beżowym tle (np. piloty IKEA) ma za mały kontrast.
    // Dlatego przeglądamy zachodzące na siebie fragmenty zdjęcia (najpierw bliżej środka) w małej rozdzielczości (zmniejszenie
    // usuwa szum i rozmycie) z rozciągniętym kontrastem, a na końcu bez zmian kontrastu jak dawniej, aż trafimy na kod MT:.
    "$('bcam').onclick=function(){$('pcam').click()};$('bgal').onclick=function(){$('pgal').click()};"
    "function done(cls,t){m.className=cls;m.textContent=t;mb--;}"
    "function stretch(d){var n=d.length/4,h=new Uint32Array(256),g=new Uint8Array(n),j,lo=0,hi=255,c=0;"
    "for(j=0;j<n;j++){g[j]=(d[4*j]*77+d[4*j+1]*150+d[4*j+2]*29)>>8;h[g[j]]++}"
    "while(c+h[lo]<n*.02)c+=h[lo++];c=0;while(c+h[hi]<n*.02)c+=h[hi--];var f=255/Math.max(1,hi-lo);"
    "for(j=0;j<n;j++){var v=(g[j]-lo)*f;d[4*j]=d[4*j+1]=d[4*j+2]=v<0?0:v>255?255:v}}"
    "function go(e){var f=e.target.files[0];e.target.value='';if(!f)return;mb++;m.className='muted';m.textContent='Odczytuję kod...';"
    "var img=new Image();img.onload=function(){URL.revokeObjectURL(img.src);var W=img.naturalWidth,H=img.naturalHeight,"
    "J=[],i=0,other=0,y,x;function grp(n,st,sz,ts,k){var G=[];for(y=0;y<n;y++)for(x=0;x<n;x++)ts.forEach(function(t){G.push([[x*st,y*st,sz],t,k])});"
    "G.sort(function(a,b){function d(e){var c=e[0][2]/2-.5;return Math.abs(e[0][0]+c)+Math.abs(e[0][1]+c)}return d(a)-d(b)});J=J.concat(G)}"
    "J.push([[0,0,1],800,1],[[0,0,1],500,1]);grp(5,.125,.5,[400],1);grp(7,.1,.4,[400,600],1);"
    "J.push([[0,0,1],800,0],[[.2,.2,.6],800,0],[[.3,.3,.4],800,0]);grp(3,.25,.5,[800,500,1200],0);"
    "function step(){if(i>=J.length){done('err',other?'Odczytano kod QR, ale to nie jest kod Matter (MT:...).':"
    "'Nie znaleziono kodu QR. Zrób zdjęcie z bliższej odległości, prostopadle i bez odblasków, albo wpisz kod ręcznie.');return;}"
    "var r=J[i][0],t=J[i][1],k=J[i][2];i++;m.textContent='Odczytuję kod... '+Math.round(100*i/J.length)+'%';"
    "var sw=W*r[2],sh=H*r[2],s=Math.min(1,t/Math.max(sw,sh)),cv=document.createElement('canvas');"
    "cv.width=Math.max(1,Math.round(sw*s));cv.height=Math.max(1,Math.round(sh*s));var x=cv.getContext('2d');"
    "x.drawImage(img,W*r[0],H*r[1],sw,sh,0,0,cv.width,cv.height);"
    "var d=x.getImageData(0,0,cv.width,cv.height).data;if(k)stretch(d);"
    "var q=jsQR(d,cv.width,cv.height,{inversionAttempts:'attemptBoth'});"
    "if(q&&q.data&&q.data.indexOf('MT:')===0){c.value=q.data;done('ok','Odczytano kod '+q.data.slice(0,5)+'... Sprawdź typ urządzenia i kliknij Paruj.');return;}"
    "if(q&&q.data)other=1;setTimeout(step,0);}step();};"
    "img.onerror=function(){done('err','Nie można otworzyć zdjęcia.');};img.src=URL.createObjectURL(f);}"
    "$('pcam').onchange=go;$('pgal').onchange=go;})();</script>";

static bool actions_visible() { return remote_count() > 0 || rules_available(); }

// Komunikat jednej akcji panelu (np. zamiana kanału w grupę), pokazywany na górze strony do restartu bramki.
static char g_web_msg[160] = {};

// Przycisk „Zamień w grupę” przy kanale pojedynczego światła (z potwierdzeniem, bo zmiana jest jednokierunkowa).
static void send_to_group(httpd_req_t* req, int channel) {
  char b[300];
  snprintf(b, sizeof(b), "<form method=post onsubmit=\"return confirm('Zamienić kanał %d w grupę świateł? Numer kanału i historia w SUPLA zostają, "
           "bramka się zrestartuje. Tego nie da się cofnąć.')\">", channel);
  send(req, b);
  send_csrf(req);
  snprintf(b, sizeof(b), "<input type=hidden name=action value=togroup><input type=hidden name=ch value=%d><button class=\"s s2\">Zamień w grupę</button></form>", channel);
  send(req, b);
}

static bool controllable(const Entry* e) {
  return e->kind != kKindMeter && (e->kind <= kKindRelay || e->kind == kKindLight || e->kind == kKindRgbLight ||
                                   e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup || e->kind == kKindCover ||
                                   e->kind == kKindCoverRelays);
}

// Opis miejsc węzła: kanały SUPLA (z rodzajem) i grupy świateł; false, gdy węzeł nigdzie nie występuje.
static bool node_summary(uint64_t node, char* buf, size_t size) {
  size_t len = 0;
  buf[0] = 0;
  bool any = false;
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!e || e->node != node || e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup) continue;
    char name[160] = {};
    if (channel_name(i)[0]) {
      char esc[150];
      escape_to(esc, sizeof(esc), channel_name(i));
      snprintf(name, sizeof(name), " „%s”", esc);
    }
    len += snprintf(buf + len, len < size ? size - len : 0, "%skanał %d%s: %s", any ? ", " : "", i, name, kind_name(e->kind));
    any = true;
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++) {
      if (grp->m[k].node != node) continue;
      len += snprintf(buf + len, len < size ? size - len : 0, "%sgrupa %d, żarówka %d", any ? ", " : "", g + 1, k + 1);
      any = true;
    }
  }
  return any;
}

// Numer węzła z zapytania strony (np. /matter?replace=1238); 0, gdy brak.
static uint64_t query_node(httpd_req_t* req, const char* key) {
  char q[64] = {}, v[24] = {};
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK || httpd_query_key_value(q, key, v, sizeof(v)) != ESP_OK) return 0;
  return strtoull(v, nullptr, 10);
}

// Kategoria karty kanału dla filtrów listy: l światła, s gniazdka i przekaźniki, c rolety, z czujniki, v kanały wirtualne.
static char card_kind(const Entry* e) {
  if (is_virtual_kind(e->kind)) return 'v';
  switch (e->kind) {
    case kKindLight: case kKindRgbLight: case kKindLightGroup: case kKindRgbLightGroup: return 'l';
    case kKindRelay: case kKindMeter: return 's';
    case kKindCover: case kKindCoverRelays: return 'c';
    default: return 'z';
  }
}

// Licznik energii gniazdka pokazywany w karcie jego przekaźnika (kanał zaraz po przekaźniku, ten sam węzeł).
static bool folded_meter(int i) {
  const Entry* e = registry_get(i);
  const Entry* p = i > 0 ? registry_get(i - 1) : nullptr;
  return e && p && e->kind == kKindMeter && p->kind == kKindRelay && p->node == e->node && !(e->flags & kEntryDetached) &&
         !(p->flags & kEntryDetached);
}

// Początek formularza kontrolki: skrypt strony wysyła go w tle (pole js=1, odpowiedź 204); bez skryptu działa zwykły POST.
static void send_ctl_form(httpd_req_t* req, int ch, int cmd, const char* cls) {
  static char b[200];
  snprintf(b, sizeof(b), "<form method=post class=\"ctl %s\">", cls);
  send(req, b);
  send_csrf(req);
  snprintf(b, sizeof(b), "<input type=hidden name=action value=ctl><input type=hidden name=ch value=%d><input type=hidden name=cmd value=%d>", ch, cmd);
  send(req, b);
}

// Suwak (jasność albo biel); value < 0: brak danych (suwak w połowie, bez liczby). Suwak jasności ma klasę lv, a przy zgaszonym kanale
// (off) także dm: jest wyszarzony, ale działa (ustawienie jasności zapala kanał). Szarość nie jaśniejsza niż #888: przy jaśniejszym
// kolorze akcentu Chrome rysuje niezapełnioną część toru na czarno.
static void send_slider(httpd_req_t* req, int ch, int cmd, const char* label, int value, bool enabled, bool off = false) {
  static char b[300];
  const bool white = cmd == kPanelWhite;
  const int v = value < 0 ? 50 : value;
  char shown[16] = "–";
  if (value >= 0) {
    if (white) snprintf(shown, sizeof(shown), "%d K", 1000000 / (454 - v * 301 / 100));
    else snprintf(shown, sizeof(shown), "%d%%", v);
  }
  const char* cls = white ? " class=wt" : (cmd == kPanelLevel ? (off ? " class=\"lv dm\"" : " class=lv") : "");
  send_ctl_form(req, ch, cmd, "sl");
  snprintf(b, sizeof(b), "<label><span>%s</span><input type=range name=v min=%d max=100 value=%d%s%s aria-label=\"%s, kanał %d\"><output>%s</output></label></form>",
           label, white ? 0 : 1, v, cls, enabled ? "" : " disabled", label, ch, shown);
  send(req, b);
}

// Kontrolki kanału: przełącznik w ostatniej kolumnie (head = true) albo suwaki i przyciski rolety w wierszu pod kanałem.
static void send_controls(httpd_req_t* req, int ch, bool head, bool online) {
  ControlState st;
  const int cls = channel_control_class(ch);
  if (!channel_control_state(ch, &st)) return;
  static char b[200];
  if (head) {
    if (cls == kCtlCover) return;
    send_ctl_form(req, ch, kPanelToggle, "tg");
    snprintf(b, sizeof(b), "<button class=tgl role=switch aria-checked=%s aria-label=\"Włącz albo wyłącz kanał %d\"%s></button></form>",
             st.on < 0 ? "false data-u=1" : (st.on ? "true" : "false"), ch, online ? "" : " disabled");
    send(req, b);
    return;
  }
  if (cls == kCtlDimmer || cls == kCtlLight) send_slider(req, ch, kPanelLevel, "Jasność", st.level, online, st.on == 0);
  if (cls == kCtlLight && (st.white >= 0 || st.level < 0)) send_slider(req, ch, kPanelWhite, "Biel", st.white, online);
  if (cls == kCtlCover) {
    static const struct { int cmd; const char* label; } kCover[] = {{kPanelOpen, "&#9650; Otwórz"}, {kPanelStop, "&#9632; Stop"}, {kPanelClose, "&#9660; Zamknij"}};
    send(req, "<div class=cv>");
    for (const auto& c : kCover) {
      send_ctl_form(req, ch, c.cmd, "cb");
      snprintf(b, sizeof(b), "<button class=s%s>%s</button></form>", online ? "" : " disabled", c.label);
      send(req, b);
    }
    send(req, "</div>");
    if (st.can_position) send_slider(req, ch, kPanelPosition, "Zamknięcie", st.position, online);
  }
}

// Zwinięta lista kanałów usuniętych z SUPLA (numery, które nie wrócą) pod listą kanałów.
static void send_retired_list(httpd_req_t* req, int count) {
  if (count == 0) return;
  static char b[300], esc[150];
  snprintf(b, sizeof(b), "<details class=muted><summary>Usunięte z SUPLA (%d)</summary><ul>", count);
  send(req, b);
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!entry_retired(e)) continue;
    escape_to(esc, sizeof(esc), channel_name(i));
    snprintf(b, sizeof(b), "<li>kanał %d: %s%s%s</li>", i, esc, esc[0] ? " - " : "", kind_name(e->kind));
    send(req, b);
  }
  send(req, "</ul><a href=\"/zaawansowane#usuwanie\">Usuwanie kanałów SUPLA</a></details>");
}

// Lista kanałów (filtry + tabela) w elemencie #chs. Skrypt strony pobiera ją co 10 s osobno (/matter?t=1) i podmienia w miejscu, bez
// przeładowania strony. Licznik energii gniazdka jest wciętym wierszem pod jego przekaźnikiem (ze swoim numerem kanału SUPLA).
static void send_channel_list(httpd_req_t* req) {
  static char desc[128], b[400], title[48], details[160];  // statyczne: mały stos serwera WWW
  int offline = 0, count[5] = {};
  static const char kKinds[] = "lsczv";
  int retired = 0;
  for (int i = 0; i < registry_count(); i++) {
    if (entry_retired(registry_get(i))) {  // kanał usunięty z SUPLA: tylko zwinięta lista pod tabelą
      retired++;
      continue;
    }
    entry_describe(i, desc, sizeof(desc));
    if (folded_meter(i)) continue;
    if (state_level(desc) == 2) offline++;
    const char* k = strchr(kKinds, card_kind(registry_get(i)));
    if (k) count[k - kKinds]++;
  }
  send(req, "<div id=chs>");
  if (active_count() == 0) {
    send(req, "<p>Brak kanałów. Sparuj pierwsze urządzenie poniżej.</p></div>");
    return;
  }
  // Filtry: tylko kategorie, które występują; „Offline” tylko, gdy coś nie odpowiada.
  static const char* const kLabels[] = {"Światła", "Gniazdka i przekaźniki", "Rolety", "Czujniki", "Wirtualne"};
  int total = 0;
  for (int k = 0; k < 5; k++) total += count[k];
  snprintf(b, sizeof(b), "<div class=flt id=flt role=group aria-label=\"Filtr kanałów\"><button type=button data-f=*>Wszystkie<span>%d</span></button>", total);
  send(req, b);
  for (int k = 0; k < 5; k++) {
    if (count[k] == 0) continue;
    snprintf(b, sizeof(b), "<button type=button data-f=%c>%s<span>%d</span></button>", kKinds[k], kLabels[k], count[k]);
    send(req, b);
  }
  if (offline > 0) {
    snprintf(b, sizeof(b), "<button type=button data-f=o class=fo>Offline<span>%d</span></button>", offline);
    send(req, b);
  }
  send(req, "</div><table class=chl><thead><tr><th>Nr</th><th>Kanał</th><th>Stan</th><th></th><th></th></tr></thead>");
  for (int i = 0; i < registry_count(); i++) {
    if (folded_meter(i) || entry_retired(registry_get(i))) continue;
    const Entry* e = registry_get(i);
    entry_describe(i, desc, sizeof(desc));
    const int level = state_level(desc);
    const bool detached = (e->flags & kEntryDetached) != 0;
    const bool is_group = e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup;
    if (is_group) {
      const unsigned n = (unsigned)entry_member_count(i);
      snprintf(title, sizeof(title), "grupa świateł %u", (unsigned)e->endpoint + 1);
      snprintf(details, sizeof(details), "%s, %u %s", e->kind == kKindRgbLightGroup ? "RGB" : "biel", n, bulbs_word(n));
    } else if (is_virtual_kind(e->kind)) {
      snprintf(title, sizeof(title), "%s", kind_name(e->kind));
      snprintf(details, sizeof(details), "bez urządzenia");
    } else {
      snprintf(title, sizeof(title), "%s", kind_name(e->kind));
      snprintf(details, sizeof(details), "węzeł %llu, ep %u%s", (unsigned long long)e->node, (unsigned)e->endpoint, fallback_note(e->node));
    }
    // Jeden kanał = jedna grupa wierszy (tbody): filtr ukrywa ją w całości.
    snprintf(b, sizeof(b), "<tbody class=\"cd o%d\" data-k=%c id=c%d><tr class=r1><td class=n><span class=nr title=\"kanał SUPLA %d\">%d</span></td><td class=tt>",
             level, card_kind(e), i, i, i);
    send(req, b);
    const char* name = channel_name(i);
    if (name[0]) {
      send(req, "<b>");
      send_escaped(req, name);
      send(req, "</b><small>");
      send(req, title);
      send(req, ", ");
    } else {
      send(req, "<b>");
      send(req, title);
      send(req, "</b><small>");
    }
    send(req, details);
    send_devinfo_inline(req, e->node, is_group || is_virtual_kind(e->kind));
    send(req, level == 2 ? "</small></td><td class=\"st off\">" : (level == 1 ? "</small></td><td class=\"st warn\">" : "</small></td><td class=st>"));
    if (level != 2) send_swatch(req, entry_color(i));
    send_escaped(req, desc);
    send(req, "</td><td class=ac><div class=act>");
    const bool locate = controllable(e) && !detached;
    const bool togroup = (e->kind == kKindLight || e->kind == kKindRgbLight) && !detached && group_count() < kMaxGroups;
    if (locate) send_locate(req, i, -1, level != 2);
    if (togroup) send_to_group(req, i);
    if (e->kind == kKindMeter && !detached) {
      snprintf(b, sizeof(b), "<a href=\"#e%d\" class=\"s s2\">Wykres</a>", i);
      send(req, b);
    }
    send(req, "</div></td><td class=tc>");
    if (!detached) send_controls(req, i, true, level != 2);
    send(req, "</td></tr>");
    // Suwaki i przyciski rolety w wierszu pod kanałem.
    const int cls = detached ? kCtlNone : channel_control_class(i);
    if (cls == kCtlDimmer || cls == kCtlLight || cls == kCtlCover) {
      send(req, "<tr class=r2><td></td><td colspan=4><div class=ctls>");
      send_controls(req, i, false, level != 2);
      send(req, "</div></td></tr>");
    }
    // Licznik energii gniazdka (kanał i+1) jako wcięty wiersz pod przekaźnikiem.
    if (i + 1 < registry_count() && folded_meter(i + 1)) {
      entry_describe(i + 1, desc, sizeof(desc));
      const int ml = state_level(desc);
      snprintf(b, sizeof(b), "<tr class=\"r1 sub\"><td class=n><span class=nr title=\"kanał SUPLA %d\">%d</span></td><td class=tt><small>&#8627; licznik energii</small></td>"
               "<td class=\"st%s\">", i + 1, i + 1, ml == 2 ? " off" : "");
      send(req, b);
      send_escaped(req, desc);
      snprintf(b, sizeof(b), "</td><td class=ac><div class=act><a href=\"#e%d\" class=\"s s2\">Wykres</a></div></td><td class=tc></td></tr>", i + 1);
      send(req, b);
    }
    if (is_group) {
      snprintf(b, sizeof(b), "<tr class=r2><td></td><td colspan=4><details id=g%d><summary>Żarówki w grupie (%d)</summary><ul class=mb>", i, entry_member_count(i));
      send(req, b);
      for (int m = 0; m < entry_member_count(i); m++) {
        uint64_t mn = 0;
        uint16_t me = 0;
        int32_t color = -1;
        if (!entry_member_info(i, m, &mn, &me, desc, sizeof(desc), &color)) break;
        const int ml = state_level(desc);
        snprintf(b, sizeof(b), "<li><span class=mn>węzeł %llu, ep %u%s</span><span class=\"%s\">", (unsigned long long)mn, (unsigned)me, fallback_note(mn), ml == 2 ? "off" : "");
        send(req, b);
        if (ml != 2) send_swatch(req, color);
        send_escaped(req, desc);
        send(req, "</span>");
        send_locate(req, i, m, ml != 2);
        send(req, "</li>");
      }
      send(req, "</ul></details></td></tr>");
    }
    send(req, "</tbody>");
  }
  send(req, "</table><p class=\"muted none\" id=fe hidden>Żaden kanał nie pasuje do filtra.</p>");
  send_retired_list(req, retired);
  send(req, "</div>");
}

static void send_matter_foot(httpd_req_t* req, bool thread) {
  static char foot[220];
  snprintf(foot, sizeof(foot), "<p class=foot id=ft>Firmware %s · sieć Thread: %s · wolna pamięć: %u KB wewnętrznej, %u KB PSRAM</p>", current_version(),
           thread ? "aktywna" : "brak", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  send(req, foot);
}

static esp_err_t matter_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  const PairStatus st = pair_status();
  const bool thread = thread_active();
  // Sam fragment z listą kanałów i stopką (odświeżanie w tle); nie zużywa jednorazowego komunikatu strony.
  char q[32] = {}, t[4] = {};
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && httpd_query_key_value(q, "t", t, sizeof(t)) == ESP_OK) {
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    send_channel_list(req);
    send_matter_foot(req, thread);
    return httpd_resp_sendstr_chunk(req, nullptr);
  }
  send_page_start(req, "urządzenia", "/matter", st.state == PairState::Running ? "<meta http-equiv=refresh content=3>" : nullptr);
  send(req, kMatterCss);

  if (update_available()) {
    char banner[200];
    snprintf(banner, sizeof(banner), "<div class=box><p class=ok>Dostępna aktualizacja firmware: <b>%s</b> (masz %s). <a href=\"/ota\">Przejdź do aktualizacji</a></p></div>", g_latest, current_version());
    send(req, banner);
  }
  if (g_web_msg[0]) {
    send(req, strncmp(g_web_msg, "Nie ", 4) == 0 ? "<div class=box><p class=err>" : "<div class=box><p class=ok>");
    send_escaped(req, g_web_msg);
    send(req, "</p></div>");
    g_web_msg[0] = 0;  // komunikat pokazujemy raz
  }
  // Wynik parowania na górze strony: po wysłaniu formularza przeglądarka wraca na początek.
  if (st.state != PairState::Idle) {
    send(req, st.state == PairState::Success ? "<div class=box><p class=ok>" : (st.state == PairState::Failed ? "<div class=box><p class=err>" : "<div class=box><p>"));
    send_escaped(req, st.message);
    if (st.state == PairState::Running) send(req, " <small>Strona odświeża się sama.</small>");
    send(req, "</p>");
    if (st.state == PairState::Failed && pair_can_retry()) {
      send(req, "<form method=post>");
      send_csrf(req);
      send(req, "<input type=hidden name=action value=pairretry><button>Ponów ostatnie parowanie</button> "
                "<small class=muted>ten sam kod i ustawienia; najpierw włącz w urządzeniu tryb parowania</small></form>");
    }
    send(req, "</div>");
  }
  if (!thread) {
    send(req, "<div class=box><h3>Sieć Thread</h3><p class=err>Brak sieci Thread. Utwórz ją przed parowaniem pierwszego urządzenia.</p><form method=post>");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=thread><button>Utwórz sieć Thread</button></form></div>");
  }

  send(req, "<div class=box><h3>Kanały SUPLA</h3>");
  send_channel_list(req);
  send(req, "<p class=muted>Przełącznikiem, suwakami i przyciskami rolet sterujesz kanałem tak jak z aplikacji SUPLA (polecenie idzie "
            "prosto do urządzenia, także bez połączenia z serwerem SUPLA). Stany odświeżają się same co 10 s. Numer w kółku to numer kanału "
            "SUPLA; kolejność kanałów jest trwała. Nazwy kanałów i przypisanie żarówek do grup: <a href=\"/zaawansowane\">Zaawansowane</a>.</p></div>");

  if (energy_has_meters()) {
    send(req, "<div class=box id=en><h3>Zużycie energii</h3><div class=seg id=eseg role=group aria-label=\"Rodzaj wykresu\">"
              "<button type=button data-v=p>Moc (24 h)</button><button type=button data-v=h>Energia na godzinę (24 h)</button>"
              "<button type=button data-v=d>Energia na dzień (7 dni)</button></div><div id=ens><p class=muted>Wczytuję historię...</p></div>"
              "<p class=muted>Historia jest liczona w bramce od jej ostatniego startu (moc: średnia co 5 minut z ostatnich 24 godzin, energia: "
              "kolejne godziny z ostatnich 7 dni) i znika po restarcie. Pełną historię zapisuje SUPLA Cloud.</p></div>");
  }

  // Parowanie zwinięte, gdy są już kanały i nic się nie dzieje; rozwinięte przy pierwszym urządzeniu, w trakcie, po błędzie i przy zamianie.
  const bool pair_open = active_count() == 0 || st.state == PairState::Running || st.state == PairState::Failed || query_node(req, "replace") != 0;
  send(req, pair_open ? "<details class=box id=pair open>" : "<details class=box id=pair>");
  send(req, "<summary><h3>Sparuj nowe urządzenie Matter</h3></summary>");
  if (st.state == PairState::Running) {
    send(req, "<p class=muted>Formularz wróci po zakończeniu parowania.</p><form method=post>");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=paircancel><button>Przerwij parowanie</button></form></details>");
  } else if (!thread) {
    send(req, "<p class=muted>Parowanie wymaga sieci Thread (przycisk wyżej).</p></details>");
  } else {
    // Zamiana urządzenia (z zakładki Zaawansowane): nowe urządzenie przejmuje kanały starego węzła.
    static char places[400];
    const uint64_t replace = query_node(req, "replace");
    const bool replacing = replace != 0 && node_summary(replace, places, sizeof(places));
    if (replacing) {
      static char b[600];
      snprintf(b, sizeof(b), "<p class=warn id=rp><b>Zamiana urządzenia:</b> nowe urządzenie przejmie miejsca węzła %llu (%s). Typ zostanie rozpoznany "
               "automatycznie; rodzaje kanałów muszą się zgadzać. <a href=\"/matter\">Anuluj</a></p>", (unsigned long long)replace, places);
      send(req, b);
    }
    send(req, "<form method=post id=pf>");
    send_csrf(req);
    if (replacing) {
      char b[64];
      snprintf(b, sizeof(b), "<input type=hidden name=replace value=%llu>", (unsigned long long)replace);
      send(req, b);
    }
    send(req,
         "<input type=hidden name=action value=pair>"
         "<p class=muted>Urządzenie musi być w trybie parowania. Zrób zdjęcie kodu QR z naklejki albo wpisz kod ręcznie.</p>"
         "<div class=row><button type=button id=bcam>Zrób zdjęcie</button><button type=button id=bgal>Wybierz z galerii</button></div>"
         "<input type=file accept=\"image/*\" capture=environment id=pcam style=display:none>"
         "<input type=file accept=\"image/*\" id=pgal style=display:none>"
         "<p class=muted id=qrmsg>Kod najlepiej na środku kadru, z bliska i bez odblasków.</p>"
         "<p>Kod parowania<input name=code id=code placeholder=\"MT:... albo 11 cyfr\" maxlength=40 autocomplete=off autocapitalize=characters spellcheck=false required></p>");
    send(req, replacing ? "<p style=display:none><select name=profile id=prof><option value=auto>auto</option></select></p>" :
         "<p>Typ urządzenia<select name=profile id=prof><option value=auto>Rozpoznaj automatycznie (zalecane)</option>"
         "<option value=grillplats>GRILLPLATS (przekaźnik + licznik energii), wymuś</option>"
         "<option value=light>Żarówka z regulacją bieli (KAJPLATS WS)</option><option value=rgb>Żarówka kolorowa RGB (KAJPLATS CWS)</option>"
         "<option value=relay>Gniazdko / przełącznik (sam przekaźnik)</option>"
         "<option value=cover2>Roleta na dwóch przekaźnikach (góra/dół, czasy przejazdu w SUPLA Cloud)</option>"
         "<option value=none>Bez kanału (na zapas, do późniejszej zamiany)</option></select></p>");
    if (group_count() > 0 && !replacing) {
      send(req, "<p id=gp>Kanał SUPLA dla żarówki<select name=group id=grp><option value=-1>osobny kanał</option>");
      for (int g = 0; g < group_count(); g++) {
        const Group* grp = group_get(g);
        if (group_retired(g)) continue;
        const int gc = group_channel(g);
        char opt[160];
        snprintf(opt, sizeof(opt), "<option value=%d data-k=%c>dołącz do grupy %d", g, grp->kind == kKindRgbLight ? 'c' : 'w', g + 1);
        send(req, opt);
        if (gc >= 0 && channel_name(gc)[0]) {
          send(req, " „");
          send_escaped(req, channel_name(gc));
          send(req, "”");
        }
        snprintf(opt, sizeof(opt), " (%s, %u %s)</option>", grp->kind == kKindRgbLight ? "RGB" : "biel", (unsigned)grp->count, bulbs_word(grp->count));
        send(req, opt);
      }
      send(req, "</select></p>");
    }
    // Nazwa (opcjonalna): nowe kanały albo nowy pilot. Przy zamianie, profilu „bez kanału” i żarówce do grupy pole jest ukryte (i pomijane).
    if (!replacing)
      send(req, "<div id=np><p>Nazwa (opcjonalnie)<input name=name id=pname maxlength=32 placeholder=\"np. Lampa salon\" autocomplete=off></p>"
                "<p class=muted>Nazwa kanału w panelu i jego nazwa początkowa w SUPLA (bez nazwy: model urządzenia z rodzajem kanału). Przy kilku "
                "kanałach kolejne dostają dopisek z rodzajem, np. „Lampa salon - licznik”. Pilot dostaje tę nazwę w zakładce Akcje.</p></div>");
    if (replacing) {
      send(req, "<button id=pb>Paruj i zamień</button></form></details><script src=\"/jsqr.js\"></script>");
    } else {
      send(req, "<button id=pb>Paruj</button></form>"
                "<details><summary>Nowa grupa świateł</summary><p class=muted>Grupa to jeden kanał SUPLA dla wielu żarówek tego samego rodzaju "
                "(same z regulacją bieli albo same RGB). Po utworzeniu wybierz ją przy parowaniu żarówki. Kanał grupy pojawia się w SUPLA "
                "po restarcie bramki, który następuje po sparowaniu.</p><form method=post>");
      send_csrf(req);
      send(req, "<input type=hidden name=action value=newgroup><p>Rodzaj<select name=kind><option value=light>żarówki z regulacją bieli</option>"
                "<option value=rgb>żarówki kolorowe RGB</option></select></p><button>Utwórz grupę</button></form></details></details>"
                "<script src=\"/jsqr.js\"></script>");
    }
    send(req, kPairScript);
  }

  send_matter_foot(req, thread);
  send(req, kMatterScript);
  if (energy_has_meters()) send(req, kEnergyScript);
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

// Historia zużycia energii do wykresów strony /matter (m2s_energy).
static void energy_out(void* ctx, const char* text) { send(static_cast<httpd_req_t*>(ctx), text); }
static esp_err_t energy_json_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  energy_json(energy_out, req);
  return httpd_resp_sendstr_chunk(req, nullptr);
}

static esp_err_t matter_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char action[16] = {}, code[64] = {}, profile[16] = {}, groupv[8] = {};
  post.getValue("action", action, sizeof(action));
  if (strcmp(action, "thread") == 0) {
    // Generowanie zestawu danych Thread (PBKDF2, losowanie kluczy) zużywa dużo stosu: z wątku httpd przepełniało go i restartowało bramkę.
    xTaskCreate([](void*) { thread_create(); vTaskDelete(nullptr); }, "thread_create", 8192, nullptr, 5, nullptr);
  } else if (strcmp(action, "pair") == 0) {
    post.getValue("code", code, sizeof(code));
    post.getValue("profile", profile, sizeof(profile));
    // Kod bywa wpisany z odstępami, małymi literami albo (kod ręczny) z myślnikami jak na naklejce: 0002-091-7621.
    const char* r = code;
    while (*r == ' ' || *r == '\t') r++;
    const bool mt = strncasecmp(r, "MT:", 3) == 0;
    char* w = code;
    for (; *r; r++) {
      if (*r == ' ' || *r == '\t' || (!mt && *r == '-')) continue;
      *w++ = mt ? (char)toupper((unsigned char)*r) : *r;
    }
    *w = 0;
    post.getValue("group", groupv, sizeof(groupv));
    char rep[24] = {}, name[2 * kChannelNameMax] = {};
    post.getValue("replace", rep, sizeof(rep));
    post.getValue("name", name, sizeof(name));  // pair_start czyści i skraca nazwę jak nazwę kanału w panelu
    pair_start(code, profile, groupv[0] ? atoi(groupv) : -1, rep[0] ? strtoull(rep, nullptr, 10) : 0, name);
  } else if (strcmp(action, "paircancel") == 0) {
    pair_cancel();
  } else if (strcmp(action, "pairretry") == 0) {
    pair_retry();
  } else if (strcmp(action, "identify") == 0) {
    char ch[8] = {}, mm[8] = {}, js[4] = {};
    post.getValue("ch", ch, sizeof(ch));
    post.getValue("m", mm, sizeof(mm));
    post.getValue("js", js, sizeof(js));
    const bool sent = entry_identify(atoi(ch), mm[0] ? atoi(mm) : -1);
    if (js[0]) {  // wywołanie z przycisku w tle: bez przekierowania i bez wysyłania całej strony
      httpd_resp_set_status(req, sent ? "204 No Content" : "409 Conflict");
      return httpd_resp_send(req, nullptr, 0);
    }
  } else if (strcmp(action, "ctl") == 0) {
    char ch[8] = {}, cmd[8] = {}, v[8] = {}, js[4] = {};
    post.getValue("ch", ch, sizeof(ch));
    post.getValue("cmd", cmd, sizeof(cmd));
    post.getValue("v", v, sizeof(v));
    post.getValue("js", js, sizeof(js));
    const bool sent = ch[0] && channel_request(atoi(ch), static_cast<uint8_t>(atoi(cmd)), atoi(v));
    if (js[0]) {
      httpd_resp_set_status(req, sent ? "204 No Content" : "409 Conflict");
      return httpd_resp_send(req, nullptr, 0);
    }
    if (!sent) snprintf(g_web_msg, sizeof(g_web_msg), "Nie wysłano polecenia do kanału %d (kanał offline albo nie przyjmuje takiego polecenia).", atoi(ch));
  } else if (strcmp(action, "togroup") == 0) {
    char ch[8] = {};
    post.getValue("ch", ch, sizeof(ch));
    const int g = group_from_channel(atoi(ch));
    if (g >= 0) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Kanał %d jest teraz grupą świateł %d. Bramka restartuje się; potem sparuj kolejne żarówki, wybierając tę grupę.", atoi(ch), g + 1);
      schedule_restart(3000);
    } else {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie udało się zamienić kanału %d w grupę.", atoi(ch));
    }
  } else if (strcmp(action, "newgroup") == 0) {
    char kind[8] = {};
    post.getValue("kind", kind, sizeof(kind));
    group_create(strcmp(kind, "rgb") == 0 ? kKindRgbLight : kKindLight);
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/matter");
  return httpd_resp_send(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------------ /zaawansowane
// Zamiana i odłączanie urządzeń: zmienia się tylko urządzenie za kanałem (usuwanie kanałów: sekcja „Usuwanie kanałów SUPLA”).

// Węzły z rejestru (także odłączone) i z grup, bez powtórzeń.
static int collect_nodes(uint64_t* out, int max) {
  int n = 0;
  auto add = [&](uint64_t node) {
    if (node == 0) return;
    for (int i = 0; i < n; i++)
      if (out[i] == node) return;
    if (n < max) out[n++] = node;
  };
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && e->kind != kKindLightGroup && e->kind != kKindRgbLightGroup) add(e->node);
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++) add(grp->m[k].node);
  }
  return n;
}

// Stan węzła do listy: opis pierwszego nieodłączonego kanału albo miejsca w grupie; false, gdy węzeł jest tylko odłączony.
static bool node_state(uint64_t node, char* desc, size_t size, bool* has_channel) {
  *has_channel = false;
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!e || e->node != node || e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup) continue;
    if (e->flags & kEntryDetached) continue;
    *has_channel = true;
    entry_describe(i, desc, size);
    return true;
  }
  for (int i = 0; i < registry_count(); i++) {
    for (int m = 0; m < entry_member_count(i); m++) {
      uint64_t mn = 0;
      uint16_t me = 0;
      int32_t color = -1;
      if (entry_member_info(i, m, &mn, &me, desc, size, &color) && mn == node) return true;
    }
  }
  if (node_in_use(node)) {  // w grupie od ostatniego restartu (skład grup działa po restarcie)
    snprintf(desc, size, "w grupie (po restarcie)");
    return true;
  }
  snprintf(desc, size, "odłączone, kanały wolne (offline)");
  return false;
}

static void send_pair_banner(httpd_req_t* req) {
  const PairStatus st = pair_status();
  if (st.state == PairState::Idle) return;
  send(req, st.state == PairState::Success ? "<div class=box><p class=ok>" : (st.state == PairState::Failed ? "<div class=box><p class=err>" : "<div class=box><p>"));
  send_escaped(req, st.message);
  send(req, "</p></div>");
}

// Żarówki do przypisania do grup: z własnym kanałem, z grup i usunięte z grup (bez kanału), bez powtórzeń.
struct BulbRow {
  uint64_t node;
  uint16_t endpoint;
  uint8_t kind;
  int own;  // własny kanał albo -1
};
static constexpr int kMaxBulbRows = kMaxEntries + kMaxGroups * kMaxMembers + 16;

static int collect_bulbs(BulbRow* out, int max) {
  int n = 0;
  auto add = [&](uint64_t node, uint16_t ep, uint8_t kind, int own) {
    if (node == 0) return;
    for (int i = 0; i < n; i++)
      if (out[i].node == node && out[i].endpoint == ep) {
        if (own >= 0 && out[i].own < 0) out[i].own = own;
        return;
      }
    if (n < max) out[n++] = BulbRow{node, ep, kind, own};
  };
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && (e->kind == kKindLight || e->kind == kKindRgbLight) && !(e->flags & kEntryDetached)) add(e->node, e->endpoint, e->kind, i);
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++) add(grp->m[k].node, grp->m[k].endpoint, grp->kind, -1);
  }
  LooseBulb loose[16];
  const int nl = loose_bulbs(loose, 16);
  for (int i = 0; i < nl; i++) add(loose[i].node, loose[i].endpoint, loose[i].kind, -1);
  return n;
}

static bool bulb_in_group(const Group* grp, uint64_t node, uint16_t ep) {
  for (int k = 0; grp && k < grp->count; k++)
    if (grp->m[k].node == node && grp->m[k].endpoint == ep) return true;
  return false;
}

// Nazwa grupy do etykiet: „grupa N” i lokalna nazwa jej kanału.
static void send_group_label(httpd_req_t* req, int g) {
  char b[24];
  snprintf(b, sizeof(b), "grupa %d", g + 1);
  send(req, b);
  const int gc = group_channel(g);
  if (gc >= 0 && channel_name(gc)[0]) {
    send(req, " „");
    send_escaped(req, channel_name(gc));
    send(req, "”");
  }
}

static void send_groups_section(httpd_req_t* req) {
  send(req, "<div class=box id=grupy><h3>Grupy świateł</h3>");
  if (group_count() == 0) {
    send(req, "<p class=muted>Brak grup. Grupę tworzy się na stronie Urządzenia (Nowa grupa świateł) albo przyciskiem „Zamień w grupę” przy świetle.</p></div>");
    return;
  }
  static BulbRow bulbs[kMaxBulbRows];
  const int n = collect_bulbs(bulbs, kMaxBulbRows);
  send(req, "<p class=muted>Zaznacz grupy, do których należy żarówka (tylko grupy jej rodzaju: biel albo RGB). Odznaczenie usuwa ją z grupy; "
            "żarówka bez grupy i bez własnego kanału zostaje na liście do ponownego przypisania. Żarówka z własnym kanałem zachowuje go "
            "także po dodaniu do grupy. Zapis kończy się restartem bramki.</p>");
  if (n == 0) {
    send(req, "<p>Brak żarówek.</p></div>");
    return;
  }
  send(req, "<form method=post onsubmit=\"return confirm('Zapisać przypisanie żarówek do grup? Bramka się zrestartuje.')\">");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=groups><table><tr class=h><th>Żarówka</th><th>Grupy</th></tr>");
  for (int i = 0; i < n; i++) {
    const BulbRow& b = bulbs[i];
    char buf[200];
    snprintf(buf, sizeof(buf), "<tr><td>węzeł %llu, ep %u<br><small>%s, ", (unsigned long long)b.node, (unsigned)b.endpoint, b.kind == kKindRgbLight ? "RGB" : "biel");
    send(req, buf);
    bool any = false;
    for (int g = 0; g < group_count(); g++) any |= bulb_in_group(group_get(g), b.node, b.endpoint);
    if (b.own >= 0) {
      snprintf(buf, sizeof(buf), "własny kanał %d", b.own);
      send(req, buf);
      if (channel_name(b.own)[0]) {
        send(req, " „");
        send_escaped(req, channel_name(b.own));
        send(req, "”");
      }
    } else {
      send(req, any ? "bez własnego kanału" : "<span class=warn>bez grupy i bez kanału</span>");
    }
    snprintf(buf, sizeof(buf), "</small></td><td><input type=hidden name=b%d value=%llu.%u.%u>", i, (unsigned long long)b.node, (unsigned)b.endpoint, (unsigned)b.kind);
    send(req, buf);
    int shown = 0;
    for (int g = 0; g < group_count(); g++) {
      const Group* grp = group_get(g);
      if (!grp || grp->kind != b.kind || group_retired(g)) continue;
      snprintf(buf, sizeof(buf), "<label class=cb><input type=checkbox name=c%d_%d value=1%s>", i, g, bulb_in_group(grp, b.node, b.endpoint) ? " checked" : "");
      send(req, buf);
      send_group_label(req, g);
      snprintf(buf, sizeof(buf), " <small>(%u/%d)</small></label>", (unsigned)grp->count, kMaxMembers);
      send(req, buf);
      shown++;
    }
    if (shown == 0) send(req, "<small>brak grup tego rodzaju</small>");
    send(req, "</td></tr>");
  }
  send(req, "</table><button>Zapisz przypisanie do grup</button></form></div>");
}

// Kanały wirtualne (przełączniki i światła): lista z rodzajem i stanem, przełączanie na próbę, usuwanie i formularz nowego.
static void send_virtual_section(httpd_req_t* req) {
  send(req, "<div class=box id=wirt><h3>Kanały wirtualne</h3><p class=muted>Kanał bez urządzenia, widoczny i sterowany w SUPLA jak prawdziwy: "
            "przełącznik (zwykły przekaźnik), ściemniacz (sama jasność), żarówka (jasność i temperatura bieli) albo żarówka RGB. Niczego "
            "fizycznie nie przełącza. Przełącznik służy jako tryb albo flaga (np. „tryb nocny”, „urlop”), światło wirtualne także jako "
            "zapamiętana jasność, biel i kolor. Stan ustawia aplikacja, harmonogram albo scena SUPLA, pilot albo reguła, a w zakładce "
            "<a href=\"/akcje#cz\">Akcje</a> włączenie i wyłączenie kanału może uruchamiać akcje i być warunkiem reguł. Stan przetrwa restart "
            "bramki. Nowy kanał wirtualny trafia na koniec listy i bramka się restartuje. Usunięty tutaj kanał wirtualny zostaje w SUPLA jako "
            "wolny kanał (offline), który przejmie następny dodany kanał tego samego rodzaju (bez restartu); żeby zniknął z SUPLA, usuń go "
            "w SUPLA Cloud albo niżej w „Usuwanie kanałów SUPLA”. Usunięcie kasuje też akcje pilotów, reguły i powiadomienia, które go używały.</p>");
  static char b[700];
  bool any = false;
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!is_virtual_kind(e->kind) || (e->flags & kEntryDetached)) continue;
    if (!any) send(req, "<table class=ch><tr class=h><th>Nr</th><th>Nazwa</th><th>Rodzaj</th><th>Stan</th><th></th></tr>");
    any = true;
    char desc[96], esc[150] = {};
    entry_describe(i, desc, sizeof(desc));
    escape_to(esc, sizeof(esc), channel_name(i));
    snprintf(b, sizeof(b), "<tr><td>%d</td><td>%s</td><td>%s</td><td>%s</td><td><div class=act><form method=post style=\"margin:0\">", i,
             esc[0] ? esc : "<span class=muted>bez nazwy</span>", kind_name(e->kind), desc);
    send(req, b);
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=vtog><input type=hidden name=ch value=%d><button class=s>Przełącz</button></form>"
             "<form method=post style=\"margin:0\" onsubmit=\"return confirm('Usunąć kanał wirtualny (kanał %d)? Kanał zostanie w SUPLA jako wolny, "
             "a akcje pilotów, reguły i powiadomienia z tym kanałem zostaną usunięte.')\">", i, i);
    send(req, b);
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=vdel><input type=hidden name=ch value=%d><button class=\"s s2\">Usuń</button></form></div></td></tr>", i);
    send(req, b);
  }
  send(req, any ? "</table>" : "<p>Brak kanałów wirtualnych.</p>");
  if (virtual_count() >= kMaxVirtual) {
    send(req, "<p class=muted>Osiągnięto limit kanałów wirtualnych.</p></div>");
    return;
  }
  send(req, "<form method=post onsubmit=\"return confirm('Dodać kanał wirtualny? Jeśli nie ma wolnego kanału po usuniętym kanale wirtualnym "
            "tego samego rodzaju, powstanie nowy kanał SUPLA i bramka się zrestartuje.')\">");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=vadd><div class=row><select name=kind><option value=sw>przełącznik</option>"
            "<option value=dim>ściemniacz</option><option value=cct>żarówka (biel)</option><option value=rgb>żarówka RGB</option></select>"
            "<input name=name maxlength=32 placeholder=\"nazwa, np. tryb nocny\"><button>Dodaj kanał wirtualny</button></div></form></div>");
}

static void send_names_section(httpd_req_t* req) {
  if (active_count() == 0) return;
  send(req, "<div class=box id=nazwy><h3>Nazwy kanałów</h3><p class=muted>Nazwa jest widoczna w panelu bramki (lista kanałów, Zaawansowane) i jest "
            "nazwą początkową kanału w SUPLA, którą serwer przyjmuje tylko dla kanału bez nazwy (przy pierwszej rejestracji): zmiana tutaj nie zmienia "
            "nazwy kanału, który już jest w SUPLA. Nazwy z aplikacji SUPLA nie wracają tutaj. Pusta nazwa usuwa nazwę. Bez restartu.</p>"
            "<table class=ch><tr class=h><th>Nr</th><th>Kanał</th><th>Nazwa</th></tr>");
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (entry_retired(e)) continue;
    char b[200];
    if (e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup)
      snprintf(b, sizeof(b), "<tr><td>%d</td><td>grupa świateł %u<br><small>%s</small></td>", i, (unsigned)e->endpoint + 1, e->kind == kKindRgbLightGroup ? "RGB" : "biel");
    else if (is_virtual_kind(e->kind))
      snprintf(b, sizeof(b), "<tr><td>%d</td><td>%s<br><small>bez urządzenia%s</small></td>", i, kind_name(e->kind), (e->flags & kEntryDetached) ? ", usunięty" : "");
    else
      snprintf(b, sizeof(b), "<tr><td>%d</td><td>%s<br><small>węzeł %llu, ep %u%s</small></td>", i, kind_name(e->kind), (unsigned long long)e->node,
               (unsigned)e->endpoint, (e->flags & kEntryDetached) ? ", odłączony" : "");
    send(req, b);
    send(req, "<td><form method=post class=nm>");
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=name><input type=hidden name=ch value=%d><input name=name maxlength=32 placeholder=\"bez nazwy\" value=\"", i);
    send(req, b);
    send_escaped(req, channel_name(i));
    send(req, "\"><button class=s>Zapisz</button></form></td></tr>");
  }
  send(req, "</table></div>");
}

// Urządzenie sparowane bez kanału (np. roleta sparowana „na zapas”, zanim bramka obsługiwała rolety): rozpoznanie typu i dopisanie kanałów.
static void send_spare_add_section(httpd_req_t* req) {
  if (pair_status().state == PairState::Running) return;
  uint64_t spare[8];
  const int ns = spare_list(spare, 8);
  if (ns == 0) return;
  send(req, "<div class=box id=dodaj><h3>Dodaj kanały sparowanemu urządzeniu</h3><p class=muted>Urządzenie sparowane bez kanału: bramka odczyta jego "
            "typ i dopisze kanały na końcu listy (kanałów SUPLA nie da się potem usunąć). Urządzenie z dwoma przekaźnikami może dostać jeden kanał "
            "rolety (góra/dół) zamiast dwóch kanałów przekaźnika.</p><form method=post onsubmit=\"return confirm('Dopisać kanały? Bramka się zrestartuje.')\">");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=addspare><p>Węzeł<select name=node>");
  char b[96];
  for (int i = 0; i < ns; i++) {
    snprintf(b, sizeof(b), "<option value=%llu>%llu</option>", (unsigned long long)spare[i], (unsigned long long)spare[i]);
    send(req, b);
  }
  send(req, "</select></p><p>Kanały<select name=mode><option value=auto>rozpoznaj automatycznie</option>"
            "<option value=cover2>roleta na dwóch przekaźnikach (góra/dół)</option></select></p><button>Dodaj kanały</button></form></div>");
}

// Wybór anteny radia Thread: tylko gdy radio to ESP32-C6 (przełącznik antenowy ma płytka Seeed Studio XIAO ESP32-C6).
// Nazwa płytki radia do panelu z identyfikatora podawanego przez obraz radia.
static const char* radio_board_name(const char* board) {
  if (strcmp(board, "xiao-esp32c6") == 0) return "Seeed Studio XIAO ESP32-C6";
  if (strcmp(board, "esp32c6") == 0) return "płytka z ESP32-C6";
  if (strcmp(board, "esp32c5") == 0) return "płytka z ESP32-C5";
  return board;
}

static void send_antenna_section(httpd_req_t* req) {
  static char version[128], board[24];  // bufory statyczne: mały stos serwera WWW, strony obsługuje jedno zadanie
  m2s_radio_version(version, sizeof(version));
  bool antenna_switch = false;
  const bool known = m2s_radio_board(board, sizeof(board), &antenna_switch);
  // Radio podaje model płytki: sekcja tylko dla płytki z przełącznikiem antenowym. Starszy obraz radia modelu nie podaje, więc
  // dla układu ESP32-C6 sekcja zostaje (nie da się odróżnić XIAO od innych płytek).
  if (known ? !antenna_switch : !strstr(version, "esp32c6")) return;
  const uint8_t mode = m2s_radio_antenna();
  if (known) {
    send(req, "<div class=box id=antena><h3>Antena radia Thread</h3><p class=muted>Radio pracuje na płytce ");
    send_escaped(req, radio_board_name(board));
    send(req, ", która ma antenę ceramiczną na płytce i gniazdo u.FL. Zmiana działa od razu, bez restartu, i jest zapamiętana. "
              "Wybraną antenę potwierdza baner na porcie USB radia. Bez anteny w gnieździe u.FL nie wybieraj zewnętrznej: "
              "urządzenia Thread stracą zasięg.</p><form method=post>");
  } else {
    send(req, "<div class=box id=antena><h3>Antena radia Thread</h3><p class=muted>Dla radia na płytce Seeed Studio XIAO ESP32-C6, która ma antenę "
              "ceramiczną na płytce i gniazdo u.FL. Zmiana działa od razu, bez restartu, i jest zapamiętana. Wgrany obraz radia nie podaje "
              "modelu płytki, więc bramka nie wie, czy to XIAO: inne płytki z ESP32-C6 i obrazy radia sprzed 11.12.2026 pomijają to "
              "ustawienie. Wybraną antenę potwierdza baner na porcie USB radia. Bez anteny w gnieździe u.FL nie wybieraj zewnętrznej: "
              "urządzenia Thread stracą zasięg.</p><form method=post>");
  }
  send_csrf(req);
  send(req, "<input type=hidden name=action value=antenna><p>Antena<select name=a>");
  static const char* const kLabels[] = {"Bez zmian (decyduje wgrany obraz radia)", "Wewnętrzna (ceramiczna na płytce)", "Zewnętrzna (gniazdo u.FL)"};
  for (int i = 0; i < 3; i++) {
    static char opt[120];
    snprintf(opt, sizeof(opt), "<option value=%d%s>%s</option>", i, i == mode ? " selected" : "", kLabels[i]);
    send(req, opt);
  }
  send(req, "</select></p><button>Zapisz antenę</button></form><p class=muted>Radio: ");
  send_escaped(req, version);
  send(req, "</p></div>");
}

// ---- usuwanie kanałów SUPLA (Zaawansowane, #usuwanie) ----------------------------------------------------------------------------
// Najpierw SUPLA Cloud: tam usunięty kanał bramka wycofuje sama z raportu konfliktu (m2s_chdel.cpp). Usunięcie w panelu bramki zostawia
// kanał w Cloud, więc serwer odrzuca rejestrację („brak na urządzeniu”), dopóki użytkownik nie usunie go także tam.

// Numery z maski jako tekst "3, 5, 12" (słowa po 64 bity).
static void numbers_text(char* out, size_t size, const uint64_t* words, int count) {
  size_t n = 0;
  out[0] = 0;
  for (int i = 0; i < count * 64 && n + 6 < size; i++)
    if ((words[i / 64] >> (i % 64)) & 1) n += snprintf(out + n, size - n, "%s%d", n ? ", " : "", i);
}

static bool retired_in_panel(int number) {
  static ChdelRetired list[kMaxEntries];
  const int n = chdel_retired_list(list, kMaxEntries);
  for (int i = 0; i < n; i++)
    if (list[i].number == number) return list[i].reason == kRetirePanel;
  return false;
}

// Baner na każdej stronie: serwer odrzuca rejestrację (konflikt kanałów) albo kanały usunięte w panelu czekają na usunięcie w Cloud.
static void send_chdel_banner(httpd_req_t* req) {
  ChdelStatus st;
  chdel_status(&st);
  const bool conflict = supla_status_code() == 27;  // STATUS_CHANNEL_CONFLICT
  if (!conflict && st.awaiting_cloud == 0) return;
  static char nums[200], b[600];
  numbers_text(nums, sizeof(nums), &st.awaiting_cloud, 1);
  if (conflict)
    snprintf(b, sizeof(b), "<div class=box><p class=err><b>Serwer SUPLA odrzuca rejestrację bramki (konflikt kanałów)</b>: w SUPLA jest ona offline. "
             "%s%s%sCo zrobić: <a href=\"/zaawansowane#usuwanie\">Zaawansowane, Usuwanie kanałów SUPLA</a>.</p></div>",
             nums[0] ? "Kanały usunięte w panelu bramki, które trzeba usunąć także w SUPLA Cloud: " : "", nums, nums[0] ? ". " : "");
  else
    snprintf(b, sizeof(b), "<div class=box><p class=warn>Kanały usunięte w panelu bramki czekają na usunięcie w SUPLA Cloud: %s. Do tego czasu "
             "serwer SUPLA odrzuci rejestrację bramki. <a href=\"/zaawansowane#usuwanie\">Szczegóły</a>.</p></div>", nums);
  send(req, b);
}

static void send_chdel_section(httpd_req_t* req) {
  static char b[900], nums[200], desc[96], esc[150];
  ChdelStatus st;
  chdel_status(&st);
  send(req, "<div class=box id=usuwanie><h3>Usuwanie kanałów SUPLA</h3><p class=muted>Kanał najlepiej usunąć w <b>SUPLA Cloud</b> (urządzenie, kanał, "
            "„Usuń”): bramka dostanie od serwera raport, wycofa ten numer i zarejestruje się bez niego, a pozostałe kanały zostaną bez zmian. "
            "Przycisk „Usuń” jest w Cloud przy każdym kanale, gdy bramka wysyła flagi usuwania kanałów (niżej), a przy kanale w konflikcie zawsze. "
            "<b>Usunięcie kasuje w SUPLA historię kanału, jego ustawienia, sceny i harmonogramy.</b> Jeśli kanał ma tylko zniknąć z aplikacji, "
            "ukryj go w SUPLA Cloud; jeśli urządzenie się zepsuło, użyj „Odłącz” albo „Zamień” wyżej. Urządzenie Matter zostaje sparowane: bez "
            "kanału trafia do urządzeń bez kanału („Przypisz”), a żarówki grupy do żarówek bez grupy. Numer usuniętego kanału nie wraca, nowe "
            "kanały dostają kolejne numery.</p>");
  // Stan rejestracji i flag.
  const int used = registry_count(), retired = registry_count() - active_count();
  snprintf(b, sizeof(b), "<p>Numery kanałów: użyte %d z %d (w tym usunięte z SUPLA: %d), zostało %d.<br>Kanały przyjęte przez serwer: %s.</p>", used,
           kMaxEntries, retired, kMaxEntries - used,
           st.known ? "znane (zapisane przy ostatniej udanej rejestracji)" : "jeszcze nieznane (do pierwszej udanej rejestracji w tej wersji firmware nic nie dzieje się automatycznie)");
  send(req, b);
  // Flagi urządzenia i wyłącznik.
  const char* flags = st.flags_now ? "wysyłane w tym starcie"
                      : st.switch_value == 1 ? "włączone, wysyłane po następnym starcie (albo czekają na zatwierdzenie nowego firmware)"
                                             : "wyłączone";
  snprintf(b, sizeof(b), "<h4>Flagi usuwania kanałów</h4><p>Stan: <b>%s</b>%s.</p><p class=muted>Z flagami każdy kanał bramki ma w SUPLA Cloud przycisk "
           "„Usuń”, a usunięty kanał nie wraca przy następnej rejestracji jako nowy (bez historii). <b>Serwer SUPLA nigdy nie zdejmuje tych flag</b>: "
           "po ich wysłaniu wyłączenie tutaj ich nie cofnie, a starsze firmware bramki (bez obsługi raportu kanałów) po usunięciu kanału w Cloud "
           "zostanie w SUPLA offline. Zmiana działa po restarcie bramki.</p>",
           flags, st.flags_sent ? "; serwer dostał je już wcześniej (nieodwracalne)" : "");
  send(req, b);
  send(req, st.switch_value == 1 ? "<form method=post>" : "<form method=post onsubmit=\"return confirm('Włączyć flagi usuwania kanałów? Serwer SUPLA "
                                                          "nigdy ich nie zdejmie. Bramka się zrestartuje.')\">");
  send_csrf(req);
  send(req, st.switch_value == 1 ? "<input type=hidden name=action value=chsw><input type=hidden name=v value=2><button class=s2>Wyłącz flagi i zrestartuj</button></form>"
                                 : "<input type=hidden name=action value=chsw><input type=hidden name=v value=1><button>Włącz flagi i zrestartuj</button></form>");
  if (!channel_numbering_ok())
    send(req, "<p class=err>Numery kanałów supla-device nie zgadzają się z rejestrem bramki (szczegóły w Logach). Bramka nie wycofuje kanałów "
              "automatycznie i nie wysyła flag usuwania kanałów.</p>");
  // Bieżący konflikt.
  ChdelReport r;
  const bool conflict = supla_status_code() == 27;
  if (chdel_report(&r) || conflict) {
    send(req, "<h4>Konflikt kanałów</h4>");
    if (!r.active) {
      send(req, "<p class=err>Serwer SUPLA odrzuca rejestrację (konflikt kanałów), ale bramka nie dostała jeszcze raportu kanałów. Sprawdź w SUPLA "
                "Cloud kanały oznaczone jako „Konflikt”.</p>");
    } else {
      send(req, "<ul>");
      if (r.retired) {
        numbers_text(nums, sizeof(nums), &r.retired, 1);
        snprintf(b, sizeof(b), "<li>Usunięte w SUPLA Cloud: %s. Bramka wycofała te numery (urządzenia zostają sparowane bez kanału) i restartuje się.</li>", nums);
        send(req, b);
      }
      if (r.retire_all) {
        numbers_text(nums, sizeof(nums), &r.retire_all, 1);
        snprintf(b, sizeof(b), "<li class=err>Serwer SUPLA nie ma żadnego z dotychczasowych kanałów bramki (%s). Jeśli usunięto je wszystkie w SUPLA Cloud, "
                 "potwierdź wycofanie. Jeśli nie (np. bramka łączy się z innym serwerem albo kontem), nie potwierdzaj.", nums);
        send(req, b);
        send(req, "<form method=post onsubmit=\"return confirm('Wycofać WSZYSTKIE kanały, których brakuje na serwerze SUPLA? Ich numery nie wrócą. Bramka się zrestartuje.')\">");
        send_csrf(req);
        send(req, "<input type=hidden name=action value=chall><button class=s2>Wycofaj wszystkie</button></form></li>");
      }
      if (r.held) send(req, "<li>Serwer SUPLA wstrzymał dopisywanie kanałów po usunięciu kanału: nowe kanały czekają na pierwszą udaną rejestrację.</li>");
      if (r.unknown) {
        numbers_text(nums, sizeof(nums), &r.unknown, 1);
        snprintf(b, sizeof(b), "<li>Na serwerze SUPLA brakuje kanałów %s, ale bramka nie wie, czy serwer przyjął je kiedykolwiek: nic nie zmieniono "
                 "automatycznie. Jeżeli usunięto je w SUPLA Cloud, usuń je też niżej („Usuń kanał z SUPLA”).</li>", nums);
        send(req, b);
      }
      if (r.other_identity)
        send(req, "<li>Raport przyszedł od innego serwera SUPLA albo dla innego GUID bramki niż ten, dla którego bramka zna przyjęte kanały: nic nie "
                  "wycofano automatycznie.</li>");
      for (int i = 0; i < 128; i++) {
        if (!((r.missing_on_device[i / 64] >> (i % 64)) & 1)) continue;
        if (retired_in_panel(i))
          snprintf(b, sizeof(b), "<li>Kanał %d usunięto w panelu bramki, a w SUPLA Cloud nadal istnieje. Bramka jest w SUPLA offline, dopóki go tam nie "
                   "usuniesz: SUPLA Cloud, urządzenie, kanał %d (oznaczony jako „Konflikt”), „Usuń”.</li>", i, i);
        else
          snprintf(b, sizeof(b), "<li>Serwer SUPLA ma kanał %d, którego bramka nie ma (np. po odtworzeniu starszej kopii zapasowej). Usuń go w SUPLA "
                   "Cloud (kanał %d, „Konflikt”, „Usuń”) albo odtwórz kopię z tym kanałem.</li>", i, i);
        send(req, b);
      }
      for (int i = 0; i < 128; i++) {
        if (!((r.invalid_type[i / 64] >> (i % 64)) & 1)) continue;
        snprintf(b, sizeof(b), "<li>Kanał %d ma w SUPLA Cloud inny typ niż w bramce. Usuń go w SUPLA Cloud (kanał %d, „Konflikt”, „Usuń”); jeśli bramka "
                 "nie wycofa go sama, usuń go też niżej. Urządzenie dodasz potem ponownie, pod nowym numerem.</li>", i, i);
        send(req, b);
      }
      send(req, "</ul>");
    }
  }
  if (st.restarts_blocked)
    send(req, "<p class=err>Bramka zrestartowała się dwa razy z rzędu po raporcie konfliktu bez udanej rejestracji i przestała restartować się "
              "sama. Sprawdź kanały w SUPLA Cloud i uruchom bramkę ponownie.</p>");
  // Wstrzymane nowe kanały.
  uint64_t held = 0;
  for (int i = 0; i < registry_count() && i < 64; i++)
    if (chdel_entry_held(i)) held |= 1ULL << i;
  if (held) {
    numbers_text(nums, sizeof(nums), &held, 1);
    snprintf(b, sizeof(b), "<p>Nowe kanały czekają na rejestrację w SUPLA: %s (serwer blokuje dopisywanie kanałów do pierwszej udanej rejestracji "
             "po usunięciu kanału; bramka doda je sama).</p>", nums);
    send(req, b);
  }
  // Lista usuniętych.
  static ChdelRetired list[kMaxEntries];
  const int nr = chdel_retired_list(list, kMaxEntries);
  bool any = false;
  for (int k = 0; k < nr; k++) {
    const ChdelRetired& x = list[k];
    if (!entry_retired(registry_get(x.number))) continue;  // np. lista z kopii zapasowej bez nagrobka
    if (!any) send(req, "<h4>Usunięte z SUPLA</h4><table class=ch><tr class=h><th>Nr</th><th>Kanał</th><th>Usunięty</th><th>Stan</th></tr>");
    any = true;
    escape_to(esc, sizeof(esc), channel_name(x.number));
    char when[24] = "";
    if (x.time) {
      const time_t t = x.time;
      struct tm tm;
      localtime_r(&t, &tm);
      strftime(when, sizeof(when), ", %Y-%m-%d %H:%M", &tm);
    }
    char dev[48] = "bez urządzenia";
    if (x.node) snprintf(dev, sizeof(dev), "węzeł %llu, ep %u", (unsigned long long)x.node, (unsigned)x.endpoint);
    snprintf(b, sizeof(b), "<tr><td>%u</td><td>%s<br><small>%s%s%s</small></td><td>%s%s</td><td>%s</td></tr>", (unsigned)x.number,
             esc[0] ? esc : kind_name(x.kind), esc[0] ? kind_name(x.kind) : "", esc[0] ? ", " : "", dev, x.reason == kRetirePanel ? "w panelu bramki" : "w SUPLA Cloud", when,
             ((st.awaiting_cloud >> x.number) & 1) ? "<span class=warn>czeka na usunięcie w SUPLA Cloud</span>" : "usunięty");
    send(req, b);
  }
  if (any) send(req, "</table>");
  // Formularz usuwania w panelu.
  if (active_count() > 0) {
    send(req, "<h4>Usuń kanał z SUPLA w panelu bramki</h4><p class=muted>Tylko gdy nie da się usunąć kanału w SUPLA Cloud. Kanał zniknie z bramki od "
              "razu (restart), ale w SUPLA Cloud zostanie: serwer będzie odrzucał rejestrację, czyli <b>cała bramka będzie w SUPLA offline</b>, "
              "dopóki nie usuniesz tego kanału także w Cloud (kanał oznaczony jako „Konflikt”, „Usuń”). Akcje pilotów, reguły i powiadomienia "
              "z tym kanałem zostaną usunięte.</p><form method=post onsubmit=\"return confirm('Usunąć wybrany kanał z SUPLA? Numer nie wróci, "
              "bramka będzie w SUPLA offline do usunięcia kanału w SUPLA Cloud. Bramka się zrestartuje.')\">");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=chret><p><select name=ch>");
    for (int i = 0; i < registry_count(); i++) {
      const Entry* e = registry_get(i);
      if (!e || entry_retired(e)) continue;
      escape_to(esc, sizeof(esc), channel_name(i));
      entry_describe(i, desc, sizeof(desc));
      snprintf(b, sizeof(b), "<option value=%d>%d: %s%s%s</option>", i, i, esc, esc[0] ? " - " : "", kind_name(e->kind));
      send(req, b);
    }
    send(req, "</select></p><p><label class=cb style=\"white-space:normal\"><input type=checkbox name=ok value=1 required> Rozumiem: kanał zniknie z SUPLA razem z historią, "
              "ustawieniami, scenami i harmonogramami, a do usunięcia go w SUPLA Cloud bramka będzie offline.</label></p>"
              "<button class=s2>Usuń kanał z SUPLA</button></form>");
  }
  send(req, "</div>");
}

static esp_err_t advanced_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "zaawansowane", "/zaawansowane", pair_status().state == PairState::Running ? "<meta http-equiv=refresh content=3>" : nullptr);
  if (g_web_msg[0]) {
    send(req, strncmp(g_web_msg, "Nie ", 4) == 0 ? "<div class=box><p class=err>" : "<div class=box><p class=ok>");
    send_escaped(req, g_web_msg);
    send(req, "</p></div>");
    g_web_msg[0] = 0;
  }
  send_pair_banner(req);

  send(req, "<div class=box><h3>Zamiana i odłączanie urządzeń</h3><p class=muted>Można zmienić "
            "urządzenie za kanałem: numer kanału, nazwa i historia w SUPLA zostają. <b>Zamień</b>: sparuj nowe urządzenie tego samego rodzaju, które "
            "przejmie kanały i miejsca w grupach starego (np. gniazdko po awarii). <b>Odłącz</b>: kanały zostają w SUPLA jako wolne (offline), "
            "a żarówka znika z grupy; wolny kanał można potem przejąć przez Zamień. Urządzenia nie są rozparowywane: odłączone urządzenie, jeśli "
            "działa, trzeba zresetować, zanim sparujesz je gdzie indziej. Każda zmiana kończy się restartem bramki.</p>"
            "<table class=ch><tr class=h><th>Węzeł</th><th>Miejsca</th><th>Stan</th><th></th></tr>");
  static uint64_t nodes[kMaxEntries + kMaxGroups * kMaxMembers];
  const int n = collect_nodes(nodes, sizeof(nodes) / sizeof(nodes[0]));
  for (int i = 0; i < n; i++) {
    char places[400], desc[128], b[900];
    node_summary(nodes[i], places, sizeof(places));
    bool has_channel = false;
    const bool in_use = node_state(nodes[i], desc, sizeof(desc), &has_channel);
    snprintf(b, sizeof(b), "<tr%s><td>%llu", in_use ? "" : " class=dead", (unsigned long long)nodes[i]);
    send(req, b);
    send_devinfo(req, nodes[i]);
    snprintf(b, sizeof(b), "</td><td><small>%s</small></td>", places[0] ? places : "-");
    send(req, b);
    send_state(req, desc, -1, in_use ? state_level(desc) : 2);
    snprintf(b, sizeof(b), "<td><div class=act><a class=s href=\"/matter?replace=%llu#rp\">%s</a>", (unsigned long long)nodes[i], in_use ? "Zamień" : "Podłącz nowe");
    send(req, b);
    if (!in_use) {  // odłączony przez pomyłkę albo urządzenie wróciło: to samo urządzenie z powrotem na swoje kanały
      snprintf(b, sizeof(b), "<form method=post onsubmit=\"return confirm('Podłączyć węzeł %llu z powrotem do jego kanałów? Bramka się zrestartuje.')\">",
               (unsigned long long)nodes[i]);
      send(req, b);
      send_csrf(req);
      snprintf(b, sizeof(b), "<input type=hidden name=action value=assign><input type=hidden name=old value=%llu><input type=hidden name=new value=%llu>"
               "<button class=\"s s2\">Podłącz ponownie</button></form>", (unsigned long long)nodes[i], (unsigned long long)nodes[i]);
      send(req, b);
    }
    if (in_use) {
      snprintf(b, sizeof(b), "<form method=post onsubmit=\"return confirm('Odłączyć węzeł %llu? %s Bramka się zrestartuje.')\">",
               (unsigned long long)nodes[i], has_channel ? "Jego kanały zostaną w SUPLA jako wolne (offline)." : "Żarówka zniknie z grupy.");
      send(req, b);
      send_csrf(req);
      snprintf(b, sizeof(b), "<input type=hidden name=action value=detach><input type=hidden name=node value=%llu><button class=\"s s2\">%s</button></form>",
               (unsigned long long)nodes[i], has_channel ? "Odłącz" : "Usuń z grupy");
      send(req, b);
    }
    send(req, "</div></td></tr>");
  }
  if (n == 0) send(req, "<tr><td colspan=4>Brak urządzeń.</td></tr>");
  send(req, "</table></div>");

  // Urządzenie sparowane, ale bez kanału (np. zamiana nie przeszła, bo nie udało się rozpoznać typu): przypięcie po numerze węzła.
  if (n > 0 && pair_status().state != PairState::Running) {
    send(req, "<div class=box><h3>Przypisz sparowane urządzenie</h3><p class=muted>Urządzenie sparowane bez kanału (typ „Bez kanału” przy parowaniu, "
              "np. zapasowe gniazdko) albo takie, które przy zamianie nie przejęło kanałów: wybierz zastępowany węzeł i numer nowego. Bramka odczyta jego typ i podepnie je pod miejsca wybranego węzła.</p>"
              "<form method=post onsubmit=\"return confirm('Podpiąć nowy węzeł pod miejsca wybranego? Bramka się zrestartuje.')\">");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=assign><p>Zastępowany węzeł<select name=old>");
    for (int i = 0; i < n; i++) {
      char places[400], b[600];
      node_summary(nodes[i], places, sizeof(places));
      snprintf(b, sizeof(b), "<option value=%llu>%llu (%s)</option>", (unsigned long long)nodes[i], (unsigned long long)nodes[i], places);
      send(req, b);
    }
    send(req, "</select></p><p>Numer nowego węzła<input name=new type=number min=1 required list=spare></p>");
    uint64_t spare[8];
    const int ns = spare_list(spare, 8);
    if (ns > 0) {
      send(req, "<datalist id=spare>");
      char b[160];
      for (int i = 0; i < ns; i++) {
        snprintf(b, sizeof(b), "<option value=%llu>sparowane bez kanału</option>", (unsigned long long)spare[i]);
        send(req, b);
      }
      send(req, "</datalist><p class=muted>Sparowane bez kanału:");
      for (int i = 0; i < ns; i++) {
        snprintf(b, sizeof(b), "%s%llu", i ? ", " : " ", (unsigned long long)spare[i]);
        send(req, b);
      }
      send(req, "</p>");
    }
    send(req, "<button>Przypisz</button></form></div>");
  }
  send_spare_add_section(req);
  send_groups_section(req);
  send_virtual_section(req);
  send_names_section(req);
  send_chdel_section(req);
  send_antenna_section(req);
  send(req, kMatterScript);
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

static esp_err_t advanced_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char action[16] = {}, a[24] = {}, b[24] = {};
  post.getValue("action", action, sizeof(action));
  if (strcmp(action, "detach") == 0) {
    post.getValue("node", a, sizeof(a));
    const uint64_t node = strtoull(a, nullptr, 10);
    if (node_detach(node) > 0) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Węzeł %llu odłączony. Bramka restartuje się.", (unsigned long long)node);
      schedule_restart(3000);
    } else {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie odłączono węzła %llu (nie ma go w kanałach ani grupach).", (unsigned long long)node);
    }
  } else if (strcmp(action, "addspare") == 0) {
    char mode[8] = {};
    post.getValue("node", a, sizeof(a));
    post.getValue("mode", mode, sizeof(mode));
    const uint64_t node = strtoull(a, nullptr, 10);
    if (node == 0 || node_in_use(node)) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano: węzeł %llu jest już w użyciu albo numer jest błędny.", (unsigned long long)node);
    } else if (detect_start(node, false, -1, 0, strcmp(mode, "cover2") == 0) != ESP_OK) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano: trwa inne parowanie.");
    }
  } else if (strcmp(action, "assign") == 0) {
    post.getValue("old", a, sizeof(a));
    post.getValue("new", b, sizeof(b));
    const uint64_t old_node = strtoull(a, nullptr, 10), new_node = strtoull(b, nullptr, 10);
    if (new_node == 0 || node_in_use(new_node)) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie przypisano: węzeł %llu jest już w użyciu albo numer jest błędny.", (unsigned long long)new_node);
    } else if (detect_start(new_node, false, -1, old_node) != ESP_OK) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie przypisano: trwa inne parowanie.");
    }
  } else if (strcmp(action, "name") == 0) {
    char ch[8] = {}, name[200] = {};
    post.getValue("ch", ch, sizeof(ch));
    const int index = ch[0] ? atoi(ch) : -1;
    const bool got = post.getValue("name", name, sizeof(name));
    if (!got) snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano nazwy kanału %d (za długa).", index);
    else if (!channel_set_name(index, name)) snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano nazwy kanału %d.", index);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", got ? "/zaawansowane#nazwy" : "/zaawansowane");
    return httpd_resp_send(req, nullptr, 0);
  } else if (strcmp(action, "vadd") == 0 || strcmp(action, "vdel") == 0 || strcmp(action, "vtog") == 0) {
    char ch[8] = {}, name[200] = {};
    post.getValue("ch", ch, sizeof(ch));
    const int index = ch[0] ? atoi(ch) : -1;
    if (action[1] == 'a') {
      // Pole kind: sw (albo brak pola, jak w starszym formularzu) = przełącznik, dim = ściemniacz, cct = żarówka z bielą, rgb = żarówka RGB.
      char kind_s[8] = {};
      post.getValue("kind", kind_s, sizeof(kind_s));
      const uint8_t kind = strcmp(kind_s, "dim") == 0 ? kKindVirtualDimmer
                           : (strcmp(kind_s, "cct") == 0 ? kKindVirtualLight
                              : (strcmp(kind_s, "rgb") == 0 ? kKindVirtualRgb : ((kind_s[0] == 0 || strcmp(kind_s, "sw") == 0) ? kKindVirtual : 0)));
      post.getValue("name", name, sizeof(name));
      bool restart = false;
      const int created = virtual_create(kind, name, &restart);
      if (created < 0) {
        snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano kanału wirtualnego (nieznany rodzaj, limit kanałów wirtualnych albo kanałów).");
      } else if (restart) {
        snprintf(g_web_msg, sizeof(g_web_msg), "Dodano kanał wirtualny (%s): kanał %d. Bramka restartuje się.", kind_name(kind), created);
        schedule_restart(3000);
      } else {
        snprintf(g_web_msg, sizeof(g_web_msg), "Dodano kanał wirtualny (%s) na wolnym kanale %d. Działa od razu.", kind_name(kind), created);
      }
    } else if (action[1] == 'd') {
      snprintf(g_web_msg, sizeof(g_web_msg), virtual_remove(index) ? "Usunięto kanał wirtualny; kanał %d jest wolny." : "Nie usunięto kanału wirtualnego (kanał %d).", index);
    } else if (!virtual_request(index, kActToggle)) {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie przełączono kanału %d.", index);
    }
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/zaawansowane#wirt");
    return httpd_resp_send(req, nullptr, 0);
  } else if (strcmp(action, "chsw") == 0) {
    char v[4] = {};
    post.getValue("v", v, sizeof(v));
    const uint8_t value = v[0] == '1' ? 1 : 2;
    if (chdel_set_switch(value)) {
      snprintf(g_web_msg, sizeof(g_web_msg), value == 1 ? "Flagi usuwania kanałów włączone. Bramka restartuje się." : "Flagi usuwania kanałów wyłączone. Bramka restartuje się.");
      chdel_restart_deferred(false);
    } else {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano wyłącznika flag usuwania kanałów.");
    }
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/zaawansowane#usuwanie");
    return httpd_resp_send(req, nullptr, 0);
  } else if (strcmp(action, "chret") == 0 || strcmp(action, "chall") == 0) {
    char ch[8] = {}, ok[4] = {};
    if (action[2] == 'a') {
      const int n = chdel_retire_all_confirm();
      snprintf(g_web_msg, sizeof(g_web_msg), n > 0 ? "Wycofano kanały usunięte w SUPLA Cloud (%d). Bramka restartuje się." : "Nie wycofano kanałów (brak raportu do potwierdzenia).", n);
    } else {
      post.getValue("ch", ch, sizeof(ch));
      post.getValue("ok", ok, sizeof(ok));
      const int index = ch[0] ? atoi(ch) : -1;
      if (ok[0] != '1') {
        snprintf(g_web_msg, sizeof(g_web_msg), "Nie usunięto kanału %d: zaznacz „Rozumiem”.", index);
      } else if (!channel_retire(index, kRetirePanel)) {
        snprintf(g_web_msg, sizeof(g_web_msg), "Nie usunięto kanału %d.", index);
      } else {
        ChdelStatus st;
        chdel_status(&st);
        snprintf(g_web_msg, sizeof(g_web_msg), ((st.awaiting_cloud >> index) & 1) ? "Kanał %d usunięty w bramce. Usuń go teraz w SUPLA Cloud. Bramka restartuje się."
                                                                                     : "Kanał %d usunięty w bramce. Bramka restartuje się.", index);
        chdel_restart_deferred(false);
      }
    }
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/zaawansowane#usuwanie");
    return httpd_resp_send(req, nullptr, 0);
  } else if (strcmp(action, "antenna") == 0) {
    post.getValue("a", a, sizeof(a));
    const int mode = atoi(a);
    if (a[0] < '0' || a[0] > '2' || a[1] || !m2s_radio_antenna_set(static_cast<uint8_t>(mode)))
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano wyboru anteny radia.");
    else if (mode == 0)
      snprintf(g_web_msg, sizeof(g_web_msg), "Zapisano: antenę wybiera obraz radia (zacznie obowiązywać po ponownym włączeniu zasilania radia).");
    else
      snprintf(g_web_msg, sizeof(g_web_msg), "Zapisano i wysłano do radia: antena %s.", mode == 2 ? "zewnętrzna (gniazdo u.FL)" : "wewnętrzna (na płytce)");
  } else if (strcmp(action, "groups") == 0) {
    static BulbAssign list[kMaxBulbRows];
    int n = 0;
    for (int i = 0; i < kMaxBulbRows; i++) {
      char key[12], v[40] = {};
      snprintf(key, sizeof(key), "b%d", i);
      if (!post.getValue(key, v, sizeof(v)) || !v[0]) break;
      char* p = v;
      BulbAssign a = {};
      a.node = strtoull(p, &p, 10);
      if (*p == '.') a.endpoint = static_cast<uint16_t>(strtoul(p + 1, &p, 10));
      if (*p == '.') a.kind = static_cast<uint8_t>(strtoul(p + 1, &p, 10));
      for (int g = 0; g < group_count() && g < 32; g++) {
        char ck[16], cv[4] = {};
        snprintf(ck, sizeof(ck), "c%d_%d", i, g);
        if (post.getValue(ck, cv, sizeof(cv)) && cv[0] == '1') a.mask |= 1u << g;
      }
      list[n++] = a;
    }
    char msg[160];
    const int changes = n > 0 ? groups_assign(list, n, msg, sizeof(msg)) : 0;
    if (n == 0) snprintf(msg, sizeof(msg), "Nie zmieniono: brak żarówek w formularzu.");
    snprintf(g_web_msg, sizeof(g_web_msg), "%s", msg);
    if (changes > 0) schedule_restart(3000);
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/zaawansowane");
  return httpd_resp_send(req, nullptr, 0);
}

// -------------------------------------------------------------------------------------------------------------------- /ota

static volatile int g_ota_state = 0;  // 0 bezczynny, 1 w toku, 2 sukces, 3 błąd
static char g_ota_message[120] = {};
static char g_ota_url[200] = {};

static void ota_set(int state, const char* message) {
  g_ota_state = state;
  snprintf(g_ota_message, sizeof(g_ota_message), "%s", message);
}

static void ota_task(void*) {
  esp_http_client_config_t http = {};
  http.url = g_ota_url;
  http.crt_bundle_attach = esp_crt_bundle_attach;
  http.timeout_ms = 20000;
  http.buffer_size = 4096;  // długie nagłówki GitHuba
  http.buffer_size_tx = 1024;
  esp_https_ota_config_t config = {};
  config.http_config = &http;
  esp_https_ota_handle_t handle = nullptr;
  esp_err_t err = esp_https_ota_begin(&config, &handle);
  if (err != ESP_OK) {
    char msg[120];
    snprintf(msg, sizeof(msg), "Nie można pobrać firmware (%s). Sprawdź adres i połączenie.", esp_err_to_name(err));
    ota_set(3, msg);
    vTaskDelete(nullptr);
    return;
  }
  const int total = esp_https_ota_get_image_size(handle);
  while ((err = esp_https_ota_perform(handle)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
    char msg[120];
    snprintf(msg, sizeof(msg), "Pobieranie: %d KB%s", esp_https_ota_get_image_len_read(handle) / 1024, total > 0 ? " z firmware" : "");
    ota_set(1, msg);
  }
  if (err == ESP_OK && esp_https_ota_is_complete_data_received(handle)) {
    err = esp_https_ota_finish(handle);
    if (err == ESP_OK) {
      ota_set(2, "Firmware zapisany. Bramka restartuje się za chwilę.");
      schedule_restart(3000);
      vTaskDelete(nullptr);
      return;
    }
  } else {
    esp_https_ota_abort(handle);
  }
  char msg[120];
  snprintf(msg, sizeof(msg), "Aktualizacja nieudana (%s). Dotychczasowe firmware zostaje.", esp_err_to_name(err));
  ota_set(3, msg);
  vTaskDelete(nullptr);
}

// Licznik działających bramek (m2s_stats): suwak, opis wysyłanych danych i bieżący identyfikator.
static char g_stats_msg[80] = {};

static void send_stats_box(httpd_req_t* req) {
  StatsStatus st;
  stats_status(&st);
  send(req, "<div class=box><h2>Licznik działających bramek</h2>");
  if (g_stats_msg[0]) {
    send(req, strncmp(g_stats_msg, "Nie ", 4) == 0 ? "<p class=err>" : "<p class=ok>");
    send(req, g_stats_msg);
    send(req, "</p>");
    g_stats_msg[0] = 0;  // komunikat pokazujemy raz
  }
  send(req, "<form method=post>");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=stats><p><label class=cb><input type=checkbox class=tg name=en value=1 "
            "onchange=\"this.form.submit()\"");
  send(req, st.enabled ? " checked" : "");
  send(req, "><b>Zgłaszaj tę bramkę do licznika</b></label></p><noscript><button>Zapisz</button></noscript></form>"
            "<p>Raz na dobę, razem ze sprawdzaniem nowej wersji, bramka wysyła na serwer projektu "
            "(<b>matter2supla-esp.zjawa.tech</b>) trzy informacje: losowy identyfikator tej instalacji, wersję firmware i rodzaj "
            "płytki. Dzięki temu autor widzi, ile bramek działa i na jakich wersjach. Nic więcej nie jest wysyłane: żadnych nazw, "
            "urządzeń, adresów sieciowych ani danych SUPLA. Licznik nie zapisuje adresu IP.</p>");
  char line[300];
  if (st.enabled && st.id[0]) {
    snprintf(line, sizeof(line), "<p>Wysyłane dane: identyfikator <b>%s</b>, wersja <b>%s</b>, płytka <b>%s</b>.<br>", st.id, stats_version(), stats_board());
    send(req, line);
    if (st.has_ok)
      snprintf(line, sizeof(line), "Ostatnie udane zgłoszenie: %lu h %lu min temu.</p>", (unsigned long)(st.ok_ago_s / 3600), (unsigned long)(st.ok_ago_s / 60 % 60));
    else
      snprintf(line, sizeof(line), "Od startu bramki nie było jeszcze udanego zgłoszenia (pierwsza próba ok. 10 min po starcie, kolejne co dobę).</p>");
    send(req, line);
  } else if (st.enabled) {
    send(req, "<p class=err>Nie udało się zapisać identyfikatora, więc bramka niczego nie wysyła.</p>");
  } else {
    send(req, "<p>Wyłączone: bramka nie ma identyfikatora i nie łączy się z licznikiem.</p>");
  }
  send(req, "<p class=muted>Identyfikator jest losowy: nie pochodzi z adresu MAC, GUID SUPLA ani innych danych urządzenia i nie trafia "
            "do kopii zapasowej. Wyłączenie kasuje go z bramki, a ponowne włączenie tworzy nowy.</p></div>");
}

static esp_err_t ota_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "aktualizacja", "/ota", g_ota_state == 1 || g_check_state == 1 ? "<meta http-equiv=refresh content=2>" : nullptr);
  send(req, "<div class=box>");
  const esp_app_desc_t* app = esp_app_get_description();
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  char info[300];
  snprintf(info, sizeof(info), "<p>Projekt: %s<br>Zbudowano: %s %s<br>Działa z partycji: %s, następna: %s</p>", app->project_name,
           app->date, app->time, running ? running->label : "?", next ? next->label : "?");
  send(req, info);
  {
    // Po wysłaniu flag usuwania kanałów powrót do firmware bez obsługi raportu kanałów (przed 0.1.39) jest ryzykowny: po usunięciu
    // kanału w SUPLA Cloud bramka zostałaby w SUPLA offline. Tylko ostrzeżenie, bez blokady.
    ChdelStatus cs;
    chdel_status(&cs);
    if (cs.flags_sent)
      send(req, "<p class=warn>Bramka wysłała do SUPLA flagi usuwania kanałów (serwer ich nie zdejmuje). Nie wgrywaj firmware starszego niż "
                "0.1.39: nie obsługuje ono raportu kanałów, więc po usunięciu kanału w SUPLA Cloud bramka zostałaby w SUPLA offline, dopóki nie "
                "wrócisz do nowszej wersji.</p>");
  }
  if (g_ota_state != 0) {
    send(req, g_ota_state == 2 ? "<p class=ok>" : (g_ota_state == 3 ? "<p class=err>" : "<p>"));
    send_escaped(req, g_ota_message);
    send(req, "</p>");
  }
  char ver[260];
  // Przyczyna ostatniego startu: pozwala odróżnić restart zlecony (np. po sparowaniu) od awarii albo zaniku zasilania.
  const char* why = reset_reason_name(static_cast<uint8_t>(esp_reset_reason()));
  const uint32_t up = static_cast<uint32_t>(esp_timer_get_time() / 1000000);
  snprintf(ver, sizeof(ver), "<p>Wersja firmware: <b>%s</b></p><p>Ostatni start: %s, %lu h %lu min temu.</p>", current_version(), why,
           (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60));
  send(req, ver);
  if (g_check_state == 1) {
    send(req, "<p>Sprawdzam dostępną wersję...</p>");
  } else if (g_check_state == 3) {
    send(req, "<p class=err>Nie udało się sprawdzić dostępnej wersji (");
    send_escaped(req, g_check_error);
    send(req, ").</p>");
  } else if (g_check_state == 4) {
    send(req, "<p>Na GitHubie nie ma jeszcze opublikowanego wydania firmware.</p>");
  } else if (g_latest[0]) {
    snprintf(ver, sizeof(ver), update_available() ? "<p class=ok>Dostępna nowa wersja: <b>%s</b></p>" : "<p>Najnowsza wydana wersja: <b>%s</b> (masz aktualną lub nowszą).</p>", g_latest);
    send(req, ver);
  }
  send(req, "<form method=post>");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=check><button>Sprawdź dostępną wersję</button></form>");
  if (update_available()) {
    send(req, "<form method=post>");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=github><button>Zaktualizuj do najnowszej wersji z GitHuba</button></form>");
  }
  send(req, "<details><summary>Aktualizacja z własnego adresu</summary><form method=post>");
  send_csrf(req);
  send(req,
       "<p>Adres pliku firmware (HTTPS)<input name=url maxlength=190 value=\"" OTA_DEFAULT_URL "\"></p>"
       "<button>Aktualizuj</button></form></details>"
       "<details><summary>Aktualizacja z pliku</summary><p>Plik aplikacji <b>gateway-esp32s3-app.bin</b> z wydania (nie pełny obraz "
       "gateway-esp32s3.bin)<input type=file id=upf accept=\".bin\"></p><button type=button id=upb>Wyślij plik i zaktualizuj</button>"
       "<p id=ups class=muted>Wysyłanie trwa ok. 4 minuty; nie zamykaj strony.</p></details>"
       "<script>(function(){var f=document.getElementById('upf'),b=document.getElementById('upb'),s=document.getElementById('ups'),"
       "T=document.querySelector('input[name=csrf]').value;"
       "function post(o){var p='csrf='+T;for(var k in o)p+='&'+k+'='+o[k];return fetch('/ota',{method:'POST',"
       "headers:{'Content-Type':'application/x-www-form-urlencoded'},body:p}).then(function(r){return r.text().then(function(t){"
       "if(!r.ok)throw new Error(t||('HTTP '+r.status));return t})})}"
       "b.onclick=function(){var x=f.files[0];if(!x){s.textContent='Wybierz plik.';return}b.disabled=true;s.className='muted';"
       "x.arrayBuffer().then(function(ab){var u=new Uint8Array(ab),C=5400,o=0;"
       "function step(){if(o>=u.length)return post({action:'upend'}).then(function(t){s.className='ok';s.textContent=t;"
       "setTimeout(function(){location.href='/ota'},25000)});"
       "var e=Math.min(o+C,u.length),n='';for(var i=o;i<e;i++)n+=String.fromCharCode(u[i]);"
       "var d=btoa(n).replace(/\\+/g,'-').replace(/\\//g,'_').replace(/=/g,'');"
       "return post({action:'upchunk',off:o,d:d}).then(function(){o=e;"
       "s.textContent='Wysyłanie: '+Math.round(o/1024)+' z '+Math.round(u.length/1024)+' KB';return step()})}"
       "return post({action:'upbegin',size:u.length}).then(step)}).catch(function(e){s.className='err';"
       "s.textContent='Błąd: '+e.message;b.disabled=false})}})();</script>"
       "<p class=muted>Pobierany jest plik aplikacji (bez bootloadera i ustawień). Po zapisaniu bramka restartuje się; "
       "przy błędzie zostaje dotychczasowe firmware. Pobieranie trwa ok. minutę.</p></div>");
  {
    // Aktualizacje urządzeń Matter (dostawca OTA): krótki stan i odnośnik.
    OtaProviderStatus prov;
    ota_provider_status(&prov);
    send(req, "<div class=box><h2>Aktualizacje urządzeń</h2><p>");
    if (prov.node == 0) send(req, "Firmware żarówek, pilotów i czujników Matter można aktualizować przez osobny moduł ESP32-C5 albo ESP32-C6 (dostawca aktualizacji). "
                                  "Dostawca nie jest sparowany.");
    else send(req, prov.online ? "Dostawca aktualizacji: <b class=ok>online</b>." : "Dostawca aktualizacji: <b class=err>offline</b>.");
    send(req, "</p><a class=b href=\"/ota-urzadzenia\">Aktualizacje urządzeń</a></div>");
  }
  send_stats_box(req);
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

// Aktualizacja z pliku wskazanego w przeglądarce. Serwer panelu przyjmuje formularze do 8 KB, więc skrypt strony wysyła plik w kawałkach
// (base64 w wariancie URL, 5400 B danych na żądanie): upbegin (rozmiar) -> upchunk (offset, dane) ... -> upend.
static struct {
  bool active;
  bool import;  // true: import kopii zapasowej (bez uchwytu OTA), false: aktualizacja firmware
  esp_ota_handle_t handle;
  const esp_partition_t* part;
  size_t size, written;
  char* b64;
  uint8_t* bin;
} g_up = {};

bool web_update_busy() { return g_ota_state == 1 || g_up.active; }
constexpr size_t kUpB64 = 7300, kUpBin = 5500;

static void upload_abort() {
  if (g_up.active && !g_up.import) esp_ota_abort(g_up.handle);
  free(g_up.b64);
  free(g_up.bin);
  g_up = {};
}

static esp_err_t upload_reply(httpd_req_t* req, bool ok, const char* text) {
  if (!ok) {
    upload_abort();
    httpd_resp_set_status(req, "409 Conflict");
  }
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  return httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
}

// Kawałek pliku z żądania (pola "off" i "d") do g_up.bin. Zwraca nullptr albo komunikat błędu.
static const char* upload_take_chunk(const Supla::EspIdfWebServer::CustomPostRequest& post, size_t* len) {
  char off[16] = {};
  post.getValue("off", off, sizeof(off));
  if (strtoul(off, nullptr, 10) != g_up.written) return "Kawałek pliku poza kolejnością.";
  if (!post.getValue("d", g_up.b64, kUpB64 - 4)) return "Za duży albo pusty kawałek pliku.";
  size_t n = strlen(g_up.b64);
  for (size_t i = 0; i < n; i++) g_up.b64[i] = g_up.b64[i] == '-' ? '+' : (g_up.b64[i] == '_' ? '/' : g_up.b64[i]);
  while (n % 4) g_up.b64[n++] = '=';
  *len = 0;
  if (mbedtls_base64_decode(g_up.bin, kUpBin, len, reinterpret_cast<const unsigned char*>(g_up.b64), n) != 0 || *len == 0)
    return "Uszkodzony kawałek pliku.";
  return nullptr;
}

static esp_err_t upload_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, const char* action) {
  if (strcmp(action, "upbegin") == 0) {
    if (g_ota_state == 1) return upload_reply(req, false, "Trwa już aktualizacja z adresu.");
    upload_abort();  // porzucone wcześniejsze wysyłanie
    char sz[16] = {};
    post.getValue("size", sz, sizeof(sz));
    g_up.size = strtoul(sz, nullptr, 10);
    g_up.part = esp_ota_get_next_update_partition(nullptr);
    if (!g_up.part || g_up.size < 100000 || g_up.size > g_up.part->size) return upload_reply(req, false, "Zły rozmiar pliku (za mały albo większy niż partycja).");
    g_up.b64 = static_cast<char*>(heap_caps_malloc(kUpB64, MALLOC_CAP_SPIRAM));
    g_up.bin = static_cast<uint8_t*>(heap_caps_malloc(kUpBin, MALLOC_CAP_SPIRAM));
    if (!g_up.b64 || !g_up.bin) return upload_reply(req, false, "Brak pamięci.");
    if (esp_ota_begin(g_up.part, OTA_WITH_SEQUENTIAL_WRITES, &g_up.handle) != ESP_OK)
      return upload_reply(req, false, "Nie można rozpocząć zapisu firmware. Tuż po aktualizacji bramka potwierdza nowe firmware przez 90 s: spróbuj za 2 minuty.");
    g_up.active = true;
    ESP_LOGI(TAG, "aktualizacja z pliku: %u B do partycji %s", (unsigned)g_up.size, g_up.part->label);
    return upload_reply(req, true, "ok");
  }
  if (!g_up.active || g_up.import) return upload_reply(req, false, "Wysyłanie nie zostało rozpoczęte (odśwież stronę i spróbuj ponownie).");
  if (strcmp(action, "upchunk") == 0) {
    size_t len = 0;
    if (const char* e = upload_take_chunk(post, &len)) return upload_reply(req, false, e);
    if (g_up.written == 0) {
      // Nagłówek obrazu (24 B) + nagłówek segmentu (8 B), potem opis aplikacji. Pełny obraz (z bootloaderem) go tu nie ma.
      const esp_app_desc_t* desc = reinterpret_cast<const esp_app_desc_t*>(g_up.bin + 32);
      if (len < 32 + sizeof(esp_app_desc_t) || g_up.bin[0] != 0xE9 || desc->magic_word != ESP_APP_DESC_MAGIC_WORD)
        return upload_reply(req, false, "To nie jest plik aplikacji bramki. Wybierz gateway-esp32s3-app.bin (nie pełny obraz gateway-esp32s3.bin).");
      if (strncmp(desc->project_name, esp_app_get_description()->project_name, sizeof(desc->project_name)) != 0)
        return upload_reply(req, false, "To firmware innego projektu.");
    }
    if (g_up.written + len > g_up.size) return upload_reply(req, false, "Plik dłuższy niż zapowiedziany.");
    if (esp_ota_write(g_up.handle, g_up.bin, len) != ESP_OK) return upload_reply(req, false, "Błąd zapisu firmware.");
    g_up.written += len;
    return upload_reply(req, true, "ok");
  }
  // upend
  if (g_up.written != g_up.size) return upload_reply(req, false, "Plik niekompletny.");
  const esp_err_t err = esp_ota_end(g_up.handle);
  g_up.active = false;  // uchwyt zwolniony przez esp_ota_end, także przy błędzie
  if (err != ESP_OK) return upload_reply(req, false, "Plik nie przeszedł weryfikacji (uszkodzony obraz). Dotychczasowe firmware zostaje.");
  if (esp_ota_set_boot_partition(g_up.part) != ESP_OK) return upload_reply(req, false, "Nie można ustawić partycji startowej.");
  upload_abort();
  ota_set(2, "Firmware z pliku zapisany. Bramka restartuje się za chwilę.");
  schedule_restart(3000);
  return upload_reply(req, true, "Firmware zapisany. Bramka restartuje się; strona odświeży się sama.");
}

// ---- kopia zapasowa (/kopia) -------------------------------------------------------------------------------------------------

// Import jest dozwolony tylko na bramce bez sieci Thread i bez urządzeń: odtworzenie kasuje całą konfigurację.
static const char* import_blocked() {
  if (thread_active()) return "bramka ma już utworzoną sieć Thread";
  uint64_t spare[1];
  if (registry_count() > 0 || group_count() > 0 || remote_count() > 0 || spare_list(spare, 1) > 0) return "bramka ma już sparowane urządzenia";
  return nullptr;
}

static char g_backup_msg[200] = {};  // wynik czyszczenia do stanu początkowego, pokazywany raz

// Przygotowanie czyszczenia (eksport wybranych wpisów NVS, SHA-256, zapis do poczekalni) w osobnym zadaniu: stos serwera
// WWW ma mały zapas. Serwer czeka na wynik.
namespace {
struct ResetJob {
  TaskHandle_t waiter;
  const char* err;
};
}  // namespace

static void reset_task(void* arg) {
  ResetJob* job = static_cast<ResetJob*>(arg);
  job->err = backup_stage_reset();
  xTaskNotifyGive(job->waiter);
  vTaskDelete(nullptr);
}

static const char* stage_reset_in_task() {
  static ResetJob job;
  job.waiter = xTaskGetCurrentTaskHandle();
  job.err = "Nie wyczyszczono: brak pamięci na zadanie.";
  ulTaskNotifyTake(pdTRUE, 0);
  if (xTaskCreate(reset_task, "m2s_reset", 6144, &job, 5, nullptr) != pdPASS) return job.err;
  if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20000)) == 0) return "Nie wyczyszczono: przygotowanie trwało za długo.";
  return job.err;
}

static bool backup_chunk(void* ctx, const uint8_t* data, size_t len) {
  return httpd_resp_send_chunk(static_cast<httpd_req_t*>(ctx), reinterpret_cast<const char*>(data), len) == ESP_OK;
}

static esp_err_t backup_file_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/octet-stream");
  // Data pobrania w nazwie pliku: z przeglądarki (?d=RRRR-MM-DD, czas lokalny użytkownika), a bez niej z zegara bramki (UTC), o ile jest ustawiony.
  char date[12] = "", q[24] = "", disp[80];
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && httpd_query_key_value(q, "d", date, sizeof(date)) == ESP_OK) {
    bool ok = strlen(date) == 10;
    for (int i = 0; ok && i < 10; i++) ok = (i == 4 || i == 7) ? date[i] == '-' : (date[i] >= '0' && date[i] <= '9');
    if (!ok) date[0] = 0;
  } else {
    date[0] = 0;
  }
  if (!date[0]) {
    const time_t t = time(nullptr);
    struct tm tm = {};
    if (t >= 1700000000 && localtime_r(&t, &tm)) strftime(date, sizeof(date), "%Y-%m-%d", &tm);
  }
  snprintf(disp, sizeof(disp), "attachment; filename=\"matter2supla-kopia%s%s.m2s\"", date[0] ? "-" : "", date);
  httpd_resp_set_hdr(req, "Content-Disposition", disp);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  // Przerwany eksport zamyka połączenie bez końcowej sumy, więc takiego pliku import nie przyjmie.
  if (!backup_export(backup_chunk, req)) return ESP_FAIL;
  return httpd_resp_send_chunk(req, nullptr, 0);
}

static esp_err_t backup_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "kopia zapasowa", "/kopia");
  if (g_backup_msg[0]) {
    send(req, "<div class=box><p class=err>");
    send_escaped(req, g_backup_msg);
    send(req, "</p></div>");
    g_backup_msg[0] = 0;
  }
  if (backup_was_reset()) {
    send(req, "<div class=box><p class=ok>Przy tym starcie bramka wróciła do stanu początkowego (zachowane Wi-Fi i hasło panelu). "
              "Możesz teraz odtworzyć kopię zapasową.</p></div>");
  } else if (backup_restored() != 0) {
    char msg[120];
    if (backup_restored() > 0) {
      snprintf(msg, sizeof(msg), "<div class=box><p class=ok>Przy tym starcie odtworzono kopię zapasową (%d wpisów).</p></div>", backup_restored());
      send(req, msg);
    } else if (backup_restored() == kBackupSkipped) {
      send(req, "<div class=box><p class=err>Nie udało się przygotować odtwarzania. Przy tym starcie bramka nie zmieniła konfiguracji.</p></div>");
    } else {
      send(req, "<div class=box><p class=err>Odtworzenie kopii zapasowej przy tym starcie nie powiodło się, konfiguracja została wyczyszczona.");
      if (backup_identity_kept())
        send(req, " Konto SUPLA (GUID, AuthKey, e-mail, serwer) zostało zachowane: po ustawieniu Wi-Fi bramka połączy się z SUPLA Cloud "
                  "jako to samo urządzenie.");
      send(req, "</p></div>");
    }
  }
  send(req, "<div class=box><h2>Pobierz kopię</h2><p>Plik zawiera całą konfigurację bramki: sparowane urządzenia Matter, sieć Thread, "
            "ustawienia SUPLA i Wi-Fi, kanały, grupy, piloty, reguły i hasło panelu. Pobieraj ją po każdym parowaniu: urządzeń "
            "dodanych później w starszej kopii nie będzie.</p>"
            "<p><a class=b href=\"/kopia.m2s\" onclick=\"var d=new Date(),p=function(n){return (n<10?'0':'')+n};this.href='/kopia.m2s?d='+d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate())\">Pobierz kopię</a></p>"
            "<p class=muted><b>Plik nie jest zaszyfrowany</b>: zawiera hasło Wi-Fi oraz klucze sieci Thread, Matter i SUPLA. "
            "Przechowuj go jak hasło.</p></div><div class=box><h2>Odtwórz z kopii</h2>");
  const char* blocked = import_blocked();
  if (blocked) {
    send(req, "<p>Odtworzenie jest możliwe tylko na bramce bez sieci Thread i bez urządzeń, a ta ");
    send(req, blocked);
    send(req, ". Żeby odtworzyć kopię, przywróć bramkę do stanu początkowego (niżej) albo wgraj firmware ze strony wgrywania "
              "z opcją „Erase device”.</p></div>");
  } else {
    send(req, "<form onsubmit=\"return false\">");
    send_csrf(req);
    send(req,
         "<p>Plik kopii (<b>.m2s</b>)<input type=file id=upf accept=\".m2s\"></p>"
         "<button type=button id=upb>Wyślij plik i odtwórz</button></form>"
         "<p id=ups class=muted>Bramka zastąpi całą swoją konfigurację zawartością kopii i uruchomi się ponownie. Po odtworzeniu "
         "obowiązuje hasło panelu z kopii, a bramka łączy się z siecią Wi-Fi zapisaną w kopii.</p>"
         "<p class=muted>Bramka, z której pochodzi kopia, nie może działać jednocześnie z tą: miałyby tę samą tożsamość w Matter, "
         "Thread i SUPLA.</p></div>"
         "<script>(function(){var f=document.getElementById('upf'),b=document.getElementById('upb'),s=document.getElementById('ups'),"
         "T=document.querySelector('input[name=csrf]').value;"
         "function post(o){var p='csrf='+T;for(var k in o)p+='&'+k+'='+o[k];return fetch('/kopia',{method:'POST',"
         "headers:{'Content-Type':'application/x-www-form-urlencoded'},body:p}).then(function(r){return r.text().then(function(t){"
         "if(!r.ok)throw new Error(t||('HTTP '+r.status));return t})})}"
         "b.onclick=function(){var x=f.files[0];if(!x){s.textContent='Wybierz plik.';return}"
         "if(!confirm('Zastąpić całą konfigurację bramki zawartością kopii?'))return;b.disabled=true;s.className='muted';"
         "x.arrayBuffer().then(function(ab){var u=new Uint8Array(ab),C=5400,o=0;"
         "function step(){if(o>=u.length)return post({action:'impend'}).then(function(t){s.className='ok';s.textContent=t});"
         "var e=Math.min(o+C,u.length),n='';for(var i=o;i<e;i++)n+=String.fromCharCode(u[i]);"
         "var d=btoa(n).replace(/\\+/g,'-').replace(/\\//g,'_').replace(/=/g,'');"
         "return post({action:'impchunk',off:o,d:d}).then(function(){o=e;"
         "s.textContent='Wysyłanie: '+Math.round(o/1024)+' z '+Math.round(u.length/1024)+' KB';return step()})}"
         "return post({action:'impbegin',size:u.length}).then(step)}).catch(function(e){s.className='err';"
         "s.textContent='Błąd: '+e.message;b.disabled=false})}})();</script>");
  }
  send(req, "<div class=box><h2>Stan początkowy</h2>"
            "<p>Usuwa całą konfigurację bramki: sieć Thread, sparowane urządzenia Matter, grupy, piloty, kanały, reguły, "
            "powiadomienia i konto SUPLA (bramka dostanie nowy GUID). Zostają Wi-Fi, hasło panelu i tryb anteny, więc po "
            "restarcie bramka jest pod tym samym adresem w sieci i przyjmie kopię zapasową.</p>"
            "<p class=err><b>Najpierw pobierz kopię</b> (wyżej). Urządzenia wrócą tylko z kopii, w której są; bez niej każde "
            "trzeba zresetować i sparować od nowa.</p>"
            "<form method=post onsubmit=\"return confirm('Usunąć całą konfigurację bramki poza Wi-Fi i hasłem panelu?')\">");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=reset>"
            "<p>Wpisz <b>RESET</b>, żeby potwierdzić: <input name=potw size=8 autocomplete=off required></p>"
            "<button type=submit>Przywróć bramkę do stanu początkowego</button></form></div>");
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

static esp_err_t backup_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char action[12] = {};
  post.getValue("action", action, sizeof(action));
  static char reason[120];
  if (strcmp(action, "reset") == 0) {
    char confirm[12] = {};
    post.getValue("potw", confirm, sizeof(confirm));
    const char* err = nullptr;
    if (strcmp(confirm, "RESET") != 0) err = "Nie wyczyszczono: wpisz słowo RESET wielkimi literami.";
    else if (g_ota_state == 1) err = "Nie wyczyszczono: trwa aktualizacja firmware.";
    if (!err) {
      upload_abort();  // porzucone wysyłanie pliku (poczekalnia to ta sama partycja)
      err = stage_reset_in_task();
    }
    if (err) {
      snprintf(g_backup_msg, sizeof(g_backup_msg), "%s", err);
      httpd_resp_set_status(req, "303 See Other");
      httpd_resp_set_hdr(req, "Location", "/kopia");
      return httpd_resp_send(req, nullptr, 0);
    }
    ESP_LOGW(TAG, "czyszczenie do stanu początkowego zlecone z panelu: restart");
    schedule_restart(3000);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    send_page_start(req, "stan początkowy", "/kopia", "<meta http-equiv=refresh content=\"45;url=/kopia\">");
    send(req, "<div class=box><p class=ok>Bramka uruchamia się ponownie i usuwa konfigurację (zostają Wi-Fi i hasło panelu). "
              "Za ok. 45 s ta strona otworzy się ponownie i będzie można odtworzyć kopię.</p></div></main></body></html>");
    return httpd_resp_sendstr_chunk(req, nullptr);
  }
  if (const char* blocked = import_blocked()) {
    snprintf(reason, sizeof(reason), "Odtworzenie niedostępne: %s.", blocked);
    return upload_reply(req, false, reason);
  }
  if (strcmp(action, "impbegin") == 0) {
    if (g_ota_state == 1) return upload_reply(req, false, "Trwa aktualizacja firmware.");
    upload_abort();  // porzucone wcześniejsze wysyłanie (także aktualizacji z pliku)
    char sz[16] = {};
    post.getValue("size", sz, sizeof(sz));
    g_up.size = strtoul(sz, nullptr, 10);
    if (const char* e = backup_stage_begin(g_up.size)) return upload_reply(req, false, e);
    g_up.b64 = static_cast<char*>(heap_caps_malloc(kUpB64, MALLOC_CAP_SPIRAM));
    g_up.bin = static_cast<uint8_t*>(heap_caps_malloc(kUpBin, MALLOC_CAP_SPIRAM));
    if (!g_up.b64 || !g_up.bin) return upload_reply(req, false, "Brak pamięci.");
    g_up.active = g_up.import = true;
    ESP_LOGI(TAG, "import kopii zapasowej: %u B", (unsigned)g_up.size);
    return upload_reply(req, true, "ok");
  }
  if (!g_up.active || !g_up.import) return upload_reply(req, false, "Wysyłanie nie zostało rozpoczęte (odśwież stronę i spróbuj ponownie).");
  if (strcmp(action, "impchunk") == 0) {
    size_t len = 0;
    if (const char* e = upload_take_chunk(post, &len)) return upload_reply(req, false, e);
    if (g_up.written + len > g_up.size) return upload_reply(req, false, "Plik dłuższy niż zapowiedziany.");
    if (const char* e = backup_stage_write(g_up.written, g_up.bin, len)) return upload_reply(req, false, e);
    g_up.written += len;
    return upload_reply(req, true, "ok");
  }
  if (strcmp(action, "impend") != 0) return upload_reply(req, false, "Nieznana akcja.");
  if (g_up.written != g_up.size) return upload_reply(req, false, "Plik niekompletny.");
  char version[kBackupVersionLen] = {};
  if (const char* e = backup_stage_verify(g_up.size, version)) return upload_reply(req, false, e);
  if (version_newer(version, current_version())) {
    snprintf(reason, sizeof(reason), "Kopia pochodzi z nowszego firmware (%s). Najpierw zaktualizuj bramkę.", version);
    return upload_reply(req, false, reason);
  }
  if (const char* e = backup_stage_commit(g_up.size)) return upload_reply(req, false, e);
  upload_abort();
  schedule_restart(3000);
  return upload_reply(req, true, "Kopia przyjęta. Bramka uruchamia się ponownie i odtwarza konfigurację; potem połącz się z nią pod adresem z sieci zapisanej w kopii.");
}

static esp_err_t ota_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char url[200] = {}, action[12] = {};
  post.getValue("url", url, sizeof(url));
  post.getValue("action", action, sizeof(action));
  if (strncmp(action, "up", 2) == 0) return upload_post(req, post, action);
  if (strcmp(action, "stats") == 0) {
    char en[4] = {};
    const bool on = post.getValue("en", en, sizeof(en)) && en[0] == '1';  // niezaznaczone pole nie jest wysyłane
    if (!stats_set_enabled(on)) snprintf(g_stats_msg, sizeof(g_stats_msg), "Nie zapisano ustawienia licznika.");
    else snprintf(g_stats_msg, sizeof(g_stats_msg), on ? "Licznik włączony." : "Licznik wyłączony, identyfikator skasowany.");
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/ota");
    return httpd_resp_send(req, nullptr, 0);
  }
  if (strcmp(action, "check") == 0) {
    if (!g_check_busy) xTaskCreate(check_task_once, "m2s_chk", 6144, nullptr, 4, nullptr);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/ota");
    return httpd_resp_send(req, nullptr, 0);
  }
  if (strcmp(action, "github") == 0 || url[0] == 0) snprintf(url, sizeof(url), "%s", OTA_DEFAULT_URL);
  if (g_ota_state == 1) {
    // trwa już pobieranie
  } else if (strncmp(url, "https://", 8) != 0) {
    ota_set(3, "Adres musi zaczynać się od https://");
  } else {
    snprintf(g_ota_url, sizeof(g_ota_url), "%s", url);
    ota_set(1, "Rozpoczynam pobieranie...");
    xTaskCreate(ota_task, "m2s_ota", 8192, nullptr, 5, nullptr);
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/ota");
  return httpd_resp_send(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------- /ota-urzadzenia
// Aktualizacje firmware urządzeń Matter przez dostawcę OTA (moduł ESP32-C5 albo ESP32-C6 z ota-provider/; logika w m2s_ota).

static char g_otad_msg[220] = {};
static bool g_otad_err = false;

static void otad_set(bool err, const char* text) {
  g_otad_err = err;
  snprintf(g_otad_msg, sizeof(g_otad_msg), "%s", text);
}

static void send_kb(char* b, size_t size, uint32_t bytes) {
  if (bytes == 0) snprintf(b, size, "?");
  else snprintf(b, size, "%lu KB", (unsigned long)((bytes + 1023) / 1024));
}

// Bufory strony w PSRAM (stos serwera WWW jest mały).
struct OtadScratch {
  char b[900];
  char esc[200];
  OtaProviderStatus prov;
  OtaJobStatus job;
  OtaDevice dev;
  OtaHistory hist[8];
  uint64_t nodes[96];
};

static void send_history(httpd_req_t* req, OtadScratch* x);

// Kod parowania z adresu strony (/ota-urzadzenia#kod=...): strona wgrywania odczytuje kod z konsoli modułu i otwiera ten adres w nowej
// karcie. Fragment po „#” przeglądarka zostawia u siebie (nie trafia do bramki ani do jej dzienników) i zachowuje go przy logowaniu
// (odpowiedź 401 i okno hasła nie zmieniają adresu). Skrypt usuwa fragment z paska adresu, a kod wpisuje do pola formularza tylko wtedy,
// gdy modułu jeszcze nie ma i kod ma format kodu ręcznego (11 albo 21 cyfr, z myślnikami albo spacjami) lub kodu QR (MT:...).
// Niczego nie paruje: nadal trzeba kliknąć „Sparuj dostawcę” (formularz z tokenem CSRF).
static const char kOtadCodeScript[] =
    "<script>(function(){var h=location.hash;if(h.indexOf('#kod=')!==0)return;"
    "try{history.replaceState(null,'',location.pathname+location.search)}catch(e){}"
    "var c='';try{c=decodeURIComponent(h.slice(5,100)).trim()}catch(e){}"
    "var d=c.replace(/[ -]/g,''),ok=c.length<=40&&(/^[0-9][0-9 -]*$/.test(c)&&(d.length==11||d.length==21)||/^MT:[0-9A-Z.-]{19,37}$/.test(c)),"
    "f=document.getElementById('pcode'),m=document.getElementById('pcodemsg');if(!m)return;"
    "if(!f){m.textContent='Moduł aktualizacji jest już sparowany z tą bramką: kod z adresu strony wgrywania pominięty.';}"
    "else if(!ok){m.className='err';m.textContent='Kod z adresu strony ma niepoprawny format: przepisz go ręcznie z konsoli modułu.';}"
    "else{if(!f.value)f.value=c;f.focus();m.className='ok';"
    "m.textContent='Kod wpisany z adresu strony wgrywania. Sprawdź, czy zgadza się z kodem na konsoli modułu, i kliknij „Sparuj dostawcę”.';}"
    "m.hidden=false;})()</script>";

static esp_err_t otad_get(httpd_req_t* req, void*) {
  auto* x = static_cast<OtadScratch*>(heap_caps_malloc(sizeof(OtadScratch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!x) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "brak pamieci");
  char* b = x->b;
  const size_t kB = sizeof(x->b);
  ota_provider_status(&x->prov);
  ota_job_status(&x->job);
  const PairStatus pst = pair_status();
  const bool pairing = pst.state == PairState::Running && strcmp(pair_profile(), "otaprovider") == 0;
  const bool refresh = pairing || x->job.state != kJobIdle || x->job.queued > 0 || ota_dcl_busy();
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "aktualizacje urządzeń", "/ota", refresh ? "<meta http-equiv=refresh content=5>" : nullptr);
  if (g_otad_msg[0]) {
    send(req, g_otad_err ? "<div class=box><p class=err>" : "<div class=box><p class=ok>");
    send_escaped(req, g_otad_msg);
    send(req, "</p></div>");
    g_otad_msg[0] = 0;  // komunikat pokazujemy raz
  }

  // --- dostawca
  const OtaProviderStatus& p = x->prov;
  send(req, "<div class=box><h2>Dostawca aktualizacji</h2>");
  if (pst.state != PairState::Idle && strcmp(pair_profile(), "otaprovider") == 0) {
    send(req, pst.state == PairState::Success ? "<p class=ok>" : pst.state == PairState::Failed ? "<p class=err>" : "<p>");
    send_escaped(req, pst.message);
    send(req, "</p>");
  }
  if (p.node == 0) {
    send(req, "<p>Brak dostawcy. Aktualizacje urządzeń Matter pobiera i wysyła osobny moduł <b>ESP32-C5</b> albo <b>ESP32-C6</b> z programem dostawcy "
              "Matter2Supla (wgrywany ze strony instalatora). Bramka tylko wskazuje go urządzeniu i pokazuje postęp.</p>"
              "<p>Dopiero po sparowaniu modułu bramka sprawdza dostępne wersje firmware urządzeń w rejestrze DCL (CSA) i pokazuje "
              "listę urządzeń z przyciskiem „Aktualizuj”. Bez modułu nie wysyła w tej sprawie żadnych zapytań poza sieć domową.</p>"
              "<p>Kod parowania dostawcy (11 cyfr) moduł wypisuje na konsoli co 30 s, dopóki nie jest sparowany. Najprościej odczytać go na "
              "stronie wgrywania (zakładka Debug): pokaże kod i otworzy tę stronę z kodem wpisanym w pole. Bramka przekaże modułowi przy "
              "parowaniu swoją sieć Wi-Fi.</p>"
              "<form method=post>");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=pairprov><p>Kod parowania dostawcy<input id=pcode name=code maxlength=40 inputmode=numeric "
              "autocomplete=off></p><p id=pcodemsg hidden></p><button>Sparuj dostawcę</button></form>"
              "<p class=muted>Dostawca ma testowy certyfikat urządzenia, którego nie ma w rejestrze DCL. Tylko przy tym przycisku bramka przyjmuje "
              "taki certyfikat, i to wyłącznie od urządzenia, które podaje się jako dostawca Matter2Supla (VID 0xFFF1, PID 0x8000). "
              "Zwykłe parowanie na stronie Urządzenia nadal go odrzuci.</p>");
  } else {
    static const char* const kAcl[] = {"jeszcze nie sprawdzone", "zapis w toku", "zapisane", "błąd"};
    char since[40];
    snprintf(since, sizeof(since), p.since_s >= 3600 ? "%lu h" : "%lu min", (unsigned long)(p.since_s >= 3600 ? p.since_s / 3600 : p.since_s / 60));
    snprintf(b, kB, "<p>Węzeł <b>%llu</b>: %s (od %s).<br>Uprawnienia urządzeń do pytania dostawcy (ACL): <b class=%s>%s</b>",
             (unsigned long long)p.node, p.online ? "<b class=ok>online</b>" : "<b class=err>offline</b>", since,
             p.acl == kAclOk ? "ok" : p.acl == kAclError ? "err" : "muted", kAcl[p.acl & 3]);
    send(req, b);
    if (p.acl_error[0]) {
      send(req, " (");
      send_escaped(req, p.acl_error);
      send(req, ")");
    }
    send(req, ".</p>");
    DevInfo d;
    if (p.software[0] || (devinfo_get(p.node, &d) && d.software[0])) {
      escape_to(x->esc, sizeof(x->esc), p.software[0] ? p.software : d.software);
      snprintf(b, kB, "<p class=muted>Program dostawcy: %s.</p>", x->esc);
      send(req, b);
    }
    if (!p.online)
      send(req, "<p class=err>Dostawca nie odpowiada. Sprawdź zasilanie modułu i zasięg Wi-Fi; bramka łączy się z nim co 30 s.</p>");
    send(req, "<p class=muted>Plik aktualizacji musi zmieścić się w pamięci modułu: XIAO ESP32-C6 do 1600 KB, ESP32-C6-DevKitC-1 i ESP32-C5 do 3392 KB. "
              "Bramka nie wie, jaką płytkę ma dostawca; za duży plik dostawca odrzuci (opis na jego konsoli: <code>otap status</code>).</p>"
              "<form method=post onsubmit=\"return confirm('Odłączyć dostawcę? Bramka usunie z modułu swoją sieć Matter; ponowne użycie wymaga "
              "parowania.')\">");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=unprov><button class=s2>Odłącz dostawcę</button></form><p id=pcodemsg class=muted hidden></p>");
  }
  send(req, kOtadCodeScript);
  send(req, "</div>");

  // --- bieżąca aktualizacja
  const OtaJobStatus& j = x->job;
  if (j.state != kJobIdle || j.queued > 0) {
    send(req, "<div class=box><h2>Bieżąca aktualizacja</h2>");
    if (j.state != kJobIdle) {
      escape_to(x->esc, sizeof(x->esc), j.name);
      char from[24], to[24], prog[24] = "";
      ota_version_text(j.from, nullptr, from, sizeof(from));
      if (j.target) ota_version_text(j.target, nullptr, to, sizeof(to));
      else snprintf(to, sizeof(to), "?");
      if (j.progress >= 0) snprintf(prog, sizeof(prog), ", %d%%", j.progress);
      snprintf(b, kB, "<p><b>%s</b> (węzeł %llu): wersja %s &rarr; %s.<br>Stan urządzenia: <b>%s%s</b>, trwa %lu min %lu s.</p>", x->esc,
               (unsigned long long)j.node, from, to, ota_update_state_name(j.update_state), prog, (unsigned long)(j.elapsed_s / 60),
               (unsigned long)(j.elapsed_s % 60));
      send(req, b);
      if (j.progress >= 0) {
        snprintf(b, kB, "<progress max=100 value=%d style=\"width:100%%\"></progress>", j.progress);
        send(req, b);
      }
      send(req, "<p>");
      send_escaped(req, j.message);
      send(req, "</p>");
      snprintf(b, kB, "<p class=muted>Próba %d z %d.", j.attempt, j.attempts_max);
      send(req, b);
      if (j.prev_fail[0]) {
        send(req, " Poprzednia nieudana: ");
        send_escaped(req, j.prev_fail);
      }
      send(req, "</p>");
    }
    if (j.queued > 8) {
      snprintf(b, kB, "<p class=muted>W kolejce razem: %d (niżej pierwsze 8).</p>", j.queued);
      send(req, b);
    }
    for (int i = 0; i < j.queued && i < 8; i++) {
      int len = snprintf(b, kB, "<p class=muted>W kolejce: węzeł %llu", (unsigned long long)j.queue[i]);
      if (j.queue_attempt[i] > 1)
        len += snprintf(b + len, kB - len, " (ponowienie, próba %u z %d)", (unsigned)j.queue_attempt[i], j.attempts_max);
      if (j.queue_offline[i]) len += snprintf(b + len, kB - len, ": czeka, aż urządzenie będzie online (najwyżej 30 min)");
      else if (j.queue_wait_s[i]) len += snprintf(b + len, kB - len, ": rusza za %lu s", (unsigned long)j.queue_wait_s[i]);
      send(req, b);
      if (j.queue_prev_fail[i][0]) {
        send(req, ". Poprzednia próba nieudana: ");
        send_escaped(req, j.queue_prev_fail[i]);
      }
      send(req, "</p>");
    }
    send(req, "<form method=post>");
    send_csrf(req);
    snprintf(b, kB, "<input type=hidden name=action value=stop><button class=s2>Przerwij i wyczyść kolejkę</button></form>"
                    "<p class=muted>Strona odświeża się co 5 s. Limit jednej próby to 60 minut. Po przerwanym pobieraniu bramka sama ponawia "
                    "aktualizację (najwyżej %d prób, ponowienie na końcu kolejki). Urządzenie, które już pobiera plik, może dokończyć "
                    "aktualizację mimo przerwania w bramce.</p></div>", j.attempts_max);
    send(req, b);
  }

  // --- urządzenia (bez dostawcy: nic do aktualizowania i żadnych zapytań do DCL)
  if (p.node == 0) {
    send_history(req, x);
    heap_caps_free(x);
    send(req, "</main></body></html>");
    return httpd_resp_sendstr_chunk(req, nullptr);
  }
  send(req, "<div class=box><h2>Urządzenia</h2>");
  const uint32_t age = ota_dcl_age_s();
  if (ota_dcl_busy()) send(req, "<p>Sprawdzam dostępne wersje w rejestrze DCL...</p>");
  else if (age == UINT32_MAX)
    send(req, "<p>Dostępnych wersji jeszcze nie sprawdzano (bramka robi to zaraz po sparowaniu dostawcy, potem raz na dobę, po restarcie "
              "pierwszy raz ok. 10 min po starcie).</p>");
  else {
    snprintf(b, kB, "<p>Dostępne wersje sprawdzone w rejestrze DCL %lu h %lu min temu.</p>", (unsigned long)(age / 3600), (unsigned long)(age / 60 % 60));
    send(req, b);
  }
  send(req, "<form method=post>");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=check><button>Sprawdź dostępne wersje</button></form>"
            "<table><tr><th>Urządzenie</th><th>Wersja</th><th>Dostępna</th><th></th></tr>");
  const bool ready = p.node != 0 && p.online && p.acl == kAclOk;
  const int n = ota_nodes(x->nodes, 96);
  for (int i = 0; i < n; i++) {
    OtaDevice& d = x->dev;
    ota_device(x->nodes[i], &d);
    escape_to(x->esc, sizeof(x->esc), d.name);
    char cur[80];
    if (d.current[0]) {
      char e[48];
      escape_to(e, sizeof(e), d.current);
      snprintf(cur, sizeof(cur), "%s", e);
    } else {
      snprintf(cur, sizeof(cur), "?");
    }
    char avail[160] = "";
    switch (d.state) {
      case kDevAvailable: {
        char kb[16];
        send_kb(kb, sizeof(kb), d.avail_size);
        snprintf(avail, sizeof(avail), "<b class=ok>%s</b><br><small>plik %s</small>", d.avail_str[0] ? d.avail_str : "?", kb);
        break;
      }
      case kDevUpToDate: snprintf(avail, sizeof(avail), "aktualna"); break;
      case kDevNoFiles:
        snprintf(avail, sizeof(avail), "<small>%s%s%sproducent nie udostępnia pliku w DCL</small>", d.newest_str[0] ? "najnowsza " : "", d.newest_str,
                 d.newest_str[0] ? ", " : "");
        break;
      case kDevNotChecked: snprintf(avail, sizeof(avail), "<small>nie sprawdzano</small>"); break;
      case kDevDclMissing: snprintf(avail, sizeof(avail), "<small>producent nie publikuje modelu w DCL</small>"); break;
      case kDevDclError: snprintf(avail, sizeof(avail), "<small class=err>błąd zapytania do DCL</small>"); break;
      case kDevNoRequestor: snprintf(avail, sizeof(avail), "<small>bez aktualizacji przez Matter (brak OTA Requestor)</small>"); break;
      case kDevUnknownList: snprintf(avail, sizeof(avail), "<small>urządzenie jeszcze nie odpowiedziało</small>"); break;
      default: snprintf(avail, sizeof(avail), "<small>brak danych</small>"); break;
    }
    char extra[120] = "";
    if (d.lit && d.battery >= 0 && d.battery <= 30)
      snprintf(extra, sizeof(extra), "<br><small class=warn>bateria %d%%: wymień przed aktualizacją</small>", d.battery);
    else if (d.lit)
      snprintf(extra, sizeof(extra), "<br><small>na baterii: po starcie naciśnij przycisk na urządzeniu</small>");
    const bool busy = (j.state != kJobIdle && j.node == d.node);
    const bool queued = !busy && ota_is_queued(d.node);
    const bool can = d.state == kDevAvailable || d.state == kDevNotChecked || d.state == kDevDclError || d.state == kDevNoFiles;
    char num[16] = "";
    if (d.has_version) snprintf(num, sizeof(num), "%lu", (unsigned long)d.version);
    if (d.state == kDevNoInfo) snprintf(x->esc, sizeof(x->esc), "(bez opisu)");
    // Pole wyboru do aktualizacji zbiorczej: tylko urządzenia z dostępną wersją, które nie są w trakcie ani w kolejce.
    char ck[120] = "";
    if (ready && d.state == kDevAvailable && !busy && !queued)
      snprintf(ck, sizeof(ck), "<input type=checkbox class=ck value=%llu data-m=\"%u:%u\" title=\"do aktualizacji zbiorczej\">",
               (unsigned long long)d.node, (unsigned)d.vid, (unsigned)d.pid);
    snprintf(b, kB, "<tr><td>%s%s<br><small>węzeł %llu</small>%s</td><td>%s<br><small>%s</small></td><td>%s</td><td>", ck, x->esc,
             (unsigned long long)d.node, extra, cur, num, avail);
    send(req, b);
    if (busy) {
      send(req, "<small>trwa</small>");
    } else if (queued) {
      send(req, "<small>w kolejce</small>");
    } else if (can) {
      send(req, "<form method=post>");
      send_csrf(req);
      snprintf(b, kB, "<input type=hidden name=action value=start><input type=hidden name=node value=%llu><button class=%s%s>Aktualizuj</button></form>",
               (unsigned long long)d.node, d.state == kDevAvailable ? "s" : "\"s s2\"", ready ? "" : " title=\"brak gotowego dostawcy\"");
      send(req, b);
    }
    send(req, "</td></tr>");
  }
  send(req, "</table>" "<div id=blk hidden><p><b>Aktualizacja zbiorcza.</b> Zaznacz urządzenia w tabeli albo cały typ przyciskiem:</p><p id=blt></p><form method=post onsubmit=\"try{sessionStorage.removeItem('m2sOtaSel')}catch(e){}\">");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=bulk><input type=hidden name=nodes id=bln><button id=blb disabled>Aktualizuj zaznaczone</button></form></div><script>(function(){var c=[].slice.call(document.querySelectorAll('input.ck'));if(!c.length)return;var K='m2sOtaSel',B=document.getElementById('blb'),T=document.getElementById('blt'),s=[];document.getElementById('blk').hidden=false;try{s=(sessionStorage.getItem(K)||'').split(',')}catch(e){}c.forEach(function(x){if(s.indexOf(x.value)>=0)x.checked=true});function up(){var v=c.filter(function(x){return x.checked}).map(function(x){return x.value});document.getElementById('bln').value=v.join(',');B.disabled=!v.length;B.textContent='Aktualizuj zaznaczone ('+v.length+')';try{sessionStorage.setItem(K,v.join(','))}catch(e){}}function btn(t,f){var b=document.createElement('button');b.type='button';b.className='s s2';b.textContent=t;b.onclick=function(){f();up()};T.appendChild(b);T.appendChild(document.createTextNode(' '))}var m={},o=[];c.forEach(function(x){var k=x.getAttribute('data-m');if(!m[k]){m[k]=[];o.push(k)}m[k].push(x)});o.forEach(function(k){var g=m[k];btn((g[0].nextSibling?g[0].nextSibling.textContent:k)+' ('+g.length+')',function(){var a=g.every(function(x){return x.checked});g.forEach(function(x){x.checked=!a})})});btn('Wszystkie',function(){c.forEach(function(x){x.checked=true})});btn('Odznacz',function(){c.forEach(function(x){x.checked=false})});c.forEach(function(x){x.onchange=up});up()})();</script>");
  send(req, "<p class=muted>Wersja: nazwa z urządzenia, pod nią numer (SoftwareVersion). Dostępna: najnowsza wersja z rejestru DCL "
            "(CSA), którą producent udostępnia do pobrania i która pasuje do obecnej wersji urządzenia. Gdy rejestr nie podaje pliku, "
            "„Aktualizuj” zostaje: dostawca zapyta DCL ponownie i odpowie urządzeniu, że nie ma aktualizacji. Naraz trwa jedna aktualizacja, "
            "kolejne czekają w kolejce (do 32). Kolejka bierze najpierw urządzenia tego samego typu co poprzednie: dostawca trzyma jeden "
            "plik naraz i kolejne urządzenie tego typu dostaje go od razu, bez ponownego pobierania z internetu.</p></div>");

  send_history(req, x);
  heap_caps_free(x);
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

// Wyniki aktualizacji od startu bramki.
static void send_history(httpd_req_t* req, OtadScratch* x) {
  char* b = x->b;
  const size_t kB = sizeof(x->b);
  const int hn = ota_history(x->hist, 8);
  if (hn > 0) {
    send(req, "<div class=box><h2>Ostatnie aktualizacje</h2><table>");
    for (int i = 0; i < hn; i++) {
      const OtaHistory& h = x->hist[i];
      escape_to(x->esc, sizeof(x->esc), h.name);
      char tries[24] = "";
      if (h.attempts > 1) snprintf(tries, sizeof(tries), ", prób: %u", (unsigned)h.attempts);
      snprintf(b, kB, "<tr><td>%s<br><small>węzeł %llu, %lu min temu, trwała %lu min%s</small></td><td class=%s>", x->esc, (unsigned long long)h.node,
               (unsigned long)(h.ago_s / 60), (unsigned long)(h.took_s / 60), tries, h.ok ? "ok" : "err");
      send(req, b);
      send_escaped(req, h.message);
      send(req, "</td></tr>");
    }
    send(req, "</table><p class=muted>Historia jest tylko w pamięci RAM: znika po restarcie bramki.</p></div>");
  }
}

static esp_err_t otad_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char action[12] = {}, value[48] = {};
  post.getValue("action", action, sizeof(action));
  if (strcmp(action, "pairprov") == 0) {
    post.getValue("code", value, sizeof(value));
    // Kod ręczny bywa wpisywany z myślnikami i spacjami.
    char code[48];
    size_t n = 0;
    for (const char* c = value; *c && n < sizeof(code) - 1; c++)
      if (*c != '-' && *c != ' ') code[n++] = *c;
    code[n] = 0;
    if (pair_start(code, "otaprovider") == ESP_OK) otad_set(false, "Parowanie dostawcy w toku (do 2 minut). Moduł musi być blisko bramki (Bluetooth).");
    else otad_set(true, pair_status().message);
  } else if (strcmp(action, "unprov") == 0) {
    if (ota_provider_node() == 0) otad_set(true, "Brak dostawcy.");
    else if (ota_provider_forget()) otad_set(false, "Dostawca odłączony. Jeśli moduł był online, bramka usunęła z niego swoją sieć Matter.");
    else otad_set(true, "Trwa aktualizacja: najpierw ją przerwij.");
  } else if (strcmp(action, "check") == 0) {
    if (ota_provider_node() == 0) otad_set(true, "Najpierw sparuj moduł aktualizacji (dostawcę OTA). Bez niego bramka nie sprawdza wersji w rejestrze DCL.");
    else if (ota_dcl_check_async()) otad_set(false, "Sprawdzam dostępne wersje (zwykle kilkanaście sekund).");
    else otad_set(true, "Sprawdzanie już trwa.");
  } else if (strcmp(action, "start") == 0) {
    post.getValue("node", value, sizeof(value));
    char msg[200];
    const int r = ota_request_start(strtoull(value, nullptr, 10), msg, sizeof(msg));
    otad_set(r != 0, msg);
  } else if (strcmp(action, "bulk") == 0) {
    char* list = static_cast<char*>(heap_caps_calloc(1, 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (list == nullptr) {
      otad_set(true, "Brak pamięci.");
    } else {
      post.getValue("nodes", list, 1024);
      uint64_t nodes[32];
      int n = 0;
      for (char* c = list; *c && n < 32;) {
        char* end = nullptr;
        const uint64_t v = strtoull(c, &end, 10);
        if (end == c) break;
        if (v != 0) nodes[n++] = v;
        c = *end == ',' ? end + 1 : end;
        if (*end != ',' ) break;
      }
      heap_caps_free(list);
      char msg[220];
      const int ok = ota_request_bulk(nodes, n, msg, sizeof(msg));
      otad_set(ok == 0, msg);
    }
  } else if (strcmp(action, "stop") == 0) {
    if (!ota_request_stop()) otad_set(true, "Żadna aktualizacja nie trwa.");
    else otad_set(false, "Aktualizacja przerwana, kolejka wyczyszczona.");
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/ota-urzadzenia");
  return httpd_resp_send(req, nullptr, 0);
}

// -------------------------------------------------------------------------------------------------------------- /haslo

static char g_pw_message[100] = {};

static esp_err_t haslo_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "hasło panelu", "/haslo", nullptr, auth_has_password());
  send(req, "<div class=box>");
  if (!auth_has_password()) {
    send(req, "<p>Panel nie ma jeszcze hasła. Ustaw je, żeby z niego korzystać. Logowanie: użytkownik <b>admin</b> i to hasło.</p>");
  } else {
    send(req, "<p>Zmiana hasła panelu (użytkownik <b>admin</b>).</p>");
  }
  if (g_pw_message[0]) {
    send(req, "<p class=err>");
    send_escaped(req, g_pw_message);
    send(req, "</p>");
    g_pw_message[0] = 0;
  }
  send(req, "<form method=post>");
  send_csrf(req);
  send(req,
       "<p>Nowe hasło (min. 8 znaków)<input type=password name=pw1 maxlength=64 autocomplete=new-password></p>"
       "<p>Powtórz hasło<input type=password name=pw2 maxlength=64 autocomplete=new-password></p>"
       "<button>Zapisz hasło</button></form>"
       "<p class=muted>Panel działa po HTTP (bez szyfrowania), więc hasło chroni przed przypadkowym użyciem w sieci domowej, "
       "ale nie przed podsłuchem. Zapomniane hasło kasuje konsola USB: <code>matter esp m2s passwd -</code>.</p></div>");
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

static esp_err_t haslo_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char p1[72] = {}, p2[72] = {};
  post.getValue("pw1", p1, sizeof(p1));
  post.getValue("pw2", p2, sizeof(p2));
  const char* where = "/haslo";
  if (strcmp(p1, p2) != 0) {
    snprintf(g_pw_message, sizeof(g_pw_message), "Hasła się różnią.");
  } else if (strlen(p1) < 8) {
    snprintf(g_pw_message, sizeof(g_pw_message), "Hasło musi mieć co najmniej 8 znaków.");
  } else if (!auth_set_password(p1)) {
    snprintf(g_pw_message, sizeof(g_pw_message), "Nie udało się zapisać hasła.");
  } else {
    where = "/matter";
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", where);
  return httpd_resp_send(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------------ /akcje
// Akcje lokalne: gest pilota -> kanał bramki + akcja. Działają w bramce (bez serwera SUPLA) i od razu po zapisie.

// Listy wyboru wypełnia skrypt: kanały z ukrytej listy wzorcowej (#chl), akcje według rodzaju wybranego kanału (przekaźnik: tylko
// włącz/wyłącz/przełącz, przełącznik wirtualny bez „lokalizuj”, ściemniacz wirtualny do „jasność 100%”, żarówka wirtualna wszystko
// oprócz „lokalizuj”). Wartości zapisane w regułach są w atrybutach data-v. Bramka i tak sprawdza reguły przy zapisie.
static const char kActionsScript[] =
    "<script>(function(){var A=[[0,'brak',0],[1,'włącz',0],[2,'wyłącz',0],[3,'przełącz',0],[4,'jaśniej',1],[5,'ciemniej',1],[6,'jasność 100%',1],"
    "[7,'biel cieplej',1],[8,'biel zimniej',1],[9,'biel: następna',1],[10,'lokalizuj',0]],src=document.getElementById('chl');"
    "function acts(c,a,v){var o=c.options[c.selectedIndex],k=o?o.getAttribute('data-k'):'';a.innerHTML='';"
    "A.forEach(function(x){if((!k&&x[0])||(k=='r'&&x[2])||(k=='v'&&(x[2]||x[0]==10))||(k=='d'&&x[0]>6)||(k=='b'&&x[0]==10))return;var e=document.createElement('option');e.value=x[0];e.textContent=x[1];a.appendChild(e)});"
    "a.value=v;if(a.selectedIndex<0)a.value=0;}"
    "document.querySelectorAll('select.cd').forEach(function(c){c.innerHTML=src.innerHTML});"
    "document.querySelectorAll('select.c').forEach(function(c){c.innerHTML=src.innerHTML;c.value=c.getAttribute('data-v');if(c.selectedIndex<0)c.value=-1;"
    "var a=c.form.elements['a'+c.name.slice(1)];acts(c,a,a.getAttribute('data-v'));c.onchange=function(){acts(c,a,a.value)};});"
    "document.querySelectorAll('button.df').forEach(function(b){b.onclick=function(){var f=b.form,d=f.elements['def'],P=b.getAttribute('data-p').split(',');"
    "if(d.value<0)return;P.forEach(function(p,g){var c=f.elements['c'+g],a=f.elements['a'+g];c.value=d.value;acts(c,a,p);"
    "if(a.value!=p){c.value=-1;acts(c,a,0);}});f.dispatchEvent(new Event('change',{bubbles:true}));};});"
    "var E={l:['wykryto wodę','woda ustąpiła'],m:['wykryto ruch','ruch ustał'],c:['zamknięto','otwarto'],v:['włączono','wyłączono']},f=document.getElementById('ra');"
    "if(f){var s=f.elements['s'],e=f.elements['e'],c=f.elements['c'],a=f.elements['a'];"
    "var ev=function(){var o=s.options[s.selectedIndex],k=o?o.getAttribute('data-k'):'';e.innerHTML='';"
    "(E[k]||[]).forEach(function(t,i){var x=document.createElement('option');x.value=i+1;x.textContent=t;e.appendChild(x)})};"
    "s.onchange=ev;ev();acts(c,a,0);c.onchange=function(){acts(c,a,a.value)};}"
    "var g=document.getElementById('la');if(g){var gc=g.elements['c'],ga=g.elements['a'];acts(gc,ga,0);gc.onchange=function(){acts(gc,ga,ga.value)};}"
    "})();</script>";

// Opis kanału do list i reguł: „4: Łazienka - czujnik zalania” (nazwa lokalna już zabezpieczona dla HTML).
static void channel_label(int index, char* buf, size_t size) {
  const Entry* e = registry_get(index);
  if (!e) { snprintf(buf, size, "%d: (brak kanału)", index); return; }
  char esc[150] = {};
  escape_to(esc, sizeof(esc), channel_name(index));
  snprintf(buf, size, "%d: %s%s%s%s", index, esc, esc[0] ? " - " : "", kind_name(e->kind), (e->flags & kEntryDetached) ? " (odłączony)" : "");
}

// Opcje listy „tylko gdy”: każdy czujnik dwustanowy i kanał wirtualny w obu stanach (wspólne dla reguł czujników i progowych).
static void send_condition_options(httpd_req_t* req, char* b, size_t size) {
  send(req, "<option value=\"\">zawsze (bez warunku)</option>");
  for (int i = 0; i < registry_count(); i++) {
    if (!rule_source_allowed(i)) continue;
    char label[230];
    channel_label(i, label, sizeof(label));
    for (int st = 1; st >= 0; st--) {
      snprintf(b, size, "<option value=\"%d:%d\">tylko gdy %s: %s</option>", i, st, label, rule_state_name(registry_get(i)->kind, static_cast<uint8_t>(st)));
      send(req, b);
    }
  }
}

// Pole „przez N minut”: puste = 0 (od razu). false = to nie liczba albo poza zakresem 0..kLevelMaxMinutes.
static bool parse_minutes(const char* s, int* out) {
  *out = 0;
  if (!s[0]) return true;
  char* end = nullptr;
  const long v = strtol(s, &end, 10);
  if (end == s || *end || v < 0 || v > kLevelMaxMinutes) return false;
  *out = static_cast<int>(v);
  return true;
}

// ---- okna godzinowe reguł ----

// Bieżący czas bramki: przy oknach godzinowych użytkownik musi widzieć, czy zegar jest dobry.
static void send_clock_line(httpd_req_t* req, char* b, size_t size) {
  static const char* const kWd[7] = {"niedziela", "poniedziałek", "wtorek", "środa", "czwartek", "piątek", "sobota"};
  struct tm t = {};
  if (clock_local(&t))
    snprintf(b, size, "<p class=muted>Czas bramki: <b>%s %04d-%02d-%02d %d:%02d</b> (%s, źródło: %s). Okna godzinowe liczą się według tego zegara.</p>",
             kWd[t.tm_wday % 7], t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_isdst > 0 ? "czas letni" : "czas zimowy",
             clock_source() ? clock_source() : "?");
  else
    snprintf(b, size, "<p class=err>Zegar bramki nieustawiony: od włączenia bramka nie połączyła się z serwerem czasu (NTP) ani z serwerem "
                      "SUPLA. Reguły z oknem godzinowym nie działają, dopóki zegar się nie ustawi.</p>");
  send(req, b);
}

// Dopisek do reguły na liście: okno godzinowe i czy teraz obowiązuje. Pusty, gdy reguła nie ma okna.
static void window_note(bool has, const RuleWindow& w, char* out, size_t size) {
  out[0] = 0;
  if (!has) return;
  if (!window_valid(w)) {
    snprintf(out, size, "<br><span class=off>okno godzinowe uszkodzone: reguła nie zadziała, ustaw godziny ponownie</span>");
    return;
  }
  char desc[64];
  window_format(w, desc, sizeof(desc));
  const int now = window_allows_now(&w);
  snprintf(out, size, "<br>tylko w godzinach <b>%s</b> %s", desc,
           now == 1 ? "(teraz w oknie)" : (now == 0 ? "(teraz poza oknem)" : "<span class=off>(zegar bramki nieustawiony: reguła nie zadziała)</span>"));
}

// Pola okna godzinowego: od, do i dni tygodnia (bez okna: puste godziny, wszystkie dni).
static void send_window_fields(httpd_req_t* req, char* b, size_t size, bool has, const RuleWindow& w) {
  char from[8] = "", to[8] = "";
  if (has && window_valid(w) && !(w.from == 0 && w.to == 0)) {
    snprintf(from, sizeof(from), "%02u:%02u", w.from / 60u, w.from % 60u);
    snprintf(to, sizeof(to), "%02u:%02u", w.to / 60u, w.to % 60u);
  }
  snprintf(b, size, "<div class=row style=\"align-items:center\"><span style=\"white-space:nowrap\">w godzinach od</span>"
                    "<input type=time name=wf value=\"%s\" aria-label=\"okno godzinowe: od\"><span>do</span>"
                    "<input type=time name=wt value=\"%s\" aria-label=\"okno godzinowe: do\"></div><div>", from, to);
  send(req, b);
  static const char* const kDays[7] = {"pn", "wt", "śr", "cz", "pt", "sb", "nd"};
  const uint8_t days = has && window_valid(w) ? w.days : kWindowAllDays;
  for (int d = 0; d < 7; d++) {
    snprintf(b, size, "<label class=cb><input type=checkbox name=d%d value=1%s>%s</label>", d, (days >> d) & 1 ? " checked" : "", kDays[d]);
    send(req, b);
  }
  send(req, "</div>");
}

// Zwinięty formularz zmiany okna istniejącej reguły (action = rwin albo lwin). „Bez okna” usuwa okno.
static void send_window_form(httpd_req_t* req, char* b, size_t size, const char* action, int index, bool has, const RuleWindow& w) {
  send(req, has ? "<details><summary class=muted>zmień okno godzinowe</summary><form method=post>"
                : "<details><summary class=muted>dodaj okno godzinowe</summary><form method=post>");
  send_csrf(req);
  snprintf(b, size, "<input type=hidden name=action value=%s><input type=hidden name=r value=%d>", action, index);
  send(req, b);
  send_window_fields(req, b, size, has, w);
  send(req, has ? "<div class=row><button class=s>Zapisz godziny</button><button class=\"s s2\" name=wx value=1>Bez okna</button></div></form></details>"
                : "<div class=row><button class=s>Zapisz godziny</button></div></form></details>");
}

// Okno godzinowe z formularza: 0 = bez okna (puste godziny, wszystkie dni), 1 = okno w *out, -1 = błąd (podana tylko jedna godzina,
// zły zapis godziny, żaden dzień). Puste godziny i część dni = cała doba w te dni.
static int parse_window(const Supla::EspIdfWebServer::CustomPostRequest& post, RuleWindow* out) {
  char from[8] = {}, to[8] = {}, key[4], v[4];
  post.getValue("wf", from, sizeof(from));
  post.getValue("wt", to, sizeof(to));
  uint8_t days = 0;
  for (int d = 0; d < 7; d++) {
    snprintf(key, sizeof(key), "d%d", d);
    v[0] = 0;
    post.getValue(key, v, sizeof(v));
    if (v[0]) days |= static_cast<uint8_t>(1u << d);
  }
  if (!from[0] && !to[0] && days == kWindowAllDays) return 0;
  if (!days || !from[0] != !to[0]) return -1;
  *out = RuleWindow{};
  out->days = days;
  if (from[0] && (!window_parse_time(from, &out->from) || !window_parse_time(to, &out->to))) return -1;
  return 1;
}

// Sekcja reguł czujników: lista reguł z przyciskami i formularz nowej reguły.
static void send_sensor_rules(httpd_req_t* req) {
  send(req, "<div class=box id=cz><h3>Czujniki i kanały wirtualne</h3><p class=muted>Zmiana stanu czujnika zalania, ruchu albo otwarcia, albo "
            "włączenie lub wyłączenie kanału wirtualnego (przełącznika, ściemniacza, żarówki), może wykonać akcję na kanale bramki, np. wykryto "
            "wodę: wyłącz gniazdko. Akcję wykonuje sama bramka, bez serwera SUPLA i bez internetu. Reguła działa w chwili zmiany stanu; restart "
            "bramki niczego nie przełącza. Reguła może mieć warunek: zadziała tylko, gdy wskazany czujnik albo kanał wirtualny jest w wybranym "
            "stanie (np. ruch: włącz światło, tylko gdy „tryb nocny” włączony), i okno godzinowe: zadziała tylko w podanych godzinach "
            "(np. 22:00-6:00), opcjonalnie w wybrane dni tygodnia. Zdarzenie poza oknem jest pomijane. Kanały wirtualne dodaje się w zakładce "
            "<a href=\"/zaawansowane#wirt\">Zaawansowane</a>.</p>");
  static char b[1300];  // statyczny: mały stos serwera WWW
  static char win[200];
  send_clock_line(req, b, sizeof(b));
  for (int i = 0; i < rule_count(); i++) {
    SensorRule r;
    if (!rule_get(i, &r)) break;
    char src[230], dst[230], st[80] = "", cond[290] = "";
    channel_label(r.src, src, sizeof(src));
    channel_label(r.dst, dst, sizeof(dst));
    if (r.cond != 0) {
      char cl[230];
      const Entry* ce = registry_get(r.cond - 1);
      channel_label(r.cond - 1, cl, sizeof(cl));
      snprintf(cond, sizeof(cond), "<br>tylko gdy <b>%s</b>: %s", cl, rule_state_name(ce ? ce->kind : 0, r.cond_state));
    }
    const Entry* se = registry_get(r.src);
    uint32_t ago = 0;
    const bool on = (r.flags & kRuleEnabled) != 0;
    if (!on) snprintf(st, sizeof(st), "<span class=off>wyłączona</span>");
    else if (!rule_active(i)) snprintf(st, sizeof(st), "<span class=off>nieaktywna (kanał odłączony)</span>");
    else if (rule_pending(i)) snprintf(st, sizeof(st), "<span class=off>czeka na urządzenie (ponawianie)</span>");
    else if (!rule_last_fired(i, &ago)) snprintf(st, sizeof(st), "jeszcze nie zadziałała");
    else if (ago < 120) snprintf(st, sizeof(st), "ostatnio: %u s temu", (unsigned)ago);
    else snprintf(st, sizeof(st), "ostatnio: %u min temu", (unsigned)(ago / 60));
    RuleWindow w = {};
    const bool has_win = rule_window(i, &w);
    window_note(has_win, w, win, sizeof(win));
    snprintf(b, sizeof(b), "<div class=row style=\"align-items:center;flex-wrap:wrap;border-top:1px solid #eee;padding:6px 0\"><div style=\"flex:1 1 260px\">"
             "<b>%s</b>: %s &rarr; <b>%s</b>: %s%s",
             src, rule_event_name(se ? se->kind : 0, r.event), dst, action_name(r.action), cond);
    send(req, b);
    send(req, win);
    snprintf(b, sizeof(b), "<br><span class=muted>%s</span>", st);
    send(req, b);
    send_window_form(req, b, sizeof(b), "rwin", i, has_win, w);
    send(req, "</div>");
    static const char* const kAct[3] = {"rtest", "rtog", "rdel"};
    const char* const label[3] = {"Wykonaj", on ? "Wyłącz" : "Włącz", "Usuń"};
    for (int k = 0; k < 3; k++) {
      send(req, k == 2 ? "<form method=post style=\"margin:0\" onsubmit=\"return confirm('Usunąć tę regułę?')\">" : "<form method=post style=\"margin:0\">");
      send_csrf(req);
      snprintf(b, sizeof(b), "<input type=hidden name=action value=%s><input type=hidden name=r value=%d><button class=\"s%s\">%s</button></form>",
               kAct[k], i, k == 0 ? "" : " s2", label[k]);
      send(req, b);
    }
    send(req, "</div>");
  }
  bool any = false;
  for (int i = 0; i < registry_count(); i++) any = any || rule_source_allowed(i);
  if (!any) {
    send(req, "<p>Brak czujników zalania, ruchu ani otwarcia i brak kanałów wirtualnych. Sparuj czujnik w zakładce "
              "<a href=\"/matter\">Urządzenia</a> albo dodaj kanał wirtualny w zakładce <a href=\"/zaawansowane#wirt\">Zaawansowane</a>.</p></div>");
    return;
  }
  if (rule_count() >= kMaxSensorRules) {
    send(req, "<p class=muted>Osiągnięto limit reguł.</p></div>");
    return;
  }
  send(req, "<form method=post id=ra style=\"border-top:1px solid #eee;margin-top:6px;padding-top:6px\">");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=radd><b>Nowa reguła</b><div class=row><select name=s>");
  for (int i = 0; i < registry_count(); i++) {
    if (!rule_source_allowed(i)) continue;
    const uint8_t kind = registry_get(i)->kind;
    char label[230];
    channel_label(i, label, sizeof(label));
    snprintf(b, sizeof(b), "<option value=%d data-k=%s>%s</option>", i, kind == kKindLeak ? "l" : (kind == kKindMotion ? "m" : (is_virtual_kind(kind) ? "v" : "c")), label);
    send(req, b);
  }
  send(req, "</select><select name=e></select></div><div class=row><select class=cd name=c></select><select name=a></select></div>"
            "<div class=row><select name=w>");
  send_condition_options(req, b, sizeof(b));
  send(req, "</select></div><p class=muted style=\"margin:6px 0 0\">Okno godzinowe (puste godziny i wszystkie dni = zawsze; okno może "
            "przechodzić przez północ, np. od 22:00 do 6:00):</p>");
  send_window_fields(req, b, sizeof(b), false, RuleWindow{});
  send(req, "<button>Dodaj regułę</button></form></div>");
}

// Bufory sekcji progów w PSRAM (mały stos serwera WWW).
struct LevelScratch {
  char b[1500], src[230], dst[230], cl[230], cond[300], desc[120], st[200], win[200];
};

// Sekcja reguł progowych: pomiar kanału powyżej albo poniżej progu (opcjonalnie przez N minut) -> kanał i akcja.
static void send_level_rules(httpd_req_t* req) {
  send(req, "<div class=box id=pr><h3>Progi pomiarów</h3><p class=muted>Pomiar kanału (moc czynna, napięcie albo natężenie gniazdka z licznikiem, "
            "temperatura, wilgotność, CO2, pył PM2.5) powyżej albo poniżej progu może wykonać akcję na kanale bramki, np. moc powyżej 2000 W: "
            "wyłącz gniazdko. Z czasem trwania reguła działa dopiero, gdy wartość jest za progiem nieprzerwanie przez podaną liczbę minut "
            "(np. moc poniżej 5 W przez 3 min: pralka skończyła). Reguła działa przy przejściu przez próg; wartość z chwili startu bramki albo "
            "dodania reguły jest tylko punktem odniesienia. Brak pomiaru (urządzenie niedostępne) niczego nie wyzwala i zeruje odliczanie czasu. "
            "Reguła może mieć warunek i okno godzinowe jak reguły czujników; oba są sprawdzane w chwili, gdy reguła ma zadziałać (po upływie "
            "czasu trwania). Powiadomienie o progu ustawia się osobno, w zakładce <a href=\"/powiadomienia#rg\">Powiadomienia</a>.</p>");
  LevelScratch* x = static_cast<LevelScratch*>(heap_caps_malloc(sizeof(LevelScratch), MALLOC_CAP_SPIRAM));
  if (!x) {
    send(req, "<p class=err>Brak pamięci na wyświetlenie reguł.</p></div>");
    return;
  }
  char* const b = x->b;
  constexpr size_t kB = sizeof(x->b);
  send_clock_line(req, b, kB);
  for (int i = 0; i < level_rule_count(); i++) {
    LevelRule r;
    if (!level_rule_get(i, &r)) break;
    channel_label(r.src, x->src, sizeof(x->src));
    channel_label(r.dst, x->dst, sizeof(x->dst));
    level_describe(r.what, r.dir, r.level, r.minutes, x->desc, sizeof(x->desc));
    x->cond[0] = 0;
    if (r.cond != 0) {
      const Entry* ce = registry_get(r.cond - 1);
      channel_label(r.cond - 1, x->cl, sizeof(x->cl));
      snprintf(x->cond, sizeof(x->cond), "<br>tylko gdy <b>%s</b>: %s", x->cl, rule_state_name(ce ? ce->kind : 0, r.cond_state));
    }
    uint32_t ago = 0, left = 0;
    const bool on = (r.flags & kRuleEnabled) != 0;
    char* const st = x->st;
    constexpr size_t kSt = sizeof(x->st);
    if (!on) snprintf(st, kSt, "<span class=off>wyłączona</span>");
    else if (!level_rule_active(i)) snprintf(st, kSt, "<span class=off>nieaktywna (kanał odłączony)</span>");
    else if (level_rule_pending(i)) snprintf(st, kSt, "<span class=off>czeka na urządzenie (ponawianie)</span>");
    else if (level_rule_timing(i, &left)) snprintf(st, kSt, left < 120 ? "wartość za progiem, zadziała za %u s" : "wartość za progiem, zadziała za %u min", (unsigned)(left < 120 ? left : left / 60));
    else if (!level_rule_last_fired(i, &ago)) snprintf(st, kSt, "jeszcze nie zadziałała");
    else if (ago < 120) snprintf(st, kSt, "ostatnio: %u s temu", (unsigned)ago);
    else snprintf(st, kSt, "ostatnio: %u min temu", (unsigned)(ago / 60));
    int32_t v = 0;
    if (on && channel_measure(r.src, r.what, &v)) {
      char value[32];
      measure_format(v, r.what, value, sizeof(value));
      const size_t len = strlen(st);
      snprintf(st + len, kSt - len, ", teraz %s", value);
    }
    RuleWindow w = {};
    const bool has_win = level_rule_window(i, &w);
    window_note(has_win, w, x->win, sizeof(x->win));
    snprintf(b, kB, "<div class=row style=\"align-items:center;flex-wrap:wrap;border-top:1px solid #eee;padding:6px 0\"><div style=\"flex:1 1 260px\">"
             "<b>%s</b>: %s &rarr; <b>%s</b>: %s%s%s<br><span class=muted>%s</span>",
             x->src, x->desc, x->dst, action_name(r.action), x->cond, x->win, st);
    send(req, b);
    send_window_form(req, b, kB, "lwin", i, has_win, w);
    send(req, "</div>");
    static const char* const kAct[3] = {"ltest", "ltog", "ldel"};
    const char* const label[3] = {"Wykonaj", on ? "Wyłącz" : "Włącz", "Usuń"};
    for (int k = 0; k < 3; k++) {
      send(req, k == 2 ? "<form method=post style=\"margin:0\" onsubmit=\"return confirm('Usunąć tę regułę?')\">" : "<form method=post style=\"margin:0\">");
      send_csrf(req);
      snprintf(b, kB, "<input type=hidden name=action value=%s><input type=hidden name=r value=%d><button class=\"s%s\">%s</button></form>",
               kAct[k], i, k == 0 ? "" : " s2", label[k]);
      send(req, b);
    }
    send(req, "</div>");
  }
  bool any = false;
  for (int i = 0; i < registry_count(); i++) any = any || measure_source(i);
  if (!any) {
    send(req, "<p>Brak kanałów z pomiarem (gniazdko z licznikiem energii, czujnik temperatury, wilgotności, CO2 albo pyłu). Sparuj urządzenie w "
              "zakładce <a href=\"/matter\">Urządzenia</a>.</p></div>");
  } else if (level_rule_count() >= kMaxLevelRules) {
    send(req, "<p class=muted>Osiągnięto limit reguł.</p></div>");
  } else {
    send(req, "<form method=post id=la style=\"border-top:1px solid #eee;margin-top:6px;padding-top:6px\">");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=ladd><b>Nowa reguła progu</b><div class=row><select name=s>");
    for (int i = 0; i < registry_count(); i++) {
      for (const uint8_t w : kMeasures) {
        if (!measure_allowed(i, w)) continue;
        channel_label(i, x->src, sizeof(x->src));
        snprintf(b, kB, "<option value=\"%d:%u\">%s: %s (%s)</option>", i, (unsigned)w, x->src, measure_name(w), measure_unit(w));
        send(req, b);
      }
    }
    send(req, "</select><select name=d><option value=1>powyżej</option><option value=2>poniżej</option></select></div>"
              "<div class=\"row w\"><input name=lv inputmode=decimal required placeholder=\"próg, np. 5 albo 2000,5\">"
              "<input name=m inputmode=numeric placeholder=\"przez ile minut (puste = od razu)\" title=\"przez ile minut (puste = od razu)\"></div>"
              "<div class=row><select class=cd name=c></select><select name=a></select></div><div class=row><select name=w>");
    send_condition_options(req, b, kB);
    send(req, "</select></div><p class=muted style=\"margin:6px 0 0\">Okno godzinowe (puste godziny i wszystkie dni = zawsze):</p>");
    send_window_fields(req, b, kB, false, RuleWindow{});
    send(req, "<button>Dodaj regułę</button></form></div>");
  }
  heap_caps_free(x);
}

static esp_err_t actions_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "akcje lokalne", "/akcje");
  if (g_web_msg[0]) {
    send(req, strncmp(g_web_msg, "Nie ", 4) == 0 ? "<div class=box><p class=err>" : "<div class=box><p class=ok>");
    send_escaped(req, g_web_msg);
    send(req, "</p></div>");
    g_web_msg[0] = 0;
  }
  send(req, "<div class=box><h3>Piloty</h3><p class=muted>Każdy gest pilota może sterować wybranym kanałem bramki: światłem, grupą świateł, "
            "przekaźnikiem albo kanałem wirtualnym. Akcje wykonuje sama bramka, bez serwera SUPLA i bez internetu, a zapisane ustawienia działają od razu. Pilot nie ma "
            "własnego kanału w SUPLA. Przytrzymanie z akcją „jaśniej”, „ciemniej”, „biel cieplej” albo „biel zimniej” powtarza krok, dopóki "
            "trzymasz przycisk. Gdy przycisk ma akcję także na podwójne naciśnięcie, pojedyncze działa z krótkim opóźnieniem (pilot czeka na "
            "drugie naciśnięcie).</p>");
  if (remote_count() == 0)
    send(req, "<p>Brak pilotów. Sparuj pilota w zakładce <a href=\"/matter\">Urządzenia</a> (typ: rozpoznaj automatycznie).</p>");
  send(req, "</div>");

  // Lista wzorcowa kanałów, które mogą być celem akcji (kopiowana przez skrypt do każdej listy wyboru). Identyfikator inny niż #chs:
  // kMatterScript (też na tej stronie) co 10 s podmienia element #chs na tabelę kanałów z /matter.
  send(req, "<select id=chl hidden><option value=-1>- brak -</option>");
  for (int i = 0; i < registry_count(); i++) {
    const int cls = channel_action_class(i);
    if (cls == 0) continue;
    char b[320], esc[150] = {};
    escape_to(esc, sizeof(esc), channel_name(i));
    snprintf(b, sizeof(b), "<option value=%d data-k=%s>%d: %s%s%s</option>", i, cls == 2 ? "l" : (cls == 3 ? "v" : (cls == 4 ? "d" : (cls == 5 ? "b" : "r"))), i, esc, esc[0] ? " - " : "", kind_name(registry_get(i)->kind));
    send(req, b);
  }
  send(req, "</select>");

  for (int r = 0; r < remote_count(); r++) {
    const Remote* rem = remote_get(r);
    char b[700], esc[150] = {}, last[96] = "brak";
    escape_to(esc, sizeof(esc), rem->name);
    uint32_t ago = 0;
    const int lg = remote_last_gesture(r, &ago);
    if (lg >= 0) {
      char gn[64];
      remote_gesture_name(rem->type, lg, gn, sizeof(gn));
      if (ago < 120) snprintf(last, sizeof(last), "%s, %u s temu", gn, (unsigned)ago);
      else snprintf(last, sizeof(last), "%s, %u min temu", gn, (unsigned)(ago / 60));
    }
    char battery[24] = "nieznana";
    if (remote_battery(r) >= 0) snprintf(battery, sizeof(battery), "%d%%", remote_battery(r));
    // Nagłówek pilota z przyciskami „Lokalizuj” i „Usuń pilota” w jednej linii.
    snprintf(b, sizeof(b), "<div class=box id=p%d><div class=row style=\"align-items:center;flex-wrap:wrap\"><h3 style=\"flex:1;margin:14px 0\">Pilot %d%s%s</h3>"
             "<form method=post style=\"margin:0\">", r, r + 1, esc[0] ? ": " : "", esc);
    send(req, b);
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=identify><input type=hidden name=r value=%d><button class=s>Lokalizuj</button></form>"
             "<form method=post style=\"margin:0\" onsubmit=\"return confirm('Usunąć pilota %d z bramki? Akcje przepadną. Pilot nie jest rozparowywany: przed "
             "ponownym sparowaniem trzeba go zresetować.')\">", r, r + 1);
    send(req, b);
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=remove><input type=hidden name=r value=%d><button class=\"s s2\">Usuń pilota</button></form></div>", r);
    send(req, b);
    snprintf(b, sizeof(b), "<p class=muted>%s, węzeł %llu, %s, bateria: %s, ostatni gest: %s</p><form method=post class=nm>",
             rem->type == kRemoteDual ? "przycisk podwójny" : "pokrętło", (unsigned long long)rem->node,
             remote_online(r) ? "<span class=ok>połączony</span>" : "<span class=off>brak połączenia</span>", battery, last);
    send(req, b);
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=name><input type=hidden name=r value=%d>"
             "<input name=name maxlength=30 placeholder=\"nazwa pilota\" value=\"%s\"><button class=s>Zapisz nazwę</button></form>"
             "<form method=post>", r, esc);
    send(req, b);
    send_csrf(req);
    snprintf(b, sizeof(b), "<input type=hidden name=action value=rules><input type=hidden name=r value=%d>"
             "<table><tr><th>Gest</th><th>Kanał</th><th>Akcja</th></tr>", r);
    send(req, b);
    const int n = remote_gesture_count(rem->type);
    for (int g = 0; g < n; g++) {
      char gn[64];
      remote_gesture_name(rem->type, g, gn, sizeof(gn));
      snprintf(b, sizeof(b), "<tr><td>%s</td><td><select class=c name=c%d data-v=%d></select></td><td><select name=a%d data-v=%u></select></td></tr>",
               gn, g, rem->rule[g].channel, g, (unsigned)rem->rule[g].action);
      send(req, b);
    }
    // Układ domyślny: jeden kanał dla wszystkich gestów (przycisk: I włącza i rozjaśnia, O wyłącza i ściemnia, podwójnie zmienia biel).
    snprintf(b, sizeof(b), "</table><div class=row><select class=cd name=def></select><button type=button class=\"s s2 df\" data-p=\"%s\">Układ domyślny</button></div>"
             "<button>Zapisz akcje</button></form>",
             rem->type == kRemoteDual ? "1,8,4,2,7,5" : "4,5,3,9,2,4,5,3,9,2,4,5,3,9,2");
    send(req, b);
    // Kopiowanie akcji z innego pilota tego samego rodzaju (np. nowy pilot w miejsce zepsutego).
    bool same = false;
    for (int o = 0; o < remote_count(); o++)
      if (o != r && remote_get(o)->type == rem->type) same = true;
    if (same) {
      snprintf(b, sizeof(b), "<form method=post onsubmit=\"return confirm('Zastąpić akcje pilota %d akcjami wybranego pilota?')\">", r + 1);
      send(req, b);
      send_csrf(req);
      snprintf(b, sizeof(b), "<input type=hidden name=action value=copy><input type=hidden name=r value=%d>"
               "<p class=muted>Skopiuj akcje z innego pilota tego samego rodzaju, np. do nowego pilota w miejsce zepsutego. Obecne akcje tego "
               "pilota zostaną zastąpione; nazwa jest przenoszona, gdy ten pilot jej nie ma.</p><div class=row><select name=from>", r);
      send(req, b);
      for (int o = 0; o < remote_count(); o++) {
        const Remote* other = remote_get(o);
        if (o == r || other->type != rem->type) continue;
        char oesc[150] = {};
        escape_to(oesc, sizeof(oesc), other->name);
        snprintf(b, sizeof(b), "<option value=%d>Pilot %d%s%s (węzeł %llu)</option>", o, o + 1, oesc[0] ? ": " : "", oesc, (unsigned long long)other->node);
        send(req, b);
      }
      send(req, "</select><button class=\"s s2\">Skopiuj akcje</button></div></form>");
    }
    send(req, "</div>");
  }
  send_sensor_rules(req);
  send_level_rules(req);
  send(req, kActionsScript);
  // Zwijanie sekcji: kliknięcie w nagłówek albo przycisk. Domyślnie wszystko zwinięte; rozwinięte sekcje pamięta przeglądarka
  // (strona odświeża się sama), a sekcja wskazana w adresie (po zapisie) jest rozwijana.
  send(req, "<style>.box.cl>*:not(.hd){display:none}.box h3{cursor:pointer}.box>h3.hd{display:flex;align-items:center;gap:8px}"
            ".box>h3.hd>span{flex:1}</style>"
            "<script>(function(){var S;try{S=JSON.parse(localStorage.getItem('m2sAkcjeR')||'{}')}catch(e){S={}}"
            "var hs=location.hash.slice(1);"
            "document.querySelectorAll('main>.box').forEach(function(x,i){var h=x.querySelector('h3');if(!h)return;"
            "var k=x.id||('b'+i),hd=h.parentNode===x?h:h.parentNode,b=document.createElement('button');"
            "b.type='button';b.className='s s2';hd.classList.add('hd');"
            "if(hd===h){var t=document.createElement('span');while(h.firstChild)t.appendChild(h.firstChild);h.appendChild(t);h.appendChild(b)}"
            "else h.after(b);"
            "function set(c){x.classList.toggle('cl',c);b.textContent=c?'Rozwiń':'Zwiń'}"
            "function tg(e){e.stopPropagation();var c=!x.classList.contains('cl');set(c);if(c)delete S[k];else S[k]=1;"
            "try{localStorage.setItem('m2sAkcjeR',JSON.stringify(S))}catch(e){}}"
            "set(!(S[k]||(hs&&hs===x.id)));h.onclick=tg;b.onclick=tg})})();</script>");
  send(req, kMatterScript);
  send(req, "</main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

static esp_err_t actions_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char action[16] = {}, rv[8] = {};
  post.getValue("action", action, sizeof(action));
  post.getValue("r", rv, sizeof(rv));
  const int r = rv[0] ? atoi(rv) : -1;
  char location[24] = "/akcje";
  if (strcmp(action, "name") == 0) {
    char name[200] = {};
    if (!post.getValue("name", name, sizeof(name))) snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano nazwy pilota %d (za długa).", r + 1);
    else if (!remote_set_name(r, name)) snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano nazwy pilota %d.", r + 1);
    else snprintf(location, sizeof(location), "/akcje#p%d", r);
  } else if (strcmp(action, "rules") == 0) {
    const Remote* rem = remote_get(r);
    RemoteRule rules[kMaxRemoteRules];
    int set = 0;
    const int n = rem ? remote_gesture_count(rem->type) : 0;
    for (int g = 0; g < n; g++) {
      char key[8], c[8] = {}, a[8] = {};
      snprintf(key, sizeof(key), "c%d", g);
      post.getValue(key, c, sizeof(c));
      snprintf(key, sizeof(key), "a%d", g);
      post.getValue(key, a, sizeof(a));
      rules[g] = RemoteRule{static_cast<int8_t>(c[0] ? atoi(c) : -1), static_cast<uint8_t>(atoi(a))};
      if (rules[g].channel >= 0 && channel_action_allowed(rules[g].channel, rules[g].action)) set++;
    }
    if (rem && remote_set_rules(r, rules, n)) snprintf(g_web_msg, sizeof(g_web_msg), "Zapisano akcje pilota %d (gestów z akcją: %d). Działają od razu.", r + 1, set);
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano akcji pilota %d.", r + 1);
  } else if (strcmp(action, "identify") == 0) {
    // Pilot śpi i odbiera polecenie przy najbliższym kontakcie z siecią, więc sygnalizacja może zacząć się z opóźnieniem.
    const Remote* rem = remote_get(r);
    if (rem && matter_identify(rem->node, rem->eps[0], 10) == ESP_OK)
      snprintf(g_web_msg, sizeof(g_web_msg), "Wysłano lokalizację do pilota %d. Pilot śpi, więc może zareagować z opóźnieniem.", r + 1);
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie wysłano lokalizacji do pilota %d (brak połączenia).", r + 1);
    snprintf(location, sizeof(location), "/akcje#p%d", r);
  } else if (strcmp(action, "radd") == 0) {
    char s[8] = {}, e[8] = {}, c[8] = {}, a[8] = {}, w[12] = {};
    post.getValue("w", w, sizeof(w));
    const char* colon = strchr(w, ':');
    const int cond = (w[0] && colon) ? atoi(w) : -1;
    const uint8_t cond_state = colon ? static_cast<uint8_t>(atoi(colon + 1)) : 1;
    post.getValue("s", s, sizeof(s));
    post.getValue("e", e, sizeof(e));
    post.getValue("c", c, sizeof(c));
    post.getValue("a", a, sizeof(a));
    RuleWindow win;
    const int has_win = parse_window(post, &win);
    if (has_win < 0)
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano reguły: okno godzinowe wymaga obu godzin (od i do) i co najmniej jednego dnia.");
    else if (s[0] && c[0] && rule_add(atoi(s), static_cast<uint8_t>(atoi(e)), atoi(c), static_cast<uint8_t>(atoi(a)), cond, cond_state, has_win ? &win : nullptr) >= 0)
      snprintf(g_web_msg, sizeof(g_web_msg), has_win ? "Dodano regułę z oknem godzinowym. Działa od razu." : "Dodano regułę. Działa od razu.");
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano reguły: już istnieje, akcja nie pasuje do kanału albo warunek jest źródłem lub celem.");
    snprintf(location, sizeof(location), "/akcje#cz");
  } else if (strcmp(action, "rdel") == 0 || strcmp(action, "rtog") == 0 || strcmp(action, "rtest") == 0) {
    SensorRule rule;
    bool ok = rule_get(r, &rule);
    if (ok && action[1] == 'd') {
      ok = rule_remove(r);
      snprintf(g_web_msg, sizeof(g_web_msg), ok ? "Usunięto regułę czujnika." : "Nie usunięto reguły.");
    } else if (ok && action[2] == 'o') {
      const bool enable = !(rule.flags & kRuleEnabled);
      ok = rule_set_enabled(r, enable);
      snprintf(g_web_msg, sizeof(g_web_msg), !ok ? "Nie zapisano reguły." : (enable ? "Włączono regułę czujnika." : "Wyłączono regułę czujnika."));
    } else if (ok) {
      ok = rule_active(r) || (!(rule.flags & kRuleEnabled) && channel_action_allowed(rule.dst, rule.action));
      if (ok) rule_test(r);
      snprintf(g_web_msg, sizeof(g_web_msg), ok ? "Wykonano akcję reguły (próba)." : "Nie wykonano akcji: kanał reguły jest odłączony.");
    } else {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie znaleziono reguły.");
    }
    snprintf(location, sizeof(location), "/akcje#cz");
  } else if (strcmp(action, "ladd") == 0) {
    char s[16] = {}, d[4] = {}, lv[24] = {}, m[8] = {}, c[8] = {}, a[8] = {}, w[12] = {};
    post.getValue("w", w, sizeof(w));
    const char* colon = strchr(w, ':');
    const int cond = (w[0] && colon) ? atoi(w) : -1;
    const uint8_t cond_state = colon ? static_cast<uint8_t>(atoi(colon + 1)) : 1;
    post.getValue("s", s, sizeof(s));
    post.getValue("d", d, sizeof(d));
    post.getValue("lv", lv, sizeof(lv));
    post.getValue("m", m, sizeof(m));
    post.getValue("c", c, sizeof(c));
    post.getValue("a", a, sizeof(a));
    const char* what = strchr(s, ':');
    int32_t level = 0;
    int minutes = 0;
    RuleWindow win;
    const int has_win = parse_window(post, &win);
    const bool ok = what && c[0] && measure_parse(lv, &level) && parse_minutes(m, &minutes);
    if (has_win < 0)
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano reguły progu: okno godzinowe wymaga obu godzin (od i do) i co najmniej jednego dnia.");
    else if (ok && level_rule_add(atoi(s), atoi(what + 1), static_cast<uint8_t>(atoi(d)), level, minutes, atoi(c), static_cast<uint8_t>(atoi(a)), cond, cond_state,
                                  has_win ? &win : nullptr) >= 0)
      snprintf(g_web_msg, sizeof(g_web_msg), "Dodano regułę progu. Bieżąca wartość jest punktem odniesienia.");
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano reguły progu: sprawdź próg, czas (0-%d min), akcję i warunek; reguła nie może się powtarzać (limit %d).", kLevelMaxMinutes, kMaxLevelRules);
    snprintf(location, sizeof(location), "/akcje#pr");
  } else if (strcmp(action, "ldel") == 0 || strcmp(action, "ltog") == 0 || strcmp(action, "ltest") == 0) {
    LevelRule rule;
    bool ok = level_rule_get(r, &rule);
    if (ok && action[1] == 'd') {
      ok = level_rule_remove(r);
      snprintf(g_web_msg, sizeof(g_web_msg), ok ? "Usunięto regułę progu." : "Nie usunięto reguły.");
    } else if (ok && action[2] == 'o') {
      const bool enable = !(rule.flags & kRuleEnabled);
      ok = level_rule_set_enabled(r, enable);
      snprintf(g_web_msg, sizeof(g_web_msg), !ok ? "Nie zapisano reguły." : (enable ? "Włączono regułę progu." : "Wyłączono regułę progu."));
    } else if (ok) {
      ok = channel_action_allowed(rule.dst, rule.action) && level_rule_test(r);
      snprintf(g_web_msg, sizeof(g_web_msg), ok ? "Wykonano akcję reguły (próba)." : "Nie wykonano akcji: kanał reguły jest odłączony.");
    } else {
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie znaleziono reguły.");
    }
    snprintf(location, sizeof(location), "/akcje#pr");
  } else if (strcmp(action, "rwin") == 0 || strcmp(action, "lwin") == 0) {
    const bool level = action[0] == 'l';
    char wx[4] = {};
    post.getValue("wx", wx, sizeof(wx));
    RuleWindow win;
    const int has_win = wx[0] ? 0 : parse_window(post, &win);
    const bool exists = level ? r >= 0 && r < level_rule_count() : r >= 0 && r < rule_count();
    if (!exists) snprintf(g_web_msg, sizeof(g_web_msg), "Nie znaleziono reguły.");
    else if (has_win < 0) snprintf(g_web_msg, sizeof(g_web_msg), "Nie zmieniono okna: podaj obie godziny (od i do) i co najmniej jeden dzień.");
    else if (!(level ? level_rule_set_window(r, has_win ? &win : nullptr) : rule_set_window(r, has_win ? &win : nullptr)))
      snprintf(g_web_msg, sizeof(g_web_msg), "Nie zmieniono okna: taka sama reguła z tym oknem już istnieje albo zapis się nie udał.");
    else snprintf(g_web_msg, sizeof(g_web_msg), has_win ? "Zapisano okno godzinowe reguły. Działa od razu." : "Reguła działa teraz bez okna godzinowego.");
    snprintf(location, sizeof(location), level ? "/akcje#pr" : "/akcje#cz");
  } else if (strcmp(action, "copy") == 0) {
    char fv[8] = {};
    post.getValue("from", fv, sizeof(fv));
    const int from = fv[0] ? atoi(fv) : -1;
    if (remote_copy(r, from)) snprintf(g_web_msg, sizeof(g_web_msg), "Skopiowano akcje pilota %d do pilota %d. Działają od razu.", from + 1, r + 1);
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie skopiowano akcji (pilot innego rodzaju albo błąd zapisu).");
    snprintf(location, sizeof(location), "/akcje#p%d", r);
  } else if (strcmp(action, "remove") == 0) {
    if (remote_remove(r)) snprintf(g_web_msg, sizeof(g_web_msg), "Usunięto pilota %d z bramki. Zresetuj go przed ponownym sparowaniem.", r + 1);
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie usunięto pilota %d.", r + 1);
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", location);
  return httpd_resp_send(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------ /powiadomienia
// Powiadomienia Pushover: dane konta, zdarzenia bramki i reguły (czujniki, piloty, progi pomiarów). Wysyłkę prowadzi m2s_notify.
static const char* priority_name(int p) {
  return p < 0 ? "ciche" : (p == 0 ? "zwykłe" : (p == 1 ? "ważne" : "alarmowe"));
}

static void send_priority_select(httpd_req_t* req) {
  send(req, "<select name=p><option value=0>zwykłe</option><option value=-1>ciche (bez dźwięku)</option><option value=1>ważne (omija ciche godziny)</option>"
            "<option value=2>alarmowe (powtarzane do potwierdzenia)</option></select>");
}

// Klucz w panelu: tylko cztery ostatnie znaki.
static void key_tail(const char* key, char* out, size_t size) {
  const size_t len = strlen(key);
  if (len < 8) snprintf(out, size, "%s", len ? "ustawiony" : "nie ustawiono");
  else snprintf(out, size, "kończy się na %s", key + len - 4);
}

static void send_notify_form_end(httpd_req_t* req) {
  send(req, "</div><div class=\"row w\">");
  send_priority_select(req);
  send(req, "<input name=text maxlength=64 placeholder=\"własny tekst (puste = opis zdarzenia)\" title=\"własny tekst (puste = opis zdarzenia)\"></div><button>Dodaj regułę</button></form>");
}

// Bufory strony w PSRAM: zadanie serwera WWW ma mały stos (6 KB), a strona składa długie fragmenty.
struct NotifyScratch {
  char b[1100], label[230], desc[260], esc[520], text[200], name[200], err[220];
};

static void send_notify_rules(httpd_req_t* req, NotifyScratch* x) {
  send(req, "<div class=box id=rg><h3>Reguły powiadomień</h3><p class=muted>Reguły są niezależne od akcji lokalnych: to samo zdarzenie może i wykonać "
            "akcję, i wysłać powiadomienie. Ta sama reguła wysyła najwyżej jedno powiadomienie na minutę. Po restarcie bramki pierwszy stan "
            "czujnika i pierwszy pomiar są tylko punktem odniesienia i niczego nie wysyłają. Próg pomiaru może mieć czas trwania: powiadomienie "
            "przyjdzie dopiero, gdy wartość jest za progiem nieprzerwanie przez podaną liczbę minut (np. moc poniżej 5 W przez 3 min).</p>");
  char* const b = x->b;
  char* const label = x->label;
  constexpr size_t kB = sizeof(x->b), kLabel = sizeof(x->label);
  for (int i = 0; i < notify_rule_count(); i++) {
    NotifyRule r;
    if (!notify_rule_get(i, &r)) break;
    char* const desc = x->desc;
    char* const esc = x->esc;
    char* const text = x->text;
    notify_rule_describe(r, desc, sizeof(x->desc));
    escape_to(esc, sizeof(x->esc), desc);
    escape_to(text, sizeof(x->text), r.text);
    const bool on = (r.flags & kNotifyRuleEnabled) != 0;
    snprintf(b, kB, "<div class=row style=\"align-items:center;flex-wrap:wrap;border-top:1px solid #eee;padding:6px 0\"><div style=\"flex:1 1 260px\">"
             "<b>%s</b><br><span class=muted>%s%s%s%s</span></div>",
             esc, priority_name(r.priority), text[0] ? ", tekst: " : "", text,
             !on ? ", <span class=off>wyłączona</span>" : (notify_rule_active(i) ? "" : ", <span class=off>nieaktywna (brak kanału albo pilota)</span>"));
    send(req, b);
    static const char* const kAct[3] = {"ntest", "ntog", "ndel"};
    const char* const label[3] = {"Wyślij próbę", on ? "Wyłącz" : "Włącz", "Usuń"};
    for (int k = 0; k < 3; k++) {
      send(req, k == 2 ? "<form method=post style=\"margin:0\" onsubmit=\"return confirm('Usunąć tę regułę?')\">" : "<form method=post style=\"margin:0\">");
      send_csrf(req);
      snprintf(b, kB, "<input type=hidden name=action value=%s><input type=hidden name=r value=%d><button class=\"s%s\">%s</button></form>",
               kAct[k], i, k == 0 ? "" : " s2", label[k]);
      send(req, b);
    }
    send(req, "</div>");
  }
  if (notify_rule_count() >= kMaxNotifyRules) {
    send(req, "<p class=muted>Osiągnięto limit reguł.</p></div>");
    return;
  }
  static const char kFormStart[] = "<form method=post style=\"border-top:1px solid #eee;margin-top:6px;padding-top:6px\">";
  // Czujniki dwustanowe: każda pozycja listy to czujnik i zdarzenie.
  bool any = false;
  for (int i = 0; i < registry_count(); i++) any = any || rule_source_allowed(i);
  if (any) {
    send(req, kFormStart);
    send_csrf(req);
    send(req, "<input type=hidden name=action value=nadd><input type=hidden name=t value=1><b>Czujnik zalania, ruchu albo otwarcia</b><div class=row><select name=s>");
    for (int i = 0; i < registry_count(); i++) {
      if (!rule_source_allowed(i)) continue;
      channel_label(i, label, kLabel);
      for (uint8_t ev = kSensorEvOn; ev <= kSensorEvOff; ev++) {
        snprintf(b, kB, "<option value=\"%d:%u\">%s: %s</option>", i, ev, label, rule_event_name(registry_get(i)->kind, ev));
        send(req, b);
      }
    }
    send(req, "</select>");
    send_notify_form_end(req);
  }
  // Piloty: każda pozycja listy to pilot i gest.
  if (remote_count() > 0) {
    send(req, kFormStart);
    send_csrf(req);
    send(req, "<input type=hidden name=action value=nadd><input type=hidden name=t value=2><b>Gest pilota</b><div class=row><select name=s>");
    for (int r = 0; r < remote_count(); r++) {
      const Remote* rem = remote_get(r);
      if (!rem) continue;
      char* const name = x->name;
      escape_to(name, sizeof(x->name), rem->name);
      snprintf(b, kB, "<optgroup label=\"Pilot %d%s%s\">", r + 1, name[0] ? ": " : "", name);
      send(req, b);
      for (int g = 0; g < remote_gesture_count(rem->type); g++) {
        char gn[64];
        remote_gesture_name(rem->type, g, gn, sizeof(gn));
        snprintf(b, kB, "<option value=\"%d:%d\">%s</option>", r, g, gn);
        send(req, b);
      }
      send(req, "</optgroup>");
    }
    send(req, "</select>");
    send_notify_form_end(req);
  }
  // Progi pomiarów: każda pozycja listy to kanał i mierzona wielkość.
  any = false;
  for (int i = 0; i < registry_count(); i++) any = any || measure_source(i);
  if (any) {
    send(req, kFormStart);
    send_csrf(req);
    send(req, "<input type=hidden name=action value=nadd><input type=hidden name=t value=3><b>Próg pomiaru</b><div class=row><select name=s>");
    for (int i = 0; i < registry_count(); i++) {
      for (const int w : kMeasures) {
        if (!measure_allowed(i, w)) continue;
        channel_label(i, label, kLabel);
        snprintf(b, kB, "<option value=\"%d:%d\">%s: %s (%s)</option>", i, w, label, measure_name(w), measure_unit(w));
        send(req, b);
      }
    }
    send(req, "</select><select name=d><option value=1>powyżej</option><option value=2>poniżej</option></select></div>"
              "<div class=\"row w\"><input name=lv inputmode=decimal required placeholder=\"próg, np. 28,5\">"
              "<input name=m inputmode=numeric placeholder=\"przez ile minut (puste = od razu)\" title=\"przez ile minut (puste = od razu)\">");
    send_notify_form_end(req);
  }
  if (!any && remote_count() == 0 && !rules_available())
    send(req, "<p>Brak czujników i pilotów, dla których można dodać regułę. Zdarzenia bramki (wyżej) działają bez reguł.</p>");
  send(req, "</div>");
}

static esp_err_t notify_get(httpd_req_t* req, void*) {
  NotifyConfig cfg;
  NotifyStatus st;
  notify_get_config(&cfg);
  notify_status(&st);
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "powiadomienia", "/powiadomienia", st.sending || st.queued > 0 ? "<meta http-equiv=refresh content=3>" : nullptr);
  if (g_web_msg[0]) {
    send(req, strncmp(g_web_msg, "Nie ", 4) == 0 ? "<div class=box><p class=err>" : "<div class=box><p class=ok>");
    send_escaped(req, g_web_msg);
    send(req, "</p></div>");
    g_web_msg[0] = 0;
  }
  NotifyScratch* x = static_cast<NotifyScratch*>(heap_caps_malloc(sizeof(NotifyScratch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!x) {
    send(req, "<div class=box><p class=err>Brak pamięci.</p></div></main></body></html>");
    return httpd_resp_send_chunk(req, nullptr, 0);
  }
  char* const b = x->b;
  constexpr size_t kB = sizeof(x->b);
  char tok[40], usr[40];
  key_tail(cfg.token, tok, sizeof(tok));
  key_tail(cfg.user, usr, sizeof(usr));
  memset(cfg.token, 0, sizeof(cfg.token));
  memset(cfg.user, 0, sizeof(cfg.user));
  send(req, "<div class=box><h3>Konto Pushover</h3><p class=muted>Bramka wysyła powiadomienia na telefon przez usługę Pushover (pushover.net). "
            "Załóż konto, zainstaluj aplikację Pushover na telefonie, a na stronie pushover.net utwórz aplikację (Create an Application/API Token). "
            "Wpisz niżej jej klucz (API Token) i swój klucz użytkownika (User Key). Powiadomienia wymagają internetu; sterowanie lokalne działa bez niego. "
            "Klucze są zapisane w bramce i trafiają do kopii zapasowej.</p>");
  snprintf(b, kB, "<p>Klucz aplikacji: <b>%s</b>. Klucz użytkownika: <b>%s</b>. Urządzenie: <b>%s</b>.</p>", tok, usr, cfg.device[0] ? cfg.device : "wszystkie");
  send(req, b);
  send(req, "<form method=post autocomplete=off>");
  send_csrf(req);
  snprintf(b, kB, "<input type=hidden name=action value=acct><div class=row>"
           "<input type=password name=tok maxlength=30 autocomplete=new-password placeholder=\"klucz aplikacji (30 znaków)%s\">"
           "<input type=password name=usr maxlength=30 autocomplete=new-password placeholder=\"klucz użytkownika albo grupy%s\"></div>"
           "<div class=row><input name=dev maxlength=25 value=\"%s\" placeholder=\"nazwa urządzenia w Pushover (puste = wszystkie)\"></div>"
           "<button>Zapisz dane konta</button></form>",
           notify_configured() ? "; puste = bez zmiany" : "", notify_configured() ? "; puste = bez zmiany" : "", cfg.device);
  send(req, b);
  if (notify_configured()) {
    send(req, "<div class=row style=\"margin-top:8px\"><form method=post style=\"margin:0\">");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=test><button class=s>Wyślij wiadomość próbną</button></form>"
              "<form method=post style=\"margin:0\" onsubmit=\"return confirm('Usunąć klucze Pushover z bramki?')\">");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=clear><button class=\"s s2\">Usuń dane konta</button></form></div>");
  }
  send(req, "<p id=st>");
  if (st.sending || st.queued > 0) send(req, "Trwa wysyłanie...");
  else if (!st.has_last) send(req, "<span class=muted>Od startu bramki nie wysłano jeszcze żadnej wiadomości.</span>");
  else {
    char when[40];
    if (st.last_ago_s < 120) snprintf(when, sizeof(when), "%u s temu", (unsigned)st.last_ago_s);
    else snprintf(when, sizeof(when), "%u min temu", (unsigned)(st.last_ago_s / 60));
    if (st.last_ok) snprintf(b, kB, "<span class=ok>Ostatnia wysyłka (%s): przyjęta przez Pushover.</span>", when);
    else {
      char* const err = x->err;
      escape_to(err, sizeof(x->err), st.last_error);
      snprintf(b, kB, "<span class=err>Ostatnia wysyłka (%s) nieudana: %s.</span>", when, err);
    }
    send(req, b);
  }
  if (st.blocked) send(req, " <b>Pushover odrzucił dane konta: wysyłka jest wstrzymana, dopóki nie poprawisz kluczy albo wiadomość próbna nie przejdzie.</b>");
  snprintf(b, kB, "<br><span class=muted>Od startu bramki: wysłane %u, nieudane %u, pominięte %u.</span></p></div>", (unsigned)st.sent, (unsigned)st.failed,
           (unsigned)st.dropped);
  send(req, b);

  send(req, "<div class=box><h3>Ustawienia i zdarzenia bramki</h3><form method=post>");
  send_csrf(req);
  snprintf(b, kB, "<input type=hidden name=action value=opts>"
           "<p><label class=cb><input type=checkbox name=en%s><b>Powiadomienia włączone</b></label></p>"
           "<p><label class=cb><input type=checkbox name=e1%s>urządzenie niedostępne (i jego powrót)</label> po "
           "<input name=om inputmode=numeric value=%u style=\"width:70px;display:inline-block\"> min</p>"
           "<p><label class=cb><input type=checkbox name=e2%s>słaba bateria czujnika albo pilota</label> od "
           "<input name=bp inputmode=numeric value=%u style=\"width:70px;display:inline-block\"> %% w dół</p>"
           "<p><label class=cb><input type=checkbox name=e4%s>restart bramki po awarii</label></p>"
           "<p><label class=cb><input type=checkbox name=e8%s>dostępna nowa wersja firmware bramki, wynik aktualizacji urządzenia</label></p>"
           "<button>Zapisz ustawienia</button></form>",
           cfg.enabled ? " checked" : "", (cfg.events & kNotifyEvOffline) ? " checked" : "", cfg.offline_min, (cfg.events & kNotifyEvBattery) ? " checked" : "",
           cfg.battery_pct, (cfg.events & kNotifyEvCrash) ? " checked" : "", (cfg.events & kNotifyEvUpdate) ? " checked" : "");
  send(req, b);
  send(req, "<p class=muted>Urządzenie niedostępne: liczy się brak połączenia z bramką przez podany czas (1-240 min); przez pierwsze 5 minut po starcie "
            "bramki nic nie jest zgłaszane. Nowa wersja firmware bramki jest zgłaszana tylko od 9:00 do 21:00 (wykryta w nocy czeka do rana). "
            "Limit: najwyżej 240 powiadomień na godzinę.</p></div>");
  send_notify_rules(req, x);
  heap_caps_free(x);
  send(req, "</main></body></html>");
  return httpd_resp_send_chunk(req, nullptr, 0);
}

static esp_err_t notify_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char action[16] = {}, rv[8] = {};
  post.getValue("action", action, sizeof(action));
  post.getValue("r", rv, sizeof(rv));
  const int r = rv[0] ? atoi(rv) : -1;
  const char* location = "/powiadomienia";
  if (strcmp(action, "acct") == 0) {
    char tok[40] = {}, usr[40] = {}, dev[40] = {};
    post.getValue("tok", tok, sizeof(tok));
    post.getValue("usr", usr, sizeof(usr));
    const bool has_dev = post.getValue("dev", dev, sizeof(dev));
    if (!notify_configured() && (!tok[0] || !usr[0])) snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano: podaj klucz aplikacji i klucz użytkownika.");
    else if (notify_set_account(tok[0] ? tok : nullptr, usr[0] ? usr : nullptr, has_dev ? dev : ""))
      snprintf(g_web_msg, sizeof(g_web_msg), "Zapisano dane konta. Wyślij wiadomość próbną, żeby je sprawdzić.");
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano: klucze mają dokładnie 30 liter i cyfr, a nazwa urządzenia do 25 znaków (litery, cyfry, _ i -).");
    memset(tok, 0, sizeof(tok));
    memset(usr, 0, sizeof(usr));
  } else if (strcmp(action, "clear") == 0) {
    snprintf(g_web_msg, sizeof(g_web_msg), notify_clear_account() ? "Usunięto dane konta Pushover." : "Nie usunięto danych konta (błąd zapisu).");
  } else if (strcmp(action, "test") == 0) {
    snprintf(g_web_msg, sizeof(g_web_msg), notify_test(-1) ? "Wiadomość próbna w drodze; wynik pojawi się niżej." : "Nie wysłano: brak danych konta albo pełna kolejka.");
    location = "/powiadomienia#st";
  } else if (strcmp(action, "opts") == 0) {
    char v[8] = {}, om[8] = {}, bp[8] = {};
    uint8_t events = 0;
    const bool en = post.getValue("en", v, sizeof(v));
    if (post.getValue("e1", v, sizeof(v))) events |= kNotifyEvOffline;
    if (post.getValue("e2", v, sizeof(v))) events |= kNotifyEvBattery;
    if (post.getValue("e4", v, sizeof(v))) events |= kNotifyEvCrash;
    if (post.getValue("e8", v, sizeof(v))) events |= kNotifyEvUpdate;
    post.getValue("om", om, sizeof(om));
    post.getValue("bp", bp, sizeof(bp));
    if (notify_set_options(en, events, atoi(om), atoi(bp)))
      snprintf(g_web_msg, sizeof(g_web_msg), en ? "Zapisano ustawienia: powiadomienia włączone." : "Zapisano ustawienia: powiadomienia wyłączone.");
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano: czas niedostępności 1-240 min, próg baterii 1-90 %%.");
  } else if (strcmp(action, "nadd") == 0) {
    char t[4] = {}, s[16] = {}, d[4] = {}, lv[24] = {}, p[4] = {}, m[8] = {};
    NotifyRule rule = {};
    post.getValue("m", m, sizeof(m));
    post.getValue("t", t, sizeof(t));
    post.getValue("s", s, sizeof(s));
    post.getValue("d", d, sizeof(d));
    post.getValue("lv", lv, sizeof(lv));
    post.getValue("p", p, sizeof(p));
    char text[200] = {};
    post.getValue("text", text, sizeof(text));
    clean_name(text, rule.text, sizeof(rule.text));  // za długi tekst jest skracany na granicy znaku
    const char* colon = strchr(s, ':');
    const int first = atoi(s), second = colon ? atoi(colon + 1) : -1;
    rule.type = static_cast<uint8_t>(atoi(t));
    rule.priority = static_cast<int8_t>(atoi(p));
    bool ok = colon && first >= 0 && second >= 0;
    if (rule.type == kNotifySensor) {
      rule.src = static_cast<uint8_t>(first);
      rule.event = static_cast<uint8_t>(second);
    } else if (rule.type == kNotifyRemote) {
      const Remote* rem = remote_get(first);
      rule.node = rem ? rem->node : 0;
      rule.event = static_cast<uint8_t>(second);
    } else if (rule.type == kNotifyLevel) {
      int minutes = 0;
      ok = ok && measure_parse(lv, &rule.level) && parse_minutes(m, &minutes);  // zakres progu sprawdza notify_rule_add
      rule.src = static_cast<uint8_t>(first);
      rule.what = static_cast<uint8_t>(second);
      rule.event = static_cast<uint8_t>(atoi(d));
      rule.minutes = static_cast<uint8_t>(minutes);
    }
    if (ok && notify_rule_add(rule) >= 0) snprintf(g_web_msg, sizeof(g_web_msg), "Dodano regułę powiadomienia. Działa od razu.");
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie dodano reguły: sprawdź źródło, próg i czas (0-%d min); taka sama reguła nie może istnieć (limit %d reguł).", kLevelMaxMinutes, kMaxNotifyRules);
    location = "/powiadomienia#rg";
  } else if (strcmp(action, "ndel") == 0) {
    snprintf(g_web_msg, sizeof(g_web_msg), notify_rule_remove(r) ? "Usunięto regułę powiadomienia." : "Nie usunięto reguły.");
    location = "/powiadomienia#rg";
  } else if (strcmp(action, "ntog") == 0) {
    NotifyRule rule;
    const bool enable = notify_rule_get(r, &rule) && !(rule.flags & kNotifyRuleEnabled);
    if (notify_rule_set_enabled(r, enable)) snprintf(g_web_msg, sizeof(g_web_msg), enable ? "Włączono regułę powiadomienia." : "Wyłączono regułę powiadomienia.");
    else snprintf(g_web_msg, sizeof(g_web_msg), "Nie zapisano reguły.");
    location = "/powiadomienia#rg";
  } else if (strcmp(action, "ntest") == 0) {
    snprintf(g_web_msg, sizeof(g_web_msg), notify_test(r) ? "Powiadomienie reguły w drodze (próba); wynik pojawi się wyżej." : "Nie wysłano: brak danych konta albo pełna kolejka.");
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", location);
  return httpd_resp_send(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------------- /mapa
// Mapa sieci Thread: dane zbiera m2s_map (diagnostyka sieci), strona pobiera je jako JSON i rysuje tabelę.

// Tekst do JSON (cudzysłów, ukośnik wsteczny, znaki sterujące).
static void json_str(char* out, size_t size, const char* s) {
  size_t n = 0;
  for (; *s && n + 7 < size; s++) {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (c == '"' || c == '\\') {
      out[n++] = '\\';
      out[n++] = c;
    } else if (c < 0x20) {
      n += snprintf(out + n, size - n, "\\u%04x", c);
    } else {
      out[n++] = c;
    }
  }
  out[n] = 0;
}

// Opis węzła na mapie (HTML): miejsca w kanałach i grupach albo pilot; pusty, gdy węzeł nie jest używany przez bramkę.
static void map_label(uint64_t node, char* out, size_t size) {
  out[0] = 0;
  if (!node) return;
  if (node_summary(node, out, size)) return;
  for (int r = 0; r < remote_count(); r++) {
    const Remote* rem = remote_get(r);
    if (!rem || rem->node != node) continue;
    char esc[150] = {};
    escape_to(esc, sizeof(esc), rem->name);
    snprintf(out, size, "pilot %d%s%s", r + 1, esc[0] ? ": " : "", esc);
    return;
  }
}

// Krótki opis węzła na mapie (tekst, bez HTML): pierwszy kanał (nazwa albo rodzaj), miejsce w grupie albo pilot.
static void map_short(uint64_t node, char* out, size_t size) {
  out[0] = 0;
  if (!node) return;
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!e || e->node != node || e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup || e->kind == kKindMeter) continue;
    if (channel_name(i)[0]) snprintf(out, size, "kanał %d: %s", i, channel_name(i));
    else snprintf(out, size, "kanał %d: %s", i, kind_name(e->kind));
    return;
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++)
      if (grp->m[k].node == node) {
        snprintf(out, size, "grupa %d, żarówka %d", g + 1, k + 1);
        return;
      }
  }
  for (int r = 0; r < remote_count(); r++) {
    const Remote* rem = remote_get(r);
    if (rem && rem->node == node) {
      snprintf(out, size, "pilot %d%s%s", r + 1, rem->name[0] ? ": " : "", rem->name);
      return;
    }
  }
}

static esp_err_t map_json_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/json; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  char q[24] = "";
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && strncmp(q, "start", 5) == 0) map_start();
  MapResult* m = static_cast<MapResult*>(heap_caps_malloc(sizeof(MapResult), MALLOC_CAP_SPIRAM));
  if (!m) return httpd_resp_send(req, "{\"state\":\"error\",\"error\":\"brak pamięci\"}", HTTPD_RESP_USE_STRLEN);
  map_get(m);
  static const char* const kStates[] = {"none", "running", "done", "error"};
  char b[900], err[140];
  json_str(err, sizeof(err), m->error);
  const uint32_t now = esp_log_timestamp();
  snprintf(b, sizeof(b), "{\"state\":\"%s\",\"error\":\"%s\",\"age\":%lu,\"took\":%lu,\"partial\":%s,\"missing\":%d,\"routers\":[",
           kStates[static_cast<int>(m->state) & 3], err, m->taken_ms ? (unsigned long)((now - m->taken_ms) / 1000) : 0UL, (unsigned long)m->duration_ms,
           m->children_partial ? "true" : "false", m->missing);
  send(req, b);
  char label[400], jl[480], sl[120], js[160];
  for (int i = 0; i < m->routers; i++) {
    const MapRouter& r = m->router[i];
    map_label(r.node, label, sizeof(label));
    json_str(jl, sizeof(jl), label);
    map_short(r.node, sl, sizeof(sl));
    json_str(js, sizeof(js), sl);
    int n = snprintf(b, sizeof(b), "%s{\"rloc\":%u,\"id\":%u,\"self\":%s,\"leader\":%s,\"missing\":%s,\"node\":\"%llu\",\"label\":\"%s\",\"short\":\"%s\",\"rssi\":%d,\"lq\":[",
                     i ? "," : "", r.rloc16, r.id, r.self ? "true" : "false", r.leader ? "true" : "false", r.missing ? "true" : "false",
                     (unsigned long long)r.node, jl, js, r.rssi);
    bool first = true;
    for (int k = 0; k < 63 && n < (int)sizeof(b) - 16; k++) {
      if (!r.lq[k]) continue;
      n += snprintf(b + n, sizeof(b) - n, "%s[%d,%u]", first ? "" : ",", k, r.lq[k]);
      first = false;
    }
    snprintf(b + n, sizeof(b) - n, "]}");
    send(req, b);
  }
  send(req, "],\"children\":[");
  for (int i = 0; i < m->children; i++) {
    const MapChild& c = m->child[i];
    map_label(c.node, label, sizeof(label));
    json_str(jl, sizeof(jl), label);
    map_short(c.node, sl, sizeof(sl));
    json_str(js, sizeof(js), sl);
    snprintf(b, sizeof(b), "%s{\"rloc\":%u,\"parent\":%u,\"lq\":%u,\"sleepy\":%s,\"node\":\"%llu\",\"label\":\"%s\",\"short\":\"%s\",\"rssi\":%d}",
             i ? "," : "", c.rloc16, c.parent, c.lq, c.sleepy ? "true" : "false", (unsigned long long)c.node, jl, js, c.rssi);
    send(req, b);
  }
  send(req, "]}");
  free(m);
  return httpd_resp_send_chunk(req, nullptr, 0);
}

static const char kMapScript[] =
    "<script>"
    "(function(){"
    "var $=function(i){return document.getElementById(i)},T=$('mt'),S=$('ms'),B=$('mb'),G=$('mg'),CK=$('mrr'),D=null,SEL=null,HOV=null,ONE=false;"
    "function hx(v){return '0x'+('000'+v.toString(16)).slice(-4)}"
    "function q(l){return l==3?'dobra':l==2?'średnia':l==1?'słaba':'brak'}"
    "function qc(l){return l==3?'#0a7a2f':l==2?'#d08000':'#c00000'}"
    "function qs(a,b){var m=Math.min(a||b,b||a);return '<span class=q'+m+'>'+q(m)+'</span> <small>('+a+'/'+b+')</small>'}"
    "function sh(x){return x.self?'<b>bramka</b>':(x.short||(x.node!='0'?'węzeł '+x.node:(x.missing?'nieznany router':'nieznane urządzenie')))}"
    "function txt(h){var d=document.createElement('div');d.innerHTML=h;return d.textContent}"
    "function desc(x,role,sig){var t=x.self?'<b>bramka</b>':(x.label||(x.node!='0'?'węzeł '+x.node+' <small>(nieużywany przez bramkę)</small>':(x.missing?'nieznany router':'nieznane urządzenie')));"
    "return t+'<br><small>'+(x.node!='0'&&!x.self?'węzeł '+x.node+', ':'')+'RLOC '+hx(x.rloc)+' · '+role+(sig?' · sygnał od bramki '+sig+' dBm':'')+'</small>'}"
    "function lq(r,id){var v=0;r.lq.forEach(function(e){if(e[0]==id)v=e[1]});return v}"
    "function table(d){var R=d.routers,C=d.children,h='',byId={};R.forEach(function(r){byId[r.id]=r});"
    "R.forEach(function(r){var L=[];"
    "if(r.missing)L.push('<span class=q1>nie odpowiada</span> <small>(wyłączone, bez zasilania albo poza zasięgiem)</small>');"
    "R.filter(function(o){return o!==r&&!o.missing&&(lq(r,o.id)||lq(o,r.id))}).sort(function(a,b){return (b.self-a.self)||txt(sh(a)).localeCompare(txt(sh(b)))})"
    ".forEach(function(o){L.push(sh(o)+': '+qs(lq(r,o.id),lq(o,r.id)))});"
    "var role=r.self?'bramka, router'+(r.leader?', lider':''):'router'+(r.leader?', lider':'');"
    "h+='<tr'+(r.missing?' class=dead':'')+'><td>'+desc(r,role,r.rssi)+'</td><td>'+(L.join('<br>')||'-')+'</td></tr>';"
    "C.filter(function(c){return c.parent==r.rloc}).forEach(function(c){"
    "h+='<tr class=sub><td>↳ '+desc(c,c.sleepy?'na baterii':'podrzędne',c.rssi)+'</td><td>'+sh(r)+': <span class=q'+c.lq+'>'+q(c.lq)+'</span> <small>('+c.lq+')</small></td></tr>'})});"
    "T.innerHTML='<tr><th>Urządzenie</th><th>Łącza (jakość)</th></tr>'+h}"
    "function graph(d){var R=d.routers,C=d.children,N=[],E=[],ix={},gw=null,Q=[];"
    "R.forEach(function(r){var v={o:r,k:r.self?'g':(r.missing?'m':'r'),x:0,y:0,sd:0};ix['r'+r.rloc]=N.length;N.push(v);if(r.self)gw=v});"
    "C.forEach(function(c){ix['c'+c.rloc]=N.length;N.push({o:c,k:c.sleepy?'s':'c',x:0,y:0,sd:0,ch:1})});"
    "for(var i=0;i<R.length;i++)for(var j=i+1;j<R.length;j++){var a=lq(R[i],R[j].id),b=lq(R[j],R[i].id);"
    "if(a||b)E.push({a:ix['r'+R[i].rloc],b:ix['r'+R[j].rloc],q:Math.min(a||b,b||a),rr:1,t:a+'/'+b})}"
    "C.forEach(function(c){if(ix['r'+c.parent]!==undefined)E.push({a:ix['c'+c.rloc],b:ix['r'+c.parent],q:c.lq,rr:0,t:''+c.lq})});"
    "E.sort(function(x,y){return (y.rr-x.rr)||(y.q-x.q)});"
    // Kolejność na obwodzie: router, zaraz po nim jego urządzenia podrzędne. Każdy węzeł ma własny wiersz, więc podpisy na siebie nie nachodzą.
    "function kids(p){C.forEach(function(c){if(c.parent==p)Q.push(N[ix['c'+c.rloc]])})}"
    "if(gw)kids(gw.o.rloc);R.forEach(function(r){if(r.self)return;Q.push(N[ix['r'+r.rloc]]);kids(r.rloc)});"
    "C.forEach(function(c){if(ix['r'+c.parent]===undefined)Q.push(N[ix['c'+c.rloc]])});"
    "ONE=G.clientWidth<620;var n=Q.length,m=ONE?n:Math.ceil(n/2),RH=ONE?24:30,H=Math.max(m*RH,ONE?220:300),W=ONE?Math.max(130,H*.3):Math.max(200,H*.5),LW=235,KO=36;"
    "Q.forEach(function(v,i){var rt=ONE||i<m,cnt=rt?m:n-m,k=rt?i:cnt-1-(i-m);v.sd=rt?1:-1;v.y=(k+.5-cnt/2)*RH;var t=2*v.y/H;v.x=v.sd*(W*Math.sqrt(1-.81*t*t)+(v.ch?KO:0))});"
    "var vx=ONE?-30:-(W+KO+LW),vw=ONE?30+W+KO+LW:2*(W+KO+LW);"
    "var s='<svg viewBox=\"'+vx+' '+(-H/2-16)+' '+vw+' '+(H+32)+'\" style=\"display:block;width:100%;max-width:'+Math.round(vw*1.3)+'px;height:auto;margin:0 auto;touch-action:manipulation\">';"
    // Łącza po tej samej stronie rysowane łukiem do środka, inaczej zlewałyby się wzdłuż obwodu.
    "E.forEach(function(e){var A=N[e.a],Z=N[e.b],p='M'+A.x.toFixed(1)+' '+A.y.toFixed(1);"
    "if(e.rr&&A.sd&&A.sd==Z.sd)p+='Q'+((A.x+Z.x)/2-A.sd*Math.min(Math.abs(A.y-Z.y)*.55+12,W*.85)).toFixed(1)+' '+((A.y+Z.y)/2).toFixed(1);"
    "s+='<path fill=none data-a='+e.a+' data-b='+e.b+(e.rr?' class=rr':'')+' d=\"'+p+' '+Z.x.toFixed(1)+' '+Z.y.toFixed(1)+"
    "'\" stroke=\"'+qc(e.q)+'\" stroke-width='+(e.rr?(e.q==3?1:1.6):2)+(e.rr?' stroke-opacity='+(e.q==3?.3:.75):'')+'><title>'+txt(sh(N[e.a].o))+' - '+txt(sh(N[e.b].o))+': '+q(e.q)+' ('+e.t+')</title></path>'});"
    "N.forEach(function(v,i){var r=v.k=='g'?13:(v.k=='r'||v.k=='m')?8:5,f=v.k=='g'?'#000':v.k=='r'?'#1565c0':v.k=='m'?'#fff':'#777',l=txt(sh(v.o));if(l.length>36)l=l.slice(0,35)+'…';"
    "s+='<g data-i='+i+' style=\"cursor:pointer\"><circle cx='+v.x.toFixed(1)+' cy='+v.y.toFixed(1)+' r='+r+' fill=\"'+f+'\" stroke=\"'+(v.k=='m'?'#c00000':'#fff')+'\" stroke-width=2'+(v.k=='m'?' stroke-dasharray=\"3 2\"':'')+'>'+"
    "'<title>'+txt(v.o.self?'bramka':(v.o.label||sh(v.o)))+(v.o.rssi?' · sygnał od bramki '+v.o.rssi+' dBm':'')+(v.k=='m'?' · nie odpowiada':'')+'</title></circle>'+"
    "'<text x='+(v.x+v.sd*(r+6)).toFixed(1)+' y='+(v.sd?v.y+4:v.y+r+14).toFixed(1)+' text-anchor='+(v.sd>0?'start':v.sd<0?'end':'middle')+' font-size=12'+(v.k=='g'?' font-weight=bold':'')+"
    "' paint-order=stroke stroke=\"#fff\" stroke-width=3>'+l.replace(/&/g,'&amp;').replace(/</g,'&lt;')+'</text></g>'});"
    "G.innerHTML=s+'</svg>';rr();"
    "G.querySelectorAll('g[data-i]').forEach(function(g){var i=+g.getAttribute('data-i');g.onclick=function(){SEL=SEL===i?null:i;hl()};"
    "g.onmouseenter=function(){HOV=i;hl()};g.onmouseleave=function(){HOV=null;hl()}});hl()}"
    "function rr(){G.querySelectorAll('path.rr').forEach(function(l){l.style.display=CK.checked?'':'none'})}"
    "function hl(){var A=SEL!==null?SEL:HOV,L=G.querySelectorAll('path'),nb={};"
    "L.forEach(function(l){var a=+l.getAttribute('data-a'),b=+l.getAttribute('data-b'),on=A===null||a===A||b===A,c=l.classList.contains('rr');"
    "if(A!==null&&on){nb[a]=nb[b]=1;l.style.opacity=1}else l.style.opacity=on?'':'.06';"
    "l.style.display=c&&!CK.checked&&!(A!==null&&on)?'none':''});"
    "G.querySelectorAll('g[data-i]').forEach(function(g){var i=+g.getAttribute('data-i');g.style.opacity=A===null||i===A||nb[i]?'':'.25'})}"
    "CK.onchange=function(){rr();hl()};"
    "function draw(d){D=d;var R=d.routers,C=d.children;"
    "R.sort(function(a,b){return (b.self-a.self)||(a.missing-b.missing)||txt(sh(a)).localeCompare(txt(sh(b)))});"
    "if(d.state!='none'&&R.length){table(d);graph(d)}"
    "S.className=d.state=='error'?'err':'muted';"
    "S.textContent=d.state=='running'?'Zbieram dane z sieci Thread...':d.state=='error'?'Błąd: '+d.error:d.state=='none'?'Brak danych.':"
    "'Stan sprzed '+(d.age<120?d.age+' s':Math.round(d.age/60)+' min')+': '+(R.length-d.missing)+' routerów, '+C.length+' urządzeń podrzędnych (zbieranie '+(d.took/1000).toFixed(1)+' s).'+"
    "(d.missing?' Bez odpowiedzi: '+d.missing+' (na mapie białe kółko z czerwoną obwódką).':'')+(d.partial?' Część routerów nie podała listy urządzeń podrzędnych - niektóre mogą być bez nazwy.':'');"
    "B.disabled=d.state=='running'}"
    "function get(start){fetch('/mapa.json'+(start?'?start':''),{cache:'no-store'}).then(function(r){return r.json()}).then(function(d){"
    "draw(d);if(d.state=='running')setTimeout(get,1000);else if(d.state=='none'&&!start)get(1)}).catch(function(){S.className='err';S.textContent='Błąd połączenia z bramką.'})}"
    "window.addEventListener('resize',function(){if(D&&D.state!='none'&&D.routers.length&&(G.clientWidth<620)!=ONE)graph(D)});"
    "B.onclick=function(){B.disabled=true;get(1)};get(0);"
    "})();"
    "</script>";

static esp_err_t map_get_page(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "mapa sieci", "/mapa", "<style>main{max-width:1200px}.q3{color:#0a7a2f}.q2{color:#b36b00}.q1,.q0{color:#a30000}</style>");
  send(req, "<div class=box><h3>Sieć Thread</h3><p class=muted>Urządzenia zasilane z sieci (żarówki, gniazdka) są routerami i przekazują dane dalej; "
            "urządzenia na baterii (czujniki, piloty) łączą się z jednym routerem, wypisanym pod nim. Jakość łącza w skali 0-3 (3 = najlepsza), "
            "w nawiasie dla obu kierunków: odbiór w tym urządzeniu / odbiór po drugiej stronie. Sygnał w dBm jest znany tylko dla urządzeń w zasięgu "
            "bramki (poniżej ok. -80 dBm słaby). Mapa pokazuje stan z chwili zbierania; trasy w sieci Thread zmieniają się same.</p>"
            "<div class=row style=\"align-items:center\"><button type=button class=s id=mb>Odśwież mapę</button><span id=ms class=muted>wczytuję...</span></div>"
            "<div id=mg></div><p class=muted><label style=\"display:inline\"><input type=checkbox id=mrr checked style=\"width:auto\"> łącza między routerami</label> · "
            "najechanie albo kliknięcie w urządzenie pokazuje tylko jego łącza · "
            "<span style=\"color:#000\">●</span> bramka <span style=\"color:#1565c0\">●</span> router <span style=\"color:#777\">●</span> na baterii · "
            "łącze: <span class=q3>dobre</span>, <span class=q2>średnie</span>, <span class=q1>słabe</span></p></div>"
            "<div class=box><h3>Łącza</h3><table id=mt></table></div>");
  send(req, kMapScript);
  send(req, "</main></body></html>");
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------------- /dev
// Ukryta strona (bez odnośnika w panelu): dane diagnostyczne do pobrania albo wysłania. Anonimizacja w przeglądarce, z podglądem.

static void sendf(httpd_req_t* req, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void sendf(httpd_req_t* req, const char* fmt, ...) {
  char b[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  send(req, b);
}

static void send_saved_log(httpd_req_t* req, const char* title, size_t (*get)(char*, size_t)) {
  const size_t cap = log_capacity();
  char* buf = static_cast<char*>(heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM));
  if (!buf) return;
  const size_t n = get ? get(buf, cap) : log_copy(buf, cap);
  sendf(req, "\n=== %s ===\n", title);
  if (n == 0) send(req, "(brak)\n");
  else {
    buf[n] = 0;
    send(req, buf);
  }
  free(buf);
}

static esp_err_t dev_diag_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"matter2supla-diag.txt\"");
  const esp_app_desc_t* app = esp_app_get_description();
  const esp_partition_t* run = esp_ota_get_running_partition();
  send(req, "=== Matter2Supla: dane diagnostyczne ===\n");
  sendf(req, "wersja: %s (zbudowano %s %s, ESP-IDF %s), partycja: %s\n", app->version, app->date, app->time, app->idf_ver, run ? run->label : "?");
  sendf(req, "czas pracy: %llu s, przyczyna startu: %s\n", (unsigned long long)(esp_timer_get_time() / 1000000),
        reset_reason_name(static_cast<uint8_t>(esp_reset_reason())));
  {
    struct tm t = {};
    if (clock_local(&t))
      sendf(req, "zegar: %04d-%02d-%02d %02d:%02d:%02d %s (źródło: %s), strefa %s\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec,
            t.tm_isdst > 0 ? "czas letni" : "czas zimowy", clock_source() ? clock_source() : "?", kTimeZone);
    else
      sendf(req, "zegar: nieustawiony (brak synchronizacji z NTP i z serwerem SUPLA), strefa %s\n", kTimeZone);
  }
  sendf(req, "pamięć: wewnętrzna wolna %u KB (minimum %u KB, największy blok %u KB), PSRAM wolna %u KB\n",
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
        (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  if (TaskHandle_t t = xTaskGetHandle("httpd")) sendf(req, "stos serwera WWW: najmniej wolnego %u B (z 6144)\n", (unsigned)uxTaskGetStackHighWaterMark(t));
  wifi_ap_record_t ap = {};
  if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) sendf(req, "Wi-Fi: połączone, sygnał %d dBm, kanał %u\n", ap.rssi, ap.primary);
  else send(req, "Wi-Fi: brak połączenia\n");
  {
    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance* inst = esp_openthread_get_instance();
    if (inst) {
      static const char* const kRoles[] = {"wyłączony", "odłączony", "dziecko", "router", "lider"};
      const int role = otThreadGetDeviceRole(inst);
      sendf(req, "Thread: rola %s, kanał %u, RLOC16 0x%04x\n", role >= 0 && role <= 4 ? kRoles[role] : "?", otLinkGetChannel(inst), otThreadGetRloc16(inst));
    }
    esp_openthread_lock_release();
  }
  {
    static char radio[128];
    m2s_radio_version(radio, sizeof(radio));
    send(req, "radio Thread: ");
    send(req, radio[0] ? radio : "nie odpowiada");
    send(req, "\n");
  }
  sendf(req, "SUPLA: status %d, kanałów %d (usuniętych z SUPLA %d)\n", supla_status_code(), active_count(), registry_count() - active_count());
  {
    ChdelStatus cs;
    chdel_status(&cs);
    sendf(req, "usuwanie kanałów: przyjęte %s 0x%llx, nowe 0x%llx, czekają na Cloud 0x%llx, wstrzymane nowe %s, numeracja %s, flagi wysłane kiedykolwiek %s, "
          "w tym starcie %s, wyłącznik %u%s\n", cs.known ? "znane" : "nieznane", (unsigned long long)cs.registered, (unsigned long long)cs.fresh,
          (unsigned long long)cs.awaiting_cloud, cs.hold_new ? "tak" : "nie", channel_numbering_ok() ? "zgodna" : "NIEZGODNA", cs.flags_sent ? "tak" : "nie",
          cs.flags_now ? "tak" : "nie", (unsigned)cs.switch_value, cs.restarts_blocked ? ", automatyczne restarty wstrzymane" : "");
    ChdelReport cr;
    if (chdel_report(&cr)) {
      sendf(req, "raport konfliktu (%u s po starcie): rozmiar %u, bajty:", (unsigned)cr.uptime_s, (unsigned)cr.size);
      for (int i = 0; i < cr.size && i < 128; i++) sendf(req, " %u", (unsigned)cr.report[i]);
      sendf(req, "\n  brak na serwerze 0x%llx%016llx, brak w bramce 0x%llx%016llx, inny typ 0x%llx%016llx, wycofane 0x%llx, nieznane 0x%llx, "
            "do potwierdzenia 0x%llx%s%s\n", (unsigned long long)cr.missing_on_server[1], (unsigned long long)cr.missing_on_server[0],
            (unsigned long long)cr.missing_on_device[1], (unsigned long long)cr.missing_on_device[0], (unsigned long long)cr.invalid_type[1],
            (unsigned long long)cr.invalid_type[0], (unsigned long long)cr.retired, (unsigned long long)cr.unknown, (unsigned long long)cr.retire_all,
            cr.held ? ", nowe wstrzymane" : "", cr.other_identity ? ", inna tożsamość" : "");
    }
  }
  if (supla_identity_missing()) send(req, "UWAGA: brak GUID albo AuthKey bramki z kontem SUPLA; nowa tożsamość zablokowana, odtwórz kopię zapasową\n");
  {
    // Licznik bramek: sam stan, bez identyfikatora.
    StatsStatus st;
    stats_status(&st);
    if (!st.enabled) send(req, "licznik bramek: wyłączony\n");
    else if (!st.id[0]) send(req, "licznik bramek: włączony, brak identyfikatora (błąd zapisu)\n");
    else if (st.has_ok) sendf(req, "licznik bramek: włączony, ostatnie udane zgłoszenie %u s temu\n", (unsigned)st.ok_ago_s);
    else if (st.has_try) sendf(req, "licznik bramek: włączony, bez udanego zgłoszenia od startu (ostatnia próba %u s temu, HTTP %d)\n", (unsigned)st.try_ago_s, st.last_http);
    else send(req, "licznik bramek: włączony, bez próby zgłoszenia od startu\n");
  }

  send(req, "\n=== Starty (od najnowszego) ===\n");
  BootRecord hist[kBootHistory];
  const int boots = boot_history(hist, kBootHistory);
  for (int i = 0; i < boots; i++)
    sendf(req, "%d: %s, Wi-Fi %s, czas pracy %u s%s, sygnał %d dBm, rozłączeń %u (ostatnie: %s, %d dBm)\n", i, reset_reason_name(hist[i].reason),
          hist[i].wifi ? "tak" : "nie", (unsigned)hist[i].uptime_s, hist[i].uptime_s == 65535 ? " (ponad godzinę)" : "", hist[i].rssi,
          (unsigned)hist[i].disc_count, hist[i].disc_count ? wifi_reason_name(hist[i].disc_reason) : "-", hist[i].disc_rssi);

  send(req, "\n=== Pamięć: zadania i sterta wewnętrzna ===\n");
  if (char* mem = static_cast<char*>(heap_caps_malloc(12 * 1024, MALLOC_CAP_SPIRAM))) {
    mem_report(mem, 12 * 1024);
    send(req, mem);
    free(mem);
  }

  send(req, "\n=== Kanały SUPLA ===\n");
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!e) continue;
    char st[200];
    entry_describe(i, st, sizeof(st));
    sendf(req, "%d: %s, węzeł %llu, endpoint %u%s, nazwa \"%s\"", i, kind_name(e->kind), (unsigned long long)e->node, e->endpoint,
          entry_retired(e) ? ", USUNIĘTY Z SUPLA" : ((e->flags & kEntryDetached) ? ", odłączony" : ""), channel_name(i));
    sendf(req, ", nazwa początkowa SUPLA \"%s\", stan: %s\n", channel_initial_caption(i), st);
  }
  send(req, "\n=== Urządzenia (marka i model) ===\n");
  {
    static uint64_t dnodes[48];
    const int dn = collect_nodes(dnodes, 48);
    for (int i = 0; i < dn; i++) {
      DevInfo d;
      if (devinfo_get(dnodes[i], &d))
        sendf(req, "węzeł %llu: %s %s, VID 0x%04x, PID 0x%04x, firmware %s\n", (unsigned long long)d.node, d.vendor, d.product, d.vendor_id,
              d.product_id, d.software[0] ? d.software : "?");
      else
        sendf(req, "węzeł %llu: brak danych\n", (unsigned long long)dnodes[i]);
    }
  }
  send(req, "\n=== Aktualizacje urządzeń (dostawca OTA) ===\n");
  ota_diag([](void* r, const char* line) { send(static_cast<httpd_req_t*>(r), line); }, req);
  send(req, "\n=== Router graniczny Thread ===\n");
  brdiag_write([](void* r, const char* line) { send(static_cast<httpd_req_t*>(r), line); }, req);
  send(req, "\n=== Grupy świateł ===\n");
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    if (!grp) continue;
    sendf(req, "grupa %d: %s%s, żarówek %d:", g + 1, kind_name(grp->kind), group_retired(g) ? " (usunięta z SUPLA)" : "", grp->count);
    for (int k = 0; k < grp->count; k++) sendf(req, " %llu/%u", (unsigned long long)grp->m[k].node, grp->m[k].endpoint);
    send(req, "\n");
  }
  send(req, "\n=== Piloty ===\n");
  for (int r = 0; r < remote_count(); r++) {
    const Remote* rem = remote_get(r);
    if (!rem) continue;
    sendf(req, "pilot %d: %s, węzeł %llu, endpointów %u, bateria %d%%, %s, nazwa \"%s\"\n", r + 1, rem->type == kRemoteDual ? "przycisk podwójny" : "pokrętło",
          (unsigned long long)rem->node, rem->ep_count, remote_battery(r), remote_online(r) ? "połączony" : "brak połączenia", rem->name);
    for (int g = 0; g < remote_gesture_count(rem->type); g++)
      if (rem->rule[g].channel >= 0) {
        char gn[64];
        remote_gesture_name(rem->type, g, gn, sizeof(gn));
        sendf(req, "  %s -> kanał %d: %s\n", gn, rem->rule[g].channel, action_name(rem->rule[g].action));
      }
  }
  send(req, "\n=== Reguły czujników ===\n");
  for (int i = 0; i < rule_count(); i++) {
    SensorRule rule;
    if (!rule_get(i, &rule)) break;
    char win[64] = "zawsze";
    RuleWindow w;
    if (rule_window(i, &w)) window_format(w, win, sizeof(win));
    sendf(req, "%d: kanał %u zdarzenie %u -> kanał %d: %s, warunek: %d=%u, okno: %s (rekord %u)%s\n", i, rule.src, rule.event, rule.dst, action_name(rule.action),
          rule.cond - 1, rule.cond_state, win, rule.window, (rule.flags & kRuleEnabled) ? "" : " (wyłączona)");
  }
  send(req, "\n=== Reguły progowe ===\n");
  for (int i = 0; i < level_rule_count(); i++) {
    LevelRule rule;
    if (!level_rule_get(i, &rule)) break;
    char desc[120];
    level_describe(rule.what, rule.dir, rule.level, rule.minutes, desc, sizeof(desc));
    char win[64] = "zawsze";
    RuleWindow w;
    if (level_rule_window(i, &w)) window_format(w, win, sizeof(win));
    sendf(req, "%d: kanał %u: %s -> kanał %d: %s, warunek: %d=%u, okno: %s (rekord %u)%s%s\n", i, rule.src, desc, rule.dst, action_name(rule.action), rule.cond - 1,
          rule.cond_state, win, rule.window, (rule.flags & kRuleEnabled) ? "" : " (wyłączona)",
          level_rule_active(i) || !(rule.flags & kRuleEnabled) ? "" : " (nieaktywna)");
  }
  {
    NotifyConfig push;
    NotifyStatus ps;
    notify_get_config(&push);
    notify_status(&ps);
    memset(push.token, 0, sizeof(push.token));  // kluczy konta nie ma w danych diagnostycznych
    memset(push.user, 0, sizeof(push.user));
    send(req, "\n=== Powiadomienia (Pushover) ===\n");
    sendf(req, "dane konta: %s, %s, zdarzenia bramki 0x%02x, niedostępne po %u min, bateria do %u%%\n", notify_configured() ? "są" : "brak",
          push.enabled ? "włączone" : "wyłączone", push.events, push.offline_min, push.battery_pct);
    sendf(req, "wysłane %u, nieudane %u, pominięte %u, w kolejce %d%s\n", (unsigned)ps.sent, (unsigned)ps.failed, (unsigned)ps.dropped, ps.queued,
          ps.blocked ? ", WSTRZYMANE (Pushover odrzucił dane konta)" : "");
    if (ps.has_last) sendf(req, "ostatnia wysyłka %u s temu: HTTP %d %s\n", (unsigned)ps.last_ago_s, ps.last_http, ps.last_error);
    for (int i = 0; i < notify_rule_count(); i++) {
      NotifyRule nr;
      if (!notify_rule_get(i, &nr)) break;
      char desc[260];
      notify_rule_describe(nr, desc, sizeof(desc));
      sendf(req, "%d: %s, priorytet %d%s%s, tekst \"%s\"\n", i, desc, nr.priority, (nr.flags & kNotifyRuleEnabled) ? "" : " (wyłączona)",
            notify_rule_active(i) || !(nr.flags & kNotifyRuleEnabled) ? "" : " (nieaktywna)", nr.text);
    }
  }

  MapResult* m = static_cast<MapResult*>(heap_caps_malloc(sizeof(MapResult), MALLOC_CAP_SPIRAM));
  if (m) {
    map_get(m);
    send(req, "\n=== Mapa sieci Thread (ostatnia) ===\n");
    if (m->state == MapState::None) send(req, "(nie zbierano)\n");
    for (int i = 0; i < m->routers; i++) {
      const MapRouter& r = m->router[i];
      sendf(req, "router 0x%04x%s%s%s, węzeł %llu, sygnał %d dBm, łącza:", r.rloc16, r.self ? " (bramka)" : "", r.leader ? " lider" : "",
            r.missing ? " BEZ ODPOWIEDZI" : "", (unsigned long long)r.node, r.rssi);
      for (int k = 0; k < 63; k++)
        if (r.lq[k]) sendf(req, " %d:%u", k, r.lq[k]);
      send(req, "\n");
    }
    for (int i = 0; i < m->children; i++)
      sendf(req, "dziecko 0x%04x rodzic 0x%04x, jakość %u, %s, węzeł %llu\n", m->child[i].rloc16, m->child[i].parent, m->child[i].lq,
            m->child[i].sleepy ? "na baterii" : "zasilane", (unsigned long long)m->child[i].node);
    free(m);
  }

  {
    // Podsumowanie zrzutu pamięci po ostatniej awarii (partycja coredump): adresy do rozwinięcia na pliku ELF tej wersji firmware.
    send(req, "\n=== Ostatnia awaria (coredump) ===\n");
    auto* cs = static_cast<esp_core_dump_summary_t*>(heap_caps_malloc(sizeof(esp_core_dump_summary_t), MALLOC_CAP_SPIRAM));
    if (cs && esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(cs) == ESP_OK) {
      sendf(req, "zadanie %s, PC 0x%08lx, przyczyna %lu, adres 0x%08lx, ELF %.16s\nślad:", cs->exc_task, (unsigned long)cs->exc_pc,
            (unsigned long)cs->ex_info.exc_cause, (unsigned long)cs->ex_info.exc_vaddr, cs->app_elf_sha256);
      for (uint32_t i = 0; i < cs->exc_bt_info.depth && i < 16; i++) sendf(req, " 0x%08lx", (unsigned long)cs->exc_bt_info.bt[i]);
      send(req, cs->exc_bt_info.corrupted ? " (ślad uszkodzony)\n" : "\n");
    } else {
      send(req, "(brak)\n");
    }
    free(cs);
  }
  {
    DumpStatus ds;
    dump_status(&ds);
    send(req, "\n=== Zrzut urządzenia (do dopisania obsługi nowego typu) ===\n");
    if (ds.state != DumpState::Done) send(req, "(nie odczytano; strona /dev, sekcja Zrzut urządzenia)\n");
    else {
      sendf(req, "węzeł %llu: %s, VID %lu, PID %lu, firmware %s; atrybutów %lu, pominiętych %lu, bez odpowiedzi %lu%s%s\n",
            (unsigned long long)ds.node, ds.product, (unsigned long)ds.vendor_id, (unsigned long)ds.product_id, ds.software,
            (unsigned long)ds.attributes, (unsigned long)ds.redacted, (unsigned long)ds.errors, ds.error[0] ? "; " : "", ds.error);
      char* buf = static_cast<char*>(heap_caps_malloc(dump_capacity(), MALLOC_CAP_SPIRAM));
      if (buf) {
        const size_t n = dump_copy(buf, dump_capacity());
        if (n) httpd_resp_send_chunk(req, buf, n);
        free(buf);
      }
    }
  }
  send_saved_log(req, "Dziennik sprzed ostatniego restartu programowego", boot_restart_log);
  send_saved_log(req, "Dziennik ostatniego startu bez Wi-Fi", boot_fail_log);
  send_saved_log(req, "Dziennik bieżący", nullptr);
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// Teksty do ukrycia przed wysłaniem: sieć Wi-Fi, konto SUPLA, nazwy kanałów i pilotów. Bez kluczy Pushover: diag.txt ich nie zawiera
// (sekcja powiadomień kasuje je przed wypisaniem, dziennik ich nie wypisuje), więc nie ma czego zastępować, a lista trafia do przeglądarki.
// E-mail SUPLA zostaje mimo wzorca e-mail w skrypcie: lista łapie też adres, którego wzorzec nie obejmie w całości (np. z apostrofem).
static esp_err_t dev_private_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/json; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  char ssid[40], server[80], email[260], j[540];
  supla_private_strings(ssid, sizeof(ssid), server, sizeof(server), email, sizeof(email));
  send(req, "[");
  const char* fixed[] = {ssid, server, email};
  bool first = true;
  auto item = [&](const char* s) {
    if (!s || !s[0]) return;
    json_str(j, sizeof(j), s);
    sendf(req, "%s\"%s\"", first ? "" : ",", j);
    first = false;
  };
  for (const char* s : fixed) item(s);
  for (int i = 0; i < registry_count(); i++) item(channel_name(i));
  for (int r = 0; r < remote_count(); r++) item(remote_get(r) ? remote_get(r)->name : nullptr);
  NotifyConfig push;
  notify_get_config(&push);
  memset(push.token, 0, sizeof(push.token));
  memset(push.user, 0, sizeof(push.user));
  item(push.device);
  {
    StatsStatus st;  // identyfikator licznika bramek (nie jest sekretem, ale w zgłoszeniu nie jest potrzebny)
    stats_status(&st);
    item(st.id);
  }
  for (int i = 0; i < notify_rule_count(); i++) {
    NotifyRule nr;
    if (notify_rule_get(i, &nr)) item(nr.text);
  }
  send(req, "]");
  return httpd_resp_send_chunk(req, nullptr, 0);
}

static const char kDevScript[] =
    "<script>"
    "(function(){"
    "var $=function(i){return document.getElementById(i)},M=$('dm'),P=$('dp'),A=$('da'),W=$('dw'),C=$('dc'),OUT='';"
    "var URL_UP='https://matter2supla-esp.zjawa.tech/api/diag';"
    "function msg(c,t){M.className=c;M.textContent=t}"
    "function esc(s){return s.replace(/[.*+?^${}()|[\\]\\\\]/g,'\\\\$&')}"
    "function anon(t,priv){"
    "priv.filter(function(s){return s&&s.length>=3}).sort(function(a,b){return b.length-a.length}).forEach(function(s){t=t.replace(new RegExp(esc(s),'g'),'[ukryte]')});"
    "return t.replace(/[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}/g,'[e-mail]')"
    ".replace(/\\b(?:[0-9a-f]{0,4}:){3,7}[0-9a-f]{1,4}(?:%\\w+)?/gi,'[adres]')"
    ".replace(/(?<![\\w])[0-9a-f]{0,4}(?::[0-9a-f]{1,4})*::(?:[0-9a-f]{1,4}:)*[0-9a-f]{0,4}/gi,function(m){return m.length>2&&/\\d/.test(m)?'[adres]':m})"
    ".replace(/\\b(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)(?:\\.(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)){3}\\b/g,'[IPv4]')"
    ".replace(/\\b[0-9a-f]{32}\\b/gi,'[id]')"
    ".replace(/(?<!ELF )\\b(0x)?(?!00000000)[0-9a-f]{16}\\b/gi,'[id]')"
    ".replace(/OpenThread-[0-9a-f]{4}/gi,'[sieć Thread]')}"
    "function prep(){msg('muted','Przygotowuję...');A.disabled=W.disabled=true;"
    "Promise.all([fetch('/dev/diag.txt',{cache:'no-store'}).then(function(r){return r.text()}),fetch('/dev/prywatne.json',{cache:'no-store'}).then(function(r){return r.json()})])"
    ".then(function(v){OUT=anon(v[0],v[1]);P.value=OUT;P.style.display='';A.disabled=W.disabled=false;"
    "msg('ok','Gotowe ('+Math.round(OUT.length/1024)+' KB). Sprawdź podgląd: nazwy, adresy, e-mail, sieć Wi-Fi i serwer SUPLA są zastąpione.')})"
    ".catch(function(e){msg('err','Błąd: '+e.message)})}"
    "var ZN=$('zn'),ZB=$('zb'),ZS=$('zs'),ZD=$('zd'),ZW=$('zw'),ZM=$('zm'),ZT=0,ZJ=null;"
    "function zshow(j){clearTimeout(ZT);ZD.style.display='none';ZJ=j.state=='done'?j:null;ZB.disabled=j.state=='running';"
    "if(j.state=='running'){ZS.className='muted';ZS.textContent='Odczytuję węzeł '+j.node+'... (atrybutów: '+j.attributes+', '+Math.round(j.bytes/1024)+' KB)';ZT=setTimeout(function(){zpoll('')},1000);return}"
    "if(j.state=='error'){ZS.className='err';ZS.textContent='Węzeł '+j.node+': '+j.error;return}"
    "if(j.state!='done'){ZS.className='muted';ZS.textContent='';return}"
    "ZS.className=j.complete?'ok':'err';"
    "ZS.textContent='Węzeł '+j.node+': '+(j.product||'?')+' (VID '+j.vid+', PID '+j.pid+(j.software?', firmware '+j.software:'')+'), atrybutów '+j.attributes+', pominiętych '+j.redacted+', bez odpowiedzi '+j.errors+', '+Math.round(j.bytes/1024)+' KB, '+(j.took/1000).toFixed(1)+' s'+(j.error?' - '+j.error:'')+(j.truncated?' - zrzut obcięty':'')+'. Zrzut jest w danych diagnostycznych.';"
    "ZD.style.display=''}"
    "function zpoll(q){fetch('/dev/zrzut'+q,{cache:'no-store'}).then(function(r){return r.json()}).then(zshow).catch(function(e){ZS.className='err';ZS.textContent='Błąd: '+e.message})}"
    "ZB.onclick=function(){ZB.disabled=true;zpoll('?start='+ZN.value)};"
    "zpoll('');"
    "function desc(){return C.value.trim()?'=== Opis problemu ===\\n'+C.value.trim()+'\\n\\n':''}"
    "function post(body){return fetch(URL_UP,{method:'POST',headers:{'Content-Type':'text/plain'},body:body}).then(function(r){return r.json().then(function(j){if(!r.ok)throw new Error(j.error||('HTTP '+r.status));return j})})}"
    "ZW.onclick=function(){var j=ZJ;if(!j)return;"
    "if(!confirm('Wysłać sam zrzut węzła '+j.node+' ('+(j.product||'?')+') na matter2supla-esp.zjawa.tech?'+(C.value.trim()?' Opis problemu z pola niżej też zostanie dołączony.':'')))return;"
    "ZW.disabled=true;ZM.className='muted';ZM.textContent='Wysyłam...';"
    "Promise.all([fetch('/dev/zrzut.json',{cache:'no-store'}).then(function(r){if(!r.ok)throw new Error('brak zrzutu');return r.text()}),fetch('/dev/prywatne.json',{cache:'no-store'}).then(function(r){return r.json()})])"
    ".then(function(v){return post(desc()+'=== Matter2Supla: dane diagnostyczne ===\\nzawartość: sam zrzut urządzenia\\n\\n=== Zrzut urządzenia (do dopisania obsługi nowego typu) ===\\nwęzeł '+j.node+': '+(j.product||'?')+', VID '+j.vid+', PID '+j.pid+', firmware '+(j.software||'?')+'; atrybutów '+j.attributes+', pominiętych '+j.redacted+', bez odpowiedzi '+j.errors+'\\n'+anon(v[0],v[1]))})"
    ".then(function(r){ZW.disabled=false;ZM.className='ok';ZM.textContent='Wysłano. Numer zgłoszenia: '+r.id+' (podaj go, opisując urządzenie).'})"
    ".catch(function(e){ZW.disabled=false;ZM.className='err';ZM.textContent='Nie wysłano: '+e.message+'. Możesz pobrać plik i przesłać go inaczej.'})};"
    "$('dg').onclick=prep;"
    "A.onclick=function(){var b=new Blob([P.value],{type:'text/plain'}),a=document.createElement('a');a.href=URL.createObjectURL(b);"
    "a.download='matter2supla-diag-anon.txt';a.click();setTimeout(function(){URL.revokeObjectURL(a.href)},1000)};"
    "W.onclick=function(){if(!confirm('Wysłać zanonimizowane dane z podglądu na matter2supla-esp.zjawa.tech?'))return;W.disabled=true;msg('muted','Wysyłam...');"
    "post(desc()+P.value)"
    ".then(function(j){msg('ok','Wysłano. Numer zgłoszenia: '+j.id+' (podaj go, opisując problem).')})"
    ".catch(function(e){W.disabled=false;msg('err','Nie wysłano: '+e.message+'. Możesz pobrać plik i przesłać go inaczej.')})};"
    "})();"
    "</script>";

// Stan zrzutu urządzenia; ?start=<węzeł> zaczyna odczyt.
static esp_err_t dev_dump_status_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/json; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const uint64_t start = query_node(req, "start");
  if (start) dump_start(start);
  DumpStatus ds;
  dump_status(&ds);
  static const char* const kStates[] = {"none", "running", "done", "error"};
  char product[140], software[80], err[180], b[700];
  json_str(product, sizeof(product), ds.product);
  json_str(software, sizeof(software), ds.software);
  json_str(err, sizeof(err), ds.error);
  snprintf(b, sizeof(b),
           "{\"state\":\"%s\",\"node\":\"%llu\",\"bytes\":%lu,\"attributes\":%lu,\"errors\":%lu,\"redacted\":%lu,\"took\":%lu,"
           "\"age\":%lu,\"truncated\":%s,\"complete\":%s,\"vid\":%lu,\"pid\":%lu,\"product\":\"%s\",\"software\":\"%s\",\"error\":\"%s\"}",
           kStates[static_cast<int>(ds.state) & 3], (unsigned long long)ds.node, (unsigned long)ds.bytes, (unsigned long)ds.attributes,
           (unsigned long)ds.errors, (unsigned long)ds.redacted, (unsigned long)ds.took_ms, (unsigned long)ds.age_s, ds.truncated ? "true" : "false",
           ds.state == DumpState::Done && !ds.error[0] ? "true" : "false", (unsigned long)ds.vendor_id, (unsigned long)ds.product_id, product,
           software, err);
  return httpd_resp_send(req, b, HTTPD_RESP_USE_STRLEN);
}

// Sam zrzut (JSON), do pobrania.
// Surowy zapis ostatniej awarii (partycja coredump) do analizy narzędziem esp-coredump z plikiem ELF tej wersji.
static esp_err_t dev_coredump_get(httpd_req_t* req, void*) {
  size_t addr = 0, size = 0;
  if (esp_core_dump_image_get(&addr, &size) != ESP_OK || size == 0) {
    httpd_resp_set_status(req, "404 Not Found");
    return httpd_resp_sendstr(req, "brak zapisu awarii");
  }
  char* buf = static_cast<char*>(heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!buf) return httpd_resp_send_500(req);
  httpd_resp_set_type(req, "application/octet-stream");
  httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"coredump.bin\"");
  esp_err_t err = ESP_OK;
  for (size_t off = 0; off < size && err == ESP_OK; off += 4096) {
    const size_t n = size - off < 4096 ? size - off : 4096;
    err = esp_flash_read(nullptr, buf, addr + off, n);
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, buf, n);
  }
  heap_caps_free(buf);
  return err == ESP_OK ? httpd_resp_send_chunk(req, nullptr, 0) : err;
}

static esp_err_t dev_dump_get(httpd_req_t* req, void*) {
  char* buf = static_cast<char*>(heap_caps_malloc(dump_capacity(), MALLOC_CAP_SPIRAM));
  const size_t n = buf ? dump_copy(buf, dump_capacity()) : 0;
  if (n == 0) {
    free(buf);
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_send(req, "brak zrzutu", HTTPD_RESP_USE_STRLEN);
  }
  DumpStatus ds;
  dump_status(&ds);
  char disp[96];
  snprintf(disp, sizeof(disp), "attachment; filename=\"matter2supla-wezel-%llu.json\"", (unsigned long long)ds.node);
  httpd_resp_set_type(req, "application/json; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "Content-Disposition", disp);
  const esp_err_t r = httpd_resp_send(req, buf, n);
  free(buf);
  return r;
}

// Lista węzłów do zrzutu: najpierw sparowane bez kanału (zwykle nieobsługiwane), potem piloty i urządzenia z kanałami.
static void send_dump_nodes(httpd_req_t* req) {
  uint64_t seen[64];
  int n = 0;
  char b[600], places[400];
  auto option = [&](uint64_t node, const char* desc) {
    if (node == 0) return;
    for (int i = 0; i < n; i++)
      if (seen[i] == node) return;
    if (n < 64) seen[n++] = node;
    snprintf(b, sizeof(b), "<option value=%llu>%llu (%s)</option>", (unsigned long long)node, (unsigned long long)node, desc);
    send(req, b);
  };
  uint64_t spare[8];
  const int ns = spare_list(spare, 8);
  for (int i = 0; i < ns; i++) option(spare[i], "sparowane bez kanału");
  for (int r = 0; r < remote_count(); r++) {
    const Remote* rem = remote_get(r);
    if (!rem) continue;
    char esc[100];
    escape_to(esc, sizeof(esc), rem->name);
    snprintf(places, sizeof(places), "pilot %d%s%s", r + 1, rem->name[0] ? ": " : "", esc);
    option(rem->node, places);
  }
  uint64_t nodes[48];
  const int nn = collect_nodes(nodes, 48);
  for (int i = 0; i < nn; i++) {
    node_summary(nodes[i], places, sizeof(places));
    option(nodes[i], places);
  }
}

static esp_err_t dev_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "diagnostyka", nullptr);
  send(req, "<div class=box><h3>Zrzut urządzenia</h3><p class=muted>Wszystkie atrybuty wybranego urządzenia Matter (endpointy, typy, klastry, "
            "obsługiwane funkcje i komendy, wartości): materiał do dopisania obsługi nowego typu urządzenia. Urządzenie na baterii wybudź "
            "przyciskiem tuż przed odczytem. Zrzut trafia do danych diagnostycznych niżej. Numer seryjny, unikalny identyfikator, nazwa, miejsce i etykiety "
            "nadane w innych aplikacjach oraz klastry z danymi sieci i poświadczeniami są pomijane już w bramce.</p>"
            "<div class=row><select id=zn>");
  send_dump_nodes(req);
  send(req, "</select><button type=button class=s id=zb>Odczytaj</button></div><p id=zs class=muted></p>"
            "<div id=zd class=row style=\"display:none\"><a class=\"s s2\" href=\"/dev/zrzut.json\" download>Pobierz sam zrzut (JSON)</a>"
            "<button type=button class=s id=zw>Wyślij sam zrzut</button></div><p id=zm class=muted></p></div>"
            "<div class=box><h3>Dane diagnostyczne</h3><p class=muted>Wersja i stan bramki, historia startów, kanały, grupy, piloty, reguły, "
            "ostatnia mapa sieci, zrzut urządzenia i dzienniki (bieżący, sprzed ostatniego restartu, ze startu bez Wi-Fi). Pełne dane zawierają nazwy, adresy w sieci "
            "i dane konta SUPLA - zostaw je u siebie. Do wysłania przygotuj wersję zanonimizowaną: przeglądarka zastępuje nazwę sieci Wi-Fi, "
            "serwer i e-mail SUPLA, nazwy kanałów i pilotów, adresy IP, adresy urządzeń i identyfikatory; przed wysłaniem widać, co wyjdzie. "
            "Wysłane zgłoszenie trafia do autora projektu, służy tylko do diagnozy i jest usuwane po 90 dniach.</p>"
            "<div class=row><a class=\"s s2\" href=\"/dev/diag.txt\" download>Pobierz pełne dane</a>"
            "<button type=button class=s id=dg>Przygotuj zanonimizowane</button></div>"
            "<p id=dm class=muted></p>"
            "<textarea id=dp readonly style=\"display:none;width:100%;height:50vh;font:11px monospace;white-space:pre\"></textarea>"
            "<label for=dc>Opis problemu (opcjonalnie, trafi na początek zgłoszenia bez anonimizacji: nie wpisuj w nim haseł ani danych, których nie chcesz przekazać)</label><textarea id=dc maxlength=2000 style=\"width:100%;height:5em\"></textarea>"
            "<div class=row><button type=button class=\"s s2\" id=da disabled>Pobierz zanonimizowane</button>"
            "<button type=button class=s id=dw disabled>Wyślij na matter2supla-esp.zjawa.tech</button></div></div>");
  send(req, kDevScript);
  send(req, "</main></body></html>");
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// ------------------------------------------------------------------------------------------------------------- /logi
// Podgląd dziennika bramki (ostatnie wpisy z pamięci). Strona pobiera tekst z /logi.txt co 2 s.
static esp_err_t logs_txt_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const size_t cap = log_capacity();
  char* buf = static_cast<char*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
  if (!buf) return httpd_resp_send(req, "brak pamięci", HTTPD_RESP_USE_STRLEN);
  // /logi.txt?start - zapisany dziennik ostatniego startu bez Wi-Fi.
  char q[16] = "";
  const bool has_q = httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK;
  const bool fail = has_q && strncmp(q, "start", 5) == 0, rst = has_q && strncmp(q, "restart", 7) == 0;
  size_t n = fail ? boot_fail_log(buf, cap) : rst ? boot_restart_log(buf, cap) : log_copy(buf, cap);
  if (fail && n == 0) n = snprintf(buf, cap, "(brak - nie było jeszcze startu bez Wi-Fi)");
  if (rst && n == 0) n = snprintf(buf, cap, "(brak - nie było jeszcze restartu programowego)");
  const esp_err_t err = httpd_resp_send(req, buf, n);
  free(buf);
  return err;
}

static esp_err_t logs_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send_page_start(req, "logi", "/logi", "<style>main{max-width:none}</style>");
  send(req, "<div class=box><h3>Dziennik bramki</h3><p class=muted>Ostatnie wpisy z pamięci bramki (giną po restarcie), odświeżane co 2 s. "
            "Pominięte są wpisy o każdym pakiecie Matter i skanowaniu Bluetooth; ostrzeżenia i błędy są zawsze. Czas w nawiasie to milisekundy "
            "od startu bramki. Dziennik może zawierać adresy urządzeń w sieci: nie publikuj go w całości.</p>"
            "<div class=row><button type=button class=\"s s2\" id=lp>Wstrzymaj</button><a class=\"s s2\" href=\"/logi.txt\" download=\"matter2supla-log.txt\">Pobierz</a></div>"
            "<pre id=lg style=\"font-size:11px;line-height:1.35;white-space:pre;max-height:75vh;overflow:auto;background:#111;color:#ddd;"
            "padding:8px;border-radius:6px\">wczytuję...</pre></div>");
  // Historia startów: co działo się z bramką wcześniej, także wtedy, gdy nie była dostępna w sieci.
  send(req, "<div class=box><h3>Ostatnie starty</h3><p class=muted>Od najnowszego. Czas pracy jest zapisywany po 10, 20, 30, 60, 120 i 300 s, więc "
            "krótki czas przy kolejnych startach oznacza restarty w pętli. „Bez Wi-Fi” znaczy, że bramka nie dostała adresu z sieci. "
            "Sygnał poniżej ok. -75 dBm jest słaby.</p><table>"
            "<tr><th>Start</th><th>Przyczyna</th><th>Wi-Fi</th><th>Czas pracy</th><th>Szczegóły Wi-Fi</th></tr>");
  BootRecord hist[kBootHistory];
  const int boots = boot_history(hist, kBootHistory);
  for (int i = 0; i < boots; i++) {
    char row[420], up[32], det[200];
    int dn = 0;
    det[0] = 0;
    if (hist[i].rssi) dn += snprintf(det + dn, sizeof(det) - dn, "sygnał %d dBm", (int)hist[i].rssi);
    if (hist[i].disc_count) {
      dn += snprintf(det + dn, sizeof(det) - dn, "%srozłączeń: %u%s, ostatnie: %s (%u)", dn ? "; " : "", (unsigned)hist[i].disc_count,
                     hist[i].disc_count == 255 ? "+" : "", wifi_reason_name(hist[i].disc_reason), (unsigned)hist[i].disc_reason);
      if (hist[i].disc_rssi && dn < (int)sizeof(det)) snprintf(det + dn, sizeof(det) - dn, " przy %d dBm", (int)hist[i].disc_rssi);
    }
    if (i == 0) snprintf(up, sizeof(up), "trwa");
    else if (hist[i].uptime_s == 65535) snprintf(up, sizeof(up), "ponad godzinę");
    else if (hist[i].uptime_s >= 300) snprintf(up, sizeof(up), "ponad 5 min");
    else if (hist[i].uptime_s == 0) snprintf(up, sizeof(up), "poniżej 10 s");
    else snprintf(up, sizeof(up), "co najmniej %u s", (unsigned)hist[i].uptime_s);
    snprintf(row, sizeof(row), "<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>",
             i == 0 ? "bieżący" : (i == 1 ? "poprzedni" : "wcześniejszy"), reset_reason_name(hist[i].reason),
             hist[i].wifi ? "tak" : (i == 0 ? "jeszcze nie" : "bez Wi-Fi"), up, det);
    send(req, row);
  }
  send(req, "</table><p class=muted>Gdy bramka przez 30 s nie dostanie adresu z sieci, zapisuje początek i koniec dziennika: "
            "<a href=\"/logi.txt?start\" target=_blank>dziennik ostatniego startu bez Wi-Fi</a>. Przy restarcie programowym (aktualizacja, zmiana "
            "ustawień, awaria radia) zapisuje koniec dziennika: <a href=\"/logi.txt?restart\" target=_blank>dziennik sprzed ostatniego restartu</a>.</p></div>"
            "<script>(function(){var p=document.getElementById('lg'),b=document.getElementById('lp'),on=true;"
            "function g(){if(!on)return;fetch('/logi.txt',{cache:'no-store'}).then(function(r){return r.text()}).then(function(t){"
            "var end=p.scrollTop+p.clientHeight>=p.scrollHeight-20;p.textContent=t||'(pusto)';if(end)p.scrollTop=p.scrollHeight;}).catch(function(){})}"
            "b.onclick=function(){on=!on;b.textContent=on?'Wstrzymaj':'Wznów';g()};g();setInterval(g,2000);})();</script></main></body></html>");
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// Odnośniki na stronie głównej panelu supla-device.
class M2sLinks : public Supla::HtmlElement {
 public:
  M2sLinks() : Supla::HtmlElement(Supla::HTML_SECTION_BUTTON_BEFORE) {}
  void send(Supla::WebSender* sender) override {
    if (remote_count() > 0 || rules_available()) sender->send("<a class=\"wide-link\" href=\"/akcje\">Akcje lokalne (piloty, czujniki, progi pomiarów)</a>");
    sender->send("<a class=\"wide-link\" href=\"/powiadomienia\">Powiadomienia (Pushover)</a>");
    sender->send("<a class=\"wide-link\" href=\"/mapa\">Mapa sieci Thread</a>");
    sender->send("<a class=\"wide-link\" href=\"/matter\">Matter: urządzenia i parowanie</a>"
                 "<a class=\"wide-link\" href=\"/ota\">Aktualizacja firmware</a>"
                 "<a class=\"wide-link\" href=\"/haslo\">Hasło panelu</a>"
                 "<a class=\"wide-link\" href=\"/kopia\">Kopia zapasowa</a>");
  }
};

static Supla::EspIdfWebServer::CustomPage g_page_matter;
static Supla::EspIdfWebServer::CustomPage g_page_ota;
static Supla::EspIdfWebServer::CustomPage g_page_otad;
static Supla::EspIdfWebServer::CustomPage g_page_jsqr;
static Supla::EspIdfWebServer::CustomPage g_page_haslo;
static Supla::EspIdfWebServer::CustomPage g_page_advanced;
static Supla::EspIdfWebServer::CustomPage g_page_actions;
static Supla::EspIdfWebServer::CustomPage g_page_notify;
static Supla::EspIdfWebServer::CustomPage g_page_logs;
static Supla::EspIdfWebServer::CustomPage g_page_logs_txt;
static Supla::EspIdfWebServer::CustomPage g_page_map;
static Supla::EspIdfWebServer::CustomPage g_page_map_json;
static Supla::EspIdfWebServer::CustomPage g_page_dev;
static Supla::EspIdfWebServer::CustomPage g_page_dev_diag;
static Supla::EspIdfWebServer::CustomPage g_page_dev_private;
static Supla::EspIdfWebServer::CustomPage g_page_dev_dump_status;
static Supla::EspIdfWebServer::CustomPage g_page_dev_dump;
static Supla::EspIdfWebServer::CustomPage g_page_dev_coredump;
static Supla::EspIdfWebServer::CustomPage g_page_backup;
static Supla::EspIdfWebServer::CustomPage g_page_backup_file;
static Supla::EspIdfWebServer::CustomPage g_page_energy_json;

void web_register(Supla::EspIdfWebServer* server) {
  g_server = server;
  g_page_matter.uri = "/matter";
  g_page_matter.getHandler = matter_get;
  g_page_matter.postHandler = matter_post;
  g_page_matter.factoryDefaultPolicy = Supla::EspIdfWebServer::CustomPageFactoryDefaultPolicy::AllowWithoutPassword;
  g_page_ota.uri = "/ota";
  g_page_ota.getHandler = ota_get;
  g_page_ota.postHandler = ota_post;
  g_page_ota.factoryDefaultPolicy = Supla::EspIdfWebServer::CustomPageFactoryDefaultPolicy::AllowWithoutPassword;
  g_page_jsqr.uri = "/jsqr.js";
  g_page_jsqr.getHandler = jsqr_get;
  g_page_jsqr.factoryDefaultPolicy = Supla::EspIdfWebServer::CustomPageFactoryDefaultPolicy::AllowWithoutPassword;
  g_page_haslo.uri = "/haslo";
  g_page_haslo.getHandler = haslo_get;
  g_page_haslo.postHandler = haslo_post;
  g_page_haslo.factoryDefaultPolicy = Supla::EspIdfWebServer::CustomPageFactoryDefaultPolicy::AllowWithoutPassword;
  g_page_advanced.uri = "/zaawansowane";
  g_page_advanced.getHandler = advanced_get;
  g_page_advanced.postHandler = advanced_post;
  g_page_advanced.factoryDefaultPolicy = Supla::EspIdfWebServer::CustomPageFactoryDefaultPolicy::AllowWithoutPassword;
  g_page_actions.uri = "/akcje";
  g_page_actions.getHandler = actions_get;
  g_page_actions.postHandler = actions_post;
  g_page_actions.factoryDefaultPolicy = Supla::EspIdfWebServer::CustomPageFactoryDefaultPolicy::AllowWithoutPassword;
  if (!server->registerCustomPage(&g_page_actions)) ESP_LOGW(TAG, "nie zarejestrowano /akcje");
  g_page_notify.uri = "/powiadomienia";
  g_page_notify.getHandler = notify_get;
  g_page_notify.postHandler = notify_post;
  if (!server->registerCustomPage(&g_page_notify)) ESP_LOGW(TAG, "nie zarejestrowano /powiadomienia");
  g_page_logs.uri = "/logi";
  g_page_logs.getHandler = logs_get;
  if (!server->registerCustomPage(&g_page_logs)) ESP_LOGW(TAG, "nie zarejestrowano /logi");
  g_page_logs_txt.uri = "/logi.txt";
  g_page_logs_txt.getHandler = logs_txt_get;
  if (!server->registerCustomPage(&g_page_logs_txt)) ESP_LOGW(TAG, "nie zarejestrowano /logi.txt");
  g_page_map.uri = "/mapa";
  g_page_map.getHandler = map_get_page;
  if (!server->registerCustomPage(&g_page_map)) ESP_LOGW(TAG, "nie zarejestrowano /mapa");
  g_page_map_json.uri = "/mapa.json";
  g_page_map_json.getHandler = map_json_get;
  if (!server->registerCustomPage(&g_page_map_json)) ESP_LOGW(TAG, "nie zarejestrowano /mapa.json");
  g_page_dev.uri = "/dev";
  g_page_dev.getHandler = dev_get;
  if (!server->registerCustomPage(&g_page_dev)) ESP_LOGW(TAG, "nie zarejestrowano /dev");
  g_page_dev_diag.uri = "/dev/diag.txt";
  g_page_dev_diag.getHandler = dev_diag_get;
  if (!server->registerCustomPage(&g_page_dev_diag)) ESP_LOGW(TAG, "nie zarejestrowano /dev/diag.txt");
  g_page_dev_private.uri = "/dev/prywatne.json";
  g_page_dev_private.getHandler = dev_private_get;
  if (!server->registerCustomPage(&g_page_dev_private)) ESP_LOGW(TAG, "nie zarejestrowano /dev/prywatne.json");
  g_page_dev_dump_status.uri = "/dev/zrzut";
  g_page_dev_dump_status.getHandler = dev_dump_status_get;
  if (!server->registerCustomPage(&g_page_dev_dump_status)) ESP_LOGW(TAG, "nie zarejestrowano /dev/zrzut");
  g_page_dev_coredump.uri = "/dev/coredump.bin";
  g_page_dev_coredump.getHandler = dev_coredump_get;
  if (!server->registerCustomPage(&g_page_dev_coredump)) ESP_LOGW(TAG, "nie zarejestrowano /dev/coredump.bin");
  g_page_dev_dump.uri = "/dev/zrzut.json";
  g_page_dev_dump.getHandler = dev_dump_get;
  if (!server->registerCustomPage(&g_page_dev_dump)) ESP_LOGW(TAG, "nie zarejestrowano /dev/zrzut.json");
  g_page_backup.uri = "/kopia";
  g_page_backup.getHandler = backup_get;
  g_page_backup.postHandler = backup_post;
  if (!server->registerCustomPage(&g_page_backup)) ESP_LOGW(TAG, "nie zarejestrowano /kopia");
  g_page_backup_file.uri = "/kopia.m2s";
  g_page_backup_file.getHandler = backup_file_get;
  if (!server->registerCustomPage(&g_page_backup_file)) ESP_LOGW(TAG, "nie zarejestrowano /kopia.m2s");
  g_page_energy_json.uri = "/energia.json";
  g_page_energy_json.getHandler = energy_json_get;
  if (!server->registerCustomPage(&g_page_energy_json)) ESP_LOGW(TAG, "nie zarejestrowano /energia.json");
  if (!server->registerCustomPage(&g_page_advanced)) ESP_LOGW(TAG, "nie zarejestrowano /zaawansowane");
  if (!server->registerCustomPage(&g_page_haslo)) ESP_LOGW(TAG, "nie zarejestrowano /haslo");
  if (!server->registerCustomPage(&g_page_jsqr)) ESP_LOGW(TAG, "nie zarejestrowano /jsqr.js");
  if (!server->registerCustomPage(&g_page_matter)) ESP_LOGW(TAG, "nie zarejestrowano /matter");
  if (!server->registerCustomPage(&g_page_ota)) ESP_LOGW(TAG, "nie zarejestrowano /ota");
  g_page_otad.uri = "/ota-urzadzenia";
  g_page_otad.getHandler = otad_get;
  g_page_otad.postHandler = otad_post;
  if (!server->registerCustomPage(&g_page_otad)) ESP_LOGW(TAG, "nie zarejestrowano /ota-urzadzenia");
  // Stos w PSRAM: zadanie działa cały czas, a robi tylko zapytanie HTTPS (bez operacji na flash, których nie wolno robić ze stosem w PSRAM).
  xTaskCreateWithCaps(update_check_task, "m2s_upd", 8192, nullptr, 3, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  new M2sLinks;
}

}  // namespace m2s
