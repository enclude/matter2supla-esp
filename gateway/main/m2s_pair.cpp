// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_pair.h"
#include "m2s_remote.h"

#include <esp_timer.h>

#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_client.h>
#include <esp_matter_controller_pairing_command.h>
#include <esp_matter_controller_read_command.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <openthread/dataset.h>
#include <openthread/dataset_ftd.h>
#include <openthread/ip6.h>
#include <openthread/thread.h>
#include <controller/CHIPDeviceController.h>
#include <credentials/attestation_verifier/DeviceAttestationDelegate.h>
#include <platform/CHIPDeviceLayer.h>
#include <setup_payload/ManualSetupPayloadParser.h>
#include <setup_payload/QRCodeSetupPayloadParser.h>
#include <string.h>

#include "m2s_devinfo.h"
#include "m2s_ota.h"
#include "m2s_supla.h"

using namespace esp_matter;

namespace m2s {

static const char* TAG = "m2s_pair";
static PairStatus g_status;
static portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
static char g_profile[16] = {};

static int64_t g_status_since_us = 0;  // kiedy ustawiono bieżący stan (limit czasu dla „w toku”)
static volatile bool g_pase_done = false;  // połączenie z urządzeniem (PASE) nawiązane w bieżącej próbie
// Ostatnia próba (do „Ponów ostatnie parowanie”): tylko w RAM; czyszczona po udanym parowaniu i przy błędnym kodzie.
static char g_last_payload[64];

static void set_status(PairState state, uint64_t node, const char* message) {
  portENTER_CRITICAL(&g_lock);
  g_status_since_us = esp_timer_get_time();
  g_status.state = state;
  g_status.node = node;
  snprintf(g_status.message, sizeof(g_status.message), "%s", message);
  portEXIT_CRITICAL(&g_lock);
}

PairStatus pair_status() {
  portENTER_CRITICAL(&g_lock);
  // Stos Matter bywa, że nigdy nie zgłasza wyniku (np. nie znalazł urządzenia przez Bluetooth); bez limitu czasu „w toku” blokowałoby kolejne próby.
  // Kontroler po nieudanym wyszukiwaniu urządzenia (Bluetooth i sieć, ok. 30 s) nie zgłasza żadnego wyniku: bez połączenia po minucie
  // kończymy próbę sami.
  if (g_status.state == PairState::Running && !g_pase_done && g_status.message[0] == 'P' &&
      strncmp(g_status.message, "Parowanie w toku", 16) == 0 && esp_timer_get_time() - g_status_since_us > 60LL * 1000000) {
    g_status.state = PairState::Failed;
    snprintf(g_status.message, sizeof(g_status.message),
             "Nie udało się połączyć z urządzeniem w ciągu minuty: nie znaleziono go (Bluetooth ani sieć) albo połączenie zostało przerwane (szczegóły w Logach). Sprawdź tryb parowania i spróbuj ponownie.");
  }
  if (g_status.state == PairState::Running && esp_timer_get_time() - g_status_since_us > 240LL * 1000000) {
    g_status.state = PairState::Failed;
    snprintf(g_status.message, sizeof(g_status.message), "Parowanie przekroczyło czas. Zresetuj urządzenie (tryb parowania) i spróbuj ponownie.");
  }
  PairStatus copy = g_status;
  portEXIT_CRITICAL(&g_lock);
  return copy;
}

static void restart_task(void* arg) {
  vTaskDelay(pdMS_TO_TICKS(reinterpret_cast<uint32_t>(arg)));
  esp_restart();
}

void schedule_restart(uint32_t delay_ms) {
  xTaskCreate(restart_task, "m2s_restart", 4096, reinterpret_cast<void*>(delay_ms), 5, nullptr);
}

// Restart po dopisaniu kanałów nowego urządzenia: najpierw (najwyżej kDevinfoWaitUs, 20 s) czekamy na markę i model, żeby kanały dostały przy
// pierwszej rejestracji w SUPLA nazwę początkową z modelu (m2s_supla.cpp, final_caption). Odczyt zleca devinfo_request zaraz po
// sparowaniu; urządzenie, które nie odpowie (np. uśpiony czujnik), dostaje nazwę domyślną. Restart nie wcześniej niż po 6 s, jak dawniej.
constexpr int64_t kDevinfoWaitUs = 20 * 1000000LL;
constexpr int64_t kRestartMinUs = 6 * 1000000LL;
static uint64_t g_restart_node = 0;

static void restart_after_devinfo_task(void*) {
  const int64_t start = esp_timer_get_time();
  DevInfo d;
  bool known = false;
  for (;;) {
    const int64_t t = esp_timer_get_time() - start;
    known = known || devinfo_get(g_restart_node, &d);
    if ((known && t >= kRestartMinUs) || t >= kDevinfoWaitUs) break;
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  ESP_LOGI(TAG, "węzeł %llu: %s, restart", (unsigned long long)g_restart_node,
           known ? "marka i model odczytane przed rejestracją kanałów" : "marki i modelu nie odczytano (nazwy początkowe domyślne)");
  esp_restart();
}

static void restart_after_devinfo(uint64_t node) {
  g_restart_node = node;
  if (xTaskCreate(restart_after_devinfo_task, "m2s_restart", 4096, nullptr, 5, nullptr) != pdPASS) schedule_restart(6000);
}


// ---- automatyczne rozpoznanie typu urządzenia ----------------------------------------------------------------------------
// Po sparowaniu czytamy z urządzenia listy klastrów (Descriptor.ServerList) na wszystkich endpointach oraz FeatureMap klastra
// ColorControl, a kanały SUPLA dobieramy z tego, co urządzenie faktycznie udostępnia:
//   OnOff + LevelControl/ColorControl -> światło, pozostałe OnOff -> przekaźnik, klastry 0x0090/0x0091 -> licznik energii.
using namespace esp_matter::controller;

namespace {
struct EpInfo {
  uint16_t endpoint;
  bool onoff, level, color, power, temp, humi, co2, pm25, boolstate, occupancy, dt_contact, dt_leak, sw;
  uint32_t color_features;
  bool cover;  // WindowCovering (0x0102)
};
constexpr int kMaxEp = 12;  // pokrętło BILRESA ma 9 endpointów Switch i endpoint 0
EpInfo g_eps[kMaxEp];
int g_ep_count = 0;
uint64_t g_detect_node = 0;
// Wynik bieżącej próby odczytu: 0 w toku, 1 powodzenie, 2 błąd (urządzenie dopiero dołącza do sieci Thread i bywa chwilę nieosiągalne).
volatile int g_read_result = 0;

EpInfo* ep_get(uint16_t endpoint) {
  for (int i = 0; i < g_ep_count; i++)
    if (g_eps[i].endpoint == endpoint) return &g_eps[i];
  if (g_ep_count >= kMaxEp) return nullptr;
  g_eps[g_ep_count] = EpInfo{endpoint, false, false, false, false, false, false, false, false, false, false, false, false, false, 0, false};
  return &g_eps[g_ep_count++];
}

bool g_detect_dry = false;
int g_pair_group = -1;        // numer grupy, do której trafia nowa żarówka (-1: osobny kanał)
uint64_t g_replace_node = 0;  // zamiana: nowe urządzenie przejmuje kanały tego węzła (0: zwykłe dodanie kanałów)
// To samo urządzenie sparowane ponownie (ten sam odcisk certyfikatu, m2s_devinfo): zamiana zlecona przez bramkę, nie przez użytkownika.
// Kanały: g_replace_node = stary węzeł i g_auto_same. Pilot: g_same_remote = stary węzeł (pilot przejmuje akcje).
bool g_auto_same = false;
uint64_t g_same_remote = 0;
FoundChannel g_found[16];     // zamiana: kanały rozpoznane na nowym urządzeniu
int g_found_count = 0;
bool g_group_mismatch = false;  // żarówka nie pasuje rodzajem (biel/RGB) do wybranej grupy
// Dwa przekaźniki jako jedna roleta (góra/dół) zamiast dwóch kanałów przekaźnika: wybór przy parowaniu (profil "cover2") albo przy
// dodawaniu kanałów urządzeniu sparowanemu bez kanału; przy zamianie wynika z kanałów zastępowanego węzła.
bool g_cover_relays = false;
// Nazwa z formularza parowania albo z konsoli (pusta: bez nazwy). Nadawana nowym kanałom (a przez to nazwa początkowa w SUPLA, bo kanał
// rejestruje się dopiero po restarcie) albo nowemu pilotowi. Nie dotyczy dostawcy OTA, urządzenia bez kanału, zamiany i żarówki do grupy.
char g_pair_name[kChannelNameMax] = {};

// Nazwy nowych kanałów first..registry_count()-1: pierwszy dostaje samą nazwę, kolejne nazwę z rodzajem („Lampa salon - licznik”,
// „Lampa salon klimat”), a drugi i dalszy kanał tego samego rodzaju także numer („Lampa salon przekaźnik 2”). Skracana jest nazwa,
// nie dopisek, na granicy znaku UTF-8.
void apply_pair_name(int first) {
  if (g_pair_name[0] == 0 || g_detect_dry || g_replace_node != 0) return;
  for (int i = first; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e == nullptr || (e->kind == kKindLightGroup || e->kind == kKindRgbLightGroup)) continue;
    char name[kChannelNameMax];
    if (i == first) {
      snprintf(name, sizeof(name), "%s", g_pair_name);
    } else {
      int same = 0;
      for (int k = first; k <= i; k++) same += registry_get(k) && registry_get(k)->kind == e->kind;
      char suffix[40];
      if (same > 1) snprintf(suffix, sizeof(suffix), "%s %d", kind_caption_suffix(e->kind), same);
      else snprintf(suffix, sizeof(suffix), "%s", kind_caption_suffix(e->kind));
      name_with_suffix(g_pair_name, suffix, name, sizeof(name));
    }
    if (!channel_set_name(i, name)) ESP_LOGW(TAG, "kanał %d: nie zapisano nazwy z parowania", i);
    else ESP_LOGI(TAG, "kanał %d: nazwa z parowania „%s”", i, name);
  }
  g_pair_name[0] = 0;
}

// Dodaje żarówkę: jako osobny kanał albo, gdy wybrano grupę, jako jej członka (rodzaj musi pasować do grupy).
int add_light(uint64_t node, uint16_t endpoint, uint8_t kind);
// Dodaje kanał, a w trybie próbnym tylko go loguje (zwraca 1, jakby został dodany).
int add_kind(uint64_t node, uint16_t endpoint, uint8_t kind) {
  if (g_replace_node != 0) {  // zamiana: tylko zbieramy rodzaje kanałów, przypisanie robi node_replace
    if (g_found_count < 16) g_found[g_found_count++] = FoundChannel{endpoint, kind};
    return 1;
  }
  if (g_detect_dry) {
    ESP_LOGI(TAG, "  (próba) węzeł %llu ep %u rodzaj %u", (unsigned long long)node, endpoint, kind);
    return 1;
  }
  return registry_add(node, endpoint, kind);
}

// Roleta na dwóch przekaźnikach: jeden kanał, endpoint „góra” w Entry::endpoint, „dół” w Entry::reserved2.
int add_cover_relays(uint64_t node, uint16_t up, uint16_t down) {
  if (g_replace_node != 0) {
    if (g_found_count < 16) g_found[g_found_count++] = FoundChannel{up, kKindCoverRelays, down};
    return 1;
  }
  if (g_detect_dry) {
    ESP_LOGI(TAG, "  (próba) węzeł %llu: roleta na przekaźnikach, góra ep %u, dół ep %u", (unsigned long long)node, up, down);
    return 1;
  }
  return registry_add(node, up, kKindCoverRelays, down);
}

// Czy zastępowany węzeł ma kanał rolety na dwóch przekaźnikach (wtedy nowe urządzenie też jest tak rozpoznawane).
bool replaced_has_cover_relays() {
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && e->node == g_replace_node && e->kind == kKindCoverRelays) return true;
  }
  return false;
}

int add_light(uint64_t node, uint16_t endpoint, uint8_t kind) {
  if (g_pair_group < 0 || g_replace_node != 0) return add_kind(node, endpoint, kind);
  const Group* g = group_get(g_pair_group);
  if (g == nullptr || g->kind != kind) {
    g_group_mismatch = true;
    return 0;
  }
  if (g_detect_dry) {
    ESP_LOGI(TAG, "  (próba) węzeł %llu ep %u do grupy %d", (unsigned long long)node, endpoint, g_pair_group);
    return 1;
  }
  return group_add_member(g_pair_group, node, endpoint, kind) ? 1 : 0;
}

void detect_finish(bool ok) {
  const uint64_t node = g_detect_node;
  const uint64_t same_remote = g_same_remote;  // pilot sparowany ponownie: przejmuje akcje starego (niżej)
  g_same_remote = 0;
  const bool auto_same = g_auto_same;  // zamiana zlecona przez bramkę (to samo urządzenie), inne komunikaty
  g_auto_same = false;
  const int first = registry_count();  // nowe kanały dopisują się na końcu rejestru
  int added = 0;
  g_found_count = 0;
  bool color_only = false;
  // Węzeł z czujnikami środowiskowymi nie dostaje przekaźnika z samego klastra OnOff (np. ALPSTUGA ma go na endpoincie z pomiarami).
  bool has_sensor = false;
  for (int i = 0; i < g_ep_count; i++) has_sensor |= g_eps[i].temp || g_eps[i].humi || g_eps[i].co2 || g_eps[i].pm25 || g_eps[i].boolstate || g_eps[i].occupancy;
  // Roleta na dwóch przekaźnikach: dwa pierwsze endpointy z samym OnOff (rosnąco: niższy = góra, wyższy = dół; odwrotne podłączenie
  // poprawia się w SUPLA Cloud opcją odwróconego silnika). Kolejne przekaźniki zostają osobnymi kanałami.
  const bool cover_relays = g_cover_relays || (g_replace_node != 0 && replaced_has_cover_relays());
  g_cover_relays = false;
  int cover_up = -1, cover_down = -1;
  if (cover_relays) {
    for (int i = 0; i < g_ep_count; i++) {
      const EpInfo& e = g_eps[i];
      if (e.endpoint == 0 || !e.onoff || e.level || e.color || e.cover || has_sensor) continue;
      if (cover_up < 0 || e.endpoint < cover_up) { cover_down = cover_up; cover_up = e.endpoint; }
      else if (cover_down < 0 || e.endpoint < cover_down) cover_down = e.endpoint;
    }
    if (ok && cover_down < 0) {
      g_pair_group = -1;
      if (g_replace_node != 0) {
        g_replace_node = 0;
        if (!g_detect_dry) spare_add(node);
        set_status(PairState::Failed, node, "Nowe urządzenie nie ma dwóch przekaźników, a zastępowana roleta ich wymaga. Nic nie zmieniono.");
        return;
      }
      if (!g_detect_dry) spare_add(node);
      char msg[200];
      snprintf(msg, sizeof(msg), "Sparowano jako węzeł %llu, ale urządzenie nie ma dwóch przekaźników, więc nie dodano rolety. Jest na liście sparowanych bez kanału "
               "(Zaawansowane).", (unsigned long long)node);
      set_status(PairState::Failed, node, msg);
      return;
    }
    if (cover_down >= 0) added += add_cover_relays(node, static_cast<uint16_t>(cover_up), static_cast<uint16_t>(cover_down));
  }
  for (int i = 0; i < g_ep_count; i++) {
    const EpInfo& e = g_eps[i];
    if (e.endpoint == 0) continue;
    if (e.cover) {
      // Roleta Matter (WindowCovering): pozycją steruje urządzenie. Ewentualny OnOff na tym endpoincie nie dostaje osobnego przekaźnika.
      added += add_kind(node, e.endpoint, kKindCover);
    } else if (e.endpoint == cover_up || e.endpoint == cover_down) {
      // przekaźnik już jest częścią rolety
    } else if (e.onoff && (e.level || e.color)) {
      // bit 0 HS: kolor obsługiwany jako kanał RGB; sam XY (bez HS) zostaje kanałem bieli
      if (e.color_features & 0x1) {
        added += add_light(node, e.endpoint, kKindRgbLight);
      } else {
        added += add_light(node, e.endpoint, kKindLight);
        if (e.color_features & 0x8) color_only = true;
      }
    } else if (e.onoff && !has_sensor) {
      added += add_kind(node, e.endpoint, kKindRelay);
    }
    if (e.power) added += add_kind(node, e.endpoint, kKindMeter);
  }
  // Czujniki: temperatura i wilgotność (mogą leżeć na różnych endpointach) tworzą jeden kanał; CO2 i PM2.5 osobne kanały.
  {
    int temp_ep = -1;
    bool any_humi = false;
    for (int i = 0; i < g_ep_count; i++) {
      if (g_eps[i].temp && temp_ep < 0) temp_ep = g_eps[i].endpoint;
      any_humi |= g_eps[i].humi;
      if (g_eps[i].co2) added += add_kind(node, g_eps[i].endpoint, kKindCo2);
      if (g_eps[i].pm25) added += add_kind(node, g_eps[i].endpoint, kKindPm25);
      if (g_eps[i].boolstate) {
        // kontaktron (typ 0x0015) albo czujnik zalania (0x0043); przy nieznanym typie zostaje czujnik zalania
        added += add_kind(node, g_eps[i].endpoint, (g_eps[i].dt_contact && !g_eps[i].dt_leak) ? kKindContact : kKindLeak);
      }
      if (g_eps[i].occupancy) added += add_kind(node, g_eps[i].endpoint, kKindMotion);
    }
    if (temp_ep >= 0) added += add_kind(node, static_cast<uint16_t>(temp_ep), any_humi ? kKindClimate : kKindThermo);
  }
  if (g_group_mismatch) {
    g_group_mismatch = false;
    g_pair_group = -1;
    set_status(PairState::Failed, node, "Ta żarówka nie pasuje rodzajem (biel albo kolor RGB) do wybranej grupy. Grupa musi być jednorodna.");
    return;
  }
  if (g_replace_node != 0) {
    const uint64_t old_node = g_replace_node;
    g_replace_node = 0;
    char msg[256];
    if (!ok || g_found_count == 0) {
      if (auto_same)
        snprintf(msg, sizeof(msg), "To urządzenie było już sparowane jako węzeł %llu, ale nie rozpoznano typu, więc nie przejęło jego kanałów. Jest "
                 "sparowane jako węzeł %llu bez kanału: w Zaawansowanych przypisz je w miejsce węzła %llu.",
                 (unsigned long long)old_node, (unsigned long long)node, (unsigned long long)old_node);
      else
        snprintf(msg, sizeof(msg), "Sparowano jako węzeł %llu, ale nie rozpoznano typu, więc nie zastąpiono węzła %llu. Spróbuj w Zaawansowanych: przypisz węzeł %llu.",
                 (unsigned long long)node, (unsigned long long)old_node, (unsigned long long)node);
      if (old_node != node) spare_add(node);
      set_status(PairState::Failed, node, msg);
      return;
    }
    if (g_detect_dry) {
      for (int k = 0; k < g_found_count; k++) ESP_LOGI(TAG, "  (próba zamiany) ep %u rodzaj %u", g_found[k].endpoint, g_found[k].kind);
      set_status(PairState::Idle, node, "Próba rozpoznawania zakończona (patrz log).");
      return;
    }
    char why[120];
    const int moved = node_replace(old_node, node, g_found, g_found_count, why, sizeof(why));
    if (moved < 0) {
      if (auto_same)
        snprintf(msg, sizeof(msg), "Urządzenie było już sparowane jako węzeł %llu, ale nie przejęło kanałów: %s Zostało bez kanału jako węzeł %llu "
                 "(Zaawansowane).", (unsigned long long)old_node, why, (unsigned long long)node);
      else
        snprintf(msg, sizeof(msg), "Węzeł %llu nie zastąpił %llu: %s", (unsigned long long)node, (unsigned long long)old_node, why);
      if (old_node != node) spare_add(node);
      set_status(PairState::Failed, node, msg);
      return;
    }
    if (old_node != node) devinfo_dac_forget(old_node);  // stary numer nie wróci (nowy węzeł ma własny odcisk)
    if (auto_same)
      snprintf(msg, sizeof(msg), "To urządzenie było już sparowane jako węzeł %llu: przejęło swoje dotychczasowe kanały, nazwy i miejsca w grupach "
               "(%d, teraz węzeł %llu). Bramka restartuje się.", (unsigned long long)old_node, moved, (unsigned long long)node);
    else
      snprintf(msg, sizeof(msg), "%s Bramka restartuje się.", why);
    set_status(PairState::Success, node, msg);
    schedule_restart(6000);
    return;
  }
  if (g_detect_dry) {   // tryb próbny: tylko zgłasza, co zostałoby dodane (kanały SUPLA są trwałe, nic nie zapisujemy)
    ESP_LOGI(TAG, "detect (próba) węzeł %llu: zostałoby dodanych kanałów: %d (ok=%d)", (unsigned long long)node, added, ok);
    for (int k = 0; k < g_ep_count; k++)
      ESP_LOGI(TAG, "  ep %u: onoff=%d level=%d color=%d power=%d temp=%d humi=%d co2=%d pm25=%d bool=%d occ=%d typ_kontaktron=%d typ_zalanie=%d roleta=%d", g_eps[k].endpoint,
               g_eps[k].onoff, g_eps[k].level, g_eps[k].color, g_eps[k].power, g_eps[k].temp, g_eps[k].humi, g_eps[k].co2, g_eps[k].pm25,
               g_eps[k].boolstate, g_eps[k].occupancy, g_eps[k].dt_contact, g_eps[k].dt_leak, g_eps[k].cover);
    for (int k = 0; k < g_ep_count; k++)
      if (g_eps[k].sw) ESP_LOGI(TAG, "  ep %u: klaster Switch (pilot)", g_eps[k].endpoint);
    set_status(PairState::Idle, node, "Próba rozpoznawania zakończona (patrz log).");
    return;
  }
  // Pilot (Generic Switch): same endpointy z klastrem Switch, żadnego kanału SUPLA. Trafia do rejestru pilotów (akcje lokalne), bez restartu.
  if (ok && added == 0) {
    uint8_t eps[kMaxEp];
    int n = 0;
    for (int i = 0; i < g_ep_count; i++)
      if (g_eps[i].sw && g_eps[i].endpoint != 0 && g_eps[i].endpoint < 255) eps[n++] = static_cast<uint8_t>(g_eps[i].endpoint);
    for (int i = 1; i < n; i++)  // rosnąco: kolejność endpointów wyznacza przyciski
      for (int k = i; k > 0 && eps[k - 1] > eps[k]; k--) { const uint8_t t = eps[k]; eps[k] = eps[k - 1]; eps[k - 1] = t; }
    if (n > 0 && same_remote != 0) {
      g_pair_group = -1;
      g_pair_name[0] = 0;
      char msg[200];
      const int index = remote_replace_node(same_remote, node, eps, n);
      if (index >= 0) {
        devinfo_dac_forget(same_remote);
        snprintf(msg, sizeof(msg), "Ten pilot był już sparowany jako węzeł %llu: przejął swoje dotychczasowe akcje i nazwę (teraz węzeł %llu).",
                 (unsigned long long)same_remote, (unsigned long long)node);
        set_status(PairState::Success, node, msg);
        return;
      }
      ESP_LOGW(TAG, "pilot węzła %llu: nie przejęto akcji przez węzeł %llu (inny rodzaj pilota?), dodaję nowego", (unsigned long long)same_remote,
               (unsigned long long)node);
    }
    if (n > 0) {
      g_pair_group = -1;
      char msg[120];
      const int index = remote_add(node, eps, n);
      if (index < 0) {
        spare_add(node);
        snprintf(msg, sizeof(msg), "Sparowano pilota (węzeł %llu), ale ten model nie jest obsługiwany (przycisków: %d).", (unsigned long long)node, n);
        set_status(PairState::Failed, node, msg);
        return;
      }
      if (g_pair_name[0] && remote_set_name(index, g_pair_name)) ESP_LOGI(TAG, "pilot %d: nazwa z parowania „%s”", index, g_pair_name);
      g_pair_name[0] = 0;
      snprintf(msg, sizeof(msg), "Sparowano pilota (węzeł %llu). Przypisz akcje w zakładce Akcje.", (unsigned long long)node);
      set_status(PairState::Success, node, msg);
      return;
    }
  }
  if (!ok || added == 0) {
    set_status(PairState::Failed, node,
               "Sparowano, ale nie udało się rozpoznać typu urządzenia. Dodaj kanały ręcznie: konsola m2s add, albo sparuj ponownie, wybierając typ.");
    return;
  }
  ESP_LOGI(TAG, "rozpoznano węzeł %llu: dodano kanałów: %d", (unsigned long long)node, added);
  if (g_pair_group < 0) apply_pair_name(first);
  set_status(PairState::Success, node,
             color_only ? "Sparowano (światło kolorowe tylko w trybie XY: na razie sterowanie bielą i jasnością). Bramka restartuje się, żeby zarejestrować kanały w SUPLA."
             : cover_down >= 0 ? "Sparowano: roleta na dwóch przekaźnikach. Bramka restartuje się; potem ustaw w SUPLA Cloud czasy otwierania i zamykania rolety."
                               : "Sparowano i rozpoznano typ. Bramka restartuje się, żeby zarejestrować kanały w SUPLA.");
  g_pair_group = -1;
  restart_after_devinfo(node);
}

// Descriptor (0x1D): atrybut 0 = DeviceTypeList (typy urządzenia na endpoincie), atrybut 1 = ServerList (klastry). Typ urządzenia
// rozstrzyga, czym jest czujnik z klastrem BooleanState: kontaktron (0x0015) albo czujnik zalania (0x0043).
void on_server_list(uint64_t, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                    const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || path.mClusterId != 0x1D) return;
  if (path.mAttributeId != 0x0000 && path.mAttributeId != 0x0001) return;
  EpInfo* e = ep_get(path.mEndpointId);
  if (e == nullptr || data->GetType() != chip::TLV::kTLVType_Array) return;
  chip::TLV::TLVReader inner;
  if (data->OpenContainer(inner) != CHIP_NO_ERROR) return;
  if (path.mAttributeId == 0x0000) {
    while (inner.Next() == CHIP_NO_ERROR) {
      chip::TLV::TLVType outer;
      if (inner.EnterContainer(outer) != CHIP_NO_ERROR) continue;
      while (inner.Next() == CHIP_NO_ERROR) {
        uint32_t device_type = 0;
        if (chip::TLV::TagNumFromTag(inner.GetTag()) == 0 && inner.Get(device_type) == CHIP_NO_ERROR) {
          if (device_type == 0x0015) e->dt_contact = true;
          if (device_type == 0x0043) e->dt_leak = true;
        }
      }
      inner.ExitContainer(outer);
    }
    return;
  }
  while (inner.Next() == CHIP_NO_ERROR) {
    uint32_t cluster = 0;
    if (inner.Get(cluster) != CHIP_NO_ERROR) continue;
    if (cluster == 0x0006) e->onoff = true;
    if (cluster == 0x0008) e->level = true;
    if (cluster == 0x0300) e->color = true;
    if (cluster == 0x0090 || cluster == 0x0091) e->power = true;
    if (cluster == 0x0402) e->temp = true;
    if (cluster == 0x0405) e->humi = true;
    if (cluster == 0x040D) e->co2 = true;
    if (cluster == 0x042A) e->pm25 = true;
    if (cluster == 0x0045) e->boolstate = true;
    if (cluster == 0x0406) e->occupancy = true;
    if (cluster == 0x003B) e->sw = true;
    if (cluster == 0x0102) e->cover = true;
  }
}

void on_feature_map(uint64_t, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                    const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || path.mClusterId != 0x0300 || path.mAttributeId != 0xFFFC) return;
  uint32_t features = 0;
  EpInfo* e = ep_get(path.mEndpointId);
  if (e != nullptr && data->Get(features) == CHIP_NO_ERROR) e->color_features = features;
}

void read_features_then_finish() {
  auto* cmd = chip::Platform::New<read_command>(
      g_detect_node, static_cast<uint16_t>(0xFFFF), static_cast<uint32_t>(0x0300), static_cast<uint32_t>(0xFFFC), READ_ATTRIBUTE,
      attribute_report_cb_t(on_feature_map),
      read_command::read_done_cb_t([](uint64_t, const auto&, const auto&) { g_read_result = 1; }), event_report_cb_t(),
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId&, CHIP_ERROR) { g_read_result = 2; }),
      read_command::on_error_callback([](uint64_t, CHIP_ERROR) { g_read_result = 2; }));
  if (cmd == nullptr || cmd->send_command() != ESP_OK) g_read_result = 2;
}

void detect_task(void*) {
  vTaskDelay(pdMS_TO_TICKS(3000));
  // Urządzenie tuż po sparowaniu dołącza do sieci Thread, więc pierwsze odczyty bywają bez odpowiedzi: ponawiamy kilka razy.
  for (int attempt = 1; attempt <= 5; attempt++) {
    g_ep_count = 0;
    g_read_result = 0;
    {
      lock::ScopedChipStackLock lock(portMAX_DELAY);
      auto* cmd = chip::Platform::New<read_command>(
          g_detect_node, static_cast<uint16_t>(0xFFFF), static_cast<uint32_t>(0x001D), static_cast<uint32_t>(0xFFFFFFFF), READ_ATTRIBUTE,
          attribute_report_cb_t(on_server_list),
          read_command::read_done_cb_t([](uint64_t, const auto&, const auto&) { g_read_result = 3; }), event_report_cb_t(),
          on_connect_failure_cb_t([](void*, const chip::ScopedNodeId&, CHIP_ERROR) { g_read_result = 2; }),
          read_command::on_error_callback([](uint64_t, CHIP_ERROR) { g_read_result = 2; }));
      if (cmd == nullptr || cmd->send_command() != ESP_OK) g_read_result = 2;
    }
    for (int i = 0; i < 100 && g_read_result == 0; i++) vTaskDelay(pdMS_TO_TICKS(250));
    if (g_read_result == 3) {  // lista klastrów odczytana: teraz FeatureMap koloru
      g_read_result = 0;
      {
        lock::ScopedChipStackLock lock(portMAX_DELAY);
        read_features_then_finish();
      }
      for (int i = 0; i < 100 && g_read_result == 0; i++) vTaskDelay(pdMS_TO_TICKS(250));
      if (g_read_result == 1) {
        detect_finish(true);
        vTaskDelete(nullptr);
        return;
      }
    }
    ESP_LOGW(TAG, "rozpoznawanie typu: próba %d nieudana, ponawiam", attempt);
    vTaskDelay(pdMS_TO_TICKS(4000));
  }
  detect_finish(false);
  vTaskDelete(nullptr);
}
}  // namespace

static bool provider_profile() { return strcmp(g_profile, "otaprovider") == 0; }

const char* pair_profile() { return g_profile; }

// ---- dostawca OTA (moduł ESP32-C5 albo ESP32-C6, ota-provider/) ---------------------------------------------------------------------------
// Dostawca ma testowy certyfikat urządzenia z connectedhomeip (PAA „Matter Test PAA”), którego nie ma w rejestrze DCL MainNet, więc
// zwykła kontrola atestacji go odrzuca (kPaaNotFound). Tylko przy profilu "otaprovider", wybranym świadomie przez użytkownika, delegat
// atestacji przepuszcza błąd, gdy BasicInformation urządzenia podaje VID/PID dostawcy (0xFFF1/0x8000). Testowego PAA nie dodajemy do
// magazynu zaufania: zwykłe parowanie nadal odrzuca każde urządzenie z testowym certyfikatem.
class ProviderAttestation : public chip::Credentials::DeviceAttestationDelegate {
 public:
  chip::Optional<uint16_t> FailSafeExpiryTimeoutSecs() const override { return chip::NullOptional; }
  void OnDeviceAttestationCompleted(chip::Controller::DeviceCommissioner* commissioner, chip::DeviceProxy* device,
                                    const chip::Credentials::DeviceAttestationVerifier::AttestationDeviceInfo& info,
                                    chip::Credentials::AttestationVerificationResult result) override {
    const uint16_t vid = info.BasicInformationVendorId(), pid = info.BasicInformationProductId();
    const bool accept = provider_profile() && vid == kOtaProviderVid && pid == kOtaProviderPid;
    if (accept) {
      ESP_LOGW(TAG, "dostawca OTA: atestacja nieudana (wynik %u), przyjęta, bo wybrano parowanie dostawcy i VID/PID to 0x%04x/0x%04x",
               static_cast<unsigned>(result), vid, pid);
    } else {
      ESP_LOGW(TAG, "parowanie dostawcy OTA: urządzenie VID 0x%04x PID 0x%04x nie jest dostawcą, atestacja nieudana (wynik %u)", vid, pid,
               static_cast<unsigned>(result));
    }
    const CHIP_ERROR err = commissioner->ContinueCommissioningAfterDeviceAttestation(
        device, accept ? chip::Credentials::AttestationVerificationResult::kSuccess : result);
    if (err != CHIP_NO_ERROR) ESP_LOGW(TAG, "dostawca OTA: nie wznowiono parowania (0x%lx)", static_cast<unsigned long>(err.AsInteger()));
  }
};
static ProviderAttestation g_provider_attestation;

// Odpowiednik pairing_command::pairing_code_wifi_thread z ESP-Matter z dodanym delegatem atestacji (wrapper nie daje go ustawić),
// bez rejestracji ICD (dostawca jest zasilany z sieci). Wywoływane w wątku Matter. Wynik zgłasza ten sam odbiorca co zwykłe parowanie.
static esp_err_t pair_provider(uint64_t node, const char* ssid, const char* password, const char* payload, uint8_t* dataset, uint8_t dataset_len) {
  auto* commissioner = controller::matter_controller_client::get_instance().get_commissioner();
  if (commissioner->GetPairingDelegate() != nullptr) return ESP_ERR_INVALID_STATE;
  chip::Controller::CommissioningParameters params;
  params.SetDeviceAttestationDelegate(&g_provider_attestation);
  if (ssid[0] != 0)
    params.SetWiFiCredentials(chip::Controller::WiFiCredentials(chip::ByteSpan(reinterpret_cast<const uint8_t*>(ssid), strlen(ssid)),
                                                                chip::ByteSpan(reinterpret_cast<const uint8_t*>(password), strlen(password))));
  if (dataset_len > 0) params.SetThreadOperationalDataset(chip::ByteSpan(dataset, dataset_len));
  commissioner->RegisterPairingDelegate(&controller::pairing_command::get_instance());
  const CHIP_ERROR err = commissioner->PairDevice(node, payload, params, chip::Controller::DiscoveryType::kAll);
  if (err != CHIP_NO_ERROR) {
    commissioner->RegisterPairingDelegate(nullptr);
    ESP_LOGW(TAG, "dostawca OTA: PairDevice 0x%lx", static_cast<unsigned long>(err.AsInteger()));
    return ESP_FAIL;
  }
  return ESP_OK;
}

static void after_pair(uint64_t node);

// Węzeł ma kanały albo miejsca w grupach, które może przejąć (jak przy zamianie: także kanały odłączone).
static bool node_has_slots(uint64_t node) {
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (e && e->node == node && e->kind != kKindLightGroup && e->kind != kKindRgbLightGroup) return true;
  }
  for (int g = 0; g < group_count(); g++) {
    const Group* grp = group_get(g);
    for (int k = 0; grp && k < grp->count; k++)
      if (grp->m[k].node == node) return true;
  }
  return false;
}

// Po sparowaniu: czy to samo urządzenie (ten sam certyfikat DAC) było już sparowane pod innym numerem. Przed ponownym parowaniem
// urządzenie trzeba zresetować, więc stary węzeł już nie działa; nowy przejmuje jego kanały (jak „Zamień”) albo akcje pilota.
// Zadanie, bo pobranie certyfikatu czeka na odpowiedź urządzenia; stos jak przy odczytach m2s_devinfo (zestawienie sesji CASE).
static uint64_t g_check_node = 0;
static void same_device_task(void*) {
  const uint64_t node = g_check_node;
  // Urządzenie tuż po sparowaniu dołącza do sieci Thread i bywa chwilę nieosiągalne: kilka prób.
  bool known = false;
  for (int attempt = 1; attempt <= 3 && !known; attempt++) {
    known = devinfo_dac_fetch(node, 10000);
    if (!known && attempt < 3) vTaskDelay(pdMS_TO_TICKS(3000));
  }
  if (known && g_replace_node == 0) {  // zamiana wybrana przez użytkownika ma pierwszeństwo
    uint64_t same[4];
    const int n = devinfo_same_device(node, same, 4);
    for (int i = 0; i < n; i++) {
      if (node_has_slots(same[i])) {
        g_replace_node = same[i];
        g_auto_same = true;
      } else if (remote_has_node(same[i])) {
        g_same_remote = same[i];
      } else {
        continue;
      }
      g_pair_group = -1;
      ESP_LOGI(TAG, "węzeł %llu to urządzenie sparowane wcześniej jako węzeł %llu: przejmuje jego %s", (unsigned long long)node,
               (unsigned long long)same[i], g_auto_same ? "kanały" : "akcje pilota");
      break;
    }
  } else if (!known) {
    ESP_LOGW(TAG, "węzeł %llu: bez odcisku certyfikatu, nie sprawdzono, czy było już sparowane", (unsigned long long)node);
  }
  after_pair(node);
  vTaskDelete(nullptr);
}

static void on_success(chip::ScopedNodeId peer) {
  g_last_payload[0] = 0;  // urządzenie sparowane: ponowienie tym samym kodem nie ma sensu
  const uint64_t node = peer.GetNodeId();
  // Dostawca OTA: bez kanałów i bez restartu; uprawnienia (ACL) zapisuje na nim m2s_ota, gdy będzie online.
  if (provider_profile()) {
    char msg[200];
    if (ota_provider_set(node))
      snprintf(msg, sizeof(msg), "Sparowano dostawcę aktualizacji (węzeł %llu). Bramka zapisze na nim uprawnienia dla urządzeń; stan na stronie "
               "Aktualizacje urządzeń.", (unsigned long long)node);
    else
      snprintf(msg, sizeof(msg), "Sparowano dostawcę aktualizacji (węzeł %llu), ale nie zapisano go w pamięci bramki: po restarcie zniknie.",
               (unsigned long long)node);
    ESP_LOGI(TAG, "%s", msg);
    set_status(PairState::Success, node, msg);
    return;
  }
  g_check_node = node;
  g_auto_same = false;
  g_same_remote = 0;
  set_status(PairState::Running, node, "Sparowano. Sprawdzam, czy to urządzenie było już sparowane...");
  if (xTaskCreate(same_device_task, "m2s_same", 8192, nullptr, 5, nullptr) != pdPASS) {
    ESP_LOGW(TAG, "węzeł %llu: nie uruchomiono sprawdzenia ponownego parowania", (unsigned long long)node);
    after_pair(node);
  }
}

// Dalszy ciąg parowania (kanały według profilu albo rozpoznanie typu); w zadaniu same_device_task.
static void after_pair(uint64_t node) {
  bool added = false;
  const int first = registry_count();
  const bool same = g_replace_node != 0 || g_same_remote != 0;  // zamiana (użytkownika albo to samo urządzenie): zawsze rozpoznanie typu
  // Bez kanału: urządzenie na zapas (do późniejszej zamiany w Zaawansowanych); rejestr bez zmian, więc bez restartu.
  if (strcmp(g_profile, "none") == 0 && !same) {
    spare_add(node);
    char msg[120];
    snprintf(msg, sizeof(msg), "Sparowano jako węzeł %llu bez kanału. Przypiszesz je w Zaawansowanych (Zamień albo Przypisz).", (unsigned long long)node);
    ESP_LOGI(TAG, "%s", msg);
    set_status(PairState::Success, node, msg);
    return;
  }
  // Marka i model od razu po sparowaniu: nazwy początkowe kanałów w SUPLA (patrz restart_after_devinfo) i opis w panelu.
  devinfo_request(node);
  // Zamiana zawsze rozpoznaje typ (rodzaje kanałów muszą się zgadzać ze starym urządzeniem).
  // "cover2": rozpoznanie jak "auto", ale dwa przekaźniki tworzą jeden kanał rolety.
  const bool cover2 = strcmp(g_profile, "cover2") == 0;
  if (g_profile[0] == 0 || strcmp(g_profile, "auto") == 0 || cover2 || same) {
    g_detect_dry = false;   // parowanie zawsze zapisuje kanały (tryb próbny dotyczy tylko komendy detect)
    g_cover_relays = cover2 && g_replace_node == 0;
    g_detect_node = node;
    set_status(PairState::Running, node, "Sparowano. Rozpoznaję typ urządzenia...");
    xTaskCreate(detect_task, "m2s_detect", 6144, nullptr, 5, nullptr);
    return;
  }
  const bool to_group = g_pair_group >= 0;
  if (strcmp(g_profile, "rgb") == 0 || strcmp(g_profile, "light") == 0) {
    g_detect_dry = false;
    const uint8_t kind = strcmp(g_profile, "rgb") == 0 ? kKindRgbLight : kKindLight;
    added |= add_light(node, 1, kind) != 0;
    if (g_group_mismatch) {
      g_group_mismatch = false;
      g_pair_group = -1;
      set_status(PairState::Failed, node, "Sparowano, ale ta żarówka nie pasuje rodzajem (biel albo RGB) do wybranej grupy.");
      return;
    }
    g_pair_group = -1;
  } else if (strcmp(g_profile, "grillplats") == 0) {
    added |= registry_add(node, 1, kKindRelay);
    added |= registry_add(node, 2, kKindMeter);
  } else {
    added |= registry_add(node, 1, kKindRelay);
  }
  ESP_LOGI(TAG, "sparowano węzeł %llu (kanały dodane: %d)", (unsigned long long)node, added);
  if (!to_group) apply_pair_name(first);
  g_pair_name[0] = 0;
  set_status(PairState::Success, node, "Sparowano. Bramka restartuje się, żeby zarejestrować kanały w SUPLA.");
  restart_after_devinfo(node);
}

esp_err_t detect_start(uint64_t node, bool dry, int group, uint64_t replace_node, bool cover_relays) {
  if (pair_status().state == PairState::Running) return ESP_ERR_INVALID_STATE;
  g_detect_dry = dry;
  g_cover_relays = cover_relays && replace_node == 0;
  g_pair_group = group;
  g_replace_node = replace_node;
  g_detect_node = node;
  g_pair_name[0] = 0;  // nazwa tylko z formularza parowania
  if (!dry) devinfo_request(node);  // nazwy początkowe nowych kanałów z modelu (zwykle już znany: odczyt po połączeniu węzła)
  set_status(PairState::Running, node, "Rozpoznaję typ urządzenia...");
  return xTaskCreate(detect_task, "m2s_detect", 6144, nullptr, 5, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

static void on_failure(chip::ScopedNodeId peer, CHIP_ERROR error, chip::Controller::CommissioningStage stage,
                       std::optional<chip::Credentials::AttestationVerificationResult>) {
  using chip::Controller::CommissioningStage;
  char msg[240];
  const char* hint = "Zresetuj urządzenie i spróbuj ponownie.";
  switch (stage) {
    case CommissioningStage::kRequestWiFiCredentials:
      hint = "Urządzenie łączy się przez Wi-Fi, a bramka nie ma zapisanych danych swojej sieci Wi-Fi.";
      break;
    case CommissioningStage::kWiFiNetworkSetup:
    case CommissioningStage::kFailsafeBeforeWiFiEnable:
    case CommissioningStage::kWiFiNetworkEnable:
      hint = "Urządzenie (Wi-Fi) nie połączyło się z siecią Wi-Fi bramki. Sprawdź zasięg sieci przy urządzeniu, zresetuj je i spróbuj ponownie.";
      break;
    case CommissioningStage::kRequestThreadCredentials:
      hint = "Urządzenie łączy się przez Thread, a bramka nie ma aktywnej sieci Thread.";
      break;
    case CommissioningStage::kAttestationVerification:
    case CommissioningStage::kAttestationRevocationCheck:
      hint = provider_profile() ? "To nie jest moduł dostawcy aktualizacji Matter2Supla (inny VID/PID albo certyfikat)."
                                : "Certyfikat urządzenia nie przeszedł kontroli w rejestrze DCL.";
      break;
    default:
      break;
  }
  // Kod błędu jako liczba: CHIP_ERROR::Format() zwraca w tej konfiguracji liczbę, nie napis (użycie %s kończyło się awarią bramki).
  snprintf(msg, sizeof(msg), "Parowanie nieudane (etap %d, błąd 0x%lx). %s",
           static_cast<int>(stage), static_cast<unsigned long>(error.AsInteger()), hint);
  ESP_LOGW(TAG, "%s", msg);
  set_status(PairState::Failed, peer.GetNodeId(), msg);
}


bool thread_active() {
  otOperationalDatasetTlvs tlvs = {};
  esp_openthread_lock_acquire(portMAX_DELAY);
  bool ok = otDatasetGetActiveTlvs(esp_openthread_get_instance(), &tlvs) == OT_ERROR_NONE;
  esp_openthread_lock_release();
  return ok;
}

esp_err_t thread_create() {
  esp_openthread_lock_acquire(portMAX_DELAY);
  otInstance* inst = esp_openthread_get_instance();
  otOperationalDataset dataset = {};
  otError err = otDatasetCreateNewNetwork(inst, &dataset);
  if (err == OT_ERROR_NONE) err = otDatasetSetActive(inst, &dataset);
  if (err == OT_ERROR_NONE) err = otIp6SetEnabled(inst, true);
  if (err == OT_ERROR_NONE) err = otThreadSetEnabled(inst, true);
  esp_openthread_lock_release();
  return err == OT_ERROR_NONE ? ESP_OK : ESP_FAIL;
}

static void on_pase(CHIP_ERROR err) {
  if (err == CHIP_NO_ERROR) {
    g_pase_done = true;
    return;
  }
  char msg[160];
  snprintf(msg, sizeof(msg), "Nie udało się połączyć z urządzeniem (błąd 0x%lx). Sprawdź kod parowania, zresetuj urządzenie i spróbuj ponownie.",
           static_cast<unsigned long>(err.AsInteger()));
  ESP_LOGW(TAG, "%s", msg);
  set_status(PairState::Failed, pair_status().node, msg);
}

static char g_last_profile[16];
static int g_last_group = -1;
static uint64_t g_last_replace = 0;
static char g_last_name[kChannelNameMax];

bool pair_can_retry() { return g_last_payload[0] != 0; }

esp_err_t pair_retry() {
  if (!pair_can_retry()) return ESP_ERR_INVALID_STATE;
  char payload[sizeof(g_last_payload)], profile[sizeof(g_last_profile)];
  memcpy(payload, g_last_payload, sizeof(payload));
  char name[sizeof(g_last_name)];
  memcpy(profile, g_last_profile, sizeof(profile));
  memcpy(name, g_last_name, sizeof(name));
  return pair_start(payload, profile, g_last_group, g_last_replace, name);
}

void pair_cancel() {
  const PairStatus st = pair_status();
  if (st.state != PairState::Running) return;
  // Stos Matter zatrzymujemy przy następnej próbie (pair_work zwalnia niezakończone parowanie).
  set_status(PairState::Failed, st.node, "Parowanie przerwane.");
}

// Start parowania w wątku Matter (duży stos). Wywołanie z zadania serwera WWW (stos 6144 B) z danymi Wi-Fi przepełniało jego stos.
struct PairJob {
  uint64_t node;
  char payload[64];
  otOperationalDatasetTlvs tlvs;
  wifi_config_t wifi;
};
static PairJob g_job;  // jedna próba naraz (stan „w toku” blokuje kolejne)

static void pair_work(intptr_t) {
  // Poprzednia próba mogła zostać bez wyniku (stos nie zgłosił ani sukcesu, ani błędu, np. nie znalazł urządzenia przez Bluetooth).
  // esp-matter trzyma wtedy zarejestrowanego odbiorcę parowania i odrzuca każdą następną próbę („There is already a pairing process”),
  // więc przed nową próbą zatrzymujemy starą i zwalniamy odbiorcę.
  static uint64_t last_node = 0;
  const uint64_t node = g_job.node;
  // esp-matter loguje błąd PairDevice, ale zwraca sukces, więc zły kod (np. literówka w cyfrze kontrolnej kodu ręcznego) zostawiał stan
  // „w toku” do limitu czasu. Kod sprawdzamy sami przed parowaniem.
  {
    chip::SetupPayload parsed;
    const bool qr = strncmp(g_job.payload, "MT:", 3) == 0;
    const CHIP_ERROR perr = qr ? chip::QRCodeSetupPayloadParser(g_job.payload).populatePayload(parsed)
                               : chip::ManualSetupPayloadParser(g_job.payload).populatePayload(parsed);
    if (perr != CHIP_NO_ERROR) {
      memset(&g_job.wifi, 0, sizeof(g_job.wifi));
      g_last_payload[0] = 0;
      char msg[160];
      snprintf(msg, sizeof(msg), "%s (błąd 0x%lx). Sprawdź kod albo zeskanuj kod QR.",
               qr ? "Nieprawidłowy kod QR" : "Nieprawidłowy kod ręczny: nie zgadza się cyfra kontrolna albo długość",
               static_cast<unsigned long>(perr.AsInteger()));
      set_status(PairState::Failed, node, msg);
      return;
    }
  }
  auto* commissioner = controller::matter_controller_client::get_instance().get_commissioner();
  if (commissioner->GetPairingDelegate() != nullptr) {
    const CHIP_ERROR stop = last_node ? commissioner->StopPairing(last_node) : CHIP_NO_ERROR;
    ESP_LOGW(TAG, "poprzednie parowanie (węzeł %llu) nie zakończyło się: zatrzymane (wynik 0x%lx)", (unsigned long long)last_node, static_cast<unsigned long>(stop.AsInteger()));
    commissioner->RegisterPairingDelegate(nullptr);
  }
  last_node = node;
  // Dane sieci Wi-Fi bramki dostaje tylko urządzenie Matter na Wi-Fi (np. Sonoff MINI-RBS); urządzenie Thread dostaje dataset Thread.
  // Urządzenie obsługujące obie sieci kontroler CHIP połączy z siecią wskazaną na jego endpoincie 0 (główną).
  static char ssid[sizeof(g_job.wifi.sta.ssid) + 1];
  static char password[sizeof(g_job.wifi.sta.password) + 1];
  memset(ssid, 0, sizeof(ssid));
  memset(password, 0, sizeof(password));
  memcpy(ssid, g_job.wifi.sta.ssid, sizeof(g_job.wifi.sta.ssid));
  memcpy(password, g_job.wifi.sta.password, sizeof(g_job.wifi.sta.password));
  esp_err_t result;
  if (strcmp(g_profile, "otaprovider") == 0) {
    ESP_LOGI(TAG, "parowanie dostawcy OTA jako węzeł %llu (sieć Wi-Fi %s)", (unsigned long long)node, ssid[0] ? ssid : "-");
    result = pair_provider(node, ssid, password, g_job.payload, g_job.tlvs.mTlvs, g_job.tlvs.mLength);
  } else if (ssid[0] != 0) {
    ESP_LOGI(TAG, "parowanie węzła %llu (dla urządzeń Wi-Fi: sieć %s)", (unsigned long long)node, ssid);
    result = controller::pairing_command::pairing_code_wifi_thread(node, ssid, password, g_job.payload, g_job.tlvs.mTlvs, g_job.tlvs.mLength);
  } else {
    result = controller::pairing_command::pairing_code_thread(node, g_job.payload, g_job.tlvs.mTlvs, g_job.tlvs.mLength);
  }
  // Kontroler kopiuje dane sieci do własnych buforów (AutoCommissioner), więc nasze kopie można wyczyścić.
  memset(password, 0, sizeof(password));
  memset(&g_job.wifi, 0, sizeof(g_job.wifi));
  if (result != ESP_OK) set_status(PairState::Failed, node, "Nie udało się rozpocząć parowania.");
}

esp_err_t pair_start(const char* payload, const char* profile, int group, uint64_t replace_node, const char* name) {
  if (pair_status().state == PairState::Running) return ESP_ERR_INVALID_STATE;
  if (profile && strcmp(profile, "otaprovider") == 0) {
    if (ota_provider_node() != 0) {
      char msg[160];
      snprintf(msg, sizeof(msg), "Dostawca aktualizacji jest już sparowany (węzeł %llu). Najpierw go odłącz na stronie Aktualizacje urządzeń.",
               (unsigned long long)ota_provider_node());
      set_status(PairState::Failed, 0, msg);
      return ESP_ERR_INVALID_STATE;
    }
    group = -1;
    replace_node = 0;
  }
  g_pair_group = replace_node ? -1 : group;
  g_replace_node = replace_node;
  bool digits = payload != nullptr && payload[0] != 0;
  for (const char* c = payload; digits && *c; c++) digits = (*c >= '0' && *c <= '9');
  if (payload == nullptr || strlen(payload) >= sizeof(g_job.payload) ||
      (strncmp(payload, "MT:", 3) != 0 && !(digits && (strlen(payload) == 11 || strlen(payload) == 21)))) {
    set_status(PairState::Failed, 0, "Kod parowania musi zaczynać się od MT: albo być kodem ręcznym (11 cyfr, bez myślników).");
    return ESP_ERR_INVALID_ARG;
  }
  snprintf(g_last_payload, sizeof(g_last_payload), "%s", payload);
  snprintf(g_last_profile, sizeof(g_last_profile), "%s", profile ? profile : "auto");
  g_last_group = group;
  g_last_replace = replace_node;
  // Nazwa: jak w panelu (clean_name: znaki sterujące usunięte, skrócenie na granicy znaku UTF-8). Pomijana tam, gdzie nie powstaje
  // nowy kanał ani pilot: dostawca OTA, „none”, zamiana węzła, żarówka do grupy.
  const bool named = name && name[0] && !(profile && (strcmp(profile, "otaprovider") == 0 || strcmp(profile, "none") == 0)) &&
                     replace_node == 0 && group < 0;
  clean_name(named ? name : "", g_last_name, sizeof(g_last_name));
  memset(&g_job, 0, sizeof(g_job));
  esp_openthread_lock_acquire(portMAX_DELAY);
  otError err = otDatasetGetActiveTlvs(esp_openthread_get_instance(), &g_job.tlvs);
  esp_openthread_lock_release();
  const bool provider = profile && strcmp(profile, "otaprovider") == 0;
  if (err != OT_ERROR_NONE && provider) {
    g_job.tlvs.mLength = 0;  // dostawca łączy się przez Wi-Fi: sieć Thread niepotrzebna
  } else if (err != OT_ERROR_NONE) {
    set_status(PairState::Failed, 0, "Brak aktywnej sieci Thread. Utwórz sieć Thread i spróbuj ponownie.");
    return ESP_FAIL;
  }
  if (esp_wifi_get_config(WIFI_IF_STA, &g_job.wifi) != ESP_OK) memset(&g_job.wifi, 0, sizeof(g_job.wifi));
  if (provider && g_job.wifi.sta.ssid[0] == 0) {
    set_status(PairState::Failed, 0, "Dostawca aktualizacji łączy się przez Wi-Fi, a bramka nie jest połączona z siecią Wi-Fi (Ethernet?).");
    return ESP_FAIL;
  }
  snprintf(g_job.payload, sizeof(g_job.payload), "%s", payload);
  snprintf(g_profile, sizeof(g_profile), "%s", profile ? profile : "auto");
  memcpy(g_pair_name, g_last_name, sizeof(g_pair_name));
  // Numer zapisany od razu: urządzenie może skończyć sparowane, ale bez kanału, a jego numer w fabric jest już zajęty.
  const uint64_t node = node_id_next();
  node_id_commit(node);
  g_job.node = node;
  controller::pairing_command_callbacks_t callbacks = {};
  callbacks.commissioning_success_callback = on_success;
  callbacks.commissioning_failure_callback = on_failure;
  callbacks.pase_callback = on_pase;
  controller::pairing_command::get_instance().set_callbacks(callbacks);
  g_pase_done = false;
  set_status(PairState::Running, node, "Parowanie w toku (do 2 minut)...");
  if (chip::DeviceLayer::PlatformMgr().ScheduleWork(pair_work, 0) != CHIP_NO_ERROR) {
    memset(&g_job.wifi, 0, sizeof(g_job.wifi));
    set_status(PairState::Failed, node, "Nie udało się rozpocząć parowania.");
    return ESP_FAIL;
  }
  return ESP_OK;
}

}  // namespace m2s
