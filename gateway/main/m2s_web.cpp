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
#include <esp_ota_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>
#include <supla/network/html_element.h>
#include <supla/network/web_sender.h>

#include "m2s_auth.h"
#include "m2s_pair.h"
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
static volatile int g_check_state = 0; // 0 nie sprawdzano, 1 w toku, 2 sprawdzono, 3 błąd
static volatile bool g_check_busy = false;

static const char* current_version() { return esp_app_get_description()->version; }

// Wersje X.Y.Z (z opcjonalnym "v"); wersja bez cyfr (budowa rozwojowa) jest uznawana za starszą od każdej wydanej.
static bool parse_version(const char* s, int v[3]) {
  if (*s == 'v') s++;
  if (*s < '0' || *s > '9') return false;
  v[0] = v[1] = v[2] = 0;
  for (int i = 0; i < 3 && *s; i++) {
    v[i] = atoi(s);
    while (*s >= '0' && *s <= '9') s++;
    if (*s == '.') s++; else break;
  }
  return true;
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
  char* body = static_cast<char*>(heap_caps_calloc(1, 512, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  bool ok = false;
  if (body) {
    esp_http_client_config_t cfg = {};
    cfg.url = VERSION_URL;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 15000;
    cfg.event_handler = version_http_event;
    cfg.user_data = body;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c) {
      if (esp_http_client_perform(c) == ESP_OK && esp_http_client_get_status_code(c) == 200) {
        const char* k = strstr(body, "\"version\"");
        const char* q = k ? strchr(k + 9, '"') : nullptr;  // pierwszy cudzysłów po kluczu: początek wartości
        if (q) {
          q++;
          size_t n = 0;
          while (q[n] && q[n] != '"' && n < sizeof(g_latest) - 1) n++;
          if (n > 0) { memcpy(g_latest, q, n); g_latest[n] = 0; ok = true; }
        }
      }
      esp_http_client_cleanup(c);
    }
    heap_caps_free(body);
  }
  g_check_state = ok ? 2 : 3;
  g_check_busy = false;
}

// Raz na dobę (pierwszy raz 10 min po starcie) sprawdza, czy jest nowsze wydanie. Tylko informuje, nic nie instaluje.
static void update_check_task(void*) {
  vTaskDelay(pdMS_TO_TICKS(10 * 60 * 1000));
  while (true) {
    check_update_now();
    vTaskDelay(pdMS_TO_TICKS(24 * 60 * 60 * 1000));
  }
}

static void check_task_once(void*) {
  check_update_now();
  vTaskDelete(nullptr);
}


static const char kHead[] =
    "<!doctype html><html lang=pl><head><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
    "<title>Matter2Supla</title><style>"
    "body{font-family:Helvetica,Arial,sans-serif;background:#00d151;color:#fff;margin:0;padding:20px 10px}"
    "main{max-width:640px;margin:0 auto}h1{font-weight:300;font-size:26px}"
    ".box{background:#fff;color:#000;border-radius:10px;padding:8px 14px;margin:12px 0;box-shadow:0 5px 6px rgba(0,0,0,.3)}"
    "table{width:100%;border-collapse:collapse;font-size:14px}td,th{padding:6px 4px;border-bottom:1px solid #eee;text-align:left}"
    "input,select{width:100%;padding:6px;border:1px solid #ccc;border-radius:6px;font:inherit;box-sizing:border-box}"
    "button,a.b{display:block;background:#000;color:#fff;text-align:center;border:0;border-radius:10px;padding:10px;margin:10px 0;"
    "text-decoration:none;cursor:pointer;font-size:16px;width:100%;box-sizing:border-box}"
    ".ok{color:#0a7a2f}.err{color:#a30000}.muted{color:#666;font-size:12px}"
    ".sw{display:inline-block;width:14px;height:14px;border-radius:50%;border:1px solid #888;vertical-align:middle;margin-right:6px}"
    "tr.sub td{background:#fafafa;font-size:13px}tr.sub td:nth-child(2){padding-left:22px}"
    "td form{margin:0}button.s{display:inline-block;width:auto;margin:0;padding:4px 8px;font-size:12px;border-radius:6px}"
    ".row{display:flex;gap:8px}.row button{margin:6px 0}</style>";

static Supla::EspIdfWebServer* g_server = nullptr;

static void send(httpd_req_t* req, const char* s) { httpd_resp_sendstr_chunk(req, s); }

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

// jsQR 1.4.0 (Apache-2.0, plik web/jsqr.js.gz) do odczytu kodu QR ze zdjęcia w przeglądarce.
static esp_err_t jsqr_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "application/javascript");
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
  return httpd_resp_send(req, reinterpret_cast<const char*>(jsqr_gz_start), jsqr_gz_end - jsqr_gz_start);
}


static const char* kind_label(uint8_t kind) {
  switch (kind) {
    case kKindMeter: return "licznik energii";
    case kKindLightGroup: return "grupa świateł (biel)";
    case kKindRgbLightGroup: return "grupa świateł (RGB)";
    case kKindLight: return "światło (biel)";
    case kKindRgbLight: return "światło RGB";
    case kKindClimate: return "temperatura i wilgotność";
    case kKindThermo: return "temperatura";
    case kKindCo2: return "CO2";
    case kKindPm25: return "pył PM2.5";
    case kKindLeak: return "czujnik zalania";
    case kKindMotion: return "czujnik ruchu";
    case kKindContact: return "czujnik otwarcia";
    default: return "przekaźnik";
  }
}

// Kółko w kolorze, jaki świeci żarówka (color < 0: nic).
static void send_swatch(httpd_req_t* req, int32_t color) {
  if (color < 0) return;
  char b[64];
  snprintf(b, sizeof(b), "<span class=sw style=\"background:#%06X\"></span>", (unsigned)color & 0xFFFFFF);
  send(req, b);
}

// Przycisk „Lokalizuj”: urządzenie sygnalizuje się (Identify) przez 10 s.
static void send_locate(httpd_req_t* req, int channel, int member) {
  char b[160];
  send(req, "<form method=post>");
  send_csrf(req);
  snprintf(b, sizeof(b), "<input type=hidden name=action value=identify><input type=hidden name=ch value=%d><input type=hidden name=m value=%d>", channel, member);
  send(req, b);
  send(req, "<button class=s>Lokalizuj</button></form>");
}

// ---------------------------------------------------------------------------------------------------------------- /matter

static esp_err_t matter_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  const PairStatus st = pair_status();
  send(req, kHead);
  if (st.state == PairState::Running) send(req, "<meta http-equiv=refresh content=3>");
  send(req, "</head><body><main><h1>Matter2Supla: urządzenia</h1>");

  if (update_available()) {
    char banner[200];
    snprintf(banner, sizeof(banner), "<div class=box><p class=ok>Dostępna aktualizacja firmware: <b>%s</b> (masz %s). <a href=\"/ota\">Przejdź do aktualizacji</a></p></div>", g_latest, current_version());
    send(req, banner);
  }
  send(req, "<div class=box><h3>Kanały SUPLA</h3><table><tr><th>Nr</th><th>Węzeł</th><th>Rodzaj</th><th>Stan</th><th></th></tr>");
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    char row[200], desc[128];
    entry_describe(i, desc, sizeof(desc));
    char who[40];
    const bool is_group = e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup;
    if (is_group) snprintf(who, sizeof(who), "grupa %u", (unsigned)e->endpoint + 1);
    else snprintf(who, sizeof(who), "%llu / %u", (unsigned long long)e->node, e->endpoint);
    snprintf(row, sizeof(row), "<tr><td>%d</td><td>%s</td><td>%s</td><td>", i, who, kind_label(e->kind));
    send(req, row);
    send_swatch(req, entry_color(i));
    send_escaped(req, desc);
    send(req, "</td><td>");
    if (e->kind != kKindMeter && (e->kind <= kKindRelay || e->kind == kKindLight || e->kind == kKindRgbLight || is_group)) send_locate(req, i, -1);
    send(req, "</td></tr>");
    if (is_group) {
      for (int m = 0; m < entry_member_count(i); m++) {
        uint64_t mn = 0;
        uint16_t me = 0;
        int32_t color = -1;
        char md[128];
        if (!entry_member_info(i, m, &mn, &me, md, sizeof(md), &color)) break;
        snprintf(row, sizeof(row), "<tr class=sub><td></td><td>&#8627; %llu / %u</td><td>żarówka</td><td>", (unsigned long long)mn, (unsigned)me);
        send(req, row);
        send_swatch(req, color);
        send_escaped(req, md);
        send(req, "</td><td>");
        send_locate(req, i, m);
        send(req, "</td></tr>");
      }
    }
  }
  if (registry_count() == 0) send(req, "<tr><td colspan=5>Brak kanałów. Sparuj pierwsze urządzenie poniżej.</td></tr>");
  send(req, "</table><p class=muted>Kolejność kanałów jest trwała (SUPLA): kanały można tylko dopisywać.</p></div>");

  send(req, "<div class=box><h3>Sieć Thread</h3>");
  if (thread_active()) {
    send(req, "<p class=ok>Sieć Thread jest skonfigurowana.</p>");
  } else {
    send(req, "<p class=err>Brak sieci Thread.</p><form method=post>");
    send_csrf(req);
    send(req, "<input type=hidden name=action value=thread><button>Utwórz sieć Thread</button></form>");
  }
  send(req, "</div>");

  send(req, "<div class=box><h3>Grupy świateł</h3><p class=muted>Grupa to jeden kanał SUPLA sterujący wieloma żarówkami (jednorodnymi: same z bielą albo same RGB). Utwórz grupę, a potem przy parowaniu wybierz ją w polu „Po sparowaniu”. Kanał grupy pojawia się w SUPLA po najbliższym restarcie bramki (następuje po sparowaniu).</p>");
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    char line[200];
    snprintf(line, sizeof(line), "<p>Grupa %d (%s): %u żarówek", g + 1, grp->kind == kKindRgbLight ? "RGB" : "biel", (unsigned)grp->count);
    send(req, line);
    for (int k = 0; k < grp->count; k++) {
      snprintf(line, sizeof(line), "%s %llu/%u", k ? "," : " -", (unsigned long long)grp->m[k].node, (unsigned)grp->m[k].endpoint);
      send(req, line);
    }
    send(req, "</p>");
  }
  if (group_count() == 0) send(req, "<p>Brak grup.</p>");
  send(req, "<form method=post>");
  send_csrf(req);
  send(req, "<input type=hidden name=action value=newgroup><p>Nowa grupa<select name=kind><option value=light>z regulacją bieli</option><option value=rgb>kolorowa RGB</option></select></p><button>Utwórz grupę</button></form></div>");

  send(req, "<div class=box><h3>Parowanie urządzenia Matter</h3>");
  if (st.state != PairState::Idle) {
    send(req, st.state == PairState::Success ? "<p class=ok>" : (st.state == PairState::Failed ? "<p class=err>" : "<p>"));
    send_escaped(req, st.message);
    send(req, "</p>");
  }
  send(req,
       "<p class=muted>Urządzenie musi być w trybie parowania. Kod z naklejki lub z kodu QR, zaczyna się od MT:, albo 11-cyfrowy kod ręczny bez myślników.</p>"
       "<form method=post>");
  send_csrf(req);
  send(req,
       "<input type=hidden name=action value=pair>"
       "<p>Kod QR z naklejki</p><div class=row><button type=button id=bcam>Zrób zdjęcie</button>"
       "<button type=button id=bgal>Wybierz z galerii</button></div>"
       "<input type=file accept=\"image/*\" capture=environment id=pcam style=display:none>"
       "<input type=file accept=\"image/*\" id=pgal style=display:none>"
       "<p class=muted id=qrmsg>Zrób zdjęcie kodu QR z bliska (kod na środku kadru, bez odblasków) albo wpisz kod ręcznie poniżej.</p>"
       "<p>Kod parowania<input name=code id=code placeholder=\"MT:... lub 11 cyfr\" maxlength=40 autocomplete=off></p>"
       "<p>Typ urządzenia<select name=profile><option value=auto>Rozpoznaj automatycznie (zalecane)</option><option value=grillplats>GRILLPLATS (przekaźnik + licznik energii), wymuś</option>"
       "<option value=light>Żarówka z regulacją bieli (KAJPLATS WS)</option><option value=rgb>Żarówka kolorowa RGB (KAJPLATS CWS)</option><option value=relay>Gniazdko / przełącznik (sam przekaźnik)</option></select></p>"
       "<p>Po sparowaniu (dotyczy żarówek)<select name=group><option value=-1>osobny kanał SUPLA</option>");
  for (int g = 0; g < group_count(); g++) {
    char opt[120];
    snprintf(opt, sizeof(opt), "<option value=%d>dodaj do grupy %d (%s, %u żarówek)</option>", g, g + 1, group_get(g)->kind == kKindRgbLight ? "RGB" : "biel", (unsigned)group_get(g)->count);
    send(req, opt);
  }
  send(req,
       "</select></p><button>Paruj</button></form>"
       "<script src=\"/jsqr.js\"></script>"
       // Zdjęcie bez HTTPS: <input capture> otwiera aparat telefonu (getUserMedia wymaga HTTPS).
       // jsQR słabo znajduje mały kod na dużym zdjęciu, więc przeglądamy całe zdjęcie, środek
       // i 9 zachodzących na siebie ćwiartek w kilku rozdzielczościach, aż trafimy na kod MT:.
       "<script>(function(){function $(i){return document.getElementById(i)}var m=$('qrmsg'),c=$('code');"
       "$('bcam').onclick=function(){$('pcam').click()};$('bgal').onclick=function(){$('pgal').click()};"
       "function go(e){var f=e.target.files[0];e.target.value='';if(!f)return;m.textContent='Odczytuję kod...';"
       "var img=new Image();img.onload=function(){URL.revokeObjectURL(img.src);var W=img.naturalWidth,H=img.naturalHeight,"
       "R=[[0,0,1],[.2,.2,.6],[.3,.3,.4]],J=[],i=0,other=0;for(var y=0;y<3;y++)for(var x=0;x<3;x++)R.push([x*.25,y*.25,.5]);"
       "[800,500,1200].forEach(function(t){R.forEach(function(r){J.push([r,t])})});"
       "function step(){if(i>=J.length){m.textContent=other?'Odczytano kod QR, ale to nie jest kod Matter (MT:...).':"
       "'Nie znaleziono kodu QR. Zrób zdjęcie z bliższej odległości, prostopadle i bez odblasków, albo wpisz kod ręcznie.';return;}"
       "var r=J[i][0],t=J[i][1];i++;m.textContent='Odczytuję kod... '+Math.round(100*i/J.length)+'%';"
       "var sw=W*r[2],sh=H*r[2],s=Math.min(1,t/Math.max(sw,sh)),cv=document.createElement('canvas');"
       "cv.width=Math.max(1,Math.round(sw*s));cv.height=Math.max(1,Math.round(sh*s));var x=cv.getContext('2d');"
       "x.drawImage(img,W*r[0],H*r[1],sw,sh,0,0,cv.width,cv.height);"
       "var q=jsQR(x.getImageData(0,0,cv.width,cv.height).data,cv.width,cv.height,{inversionAttempts:'attemptBoth'});"
       "if(q&&q.data&&q.data.indexOf('MT:')===0){c.value=q.data;m.textContent='Odczytano kod '+q.data.slice(0,5)+'... Wybierz typ urządzenia i kliknij Paruj.';return;}"
       "if(q&&q.data)other=1;setTimeout(step,0);}step();};"
       "img.onerror=function(){m.textContent='Nie można otworzyć zdjęcia.';};img.src=URL.createObjectURL(f);}"
       "$('pcam').onchange=go;$('pgal').onchange=go;})();</script></div>");

  char mem[100];
  snprintf(mem, sizeof(mem), "<p class=muted>Wolna pamięć: %u KB wewnętrznej, %u KB PSRAM</p>",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  send(req, mem);
  send(req, "<a class=b href=\"/\">Ustawienia SUPLA i Wi-Fi</a><a class=b href=\"/ota\">Aktualizacja firmware</a><a class=b href=\"/haslo\">Hasło panelu</a></main></body></html>");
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
    // pierwsze znaki kodu zdarza się wkleić z odstępem lub dużymi/małymi literami
    char* p = code;
    while (*p == ' ') p++;
    post.getValue("group", groupv, sizeof(groupv));
    pair_start(p, profile, groupv[0] ? atoi(groupv) : -1);
  } else if (strcmp(action, "identify") == 0) {
    char ch[8] = {}, mm[8] = {};
    post.getValue("ch", ch, sizeof(ch));
    post.getValue("m", mm, sizeof(mm));
    entry_identify(atoi(ch), mm[0] ? atoi(mm) : -1);
  } else if (strcmp(action, "newgroup") == 0) {
    char kind[8] = {};
    post.getValue("kind", kind, sizeof(kind));
    group_create(strcmp(kind, "rgb") == 0 ? kKindRgbLight : kKindLight);
  }
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/matter");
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

static esp_err_t ota_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send(req, kHead);
  if (g_ota_state == 1) send(req, "<meta http-equiv=refresh content=2>");
  send(req, "</head><body><main><h1>Aktualizacja firmware</h1><div class=box>");
  const esp_app_desc_t* app = esp_app_get_description();
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  char info[300];
  snprintf(info, sizeof(info), "<p>Projekt: %s<br>Zbudowano: %s %s<br>Działa z partycji: %s, następna: %s</p>", app->project_name,
           app->date, app->time, running ? running->label : "?", next ? next->label : "?");
  send(req, info);
  if (g_ota_state != 0) {
    send(req, g_ota_state == 2 ? "<p class=ok>" : (g_ota_state == 3 ? "<p class=err>" : "<p>"));
    send_escaped(req, g_ota_message);
    send(req, "</p>");
  }
  char ver[200];
  snprintf(ver, sizeof(ver), "<p>Wersja firmware: <b>%s</b></p>", current_version());
  send(req, ver);
  if (g_check_state == 1) {
    send(req, "<p>Sprawdzam dostępną wersję...</p>");
  } else if (g_check_state == 3) {
    send(req, "<p class=err>Nie udało się sprawdzić dostępnej wersji (brak połączenia z GitHubem albo brak wydania).</p>");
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
       "<p class=muted>Pobierany jest plik aplikacji (bez bootloadera i ustawień). Po zapisaniu bramka restartuje się; "
       "przy błędzie zostaje dotychczasowe firmware. Pobieranie trwa ok. minutę.</p></div>"
       "<a class=b href=\"/matter\">Urządzenia Matter</a><a class=b href=\"/\">Ustawienia SUPLA i Wi-Fi</a></main></body></html>");
  return httpd_resp_sendstr_chunk(req, nullptr);
}

static esp_err_t ota_post(httpd_req_t* req, const Supla::EspIdfWebServer::CustomPostRequest& post, void*) {
  char url[200] = {}, action[12] = {};
  post.getValue("url", url, sizeof(url));
  post.getValue("action", action, sizeof(action));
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

// -------------------------------------------------------------------------------------------------------------- /haslo

static char g_pw_message[100] = {};

static esp_err_t haslo_get(httpd_req_t* req, void*) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  send(req, kHead);
  send(req, "</head><body><main><h1>Hasło panelu</h1><div class=box>");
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
  if (auth_has_password()) send(req, "<a class=b href=\"/matter\">Urządzenia Matter</a><a class=b href=\"/\">Ustawienia SUPLA i Wi-Fi</a>");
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

// Odnośniki na stronie głównej panelu supla-device.
class M2sLinks : public Supla::HtmlElement {
 public:
  M2sLinks() : Supla::HtmlElement(Supla::HTML_SECTION_BUTTON_BEFORE) {}
  void send(Supla::WebSender* sender) override {
    sender->send("<a class=\"wide-link\" href=\"/matter\">Matter: urządzenia i parowanie</a>"
                 "<a class=\"wide-link\" href=\"/ota\">Aktualizacja firmware</a>"
                 "<a class=\"wide-link\" href=\"/haslo\">Hasło panelu</a>");
  }
};

static Supla::EspIdfWebServer::CustomPage g_page_matter;
static Supla::EspIdfWebServer::CustomPage g_page_ota;
static Supla::EspIdfWebServer::CustomPage g_page_jsqr;
static Supla::EspIdfWebServer::CustomPage g_page_haslo;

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
  if (!server->registerCustomPage(&g_page_haslo)) ESP_LOGW(TAG, "nie zarejestrowano /haslo");
  if (!server->registerCustomPage(&g_page_jsqr)) ESP_LOGW(TAG, "nie zarejestrowano /jsqr.js");
  if (!server->registerCustomPage(&g_page_matter)) ESP_LOGW(TAG, "nie zarejestrowano /matter");
  if (!server->registerCustomPage(&g_page_ota)) ESP_LOGW(TAG, "nie zarejestrowano /ota");
  xTaskCreate(update_check_task, "m2s_upd", 6144, nullptr, 3, nullptr);
  new M2sLinks;
}

}  // namespace m2s
