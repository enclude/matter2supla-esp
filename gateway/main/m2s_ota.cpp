// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_ota.h"

#include <esp_attr.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_client.h>
#include <esp_matter_controller_cluster_command.h>
#include <esp_matter_controller_read_command.h>
#include <esp_matter_controller_subscribe_command.h>
#include <esp_matter_controller_write_command.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <stdarg.h>
#include <platform/CHIPDeviceLayer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m2s_brdiag.h"
#include "m2s_devinfo.h"
#include "m2s_notify.h"
#include "m2s_remote.h"
#include "m2s_supla.h"
#include "m2s_web.h"

using namespace esp_matter;
using namespace esp_matter::controller;

namespace m2s {

namespace {

const char* TAG = "m2s_ota";
const char kNs[] = "m2s";
const char kKeyProvider[] = "otaprov";  // u64: węzeł dostawcy OTA (brak klucza = brak dostawcy)

constexpr uint32_t kClusterRequestor = 0x002A;
constexpr uint32_t kClusterProvider = 0x0029;
constexpr uint32_t kClusterIcd = 0x0046;
constexpr uint32_t kCmdAnnounce = 0x00;      // AnnounceOTAProvider
constexpr uint32_t kCmdStayActive = 0x03;    // StayActiveRequest
constexpr uint32_t kStayActiveMs = 30000;    // StayActiveDuration
constexpr uint8_t kReasonUpdateAvailable = 1;

constexpr int64_t kSec = 1000000LL;
constexpr int64_t kJobLimitUs = 60 * 60 * kSec;      // cała aktualizacja
constexpr int64_t kWakeLimitUs = 15 * 60 * kSec;     // czekanie na naciśnięcie przycisku (LIT)
constexpr int64_t kQueryLimitUs = 10 * 60 * kSec;    // od ogłoszenia dostawcy do pierwszego zapytania urządzenia
constexpr int64_t kVerifyLimitUs = 20 * 60 * kSec;   // od wgrywania do potwierdzenia nowej wersji
constexpr int64_t kCommandLimitUs = 90 * kSec;       // odpowiedź na polecenie (z nawiązaniem sesji)
// Powrót do Idle bez wgrania nie kończy od razu: urządzenie po nieudanym zapytaniu (np. nieaktualna sesja z dostawcą po jego
// restarcie) samo pyta ponownie po kilku sekundach i zaczyna pobieranie. Sprawdzone na KAJPLATS 13.12.2026.
constexpr int64_t kIdleGraceUs = 2 * 60 * kSec;
// Ponawianie po przejściowej porażce (przerwane pobieranie, DownloadError, TimeOut, restart urządzenia w trakcie, brak
// połączenia). Ponowienie idzie na koniec kolejki, więc nie blokuje innych zleceń; przerwa liczona od zakończenia próby, a przed
// nią bramka i tak czekała 2 min (kIdleGraceUs), czy urządzenie nie ponowi samo.
constexpr int kAttemptsMax = 5;  // decyzja właściciela 13.12.2026 (wcześniej 3)
constexpr int64_t kRetryDelayUs = 60 * kSec;
constexpr int64_t kOfflineWaitUs = 30 * 60 * kSec;   // zlecenie urządzenia offline czeka na powrót najwyżej tyle
constexpr int64_t kOfflineFailUs = 5 * 60 * kSec;    // urządzenie offline tyle w trakcie zapytania/pobierania = próba przerwana
// Całe zlecenie ze wszystkimi próbami i czekaniem. Typowa przerwana próba: do ok. 15 min (przestój ok. 6,5 min, 2 min czekania na
// samo urządzenie, 60 s przerwy), więc 5 prób to ok. 75 min; zapas na kilka powrotów urządzenia po zawieszeniu (do 30 min każdy).
constexpr int64_t kOrderLimitUs = 4 * 60 * 60 * kSec;
constexpr int kQueueMax = 32;  // aktualizacja zbiorcza: tyle zleceń naraz (panel pokazuje pierwsze 8)
constexpr int kLinksMax = 48;
constexpr int kHistoryMax = 8;
constexpr int kModelsMax = 16;
constexpr int kVersionsMax = 4;    // szczegóły najwyżej tylu najnowszych wersji modelu
constexpr int kBatteryMax = 24;
constexpr size_t kBodyMax = 3072;  // odpowiedź DCL (szczegóły wersji ok. 700 B)
constexpr size_t kAclJsonMax = 1536;

int64_t now_us() { return esp_timer_get_time(); }

SemaphoreHandle_t g_mutex = nullptr;  // rekurencyjny: wywołania zwrotne kontrolera bywają synchroniczne
struct Lock {
  Lock() { xSemaphoreTakeRecursive(g_mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGiveRecursive(g_mutex); }
};

// ---- stan (PSRAM) ----------------------------------------------------------------------------------------------------------
struct Provider {
  uint64_t node;
  bool online;
  int64_t since_us;
  bool sub_pending, sub_established;
  int64_t sub_try_us;
  uint8_t acl;
  int acl_attempts;
  int64_t acl_try_us;
  char acl_error[96];
  bool acl_write_ok;
  uint64_t forget_node;  // do usunięcia z sieci Matter (wątek Matter)
  char software[64];     // SoftwareVersionString modułu z subskrypcji (opis w m2s_devinfo ma tylko 23 znaki)
};

struct DclVer {
  uint32_t version, min, max, size;
  bool valid, url;
  char str[24];
};
struct DclModel {
  uint16_t vid, pid;
  uint8_t state;  // OtaDcl
  int http;
  uint8_t n;
  uint32_t newest;
  char newest_str[24];
  DclVer v[kVersionsMax];
};

struct Job {
  uint8_t state;  // OtaJobState
  uint32_t gen;
  uint64_t node;
  char name[64];
  uint16_t vid, pid;
  uint32_t from, target;
  bool lit, woke;
  int64_t start_us, state_us;
  int update_state, progress;
  bool saw_active, saw_applying;
  bool saw_download;  // był stan Downloading
  bool idle_event;    // powrót do Idle zgłoszony zdarzeniem StateTransition (a nie samym atrybutem, np. po restarcie)
  int last_reason;  // StateTransition.Reason (-1 brak)
  bool sub_requested, sub_active;
  uint32_t sub_id;
  int64_t sub_try_us;
  bool events_primed;     // po pierwszym raporcie subskrypcji: starsze zdarzenia pomijamy
  uint64_t event_floor;   // najwyższy numer zdarzenia z pierwszego raportu
  bool cmd_busy;
  int64_t cmd_us;
  int64_t next_stay_us;
  bool read_busy;
  int64_t next_read_us;
  uint32_t read_version;
  bool read_got;
  char message[160];
  char error[200];
  int64_t idle_since_us;  // Idle po aktywności, przed zakończeniem (0 = nie)
  char idle_msg[200];     // komunikat porażki, jeśli urządzenie nie wróci do pracy
  bool idle_transient;    // ta porażka pozwala na ponowienie
  int attempt;            // numer próby (1..kAttemptsMax)
  int64_t order_us;       // początek zlecenia (pierwszej próby)
  char prev_fail[200];    // powód porażki poprzedniej próby
};

// Wpis kolejki: nowe zlecenie albo ponowienie.
struct QEntry {
  uint64_t node;
  uint8_t attempt;          // numer próby, którą zacznie
  uint16_t vid, pid;        // model: kolejka trzyma się jednego modelu, dopóki są jego zlecenia (dostawca ma jeden plik naraz)
  int64_t not_before_us;    // przerwa przed ponowieniem
  int64_t order_us;         // początek zlecenia
  int64_t offline_since_us; // od kiedy wpis czeka na urządzenie offline (0 = nie czeka)
  char prev_fail[200];
};

// Stan online urządzeń zgłaszany przez m2s_supla (brak wpisu = nieznany, traktowany jak online).
struct Link {
  uint64_t node;
  bool online;
  int64_t since_us;
};

struct History {
  uint64_t node;
  char name[48];
  uint32_t from, to;
  bool ok;
  int64_t end_us;
  uint32_t took_s;
  uint8_t attempts;
  char message[220];
};

struct Battery {
  uint64_t node;
  int8_t percent;
};

// Subskrypcja do zamknięcia przy następnym takcie zegara: zamknięcie w wywołaniu zwrotnym tej samej subskrypcji usunęłoby obiekt,
// w którym właśnie jesteśmy.
struct Kill {
  uint64_t node;
  uint32_t id;
};
constexpr int kKillMax = 4;

struct State {
  Kill kill[kKillMax];
  Provider prov;
  Job job;
  QEntry queue[kQueueMax];
  int queued;
  uint16_t last_vid, last_pid;  // model ostatnio rozpoczętej aktualizacji (0 = brak)
  Link links[kLinksMax];
  bool stop_requested;
  History hist[kHistoryMax];
  int hist_count;
  DclModel models[kModelsMax];
  int model_count;
  int64_t dcl_done_us;  // 0 = nie sprawdzano
  Battery battery[kBatteryMax];
  char acl_json[kAclJsonMax];
  bool acl_parsed, acl_has_admin, acl_has_ours;
};
State* S = nullptr;
volatile bool g_dcl_busy = false;
portMUX_TYPE g_dcl_mux = portMUX_INITIALIZER_UNLOCKED;

void copy_text(char* out, size_t size, const char* s) { snprintf(out, size, "%s", s ? s : ""); }

// Marka i model z DevInfo (bez wersji).
void device_name(uint64_t node, char* out, size_t size) {
  DevInfo d;
  out[0] = 0;
  if (!devinfo_get(node, &d)) {
    snprintf(out, size, "węzeł %llu", (unsigned long long)node);
    return;
  }
  if (d.vendor[0] || d.product[0]) snprintf(out, size, "%s%s%s", d.vendor, d.vendor[0] && d.product[0] ? " " : "", d.product);
  else snprintf(out, size, "VID 0x%04x, PID 0x%04x", d.vendor_id, d.product_id);
}

// ---- dostawca: NVS ---------------------------------------------------------------------------------------------------------
uint64_t load_provider() {
  nvs_handle_t h;
  uint64_t node = 0;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_u64(h, kKeyProvider, &node) != ESP_OK) node = 0;
  nvs_close(h);
  return node;
}

void reset_provider_state(uint64_t node) {
  Provider& p = S->prov;
  p = Provider{};
  p.node = node;
  p.since_us = now_us();
}

// ---- dostawca: subskrypcja (stan online) -------------------------------------------------------------------------------------
void prov_ended(uint64_t node) {
  Lock lock;
  Provider& p = S->prov;
  if (node != p.node || p.node == 0) return;
  p.sub_pending = p.sub_established = false;
  if (p.online) {
    p.online = false;
    p.since_us = now_us();
    ESP_LOGW(TAG, "dostawca OTA (węzeł %llu): offline", (unsigned long long)node);
  }
}

void prov_established(uint64_t node) {
  {
    Lock lock;
    Provider& p = S->prov;
    if (node != p.node || p.node == 0) return;
    p.sub_pending = false;
    p.sub_established = true;
    if (!p.online) {
      p.online = true;
      p.since_us = now_us();
      ESP_LOGI(TAG, "dostawca OTA (węzeł %llu): online", (unsigned long long)node);
    }
  }
  devinfo_request(node);  // nazwa i wersja programu modułu (raz na start bramki)
}

// Wątek Matter. Subskrypcja jednego atrybutu (SoftwareVersionString: przy okazji pełna wersja programu modułu), bez
// automatycznego wznawiania: zerwanie zgłasza się jako koniec, a zegar zakłada nową. Dzięki temu „online” znaczy: dostawca odpowiada.
void prov_subscribe() {
  Provider& p = S->prov;
  p.sub_pending = true;
  p.sub_try_us = now_us();
  auto* cmd = chip::Platform::New<subscribe_command>(
      p.node, static_cast<uint16_t>(0), static_cast<uint32_t>(0x0028), static_cast<uint32_t>(0x000A), SUBSCRIBE_ATTRIBUTE,
      static_cast<uint16_t>(0), static_cast<uint16_t>(300), /*auto_resubscribe=*/false,
      attribute_report_cb_t([](uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data, const chip::app::StatusIB& st) {
        chip::CharSpan v;
        if (data == nullptr || !st.IsSuccess() || path.mAttributeId != 0x000A || data->Get(v) != CHIP_NO_ERROR) return;
        Lock lock;
        if (n != S->prov.node) return;
        snprintf(S->prov.software, sizeof(S->prov.software), "%.*s", static_cast<int>(v.size()), v.data());
      }),
      event_report_cb_t(), +[](uint64_t n, uint32_t) { prov_established(n); }, +[](uint64_t n, uint32_t) { prov_ended(n); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { prov_ended(id.GetNodeId()); }), /*keep_subscription=*/true);
  if (cmd == nullptr || cmd->send_command() != ESP_OK) p.sub_pending = false;
}

// ---- dostawca: ACL ---------------------------------------------------------------------------------------------------------
// Na dostawcy zapisujemy całą listę ACL (klaster 0x001F, atrybut 0): dotychczasowe wpisy tej sieci Matter bez zmian (wpis
// administratora = bramka) i wpis {Operate, CASE, bez podmiotów, cel: klaster 0x0029 na endpoincie 0}, czyli prawo do zapytań
// o aktualizację dla każdego węzła tej sieci Matter. Wpisy innych sieci Matter (odczyt bez filtra sieci zwraca je bez pól) pomijamy.

void acl_fail(const char* why) {
  Lock lock;
  Provider& p = S->prov;
  p.acl = kAclError;
  copy_text(p.acl_error, sizeof(p.acl_error), why);
  ESP_LOGW(TAG, "ACL dostawcy: %s", why);
}

size_t jappend(char* buf, size_t len, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
size_t jappend(char* buf, size_t len, const char* fmt, ...) {
  if (len >= kAclJsonMax) return len;
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf + len, kAclJsonMax - len, fmt, ap);
  va_end(ap);
  return n < 0 ? kAclJsonMax : len + static_cast<size_t>(n);
}

// Lista ACL z odczytu -> JSON dla zapisu (esp_matter json_to_tlv). Wywołanie w wątku Matter.
void acl_parse(chip::TLV::TLVReader* data) {
  S->acl_parsed = S->acl_has_admin = S->acl_has_ours = false;
  char* j = S->acl_json;
  size_t len = 0;
  chip::TLV::TLVReader r;
  r.Init(*data);
  if (r.GetType() != chip::TLV::kTLVType_Array) return;
  chip::TLV::TLVType list;
  if (r.EnterContainer(list) != CHIP_NO_ERROR) return;
  const uint64_t self = matter_controller_client::get_instance().get_commissioner()->GetNodeId();
  len = jappend(j, len, "{\"0:ARR-OBJ\":[");
  int written = 0;
  while (r.Next() == CHIP_NO_ERROR) {
    if (r.GetType() != chip::TLV::kTLVType_Structure) continue;
    chip::TLV::TLVType entry;
    if (r.EnterContainer(entry) != CHIP_NO_ERROR) return;
    int priv = -1, auth = -1, subjects = 0;
    bool self_subject = false, ota_target = false;
    char part[640];  // podmioty i cele tego wpisu
    size_t plen = 0;
    part[0] = 0;
    auto pappend = [&](const char* s) {
      const size_t n = strlen(s);
      if (plen + n + 1 < sizeof(part)) {
        memcpy(part + plen, s, n + 1);
        plen += n;
      } else {
        plen = sizeof(part);  // za długo: wpis odrzucony niżej
      }
    };
    while (r.Next() == CHIP_NO_ERROR) {
      const uint32_t tag = chip::TLV::TagNumFromTag(r.GetTag());
      char tmp[96];
      if (tag == 1 || tag == 2) {
        uint8_t v = 0;
        if (r.Get(v) == CHIP_NO_ERROR) (tag == 1 ? priv : auth) = v;
      } else if (tag == 3) {
        if (r.GetType() == chip::TLV::kTLVType_Null) {
          pappend(",\"3:NULL\":null");
          continue;
        }
        chip::TLV::TLVType arr;
        if (r.EnterContainer(arr) != CHIP_NO_ERROR) return;
        pappend(",\"3:ARR-U64\":[");
        while (r.Next() == CHIP_NO_ERROR) {
          uint64_t s = 0;
          if (r.Get(s) != CHIP_NO_ERROR) continue;
          if (s == self) self_subject = true;
          snprintf(tmp, sizeof(tmp), "%s\"%llu\"", subjects ? "," : "", (unsigned long long)s);
          pappend(tmp);
          subjects++;
        }
        (void)r.ExitContainer(arr);
        pappend("]");
      } else if (tag == 4) {
        if (r.GetType() == chip::TLV::kTLVType_Null) {
          pappend(",\"4:NULL\":null");
          continue;
        }
        chip::TLV::TLVType arr;
        if (r.EnterContainer(arr) != CHIP_NO_ERROR) return;
        pappend(",\"4:ARR-OBJ\":[");
        int targets = 0;
        while (r.Next() == CHIP_NO_ERROR) {
          if (r.GetType() != chip::TLV::kTLVType_Structure) continue;
          chip::TLV::TLVType t;
          if (r.EnterContainer(t) != CHIP_NO_ERROR) return;
          char tj[160];
          size_t tl = 0;
          bool has[3] = {false, false, false};
          int64_t cluster = -1;
          tj[0] = 0;
          while (r.Next() == CHIP_NO_ERROR) {
            const uint32_t f = chip::TLV::TagNumFromTag(r.GetTag());
            if (f > 2) continue;
            has[f] = true;
            static const char* const kTypes[3] = {"U32", "U16", "U32"};
            if (r.GetType() == chip::TLV::kTLVType_Null) {
              tl += snprintf(tj + tl, sizeof(tj) - tl, "%s\"%lu:NULL\":null", tl ? "," : "", (unsigned long)f);
            } else {
              uint64_t v = 0;
              if (r.Get(v) != CHIP_NO_ERROR) continue;
              if (f == 0) cluster = static_cast<int64_t>(v);
              tl += snprintf(tj + tl, sizeof(tj) - tl, "%s\"%lu:%s\":%llu", tl ? "," : "", (unsigned long)f, kTypes[f], (unsigned long long)v);
            }
          }
          (void)r.ExitContainer(t);
          for (int f = 0; f < 3; f++)
            if (!has[f]) tl += snprintf(tj + tl, sizeof(tj) - tl, "%s\"%d:NULL\":null", tl ? "," : "", f);
          if (cluster == static_cast<int64_t>(kClusterProvider)) ota_target = true;
          snprintf(tmp, sizeof(tmp), "%s{", targets ? "," : "");
          pappend(tmp);
          pappend(tj);
          pappend("}");
          targets++;
        }
        (void)r.ExitContainer(arr);
        pappend("]");
      }
    }
    (void)r.ExitContainer(entry);
    if (priv < 0 || auth < 0) continue;  // wpis innej sieci Matter (bez pól)
    if (plen >= sizeof(part)) return;
    if (priv == 5 && auth == 2 && self_subject) S->acl_has_admin = true;
    if (priv == 3 && auth == 2 && subjects == 0 && ota_target) S->acl_has_ours = true;
    // Brakujące pola (nie powinno się zdarzyć) jako null.
    if (!strstr(part, "\"3:")) pappend(",\"3:NULL\":null");
    if (!strstr(part, "\"4:")) pappend(",\"4:NULL\":null");
    len = jappend(j, len, "%s{\"1:U8\":%d,\"2:U8\":%d%s}", written ? "," : "", priv, auth, part);
    written++;
  }
  (void)r.ExitContainer(list);
  if (written == 0 || len >= kAclJsonMax - 160) return;
  // Wpis dla urządzeń: Operate (3), CASE (2), bez podmiotów, cel: klaster 0x0029 na endpoincie 0.
  jappend(j, len, ",{\"1:U8\":3,\"2:U8\":2,\"3:NULL\":null,\"4:ARR-OBJ\":[{\"0:U32\":%lu,\"1:U16\":0,\"2:NULL\":null}]}]}",
          (unsigned long)kClusterProvider);
  S->acl_parsed = true;
}

void acl_write() {
  const uint64_t node = S->prov.node;
  ESP_LOGI(TAG, "ACL dostawcy (węzeł %llu): zapis listy z wpisem dla urządzeń", (unsigned long long)node);
  S->prov.acl_write_ok = false;
  auto* cmd = chip::Platform::New<write_command>(
      node, static_cast<uint16_t>(0), static_cast<uint32_t>(0x001F), static_cast<uint32_t>(0x0000), S->acl_json, chip::NullOptional,
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId&, CHIP_ERROR e) {
        char why[80];
        snprintf(why, sizeof(why), "brak połączenia przy zapisie (błąd 0x%lx)", static_cast<unsigned long>(e.AsInteger()));
        acl_fail(why);
      }),
      write_command::on_success_callback([](const chip::app::ConcreteDataAttributePath&) {
        Lock lock;
        S->prov.acl_write_ok = true;
      }),
      write_command::on_error_callback([](const chip::app::ConcreteDataAttributePath&, CHIP_ERROR e) {
        char why[80];
        snprintf(why, sizeof(why), "dostawca odrzucił zapis (błąd 0x%lx)", static_cast<unsigned long>(e.AsInteger()));
        acl_fail(why);
      }),
      write_command::on_write_done_callback([](chip::app::WriteClient*) {
        Lock lock;
        Provider& p = S->prov;
        if (p.acl_write_ok) {
          p.acl = kAclOk;
          p.acl_error[0] = 0;
          ESP_LOGI(TAG, "ACL dostawcy zapisana: urządzenia tej sieci Matter mogą pytać o aktualizacje");
        } else if (p.acl == kAclBusy) {
          acl_fail("zapis nie został potwierdzony");
        }
      }));
  if (cmd == nullptr || cmd->send_command() != ESP_OK) acl_fail("nie udało się wysłać zapisu");
}

// Wątek Matter: odczyt listy ACL, potem (gdy trzeba) zapis.
void acl_start() {
  Provider& p = S->prov;
  p.acl = kAclBusy;
  p.acl_try_us = now_us();
  p.acl_attempts++;
  S->acl_parsed = false;
  auto* cmd = chip::Platform::New<read_command>(
      p.node, static_cast<uint16_t>(0), static_cast<uint32_t>(0x001F), static_cast<uint32_t>(0x0000), READ_ATTRIBUTE,
      attribute_report_cb_t([](uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data, const chip::app::StatusIB& st) {
        if (n != S->prov.node || data == nullptr || !st.IsSuccess() || path.mClusterId != 0x001F || path.mAttributeId != 0) return;
        Lock lock;
        acl_parse(data);
      }),
      read_command::read_done_cb_t([](uint64_t n, const auto&, const auto&) {
        Lock lock;
        if (n != S->prov.node || S->prov.acl != kAclBusy) return;
        if (!S->acl_parsed) {
          acl_fail("nie odczytano listy ACL dostawcy");
        } else if (S->acl_has_ours) {
          S->prov.acl = kAclOk;
          S->prov.acl_error[0] = 0;
          ESP_LOGI(TAG, "ACL dostawcy: wpis dla urządzeń już jest");
        } else if (!S->acl_has_admin) {
          // Bez wpisu administratora bramki zapis odebrałby jej dostęp do modułu: nie zapisujemy.
          acl_fail("na liście ACL dostawcy nie ma wpisu administratora bramki; nie zapisuję");
        } else {
          acl_write();
        }
      }),
      event_report_cb_t(), on_connect_failure_cb_t([](void*, const chip::ScopedNodeId&, CHIP_ERROR e) {
        char why[80];
        snprintf(why, sizeof(why), "brak połączenia przy odczycie (błąd 0x%lx)", static_cast<unsigned long>(e.AsInteger()));
        acl_fail(why);
      }),
      read_command::on_error_callback([](uint64_t, CHIP_ERROR e) {
        char why[80];
        snprintf(why, sizeof(why), "błąd odczytu listy ACL (0x%lx)", static_cast<unsigned long>(e.AsInteger()));
        acl_fail(why);
      }));
  if (cmd == nullptr || cmd->send_command() != ESP_OK) acl_fail("nie udało się wysłać odczytu");
}

void provider_tick() {
  Provider& p = S->prov;
  const int64_t now = now_us();
  if (p.forget_node != 0) {
    const uint64_t node = p.forget_node;
    p.forget_node = 0;
    send_shutdown_subscriptions(node);
    const esp_err_t err = matter_controller_client::get_instance().unpair(node, [](chip::NodeId n, CHIP_ERROR e) {
      if (e == CHIP_NO_ERROR) ESP_LOGI(TAG, "dostawca OTA (węzeł %llu) usunięty z sieci Matter bramki", (unsigned long long)n);
      else ESP_LOGW(TAG, "dostawca OTA (węzeł %llu): nie usunięto sieci Matter z modułu (błąd 0x%lx); przywróć jego ustawienia fabryczne (BOOT 10 s)",
                    (unsigned long long)n, static_cast<unsigned long>(e.AsInteger()));
    });
    if (err != ESP_OK) ESP_LOGW(TAG, "dostawca OTA (węzeł %llu): nie wysłano usunięcia z sieci Matter", (unsigned long long)node);
  }
  if (p.node == 0 || now < 20 * kSec) return;
  if (!p.sub_established && (!p.sub_pending || now - p.sub_try_us > 120 * kSec) && (p.sub_try_us == 0 || now - p.sub_try_us > 30 * kSec))
    prov_subscribe();
  if (!p.online) return;
  if (p.acl == kAclUnknown || (p.acl == kAclError && p.acl_attempts < 5 && now - p.acl_try_us > 10 * 60 * kSec)) acl_start();
  if (p.acl == kAclBusy && now - p.acl_try_us > 3 * 60 * kSec) acl_fail("brak odpowiedzi dostawcy");
}

// ---- urządzenia: bateria ---------------------------------------------------------------------------------------------------
int battery_of(uint64_t node) {
  for (int i = 0; i < kBatteryMax; i++)
    if (S->battery[i].node == node) return S->battery[i].percent;
  return -1;
}

// ---- DCL ----------------------------------------------------------------------------------------------------------------------
struct Body {
  char* buf;
  size_t len;
};

esp_err_t http_event(esp_http_client_event_t* evt) {
  if (evt->event_id == HTTP_EVENT_ON_DATA && evt->user_data && evt->data_len > 0) {
    Body* b = static_cast<Body*>(evt->user_data);
    const size_t room = kBodyMax - 1 - b->len;
    const size_t n = static_cast<size_t>(evt->data_len) < room ? static_cast<size_t>(evt->data_len) : room;
    memcpy(b->buf + b->len, evt->data, n);
    b->len += n;
    b->buf[b->len] = 0;
  }
  return ESP_OK;
}

// Wartość po kluczu JSON ("klucz":), bez pustych znaków; nullptr, gdy brak.
const char* json_value(const char* body, const char* key) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char* p = strstr(body, pat);
  if (!p) return nullptr;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  if (*p != ':') return nullptr;
  p++;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  return p;
}

// Liczba zapisana jako liczba albo napis (otaFileSize przychodzi jako napis).
bool json_u32(const char* body, const char* key, uint32_t* out) {
  const char* p = json_value(body, key);
  if (!p) return false;
  if (*p == '"') p++;
  if (*p < '0' || *p > '9') return false;
  *out = static_cast<uint32_t>(strtoul(p, nullptr, 10));
  return true;
}

bool json_str(const char* body, const char* key, char* out, size_t size) {
  out[0] = 0;
  const char* p = json_value(body, key);
  if (!p || *p != '"') return false;
  p++;
  size_t n = 0;
  while (p[n] && p[n] != '"' && n < size - 1) n++;
  memcpy(out, p, n);
  out[n] = 0;
  return true;
}

bool json_true(const char* body, const char* key) {
  const char* p = json_value(body, key);
  return p && strncmp(p, "true", 4) == 0;
}

int dcl_get(esp_http_client_handle_t c, Body* b, const char* url) {
  b->len = 0;
  b->buf[0] = 0;
  esp_http_client_set_url(c, url);
  const esp_err_t err = esp_http_client_perform(c);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "DCL: %s: %s", url, esp_err_to_name(err));
    return 0;
  }
  return esp_http_client_get_status_code(c);
}

struct ModelQuery {
  uint16_t vid, pid;
  uint32_t min_current;  // najniższa obecna wersja urządzeń tego modelu (0 = nieznana)
};

// Zapytania o jeden model: lista wersji, potem szczegóły najnowszych (najwyżej kVersionsMax, nowszych niż najstarsze urządzenie,
// a zawsze najnowszej, żeby znać jej nazwę).
void dcl_model(esp_http_client_handle_t c, Body* b, const ModelQuery& q, DclModel* m) {
  *m = DclModel{};
  m->vid = q.vid;
  m->pid = q.pid;
  char url[112];
  snprintf(url, sizeof(url), "https://on.dcl.csa-iot.org/dcl/model/versions/%u/%u", (unsigned)q.vid, (unsigned)q.pid);
  m->http = dcl_get(c, b, url);
  if (m->http == 404) {
    m->state = kDclNotFound;
    return;
  }
  if (m->http != 200) {
    m->state = kDclError;
    return;
  }
  uint32_t list[24];
  int count = 0;
  const char* p = json_value(b->buf, "softwareVersions");
  if (p && *p == '[') {
    p++;
    while (*p && *p != ']' && count < 24) {
      while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t') p++;
      if (*p < '0' || *p > '9') break;
      char* end = nullptr;
      list[count++] = static_cast<uint32_t>(strtoul(p, &end, 10));
      p = end;
    }
  }
  for (int i = 1; i < count; i++)  // malejąco
    for (int k = i; k > 0 && list[k - 1] < list[k]; k--) {
      const uint32_t t = list[k];
      list[k] = list[k - 1];
      list[k - 1] = t;
    }
  m->state = kDclOk;
  if (count == 0) return;
  m->newest = list[0];
  for (int i = 0; i < count && m->n < kVersionsMax; i++) {
    if (i > 0 && list[i] <= q.min_current) break;
    snprintf(url, sizeof(url), "https://on.dcl.csa-iot.org/dcl/model/versions/%u/%u/%lu", (unsigned)q.vid, (unsigned)q.pid, (unsigned long)list[i]);
    const int http = dcl_get(c, b, url);
    if (http != 200) {
      ESP_LOGW(TAG, "DCL: szczegóły wersji %lu modelu %u/%u: HTTP %d", (unsigned long)list[i], (unsigned)q.vid, (unsigned)q.pid, http);
      continue;
    }
    DclVer& v = m->v[m->n++];
    v.version = list[i];
    json_str(b->buf, "softwareVersionString", v.str, sizeof(v.str));
    v.valid = json_true(b->buf, "softwareVersionValid");
    char ota_url[16];
    v.url = json_str(b->buf, "otaUrl", ota_url, sizeof(ota_url)) && ota_url[0] != 0;
    if (!json_u32(b->buf, "otaFileSize", &v.size)) v.size = 0;
    if (!json_u32(b->buf, "minApplicableSoftwareVersion", &v.min)) v.min = 0;
    if (!json_u32(b->buf, "maxApplicableSoftwareVersion", &v.max)) v.max = 0xFFFFFFFF;
    if (i == 0) copy_text(m->newest_str, sizeof(m->newest_str), v.str);
  }
}

DclModel* find_model(uint16_t vid, uint16_t pid) {
  for (int i = 0; i < S->model_count; i++)
    if (S->models[i].vid == vid && S->models[i].pid == pid) return &S->models[i];
  return nullptr;
}

// Najlepsza wersja dla urządzenia w wersji current: najnowsza ważna, z plikiem, dla której current mieści się w zakresie.
const DclVer* best_version(const DclModel& m, uint32_t current, bool* newer_exists) {
  const DclVer* best = nullptr;
  *newer_exists = m.newest > current;
  for (int i = 0; i < m.n; i++) {
    const DclVer& v = m.v[i];
    if (v.version <= current || !v.valid || !v.url || current < v.min || current > v.max) continue;
    if (!best || v.version > best->version) best = &v;
  }
  return best;
}

void dcl_task(void*) {
  ota_dcl_check();
  vTaskDeleteWithCaps(nullptr);
}

// ---- aktualizacja: pomocnicze --------------------------------------------------------------------------------------------
bool job_active() { return S->job.state != kJobIdle; }

void kill_later(uint64_t node, uint32_t id) {
  if (node == 0 || id == 0) return;
  for (auto& k : S->kill)
    if (k.node == 0 || (k.node == node && k.id == id)) {
      k = Kill{node, id};
      return;
    }
  S->kill[0] = Kill{node, id};  // pełna lista: nie powinno się zdarzyć (jedna aktualizacja naraz)
}

void kill_tick() {
  for (auto& k : S->kill) {
    if (k.node == 0) continue;
    ESP_LOGI(TAG, "węzeł %llu: koniec subskrypcji postępu aktualizacji", (unsigned long long)k.node);
    send_shutdown_subscription(k.node, k.id);
    k = Kill{};
  }
}

void set_message(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void set_message(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(S->job.message, sizeof(S->job.message), fmt, ap);
  va_end(ap);
}

void set_state(uint8_t state) {
  S->job.state = state;
  S->job.state_us = now_us();
}

// Urządzenie offline od (0 = online albo nieznany).
int64_t offline_since(uint64_t node) {
  for (const Link& l : S->links)
    if (l.node == node) return l.online ? 0 : l.since_us;
  return 0;
}

void history_add(uint64_t node, const char* name, uint32_t from, uint32_t to, bool ok, int64_t order_us, int attempts, const char* message) {
  memmove(&S->hist[1], &S->hist[0], sizeof(History) * (kHistoryMax - 1));
  if (S->hist_count < kHistoryMax) S->hist_count++;
  History& h = S->hist[0];
  h = History{};
  h.node = node;
  copy_text(h.name, sizeof(h.name), name);
  h.from = from;
  h.to = to;
  h.ok = ok;
  h.end_us = now_us();
  h.took_s = static_cast<uint32_t>((h.end_us - order_us) / kSec);
  h.attempts = static_cast<uint8_t>(attempts);
  copy_text(h.message, sizeof(h.message), message);
}

void notify_result(bool ok, uint64_t node, const char* name, int attempts, const char* message) {
  char text[240];
  char tries[24] = "";
  if (attempts > 1) snprintf(tries, sizeof(tries), " (prób: %d)", attempts);
  snprintf(text, sizeof(text), ok ? "Aktualizacja urządzenia %s (węzeł %llu) zakończona%s: %s" : "Aktualizacja urządzenia %s (węzeł %llu) nieudana%s: %s",
           name, (unsigned long long)node, tries, message);
  notify_on_device_update(text);
}

enum Retry : uint8_t {
  kNoRetry = 0,      // porażka trwała (brak pliku, NotAvailable, brak dostawcy, przerwanie przez użytkownika, limity)
  kRetry = 1,        // przejściowa: następna próba
  kRetryOffline = 2  // urządzenie nieosiągalne przed rozpoczęciem: czekanie na powrót online bez zużywania próby
};

// Koniec próby. Przejściowa porażka nie trafia do historii ani do powiadomień: zlecenie wraca na koniec kolejki z kolejnym
// numerem próby. Wynik końcowy (sukces, porażka trwała albo ostatnia próba) - jeden wpis historii z liczbą prób.
void job_finish(bool ok, const char* message, Retry retry = kNoRetry) {
  Job& j = S->job;
  if (!job_active()) return;
  const uint64_t node = j.node;
  if (j.sub_active && j.sub_id != 0) kill_later(node, j.sub_id);
  // Bez czekania (i bez zużywania próby) tylko wtedy, gdy bramka wie, że urządzenie jest offline; urządzenie „online”, które
  // nie odbiera poleceń, zużywa próbę (inaczej ponawianie nie miałoby końca).
  if (retry == kRetryOffline && offline_since(node) == 0) retry = kRetry;
  if (!ok && retry != kNoRetry) {
    const int next = retry == kRetryOffline ? j.attempt : j.attempt + 1;
    const bool in_time = now_us() - j.order_us < kOrderLimitUs;
    if (next <= kAttemptsMax && in_time && S->queued < kQueueMax) {
      QEntry& q = S->queue[S->queued++];
      q = QEntry{};
      q.node = node;
      q.attempt = static_cast<uint8_t>(next);
      q.vid = j.vid;
      q.pid = j.pid;
      q.not_before_us = now_us() + kRetryDelayUs;
      q.order_us = j.order_us;
      copy_text(q.prev_fail, sizeof(q.prev_fail), message);
      ESP_LOGW(TAG, "aktualizacja węzła %llu (%s), próba %d z %d nieudana: %s Następna: %s", (unsigned long long)node, j.name, j.attempt, kAttemptsMax, message,
               retry == kRetryOffline ? "gdy urządzenie będzie osiągalne" : "na końcu kolejki");
      j.state = kJobIdle;
      j.node = 0;
      j.gen++;
      return;
    }
  }
  char final_msg[220];
  if (!ok && j.attempt > 1) snprintf(final_msg, sizeof(final_msg), "%s (próba %d z %d)", message, j.attempt, kAttemptsMax);
  else copy_text(final_msg, sizeof(final_msg), message);
  message = final_msg;
  // Wpis do historii (najnowszy na początku).
  history_add(node, j.name, j.from, ok ? j.read_version : 0, ok, j.order_us, j.attempt, message);
  if (ok) ESP_LOGI(TAG, "aktualizacja węzła %llu (%s) zakończona: wersja %lu -> %lu, %lu s, prób %d", (unsigned long long)node, j.name,
                   (unsigned long)j.from, (unsigned long)j.read_version, (unsigned long)S->hist[0].took_s, j.attempt);
  else ESP_LOGW(TAG, "aktualizacja węzła %llu (%s) nieudana: %s", (unsigned long long)node, j.name, message);
  notify_result(ok, node, j.name, j.attempt, message);
  j.state = kJobIdle;
  j.node = 0;
  j.gen++;
  if (ok) devinfo_refresh(node);  // nowa wersja w opisie urządzenia i w NVS
}

void job_read_version();
void job_subscribe();
void job_announce();

// UpdateState (atrybut albo NewState ze zdarzenia StateTransition).
void job_update_state(int state) {
  Job& j = S->job;
  if (state == j.update_state) return;
  j.update_state = state;
  ESP_LOGI(TAG, "węzeł %llu: stan aktualizacji %s", (unsigned long long)j.node, ota_update_state_name(state));
  switch (state) {
    case 2: case 3: case 4: case 8:  // Querying, DelayedOnQuery, Downloading, DelayedOnUserConsent
      j.saw_active = true;
      if (state == 4) j.saw_download = true;
      if (j.idle_since_us) {  // urządzenie wróciło do pracy po nieudanej próbie
        ESP_LOGI(TAG, "węzeł %llu: urządzenie ponawia aktualizację samo", (unsigned long long)j.node);
        j.idle_since_us = 0;
        j.error[0] = 0;
      }
      if (j.state == kJobAnnounce || j.state == kJobWaitQuery) set_state(kJobRunning);
      if (state == 3) set_message("Dostawca sprawdza rejestr DCL albo pobiera plik z serwera producenta. Urządzenie zapyta ponownie za ok. 2 minuty.");
      else if (state == 4) set_message("Urządzenie pobiera plik od dostawcy.");
      else if (state == 2) set_message("Urządzenie pyta dostawcę o aktualizację.");
      else set_message("Urządzenie czeka na zgodę na aktualizację.");
      break;
    case 5: case 6:  // Applying, DelayedOnApply
      j.saw_active = j.saw_applying = true;
      if (j.state != kJobVerify) set_state(kJobVerify);
      j.next_read_us = now_us() + 30 * kSec;
      set_message("Urządzenie wgrywa nowy program i uruchamia się ponownie. Bramka sprawdzi jego wersję.");
      break;
    case 7:  // RollingBack
      copy_text(j.error, sizeof(j.error), "urządzenie wycofało aktualizację (RollingBack)");
      break;
    case 1:  // Idle
      if (j.state == kJobVerify) {
        j.next_read_us = now_us();  // po restarcie urządzenia: od razu odczyt wersji
      } else if (j.saw_active) {
        char msg[200];
        if (j.error[0]) snprintf(msg, sizeof(msg), "Urządzenie przerwało aktualizację: %s.", j.error);
        else if (j.saw_download && !j.idle_event)
          snprintf(msg, sizeof(msg), "Pobieranie przerwane (%d%%): urządzenie uruchomiło się ponownie albo straciło łączność. Spróbuj ponownie; "
                                     "dostawca ma już plik.", j.progress);
        else if (j.last_reason == 1 || j.last_reason < 0)
          snprintf(msg, sizeof(msg), "Dostawca nie dał urządzeniu pliku (brak nowszej wersji w DCL, plik za duży dla płytki dostawcy albo błąd "
                                     "pobierania; szczegóły na konsoli dostawcy: otap status).");
        else snprintf(msg, sizeof(msg), "Urządzenie zakończyło aktualizację bez wgrania (powód %d: %s).", j.last_reason,
                      j.last_reason == 2 ? "błąd" : j.last_reason == 3 ? "przekroczony czas" : j.last_reason == 4 ? "opóźnione przez dostawcę" : "nieznany");
        copy_text(j.idle_msg, sizeof(j.idle_msg), msg);
        // Przejściowe: błąd pobierania, restart urządzenia w trakcie, powód Failure albo TimeOut. Trwałe: Success bez pobierania
        // (dostawca odpowiedział NotAvailable: brak pliku albo nowszej wersji) i DelayByProvider (dostawca nie zdobył pliku).
        j.idle_transient = j.error[0] || j.saw_download || j.last_reason == 2 || j.last_reason == 3;
        j.idle_since_us = now_us();
        set_message("Urządzenie przerwało próbę; bramka czeka 2 minuty, czy zacznie ponownie samo.");
      }
      break;
    default:
      break;
  }
}

void job_attr(uint32_t gen, uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data, const chip::app::StatusIB& st) {
  Lock lock;
  Job& j = S->job;
  if (gen != j.gen || n != j.node || !job_active() || data == nullptr || !st.IsSuccess() || path.mClusterId != kClusterRequestor) return;
  if (path.mAttributeId == 0x0002) {
    uint8_t v = 0;
    if (data->Get(v) == CHIP_NO_ERROR) job_update_state(v);
  } else if (path.mAttributeId == 0x0003) {
    uint8_t v = 0;
    j.progress = data->GetType() == chip::TLV::kTLVType_Null || data->Get(v) != CHIP_NO_ERROR ? -1 : v;
  }
}

void job_event(uint32_t gen, uint64_t n, const chip::app::EventHeader& header, chip::TLV::TLVReader* data, const chip::app::StatusIB* st) {
  Lock lock;
  Job& j = S->job;
  if (gen != j.gen || n != j.node || !job_active() || data == nullptr || (st && !st->IsSuccess()) || header.mPath.mClusterId != kClusterRequestor) return;
  if (!j.events_primed) {  // zdarzenia sprzed tej aktualizacji (pierwszy raport subskrypcji)
    if (header.mEventNumber > j.event_floor) j.event_floor = header.mEventNumber;
    return;
  }
  if (header.mEventNumber <= j.event_floor) return;
  j.event_floor = header.mEventNumber;
  uint64_t f[4] = {0, 0, 0, 0};
  bool null_f[4] = {false, false, false, false};
  if (data->GetType() == chip::TLV::kTLVType_Structure) {
    chip::TLV::TLVReader r;
    r.Init(*data);
    chip::TLV::TLVType outer;
    if (r.EnterContainer(outer) == CHIP_NO_ERROR) {
      while (r.Next() == CHIP_NO_ERROR) {
        const uint32_t tag = chip::TLV::TagNumFromTag(r.GetTag());
        if (tag > 3) continue;
        if (r.GetType() == chip::TLV::kTLVType_Null) null_f[tag] = true;
        else if (r.GetType() == chip::TLV::kTLVType_SignedInteger) {
          int64_t v = 0;
          if (r.Get(v) == CHIP_NO_ERROR) f[tag] = static_cast<uint64_t>(v);
        } else {
          (void)r.Get(f[tag]);
        }
      }
      (void)r.ExitContainer(outer);
    }
  }
  switch (header.mPath.mEventId) {
    case 0:  // StateTransition: PreviousState, NewState, Reason, TargetSoftwareVersion
      ESP_LOGI(TAG, "węzeł %llu: zdarzenie StateTransition %s -> %s, powód %u", (unsigned long long)n, ota_update_state_name(static_cast<int>(f[0])),
               ota_update_state_name(static_cast<int>(f[1])), (unsigned)f[2]);
      j.last_reason = static_cast<int>(f[2]);
      j.idle_event = f[1] == 1;
      if (!null_f[3] && f[3] != 0) j.target = static_cast<uint32_t>(f[3]);
      job_update_state(static_cast<int>(f[1]));
      break;
    case 1:  // VersionApplied: SoftwareVersion, ProductID
      ESP_LOGI(TAG, "węzeł %llu: zdarzenie VersionApplied, wersja %lu", (unsigned long long)n, (unsigned long)f[0]);
      if (j.state != kJobVerify) set_state(kJobVerify);
      j.saw_applying = true;
      j.next_read_us = now_us();
      break;
    case 2: {  // DownloadError: SoftwareVersion, BytesDownloaded, ProgressPercent, PlatformCode
      char pct[16] = "?";
      if (!null_f[2]) snprintf(pct, sizeof(pct), "%u%%", (unsigned)f[2]);
      // DownloadError w stanie Querying (bez pobierania w tym zleceniu): DefaultOTARequestor zgłasza tak nieudane połączenie
      // CASE z dostawcą albo brak odpowiedzi na QueryImage. Liczba bajtów może pochodzić z wcześniejszej, przerwanej próby.
      // Częsta przyczyna: router Wi-Fi ogłasza nieprawidłowy prefiks IPv6 i moduł nie ma adresu osiągalnego z sieci Thread.
      if (j.update_state == 2 && !j.saw_download && brdiag_bad_onlink_prefix())
        copy_text(j.error, sizeof(j.error), "nie połączyło się z modułem aktualizacji: router Wi-Fi ogłasza nieprawidłowy prefiks IPv6 "
                                            "(napraw IPv6 w routerze albo wyłącz w nim RA)");
      else if (j.update_state == 2 && !j.saw_download)
        copy_text(j.error, sizeof(j.error), "nie połączyło się z modułem aktualizacji albo nie dostało od niego odpowiedzi");
      else
        snprintf(j.error, sizeof(j.error), "błąd pobierania po %llu B (%s)%s", (unsigned long long)f[1], pct,
                 j.lit ? "; przy urządzeniach na baterii pomagają świeże baterie i bliskość routera" : "");
      ESP_LOGW(TAG, "węzeł %llu: zdarzenie DownloadError: %s, kod %lld", (unsigned long long)n, j.error, null_f[3] ? 0LL : static_cast<long long>(f[3]));
      break;
    }
    default:
      break;
  }
}

void job_sub_established(uint64_t n, uint32_t id) {
  Lock lock;
  Job& j = S->job;
  // Subskrypcja zakończonej aktualizacji (nawiązana po czasie): do zamknięcia, żeby nie zajmowała miejsca w urządzeniu (urządzenia
  // przyjmują niewiele subskrypcji). Ta sama subskrypcja po wznowieniu (restart urządzenia) przychodzi z nowym numerem.
  if (n != j.node || !job_active()) {
    kill_later(n, id);
    return;
  }
  j.sub_active = true;
  j.sub_requested = false;
  j.sub_id = id;
  j.events_primed = true;  // kolejne raporty (także po wznowieniu) niosą już nowe zdarzenia
}

void job_sub_ended(uint64_t n, uint32_t id) {
  Lock lock;
  Job& j = S->job;
  if (n != j.node || (id != 0 && j.sub_id != 0 && id != j.sub_id)) return;
  j.sub_active = false;
  j.sub_requested = false;
}

// Wątek Matter: subskrypcja UpdateState, UpdateStateProgress i zdarzeń klastra OTA Requestor (z automatycznym wznawianiem, bo
// urządzenie restartuje się po wgraniu).
void job_subscribe() {
  Job& j = S->job;
  chip::Platform::ScopedMemoryBufferWithSize<chip::app::AttributePathParams> attrs;
  chip::Platform::ScopedMemoryBufferWithSize<chip::app::EventPathParams> events;
  attrs.Alloc(2);
  events.Alloc(1);
  if (!attrs.Get() || !events.Get()) return;
  attrs[0] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), kClusterRequestor, 0x0002);
  attrs[1] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), kClusterRequestor, 0x0003);
  events[0] = chip::app::EventPathParams(static_cast<chip::EndpointId>(0), kClusterRequestor, chip::kInvalidEventId, /*urgent=*/true);
  const uint32_t gen = j.gen;
  j.sub_requested = true;
  j.sub_try_us = now_us();
  auto* cmd = chip::Platform::New<subscribe_command>(
      j.node, std::move(attrs), std::move(events), static_cast<uint16_t>(0), static_cast<uint16_t>(60), /*auto_resubscribe=*/true,
      attribute_report_cb_t([gen](uint64_t n, const chip::app::ConcreteDataAttributePath& p, chip::TLV::TLVReader* d, const chip::app::StatusIB& s) {
        job_attr(gen, n, p, d, s);
      }),
      event_report_cb_t([gen](uint64_t n, const chip::app::EventHeader& h, chip::TLV::TLVReader* d, const chip::app::StatusIB* s) {
        job_event(gen, n, h, d, s);
      }),
      +[](uint64_t n, uint32_t id) { job_sub_established(n, id); }, +[](uint64_t n, uint32_t id) { job_sub_ended(n, id); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { job_sub_ended(id.GetNodeId(), 0); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr || cmd->send_command() != ESP_OK) j.sub_requested = false;
}

// Odczyt SoftwareVersion (potwierdzenie sukcesu).
void job_read_version() {
  Job& j = S->job;
  if (j.read_busy) return;
  j.read_busy = true;
  j.read_got = false;
  const uint32_t gen = j.gen;
  auto* cmd = chip::Platform::New<read_command>(
      j.node, static_cast<uint16_t>(0), static_cast<uint32_t>(0x0028), static_cast<uint32_t>(0x0009), READ_ATTRIBUTE,
      attribute_report_cb_t([gen](uint64_t n, const chip::app::ConcreteDataAttributePath& p, chip::TLV::TLVReader* d, const chip::app::StatusIB& s) {
        Lock lock;
        Job& jj = S->job;
        if (gen != jj.gen || n != jj.node || d == nullptr || !s.IsSuccess() || p.mClusterId != 0x0028 || p.mAttributeId != 0x0009) return;
        uint32_t v = 0;
        if (d->Get(v) == CHIP_NO_ERROR) {
          jj.read_version = v;
          jj.read_got = true;
        }
      }),
      read_command::read_done_cb_t([gen](uint64_t, const auto&, const auto&) {
        Lock lock;
        Job& jj = S->job;
        if (gen != jj.gen) return;
        jj.read_busy = false;
        if (!jj.read_got) return;
        if (jj.read_version > jj.from) {
          char msg[120], a[24], b[24];
          ota_version_text(jj.from, nullptr, a, sizeof(a));
          ota_version_text(jj.read_version, nullptr, b, sizeof(b));
          snprintf(msg, sizeof(msg), "urządzenie ma nową wersję (%s -> %s)", a, b);
          job_finish(true, msg);
        } else if (jj.state == kJobVerify) {
          set_message("Urządzenie odpowiada, ale wersja jest jeszcze stara. Bramka sprawdza dalej.");
        }
      }),
      event_report_cb_t(), on_connect_failure_cb_t([gen](void*, const chip::ScopedNodeId&, CHIP_ERROR) {
        Lock lock;
        if (gen == S->job.gen) S->job.read_busy = false;
      }),
      read_command::on_error_callback([gen](uint64_t, CHIP_ERROR) {
        Lock lock;
        if (gen == S->job.gen) S->job.read_busy = false;
      }));
  if (cmd == nullptr || cmd->send_command() != ESP_OK) j.read_busy = false;
}

void announce_failed(uint32_t gen, const char* why) {
  Lock lock;
  Job& j = S->job;
  if (gen != j.gen || !job_active()) return;
  j.cmd_busy = false;
  if (j.lit) {  // urządzenie zdążyło zasnąć: czekamy na kolejne naciśnięcie
    set_state(kJobWaitWake);
    j.woke = false;
    set_message("Urządzenie nie odebrało polecenia (%s). Naciśnij przycisk na urządzeniu jeszcze raz.", why);
    return;
  }
  char msg[160];
  snprintf(msg, sizeof(msg), "Urządzenie nie odebrało wskazania dostawcy (%s). Sprawdź, czy jest online.", why);
  job_finish(false, msg, kRetryOffline);  // chwilowy brak połączenia: czekanie na urządzenie, bez zużywania próby
}

// Wątek Matter: AnnounceOTAProvider (klaster 0x002A, polecenie 0x00) na endpoint 0 urządzenia.
void job_send_announce() {
  Job& j = S->job;
  const uint64_t provider = S->prov.node;
  char json[112];
  snprintf(json, sizeof(json), "{\"0:U64\":\"%llu\",\"1:U16\":%u,\"2:U8\":%u,\"4:U16\":0}", (unsigned long long)provider,
           (unsigned)CONFIG_ESP_MATTER_CONTROLLER_VENDOR_ID, (unsigned)kReasonUpdateAvailable);
  const uint32_t gen = j.gen;
  j.cmd_busy = true;
  j.cmd_us = now_us();
  ESP_LOGI(TAG, "węzeł %llu: AnnounceOTAProvider (dostawca %llu)", (unsigned long long)j.node, (unsigned long long)provider);
  auto* cmd = chip::Platform::New<cluster_command>(
      j.node, static_cast<uint16_t>(0), kClusterRequestor, kCmdAnnounce, json, chip::NullOptional,
      custom_command_callback::on_success_callback_t([gen](void*, const chip::app::ConcreteCommandPath&, const chip::app::StatusIB& st, chip::TLV::TLVReader*) {
        Lock lock;
        Job& jj = S->job;
        if (gen != jj.gen || !job_active()) return;
        jj.cmd_busy = false;
        if (!st.IsSuccess()) {
          char msg[120];
          snprintf(msg, sizeof(msg), "Urządzenie odrzuciło polecenie AnnounceOTAProvider (status 0x%02x).", static_cast<unsigned>(st.mStatus));
          job_finish(false, msg);
          return;
        }
        ESP_LOGI(TAG, "węzeł %llu: AnnounceOTAProvider przyjęte", (unsigned long long)jj.node);
        if (jj.state == kJobAnnounce) set_state(kJobWaitQuery);
        set_message("Urządzenie przyjęło wskazanie dostawcy. Czekam, aż o nie zapyta (zwykle od razu, czasem do kilku minut).");
      }),
      custom_command_callback::on_error_callback_t([gen](void*, CHIP_ERROR e) {
        char why[48];
        snprintf(why, sizeof(why), "błąd 0x%lx", static_cast<unsigned long>(e.AsInteger()));
        announce_failed(gen, why);
      }),
      on_connect_failure_cb_t([gen](void*, const chip::ScopedNodeId&, CHIP_ERROR e) {
        char why[48];
        snprintf(why, sizeof(why), "brak połączenia, błąd 0x%lx", static_cast<unsigned long>(e.AsInteger()));
        announce_failed(gen, why);
      }));
  if (cmd == nullptr || cmd->send_command() != ESP_OK) announce_failed(gen, "nie wysłano polecenia");
}

// Wątek Matter: StayActiveRequest (klaster 0x0046, polecenie 0x03) dla urządzenia LIT; po odpowiedzi (albo błędzie) callback.
void job_stay_active(bool then_announce) {
  Job& j = S->job;
  const uint32_t gen = j.gen;
  char json[32];
  snprintf(json, sizeof(json), "{\"0:U32\":%lu}", (unsigned long)kStayActiveMs);
  j.next_stay_us = now_us() + 15 * kSec;
  auto* cmd = chip::Platform::New<cluster_command>(
      j.node, static_cast<uint16_t>(0), kClusterIcd, kCmdStayActive, json, chip::NullOptional,
      custom_command_callback::on_success_callback_t([gen, then_announce](void*, const chip::app::ConcreteCommandPath&, const chip::app::StatusIB& st,
                                                                          chip::TLV::TLVReader* data) {
        Lock lock;
        Job& jj = S->job;
        if (gen != jj.gen || !job_active()) return;
        uint32_t promised = 0;
        if (st.IsSuccess() && data && data->GetType() == chip::TLV::kTLVType_Structure) {
          chip::TLV::TLVReader r;
          r.Init(*data);
          chip::TLV::TLVType outer;
          if (r.EnterContainer(outer) == CHIP_NO_ERROR) {
            while (r.Next() == CHIP_NO_ERROR)
              if (chip::TLV::TagNumFromTag(r.GetTag()) == 0) (void)r.Get(promised);
            (void)r.ExitContainer(outer);
          }
        }
        // Następne polecenie po połowie obiecanego czasu (najwyżej co 15 s).
        if (promised > 2000) {
          const int64_t half = static_cast<int64_t>(promised) * 500;
          jj.next_stay_us = now_us() + (half < 15 * kSec ? half : 15 * kSec);
        }
        if (then_announce) job_send_announce();
      }),
      custom_command_callback::on_error_callback_t([gen, then_announce](void*, CHIP_ERROR) {
        Lock lock;
        if (gen == S->job.gen && then_announce && job_active()) job_send_announce();  // spróbuj mimo to
      }),
      on_connect_failure_cb_t([gen, then_announce](void*, const chip::ScopedNodeId&, CHIP_ERROR) {
        Lock lock;
        if (gen == S->job.gen && then_announce && job_active()) job_send_announce();
      }));
  if (cmd == nullptr || cmd->send_command() != ESP_OK) {
    if (then_announce) job_send_announce();
  }
}

// Wątek Matter: urządzenie dostępne (zasilane z sieci albo LIT tuż po naciśnięciu przycisku).
void job_announce() {
  Job& j = S->job;
  set_state(kJobAnnounce);
  set_message("Wysyłam urządzeniu wskazanie dostawcy (AnnounceOTAProvider).");
  if (!j.sub_active && !j.sub_requested) job_subscribe();
  if (j.lit) job_stay_active(true);
  else job_send_announce();
}

// Wątek Matter: początek aktualizacji z kolejki.
void job_begin(uint64_t node, int attempt, int64_t order_us, const char* prev_fail) {
  Job& j = S->job;
  const uint32_t gen = j.gen + 1;
  j = Job{};
  j.gen = gen;
  j.node = node;
  j.attempt = attempt;
  // Limit czasu zlecenia liczy się od początku pierwszej próby, nie od wstawienia do kolejki (długa kolejka zbiorcza).
  j.order_us = attempt <= 1 ? now_us() : order_us;
  copy_text(j.prev_fail, sizeof(j.prev_fail), prev_fail);
  j.update_state = -1;
  j.progress = -1;
  j.last_reason = -1;
  j.start_us = now_us();
  j.state = kJobAnnounce;  // aktywna (job_finish działa)
  device_name(node, j.name, sizeof(j.name));
  DevInfo d;
  if (devinfo_get(node, &d)) {
    j.vid = d.vendor_id;
    j.pid = d.product_id;
  }
  S->last_vid = j.vid;
  S->last_pid = j.pid;
  DevOta o;
  if (devinfo_ota(node, &o)) {
    j.from = (o.flags & kDevOtaVersion) ? o.version : 0;
    j.lit = (o.flags & kDevOtaLit) != 0;
  }
  if (const DclModel* m = find_model(j.vid, j.pid)) {
    bool newer = false;
    if (const DclVer* v = best_version(*m, j.from, &newer)) j.target = v->version;
  }
  ESP_LOGI(TAG, "aktualizacja węzła %llu (%s): wersja %lu%s, próba %d z %d", (unsigned long long)node, j.name, (unsigned long)j.from,
           j.lit ? ", urządzenie LIT" : "", attempt, kAttemptsMax);
  const Provider& p = S->prov;
  if (p.node == 0 || !p.online || p.acl != kAclOk) {
    job_finish(false, p.node == 0 ? "Brak dostawcy OTA." : !p.online ? "Dostawca OTA jest offline." : "Dostawca OTA nie ma zapisanych uprawnień dla urządzeń (ACL).");
    return;
  }
  if (j.lit) {
    set_state(kJobWaitWake);
    set_message("Urządzenie na baterii śpi. Naciśnij na nim przycisk (pilot: dowolny przycisk albo obrót pokrętła), żeby je obudzić. "
                "Bramka czeka do 15 minut.");
    return;
  }
  job_announce();
}

void job_tick() {
  Job& j = S->job;
  const int64_t now = now_us();
  if (S->stop_requested) {
    S->stop_requested = false;
    S->queued = 0;
    if (job_active()) job_finish(false, "Przerwane w bramce. Urządzenie, które już pobiera plik, może dokończyć aktualizację samo.");
  }
  if (!job_active()) {
    // Wpis, który może ruszyć: po przerwie przed ponowieniem i z urządzeniem online (albo o nieznanym stanie). Wpisy
    // czekające na urządzenie offline nie blokują następnych. Pierwszeństwo ma model ostatniej aktualizacji: dostawca trzyma
    // jeden plik naraz, więc zmiana modelu to nowe pobieranie z internetu i 2 min czekania urządzenia. Dlatego kolejka nie
    // przechodzi do innego modelu, dopóki zlecenie tego samego modelu czeka tylko na koniec przerwy przed ponowieniem.
    int pick = -1, other = -1;
    bool pick_expired = false, hold = false;
    for (int i = 0; i < S->queued && pick < 0; i++) {
      QEntry& q = S->queue[i];
      const bool offline = offline_since(q.node) != 0;
      if (offline && q.offline_since_us == 0) q.offline_since_us = now;
      if (!offline) q.offline_since_us = 0;
      const bool expired = (q.offline_since_us && now - q.offline_since_us > kOfflineWaitUs) || (q.attempt > 1 && now - q.order_us > kOrderLimitUs);
      const bool same = S->last_vid != 0 && q.vid == S->last_vid && q.pid == S->last_pid;
      if (expired) {
        pick = i;
        pick_expired = true;
      } else if (offline) {
        continue;
      } else if (now < q.not_before_us) {
        if (same) hold = true;
      } else if (same) {
        pick = i;
      } else if (other < 0) {
        other = i;
      }
    }
    if (pick < 0 && !hold) pick = other;
    if (pick >= 0) {
      const int i = pick;
      const bool expired = pick_expired;
      const QEntry e = S->queue[i];
      memmove(&S->queue[i], &S->queue[i + 1], sizeof(QEntry) * (kQueueMax - 1 - i));
      S->queued--;
      if (expired) {  // wynik końcowy bez kolejnej próby
        char name[64], msg[200];
        device_name(e.node, name, sizeof(name));
        DevOta o = {};
        const uint32_t from = devinfo_ota(e.node, &o) && (o.flags & kDevOtaVersion) ? o.version : 0;
        if (e.prev_fail[0]) snprintf(msg, sizeof(msg), "Urządzenie było offline przez 30 minut, nie ponowiono. Poprzednia próba: %s", e.prev_fail);
        else snprintf(msg, sizeof(msg), "Urządzenie było offline przez 30 minut od zlecenia.");
        const int attempts = e.attempt - 1;  // próby rozpoczęte i policzone
        ESP_LOGW(TAG, "aktualizacja węzła %llu (%s) nieudana: %s", (unsigned long long)e.node, name, msg);
        history_add(e.node, name, from, 0, false, e.order_us, attempts, msg);
        notify_result(false, e.node, name, attempts, msg);
        return;
      }
      job_begin(e.node, e.attempt, e.order_us, e.prev_fail);
    }
    return;
  }
  if (now - j.start_us > kJobLimitUs) {
    job_finish(false, "Przekroczono 60 minut. Jeśli urządzenie pobierało plik, może dokończyć aktualizację samo; sprawdź jego wersję później.");
    return;
  }
  if (j.cmd_busy && now - j.cmd_us > kCommandLimitUs) j.cmd_busy = false;  // odpowiedź nie przyszła
  switch (j.state) {
    case kJobWaitWake:
      if (now - j.state_us > kWakeLimitUs) job_finish(false, "Nie wykryto naciśnięcia przycisku na urządzeniu w ciągu 15 minut.");
      return;
    case kJobAnnounce:
      if (!j.cmd_busy && now - j.state_us > kCommandLimitUs) announce_failed(j.gen, "brak odpowiedzi");
      return;
    case kJobWaitQuery:
      if (!j.saw_active && now - j.state_us > kQueryLimitUs) {
        job_finish(false, "Urządzenie nie zapytało dostawcy w ciągu 10 minut. Sprawdź, czy dostawca jest online i czy urządzenie ma dostęp "
                          "do sieci Wi-Fi (urządzenia Thread przez router graniczny bramki).", kRetry);
        return;
      }
      break;
    case kJobRunning:
      if (const int64_t off = offline_since(j.node); off && !j.saw_applying && now - off > kOfflineFailUs) {
        char msg[160];
        snprintf(msg, sizeof(msg), "Urządzenie zniknęło z sieci w trakcie aktualizacji (%s, %d%%) i nie wróciło przez 5 minut.",
                 ota_update_state_name(j.update_state), j.progress);
        job_finish(false, msg, kRetry);
        return;
      }
      if (j.idle_since_us && now - j.idle_since_us > kIdleGraceUs) {
        char msg[200];
        copy_text(msg, sizeof(msg), j.idle_msg);
        job_finish(false, msg, j.idle_transient ? kRetry : kNoRetry);
        return;
      }
      break;
    case kJobVerify:
      if (now - j.state_us > kVerifyLimitUs) {
        job_finish(false, "Urządzenie nie potwierdziło nowej wersji w ciągu 20 minut od wgrywania.");
        return;
      }
      break;
    default:
      break;
  }
  // Dalej tylko po ogłoszeniu dostawcy (urządzenie LIT jest wtedy obudzone i trzymane w trybie aktywnym).
  if (j.state != kJobWaitQuery && j.state != kJobRunning && j.state != kJobVerify) return;
  // Subskrypcja postępu: ponawiana, gdy zerwana (nowa dopiero po zgłoszeniu końca poprzedniej, żeby nie było dwóch naraz).
  if (!j.sub_active && !j.sub_requested && now - j.sub_try_us > 30 * kSec) job_subscribe();
  // Urządzenie LIT: nie zasypiaj w trakcie zapytania i pobierania.
  if (j.lit && j.state != kJobVerify && !j.saw_applying && now >= j.next_stay_us) job_stay_active(false);
  // Odczyt wersji: w czasie wgrywania co 20 s, a gdy subskrypcja nie działa, co minutę (urządzenie mogło się zaktualizować bez raportów).
  if (!j.read_busy && now >= j.next_read_us && (j.state == kJobVerify || !j.sub_active)) {
    j.next_read_us = now + (j.state == kJobVerify ? 20 : 60) * kSec;
    job_read_version();
  }
}

void tick(chip::System::Layer*, void*) {
  {
    Lock lock;
    kill_tick();
    provider_tick();
    job_tick();
  }
  chip::DeviceLayer::SystemLayer().StartTimer(chip::System::Clock::Seconds32(1), tick, nullptr);
}

}  // namespace

// ==== API ========================================================================================================================

void ota_start() {
  if (S != nullptr) return;
  S = static_cast<State*>(heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_mutex = xSemaphoreCreateRecursiveMutex();
  if (S == nullptr || g_mutex == nullptr) {
    ESP_LOGE(TAG, "brak pamięci: aktualizacje urządzeń wyłączone");
    S = nullptr;
    return;
  }
  reset_provider_state(load_provider());
  S->job.update_state = -1;
  if (S->prov.node) ESP_LOGI(TAG, "dostawca OTA: węzeł %llu", (unsigned long long)S->prov.node);
  chip::DeviceLayer::SystemLayer().StartTimer(chip::System::Clock::Seconds32(1), tick, nullptr);
}

uint64_t ota_provider_node() {
  if (!S) return 0;
  Lock lock;
  return S->prov.node;
}

bool ota_provider_set(uint64_t node) {
  if (!S || node == 0) return false;
  nvs_handle_t h;
  bool ok = nvs_open(kNs, NVS_READWRITE, &h) == ESP_OK;
  if (ok) {
    ok = nvs_set_u64(h, kKeyProvider, node) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
  }
  {
    Lock lock;
    reset_provider_state(node);
  }
  ESP_LOGI(TAG, "dostawca OTA: węzeł %llu%s", (unsigned long long)node, ok ? "" : " (nie zapisano w NVS: zniknie po restarcie)");
  ota_dcl_check_async();  // pierwsze sprawdzenie dostępnych wersji od razu, bez czekania na cykl dobowy
  return ok;
}

bool ota_provider_forget() {
  if (!S) return false;
  uint64_t node;
  {
    Lock lock;
    if (job_active() || S->queued > 0) return false;
    node = S->prov.node;
    if (node == 0) return true;
  }
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_key(h, kKeyProvider);
    nvs_commit(h);
    nvs_close(h);
  }
  Lock lock;
  reset_provider_state(0);
  S->prov.forget_node = node;  // usunięcie z sieci Matter: w wątku Matter (zegar)
  S->model_count = 0;          // wyniki DCL bez modułu są niepotrzebne (nowe po ponownym sparowaniu)
  S->dcl_done_us = 0;
  ESP_LOGI(TAG, "dostawca OTA (węzeł %llu) odłączony", (unsigned long long)node);
  return true;
}

void ota_provider_status(OtaProviderStatus* out) {
  *out = OtaProviderStatus{};
  if (!S) return;
  Lock lock;
  const Provider& p = S->prov;
  out->node = p.node;
  out->online = p.online;
  out->since_s = static_cast<uint32_t>((now_us() - p.since_us) / kSec);
  out->acl = p.acl;
  copy_text(out->acl_error, sizeof(out->acl_error), p.acl_error);
  copy_text(out->software, sizeof(out->software), p.software);
}

int ota_nodes(uint64_t* out, int max) {
  int n = 0;
  const uint64_t provider = ota_provider_node();
  auto add = [&](uint64_t node) {
    if (node == 0 || node == provider) return;
    for (int i = 0; i < n; i++)
      if (out[i] == node) return;
    if (n < max) out[n++] = node;
  };
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && !(e->flags & kEntryDetached) && e->kind != kKindLightGroup && e->kind != kKindRgbLightGroup && !is_virtual_kind(e->kind)) add(e->node);
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++) add(grp->m[k].node);
  }
  for (int r = 0; r < remote_count(); r++)
    if (const Remote* rem = remote_get(r)) add(rem->node);
  return n;
}

void ota_dcl_check() {
  if (!S || ota_provider_node() == 0) return;  // bez modułu aktualizacji żadnych zapytań poza sieć domową
  portENTER_CRITICAL(&g_dcl_mux);
  const bool busy = g_dcl_busy;
  g_dcl_busy = true;
  portEXIT_CRITICAL(&g_dcl_mux);
  if (busy) return;
  // Modele do sprawdzenia: urządzenia z klastrem OTA Requestor (albo jeszcze bez odczytu listy klastrów), bez testowych VID.
  EXT_RAM_BSS_ATTR static ModelQuery queries[kModelsMax];  // tylko to zadanie (g_dcl_busy)
  int nq = 0;
  {
    EXT_RAM_BSS_ATTR static uint64_t nodes[96];
    const int nn = ota_nodes(nodes, 96);
    for (int i = 0; i < nn; i++) {
      DevInfo d;
      if (!devinfo_get(nodes[i], &d) || d.vendor_id == 0 || (d.vendor_id >= 0xFFF1 && d.vendor_id <= 0xFFF4)) continue;
      DevOta o = {};
      const bool has_ota = devinfo_ota(nodes[i], &o);
      if (has_ota && (o.flags & kDevOtaServerList) && !(o.flags & kDevOtaRequestor)) continue;
      const uint32_t cur = has_ota && (o.flags & kDevOtaVersion) ? o.version : 0;
      int k = 0;
      while (k < nq && !(queries[k].vid == d.vendor_id && queries[k].pid == d.product_id)) k++;
      if (k == nq) {
        if (nq >= kModelsMax) continue;
        queries[nq++] = ModelQuery{d.vendor_id, d.product_id, cur};
      } else if (cur < queries[k].min_current) {
        queries[k].min_current = cur;
      }
    }
  }
  Body body = {static_cast<char*>(heap_caps_malloc(kBodyMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), 0};
  DclModel* results = static_cast<DclModel*>(heap_caps_calloc(kModelsMax, sizeof(DclModel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (body.buf && results && nq > 0) {
    esp_http_client_config_t cfg = {};
    cfg.url = "https://on.dcl.csa-iot.org/dcl/model/versions/0/0";
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 15000;
    cfg.buffer_size = 2048;
    cfg.buffer_size_tx = 512;
    cfg.event_handler = http_event;
    cfg.user_data = &body;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c) {
      const int64_t t0 = now_us();
      for (int i = 0; i < nq; i++) {
        if (web_update_busy()) break;  // aktualizacja bramki ma pierwszeństwo
        dcl_model(c, &body, queries[i], &results[i]);
        ESP_LOGI(TAG, "DCL: model %u/%u: %s (HTTP %d), wersji ze szczegółami %u, najnowsza %lu", (unsigned)queries[i].vid, (unsigned)queries[i].pid,
                 results[i].state == kDclOk ? "jest" : results[i].state == kDclNotFound ? "brak w DCL" : "błąd", results[i].http,
                 (unsigned)results[i].n, (unsigned long)results[i].newest);
      }
      esp_http_client_cleanup(c);
      ESP_LOGI(TAG, "DCL: sprawdzono modeli %d w %lld ms, najmniej wolnego stosu %u B", nq, (long long)((now_us() - t0) / 1000),
               (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    }
    Lock lock;
    // Wynik zastępuje poprzedni; modele, których tym razem nie sprawdzono (błąd przerwania), zostają z poprzedniego sprawdzenia.
    for (int i = 0; i < nq; i++) {
      if (results[i].state == kDclNone) continue;
      DclModel* m = find_model(results[i].vid, results[i].pid);
      if (m == nullptr && S->model_count < kModelsMax) m = &S->models[S->model_count++];
      if (m == nullptr) continue;
      if (results[i].state == kDclError && m->state == kDclOk) {  // chwilowy błąd: zostaje poprzedni wynik, tylko kod błędu
        m->http = results[i].http;
        continue;
      }
      *m = results[i];
    }
    S->dcl_done_us = now_us();
  } else if (nq == 0) {
    Lock lock;
    S->dcl_done_us = now_us();
  }
  heap_caps_free(body.buf);
  heap_caps_free(results);
  g_dcl_busy = false;
}

bool ota_dcl_check_async() {
  if (!S || g_dcl_busy || ota_provider_node() == 0) return false;
  // Stos w PSRAM: zadanie tylko łączy się z DCL i zapisuje wynik w RAM (bez flash).
  return xTaskCreateWithCaps(dcl_task, "m2s_dcl", 8192, nullptr, 3, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}

bool ota_dcl_busy() { return g_dcl_busy; }

uint32_t ota_dcl_age_s() {
  if (!S) return UINT32_MAX;
  Lock lock;
  return S->dcl_done_us == 0 ? UINT32_MAX : static_cast<uint32_t>((now_us() - S->dcl_done_us) / kSec);
}

bool ota_device(uint64_t node, OtaDevice* out) {
  *out = OtaDevice{};
  out->node = node;
  out->battery = -1;
  if (!S) return false;
  DevInfo d;
  if (!devinfo_get(node, &d)) {
    snprintf(out->name, sizeof(out->name), "węzeł %llu", (unsigned long long)node);
    out->state = kDevNoInfo;
    return true;
  }
  device_name(node, out->name, sizeof(out->name));
  out->vid = d.vendor_id;
  out->pid = d.product_id;
  copy_text(out->current, sizeof(out->current), d.software);
  DevOta o = {};
  const bool has_ota = devinfo_ota(node, &o);
  out->has_version = has_ota && (o.flags & kDevOtaVersion);
  out->version = out->has_version ? o.version : 0;
  out->lit = has_ota && (o.flags & kDevOtaLit);
  Lock lock;
  out->battery = battery_of(node);
  if (!has_ota || !(o.flags & kDevOtaServerList) || !out->has_version) {
    out->state = kDevUnknownList;
    return true;
  }
  if (!(o.flags & kDevOtaRequestor)) {
    out->state = kDevNoRequestor;
    return true;
  }
  const DclModel* m = find_model(d.vendor_id, d.product_id);
  if (m == nullptr || m->state == kDclNone) {
    out->state = kDevNotChecked;
    return true;
  }
  if (m->state == kDclNotFound) {
    out->state = kDevDclMissing;
    return true;
  }
  if (m->state == kDclError) {
    out->state = kDevDclError;
    return true;
  }
  copy_text(out->newest_str, sizeof(out->newest_str), m->newest_str);
  if (!out->newest_str[0] && m->newest) snprintf(out->newest_str, sizeof(out->newest_str), "%lu", (unsigned long)m->newest);
  bool newer = false;
  const DclVer* v = best_version(*m, out->version, &newer);
  if (v) {
    out->state = kDevAvailable;
    out->avail = v->version;
    copy_text(out->avail_str, sizeof(out->avail_str), v->str);
    out->avail_size = v->size;
  } else {
    out->state = newer || m->n == 0 ? kDevNoFiles : kDevUpToDate;
  }
  return true;
}

int ota_request_start(uint64_t node, char* msg, size_t size) {
  if (!S) {
    snprintf(msg, size, "Moduł aktualizacji nie działa (brak pamięci).");
    return -1;
  }
  DevOta o = {};
  const bool has_ota = devinfo_ota(node, &o);
  uint16_t vid = 0, pid = 0;
  {
    DevInfo d;
    if (devinfo_get(node, &d)) {
      vid = d.vendor_id;
      pid = d.product_id;
    }
  }
  Lock lock;
  const Provider& p = S->prov;
  if (p.node == 0) {
    snprintf(msg, size, "Brak dostawcy OTA. Sparuj moduł ESP32-C5 albo ESP32-C6 z programem dostawcy na stronie Aktualizacje urządzeń.");
    return -1;
  }
  if (node == 0 || node == p.node) {
    snprintf(msg, size, "Zły numer węzła.");
    return -1;
  }
  if (!p.online) {
    snprintf(msg, size, "Dostawca OTA (węzeł %llu) jest offline. Sprawdź jego zasilanie i Wi-Fi.", (unsigned long long)p.node);
    return -1;
  }
  if (p.acl != kAclOk) {
    snprintf(msg, size, p.acl == kAclError ? "Dostawca nie ma zapisanych uprawnień dla urządzeń (ACL): %s." : "Bramka zapisuje uprawnienia na dostawcy. Spróbuj za chwilę.",
             p.acl_error);
    return -1;
  }
  if (!has_ota || !(o.flags & kDevOtaServerList)) {
    snprintf(msg, size, "Bramka nie odczytała jeszcze listy klastrów węzła %llu (urządzenie nie odpowiedziało od startu bramki).", (unsigned long long)node);
    return -1;
  }
  if (!(o.flags & kDevOtaRequestor)) {
    snprintf(msg, size, "Węzeł %llu nie ma klastra OTA Requestor: nie da się go aktualizować przez Matter.", (unsigned long long)node);
    return -1;
  }
  if (S->job.state != kJobIdle && S->job.node == node) {
    snprintf(msg, size, "Aktualizacja węzła %llu już trwa.", (unsigned long long)node);
    return -1;
  }
  for (int i = 0; i < S->queued; i++)
    if (S->queue[i].node == node) {
      snprintf(msg, size, "Węzeł %llu już czeka w kolejce.", (unsigned long long)node);
      return -1;
    }
  if (S->queued >= kQueueMax) {
    snprintf(msg, size, "Kolejka aktualizacji jest pełna (%d).", kQueueMax);
    return -1;
  }
  QEntry& q = S->queue[S->queued++];
  q = QEntry{};
  q.node = node;
  q.attempt = 1;
  q.vid = vid;
  q.pid = pid;
  q.order_us = now_us();
  if (offline_since(node) != 0)
    snprintf(msg, size, "Węzeł %llu jest offline: zlecenie czeka w kolejce, aż urządzenie wróci (najwyżej 30 minut).", (unsigned long long)node);
  else if (job_active() || S->queued > 1) snprintf(msg, size, "Węzeł %llu czeka w kolejce (pozycja %d). Naraz trwa jedna aktualizacja.", (unsigned long long)node, S->queued);
  else snprintf(msg, size, "Aktualizacja węzła %llu rozpoczęta.", (unsigned long long)node);
  ESP_LOGI(TAG, "zlecono aktualizację węzła %llu", (unsigned long long)node);
  return 0;
}

int ota_request_bulk(const uint64_t* nodes, int n, char* msg, size_t size) {
  int ok = 0, bad = 0;
  char one[200], first_bad[200] = "";
  for (int i = 0; i < n; i++) {
    if (ota_request_start(nodes[i], one, sizeof(one)) == 0) ok++;
    else if (bad++ == 0) copy_text(first_bad, sizeof(first_bad), one);
  }
  if (n <= 0) snprintf(msg, size, "Nie zaznaczono żadnego urządzenia.");
  else if (bad == 0) snprintf(msg, size, "Zlecono aktualizacji: %d. Idą po kolei, urządzenia tego samego typu jedno po drugim.", ok);
  else snprintf(msg, size, "Zlecono aktualizacji: %d, odrzucono: %d. %s", ok, bad, first_bad);
  return ok;
}

bool ota_is_queued(uint64_t node) {
  if (!S) return false;
  Lock lock;
  for (int i = 0; i < S->queued; i++)
    if (S->queue[i].node == node) return true;
  return false;
}

bool ota_request_stop() {
  if (!S) return false;
  Lock lock;
  S->stop_requested = true;
  return job_active() || S->queued > 0;
}

void ota_job_status(OtaJobStatus* out) {
  *out = OtaJobStatus{};
  out->update_state = -1;
  out->progress = -1;
  if (!S) return;
  Lock lock;
  const Job& j = S->job;
  out->state = j.state;
  out->queued = S->queued;
  out->attempts_max = kAttemptsMax;
  const int64_t now = now_us();
  for (int i = 0; i < S->queued && i < 8; i++) {
    const QEntry& q = S->queue[i];
    out->queue[i] = q.node;
    out->queue_attempt[i] = q.attempt;
    out->queue_offline[i] = offline_since(q.node) != 0;
    out->queue_wait_s[i] = q.not_before_us > now ? static_cast<uint32_t>((q.not_before_us - now) / kSec) + 1 : 0;
    copy_text(out->queue_prev_fail[i], sizeof(out->queue_prev_fail[i]), q.prev_fail);
  }
  if (j.state == kJobIdle) return;
  out->attempt = j.attempt;
  copy_text(out->prev_fail, sizeof(out->prev_fail), j.prev_fail);
  out->node = j.node;
  copy_text(out->name, sizeof(out->name), j.name);
  out->from = j.from;
  out->target = j.target;
  out->update_state = j.update_state;
  out->progress = j.progress;
  out->elapsed_s = static_cast<uint32_t>((now_us() - j.start_us) / kSec);
  copy_text(out->message, sizeof(out->message), j.message);
}

int ota_history(OtaHistory* out, int max) {
  if (!S) return 0;
  Lock lock;
  int n = 0;
  const int64_t now = now_us();
  for (int i = 0; i < S->hist_count && n < max; i++, n++) {
    const History& h = S->hist[i];
    OtaHistory& o = out[n];
    o.node = h.node;
    copy_text(o.name, sizeof(o.name), h.name);
    o.from = h.from;
    o.to = h.to;
    o.ok = h.ok;
    o.ago_s = static_cast<uint32_t>((now - h.end_us) / kSec);
    o.took_s = h.took_s;
    o.attempts = h.attempts;
    copy_text(o.message, sizeof(o.message), h.message);
  }
  return n;
}

const char* ota_update_state_name(int state) {
  switch (state) {
    case 0: return "nieznany";
    case 1: return "bezczynny";
    case 2: return "zapytanie do dostawcy";
    case 3: return "czeka na dostawcę";
    case 4: return "pobieranie";
    case 5: return "wgrywanie";
    case 6: return "wgrywanie odroczone";
    case 7: return "wycofywanie";
    case 8: return "czeka na zgodę";
    default: return "brak danych";
  }
}

void ota_version_text(uint32_t version, const char* str, char* buf, size_t size) {
  if (str && str[0]) snprintf(buf, size, "%s", str);
  else snprintf(buf, size, "%lu", (unsigned long)version);
}

static const char* dev_state_text(uint8_t s) {
  switch (s) {
    case kDevNoInfo: return "brak danych (urządzenie nie odpowiedziało)";
    case kDevNoRequestor: return "bez OTA Requestor (nie da się aktualizować przez Matter)";
    case kDevUnknownList: return "nie odczytano jeszcze wersji i listy klastrów";
    case kDevNotChecked: return "DCL jeszcze nie sprawdzony";
    case kDevDclMissing: return "producent nie publikuje modelu w DCL";
    case kDevDclError: return "błąd zapytania do DCL";
    case kDevNoFiles: return "producent nie udostępnia pliku aktualizacji w DCL";
    case kDevUpToDate: return "aktualne";
    case kDevAvailable: return "dostępna aktualizacja";
    default: return "?";
  }
}

// Bufory konsoli i danych diagnostycznych (PSRAM): stos serwera WWW jest mały.
struct Scratch {
  char line[320];
  OtaProviderStatus prov;
  OtaJobStatus job;
  OtaDevice dev;
  OtaHistory hist[kHistoryMax];
  uint64_t nodes[96];
};

static Scratch* scratch_new() { return static_cast<Scratch*>(heap_caps_malloc(sizeof(Scratch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)); }

static const char* const kAclNames[] = {"nieznane", "zapis w toku", "zapisane", "błąd"};

void ota_print_list() {
  Scratch* x = scratch_new();
  if (!x) return;
  const int n = ota_nodes(x->nodes, 96);
  for (int i = 0; i < n; i++) {
    OtaDevice& d = x->dev;
    ota_device(x->nodes[i], &d);
    char avail[64] = "";
    if (d.state == kDevAvailable)
      snprintf(avail, sizeof(avail), " -> %s (%lu, %lu B)", d.avail_str[0] ? d.avail_str : "?", (unsigned long)d.avail, (unsigned long)d.avail_size);
    printf("wezel %llu: %s, fw %s (%lu)%s%s: %s%s\n", (unsigned long long)d.node, d.name, d.current[0] ? d.current : "?", (unsigned long)d.version,
           d.lit ? ", LIT" : "", d.battery >= 0 ? ", na baterii" : "", dev_state_text(d.state), avail);
  }
  const uint32_t age = ota_dcl_age_s();
  if (ota_provider_node() == 0) printf("DCL: nie sprawdzam, brak sparowanego dostawcy OTA (modułu aktualizacji)\n");
  else if (age == UINT32_MAX) printf("DCL: nie sprawdzano od startu%s (m2s ota check)\n", ota_dcl_busy() ? ", sprawdzanie trwa" : "");
  else printf("DCL: sprawdzono %lu s temu%s\n", (unsigned long)age, ota_dcl_busy() ? ", sprawdzanie trwa" : "");
  heap_caps_free(x);
}

void ota_print_status() {
  ota_diag([](void*, const char* line) { printf("%s", line); }, nullptr);
}

void ota_diag(void (*out)(void*, const char*), void* ctx) {
  Scratch* x = scratch_new();
  if (!x) return;
  char* line = x->line;
  const size_t size = sizeof(x->line);
  OtaProviderStatus& p = x->prov;
  ota_provider_status(&p);
  if (p.node == 0) snprintf(line, size, "dostawca OTA: brak\n");
  else snprintf(line, size, "dostawca OTA: węzeł %llu, %s od %lu s, ACL: %s%s%s\n", (unsigned long long)p.node, p.online ? "online" : "offline",
                (unsigned long)p.since_s, kAclNames[p.acl & 3], p.acl_error[0] ? ": " : "", p.acl_error);
  out(ctx, line);
  if (p.software[0]) {
    snprintf(line, size, "program dostawcy: %s\n", p.software);
    out(ctx, line);
  }
  OtaJobStatus& j = x->job;
  ota_job_status(&j);
  if (j.state != kJobIdle) {
    snprintf(line, size, "bieżąca aktualizacja: węzeł %llu (%s), etap %u, wersja %lu -> %lu, stan urządzenia: %s, postęp %d, %lu s: %s\n",
             (unsigned long long)j.node, j.name, (unsigned)j.state, (unsigned long)j.from, (unsigned long)j.target, ota_update_state_name(j.update_state),
             j.progress, (unsigned long)j.elapsed_s, j.message);
    out(ctx, line);
    snprintf(line, size, "próba %d z %d%s%s\n", j.attempt, j.attempts_max, j.prev_fail[0] ? ", poprzednia nieudana: " : "", j.prev_fail);
    out(ctx, line);
  } else {
    out(ctx, "bieżąca aktualizacja: brak\n");
  }
  if (j.queued > 8) {
    snprintf(line, size, "w kolejce razem: %d (niżej pierwsze 8)\n", j.queued);
    out(ctx, line);
  }
  for (int i = 0; i < j.queued && i < 8; i++) {
    int len = snprintf(line, size, "w kolejce: węzeł %llu", (unsigned long long)j.queue[i]);
    if (j.queue_attempt[i] > 1) len += snprintf(line + len, size - len, ", ponowienie: próba %u z %d", (unsigned)j.queue_attempt[i], j.attempts_max);
    if (j.queue_offline[i]) len += snprintf(line + len, size - len, ", czeka, aż urządzenie będzie online");
    else if (j.queue_wait_s[i]) len += snprintf(line + len, size - len, ", za %lu s", (unsigned long)j.queue_wait_s[i]);
    if (j.queue_prev_fail[i][0]) len += snprintf(line + len, size - len, "; poprzednia nieudana: %s", j.queue_prev_fail[i]);
    if (len >= (int)size - 1) len = size - 2;
    snprintf(line + len, size - len, "\n");
    out(ctx, line);
  }
  const int hn = ota_history(x->hist, kHistoryMax);
  for (int i = 0; i < hn; i++) {
    const OtaHistory& h = x->hist[i];
    if (h.ok)
      snprintf(line, size, "udana: węzeł %llu (%s), wersja %lu -> %lu, prób %u, trwała %lu s, %lu s temu: %s\n", (unsigned long long)h.node, h.name,
               (unsigned long)h.from, (unsigned long)h.to, (unsigned)h.attempts, (unsigned long)h.took_s, (unsigned long)h.ago_s, h.message);
    else
      snprintf(line, size, "nieudana: węzeł %llu (%s), wersja %lu, prób %u, trwała %lu s, %lu s temu: %s\n", (unsigned long long)h.node, h.name,
               (unsigned long)h.from, (unsigned)h.attempts, (unsigned long)h.took_s, (unsigned long)h.ago_s, h.message);
    out(ctx, line);
  }
  const uint32_t age = ota_dcl_age_s();
  if (ota_provider_node() == 0) snprintf(line, size, "DCL: nie sprawdzam (brak dostawcy)\n");
  else if (age == UINT32_MAX) snprintf(line, size, "DCL: nie sprawdzano od startu%s\n", ota_dcl_busy() ? " (trwa)" : "");
  else snprintf(line, size, "DCL: sprawdzono %lu s temu%s\n", (unsigned long)age, ota_dcl_busy() ? " (trwa kolejne)" : "");
  out(ctx, line);
  if (S) {
    Lock lock;
    for (int i = 0; i < S->model_count; i++) {
      const DclModel& m = S->models[i];
      int len = snprintf(line, size, "  model %u/%u: %s, HTTP %d, najnowsza %lu", (unsigned)m.vid, (unsigned)m.pid,
                         m.state == kDclOk ? "jest" : m.state == kDclNotFound ? "brak w DCL" : m.state == kDclError ? "błąd" : "?", m.http, (unsigned long)m.newest);
      for (int k = 0; k < m.n && len < static_cast<int>(size) - 90; k++)
        len += snprintf(line + len, size - len, "; %lu (%s)%s%s, %lu B, dla %lu-%lu", (unsigned long)m.v[k].version, m.v[k].str,
                        m.v[k].valid ? "" : " nieważna", m.v[k].url ? "" : " bez pliku", (unsigned long)m.v[k].size, (unsigned long)m.v[k].min,
                        (unsigned long)m.v[k].max);
      if (len > static_cast<int>(size) - 2) len = static_cast<int>(size) - 2;
      snprintf(line + len, size - len, "\n");
      out(ctx, line);
    }
  }
  const int n = ota_nodes(x->nodes, 96);
  for (int i = 0; i < n; i++) {
    OtaDevice& d = x->dev;
    ota_device(x->nodes[i], &d);
    snprintf(line, size, "węzeł %llu: wersja %lu (%s)%s%s, %s%s%s\n", (unsigned long long)d.node, (unsigned long)d.version, d.current[0] ? d.current : "?",
             d.lit ? ", LIT" : "", d.battery >= 0 ? ", na baterii" : "", dev_state_text(d.state), d.state == kDevAvailable ? ": " : "",
             d.state == kDevAvailable ? d.avail_str : "");
    out(ctx, line);
  }
  heap_caps_free(x);
}

void ota_on_activity(uint64_t node) {
  if (!S || node == 0) return;
  Lock lock;
  Job& j = S->job;
  if (!job_active() || j.node != node || !j.lit) return;
  if (j.state == kJobWaitWake && !j.cmd_busy) {
    ESP_LOGI(TAG, "węzeł %llu: urządzenie się obudziło, wysyłam StayActiveRequest i AnnounceOTAProvider", (unsigned long long)node);
    j.woke = true;
    job_announce();
  } else if (!j.sub_active && !j.sub_requested) {
    job_subscribe();  // urządzenie nie śpi: dobry moment na wznowienie subskrypcji postępu
  }
}

void ota_on_online(uint64_t node, bool online) {
  if (!S || node == 0) return;
  {
    Lock lock;
    int slot = -1;
    for (int i = 0; i < kLinksMax && slot < 0; i++)
      if (S->links[i].node == node) slot = i;
    for (int i = 0; i < kLinksMax && slot < 0; i++)
      if (S->links[i].node == 0) slot = i;
    if (slot >= 0 && (S->links[slot].node != node || S->links[slot].online != online)) S->links[slot] = Link{node, online, now_us()};
  }
  if (online) ota_on_activity(node);
}

void ota_on_battery(uint64_t node, int percent) {
  if (!S || node == 0) return;
  Lock lock;
  int slot = -1;
  for (int i = 0; i < kBatteryMax && slot < 0; i++)
    if (S->battery[i].node == node) slot = i;
  for (int i = 0; i < kBatteryMax && slot < 0; i++)
    if (S->battery[i].node == 0) slot = i;
  if (slot < 0) return;
  S->battery[slot] = Battery{node, static_cast<int8_t>(percent < 0 ? -1 : percent > 100 ? 100 : percent)};
}

}  // namespace m2s
