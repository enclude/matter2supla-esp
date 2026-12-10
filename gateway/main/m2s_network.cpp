// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_network.h"
#include "m2s_boot.h"

#include <esp_event.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_idf_client.h>
#include <string.h>
#include <supla/network/wifi_scan_result.h>
#include <supla/storage/storage.h>
#include <supla/time.h>
#include <platform/ConnectivityManager.h>
#include <platform/PlatformManager.h>

static const char* TAG = "m2s_net";

// Awaryjny punkt dostępowy: po tylu ms od startu bez ani jednego adresu IP na stacji bramka włącza punkt dostępowy z panelem.
static constexpr uint32_t kFallbackApAfterMs = 3 * 60 * 1000;
// Jak często, dopóki bramka od startu nie dostała adresu IP, sprawdzać, czy sterownik Wi-Fi ma dane sieci zapisane w panelu.
static constexpr uint32_t kCredentialsCheckMs = 5 * 1000;

M2sNetwork::M2sNetwork() {
  intfType = IntfType::WiFi;
}

Supla::Client* M2sNetwork::createClient() {
  return new Supla::EspIdfClient();
}

bool M2sNetwork::getMacAddr(uint8_t* out) {
  return esp_read_mac(out, ESP_MAC_WIFI_STA) == ESP_OK;
}

bool M2sNetwork::StationConfigured() {
  wifi_config_t cfg = {};
  return esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK && cfg.sta.ssid[0] != 0;
}

bool M2sNetwork::ReadStationCredentials(char* ssidOut, size_t ssidSize, char* passwordOut, size_t passwordSize) {
  for (int i = 0; i < 50; i++) {  // do 5 s na uruchomienie sterownika Wi-Fi
    wifi_config_t cfg = {};
    if (esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK) {
      if (cfg.sta.ssid[0] == 0) return false;
      snprintf(ssidOut, ssidSize, "%s", reinterpret_cast<const char*>(cfg.sta.ssid));
      snprintf(passwordOut, passwordSize, "%s", reinterpret_cast<const char*>(cfg.sta.password));
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  return false;
}

// SSID i hasło z panelu (zapisane w konfiguracji supla-device) przekazujemy do sterownika Wi-Fi. ESP-Matter widzi wtedy
// stację jako skonfigurowaną i sam się łączy; dane sieci zapamiętuje sterownik Wi-Fi.
// Sterownik odrzuca zmianę konfiguracji w trakcie łączenia ("sta is connecting, cannot set config"), a przy złym haśle stacja łączy
// się prawie bez przerwy. Dlatego najpierw rozłączamy, wynik zapisu sprawdzamy, a nieudany zapis ponawia tick().
void M2sNetwork::applyCredentials() {
  if (ssid[0] == 0) return;
  wifi_config_t cfg = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &cfg) != ESP_OK) return;
  if (strncmp(reinterpret_cast<const char*>(cfg.sta.ssid), ssid, sizeof(cfg.sta.ssid)) == 0 &&
      strncmp(reinterpret_cast<const char*>(cfg.sta.password), password, sizeof(cfg.sta.password)) == 0) {
    return;  // bez zmian
  }
  memset(&cfg.sta.ssid, 0, sizeof(cfg.sta.ssid));
  memset(&cfg.sta.password, 0, sizeof(cfg.sta.password));
  strncpy(reinterpret_cast<char*>(cfg.sta.ssid), ssid, sizeof(cfg.sta.ssid) - 1);
  strncpy(reinterpret_cast<char*>(cfg.sta.password), password, sizeof(cfg.sta.password) - 1);
  esp_wifi_disconnect();
  const esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "sterownik Wi-Fi nie przyjął danych sieci %s z panelu (%s): ponowię za chwilę", ssid, esp_err_to_name(err));
    return;
  }
  ESP_LOGI(TAG, "zapisano dane sieci Wi-Fi z panelu: %s", ssid);
  esp_wifi_connect();
}

// ESP-Matter domyślnie uruchamia własny punkt dostępowy (tryb APSTA). Punkt dostępowy ma działać tylko w trybie
// konfiguracji supla-device, więc na starcie wyłączamy ten z warstwy Matter i wracamy do samej stacji.
void M2sNetwork::disableForeignAp() {
  if (apActive_) return;
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  chip::DeviceLayer::ConnectivityMgr().SetWiFiAPMode(chip::DeviceLayer::ConnectivityManager::kWiFiAPMode_Disabled);
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) == ESP_OK && mode == WIFI_MODE_APSTA) {
    esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_LOGI(TAG, "wyłączono punkt dostępowy warstwy Matter");
  }
}

void M2sNetwork::setup() {
  disableForeignAp();
  // Bez tego supla-device ignoruje powiadomienia o połączeniu (patrz Network::setLinkConnected).
  setAllowDisable(true);
  reportStartResult(true);
  if (!registered_) {
    registered_ = true;
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &M2sNetwork::OnEvent, this);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &M2sNetwork::OnEvent, this);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &M2sNetwork::OnEvent, this);
  }
  applyCredentials();
  // Wi-Fi mogło połączyć się, zanim supla-device wystartowało.
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t info = {};
  if (sta != nullptr && esp_netif_get_ip_info(sta, &info) == ESP_OK && info.ip.addr != 0) {
    ESP_LOGI(TAG, "Wi-Fi już połączone");
    everHadIp_ = true;
    setLinkConnected(true, nullptr);
    setIpv4Addr(info.ip.addr);
  }
}

void m2s::device_name(char* out, size_t size) {
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
  snprintf(out, size, "Matter2Supla-%02X%02X", mac[4], mac[5]);
}

// Ustawia nazwę hosta na interfejsie stacji. Bez tego klient DHCP zgłasza się jako "espressif" (CONFIG_LWIP_LOCAL_HOSTNAME).
static void apply_hostname() {
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (sta == nullptr) return;
  char name[32];
  m2s::device_name(name, sizeof(name));
  const char* current = nullptr;
  if (esp_netif_get_hostname(sta, &current) == ESP_OK && current != nullptr && strcmp(current, name) == 0) return;
  const esp_err_t err = esp_netif_set_hostname(sta, name);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "nazwa hosta: %s", name);
  } else {
    ESP_LOGW(TAG, "nie udało się ustawić nazwy hosta %s: %s", name, esp_err_to_name(err));
  }
}

static void hostname_event(void*, esp_event_base_t, int32_t id, void*) {
  if (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_CONNECTED) apply_hostname();
}

// Interfejs stacji tworzy i Wi-Fi uruchamia ESP-Matter (esp_matter::start), a klienta DHCP startuje obsługa zdarzenia
// WIFI_EVENT_STA_CONNECTED z esp_netif. Nazwę ustawiamy więc w obsłudze zdarzeń Wi-Fi: przy starcie stacji i przy każdym połączeniu.
// Obsługa zarejestrowana dla wszystkich zdarzeń Wi-Fi jest wywoływana przed obsługą konkretnego zdarzenia (kolejność w esp_event),
// czyli przed startem klienta DHCP - nazwa jest gotowa przed pierwszym zapytaniem, także po ponownym połączeniu. Domyślną pętlę zdarzeń
// tworzymy tu sami; esp_matter::start przyjmuje już istniejącą.
void m2s::hostname_init() {
  const esp_err_t err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    ESP_LOGW(TAG, "brak pętli zdarzeń (%s): nazwa hosta zostanie domyślna", esp_err_to_name(err));
    return;
  }
  // Samej nazwy tu nie ustawiamy: interfejsu jeszcze nie ma (esp_netif nie jest zainicjowany), powstanie w esp_matter::start.
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &hostname_event, nullptr);
}

// Włącza punkt dostępowy "Matter2Supla-XXXX" (tryb APSTA, bez hasła) z serwerem DHCP pod 192.168.4.1. Wspólne dla trybu
// konfiguracji supla-device i trybu ratunkowego (m2s_rescue), który działa bez obiektu M2sNetwork.
//
// Kolejność ma znaczenie. ESP-Matter tworzy tylko interfejs stacji; interfejs AP (z serwerem DHCP) tworzymy tutaj, a uruchamia go
// dopiero obsługa zdarzenia WIFI_EVENT_AP_START, rejestrowana razem z interfejsem. Jeśli punkt dostępowy wystartuje wcześniej
// (tryb APSTA zapamiętany przez sterownik Wi-Fi albo zmiana trybu przed utworzeniem interfejsu), zdarzenie przepada: sieć jest
// widoczna, ale bramka nie ma w niej adresu i nie przydziela adresów (0.1.18: tryb ratunkowy bez DHCP). Dlatego najpierw interfejs,
// potem konfiguracja, a na końcu wymuszony restart punktu dostępowego, żeby zdarzenie na pewno trafiło do gotowej obsługi.
void m2s::ap_start() {
  esp_netif_t* apn = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (apn == nullptr) apn = esp_netif_create_default_wifi_ap();
  wifi_config_t ap = {};
  m2s::device_name(reinterpret_cast<char*>(ap.ap.ssid), sizeof(ap.ap.ssid));
  ap.ap.ssid_len = strlen(reinterpret_cast<char*>(ap.ap.ssid));
  ap.ap.channel = 1;
  ap.ap.max_connection = 3;
  ap.ap.authmode = WIFI_AUTH_OPEN;  // panel konfiguracji bez hasła, jak w supla-device
  esp_wifi_set_mode(WIFI_MODE_APSTA);
  esp_wifi_set_config(WIFI_IF_AP, &ap);
  esp_wifi_set_mode(WIFI_MODE_STA);
  esp_wifi_set_mode(WIFI_MODE_APSTA);
  if (apn == nullptr) {
    ESP_LOGE(TAG, "brak interfejsu AP: telefon nie dostanie adresu IP");
    return;
  }
  // Interfejs wstaje w zadaniu zdarzeń; czekamy chwilę, żeby potwierdzić w dzienniku, że ma adres i serwer DHCP.
  bool up = false;
  for (int i = 0; i < 60 && !(up = esp_netif_is_netif_up(apn)); i++) vTaskDelay(pdMS_TO_TICKS(50));
  const esp_err_t dr = up ? esp_netif_dhcps_start(apn) : ESP_ERR_TIMEOUT;  // zwykle już działa (uruchamia go start interfejsu)
  esp_netif_ip_info_t ipi = {};
  esp_netif_get_ip_info(apn, &ipi);
  if (up && (dr == ESP_OK || dr == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)) {
    ESP_LOGI(TAG, "punkt dostępowy: %s, panel pod " IPSTR ", serwer DHCP działa", ap.ap.ssid, IP2STR(&ipi.ip));
  } else {
    ESP_LOGE(TAG, "punkt dostępowy %s bez serwera DHCP (interfejs %s, %s): telefon nie dostanie adresu IP", ap.ap.ssid,
             up ? "działa" : "nie wstał", esp_err_to_name(dr));
  }
}

void M2sNetwork::startAp() {
  if (apActive_) return;
  m2s::ap_start();
  apActive_ = true;
}

void M2sNetwork::stopAp() {
  if (!apActive_) return;
  esp_wifi_set_mode(WIFI_MODE_STA);
  apActive_ = false;
  ESP_LOGI(TAG, "punkt dostępowy wyłączony");
}

void M2sNetwork::setConfigMode() {
  Supla::Wifi::setConfigMode();
  fallbackAp_ = false;  // tryb konfiguracji przejmuje działający punkt dostępowy: nie wyłączy go już pierwszy adres IP
  startAp();
}

void M2sNetwork::setNormalMode() {
  Supla::Wifi::setNormalMode();
  if (!fallbackAp_) stopAp();
}

// Dane Wi-Fi zapisane w panelu samym „Zapisz” (bez restartu) trafiają tylko do konfiguracji supla-device. Dopóki bramka od startu
// nie dostała adresu IP, przekazujemy je do sterownika Wi-Fi: poprawione hasło działa bez restartu, a zapis odrzucony przez
// sterownik przy starcie (stacja w trakcie łączenia) jest ponawiany.
void M2sNetwork::reloadCredentials() {
  auto* cfg = Supla::Storage::ConfigInstance();
  if (cfg == nullptr) return;
  char newSsid[MAX_SSID_SIZE] = {};
  char newPassword[MAX_WIFI_PASSWORD_SIZE] = {};
  if (!cfg->getWiFiSSID(newSsid) || newSsid[0] == 0) return;
  cfg->getWiFiPassword(newPassword);
  setSsid(newSsid);
  setPassword(newPassword);
  applyCredentials();  // nic nie robi, gdy sterownik Wi-Fi ma już te same dane
}

void M2sNetwork::tick(uint32_t nowMs) {
  if (!everHadIp_ && nowMs - lastCredentialsCheckMs_ >= kCredentialsCheckMs) {
    lastCredentialsCheckMs_ = nowMs;
    reloadCredentials();
  }
  if (fallbackAp_) {
    if (everHadIp_) {
      fallbackAp_ = false;
      ESP_LOGI(TAG, "Wi-Fi połączone: wyłączam awaryjny punkt dostępowy");
      stopAp();
    }
    return;
  }
  // Tylko gdy od startu nie było ani jednego adresu IP: po utracie działającej sieci (np. restart routera) bramka czeka bez punktu
  // dostępowego. Brak zapisanej sieci obsługuje osobna reguła (tryb konfiguracji), a tryb konfiguracji ma własny punkt dostępowy.
  if (everHadIp_ || apActive_ || nowMs < kFallbackApAfterMs || !StationConfigured()) return;
  ESP_LOGW(TAG, "od startu przez %u min bez adresu IP z zapisanej sieci Wi-Fi (sieć niedostępna albo złe hasło): włączam awaryjny "
                "punkt dostępowy z panelem pod 192.168.4.1; bramka dalej próbuje połączyć się z zapisaną siecią",
           static_cast<unsigned>(kFallbackApAfterMs / 60000));
  startAp();
  fallbackAp_ = true;
}

void M2sNetwork::startConfigModeScan() {
  if (scanInProgress_) return;
  wifi_scan_config_t scan = {};
  scan.show_hidden = true;
  if (esp_wifi_scan_start(&scan, false) == ESP_OK) {
    scanInProgress_ = true;
    ESP_LOGI(TAG, "skanowanie sieci Wi-Fi");
  }
}

void M2sNetwork::finishScan() {
  if (!scanInProgress_) return;
  scanInProgress_ = false;
  auto cache = Supla::WifiScanResultCache::Instance();
  cache->beginUpdate();
  uint16_t count = 0;
  if (esp_wifi_scan_get_ap_num(&count) != ESP_OK) {
    cache->clear();
    esp_wifi_clear_ap_list();
    return;
  }
  for (uint16_t i = 0; i < count; i++) {
    wifi_ap_record_t ap = {};
    if (esp_wifi_scan_get_ap_record(&ap) != ESP_OK) break;
    cache->addOrUpdate(reinterpret_cast<const char*>(ap.ssid), ap.rssi, ap.primary);
  }
  esp_wifi_clear_ap_list();
  cache->finishUpdate(millis());
  ESP_LOGI(TAG, "skan zakończony: %u sieci", static_cast<unsigned>(count));
}

void M2sNetwork::OnEvent(void* arg, esp_event_base_t base, int32_t id, void* data) {
  auto* self = static_cast<M2sNetwork*>(arg);
  if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    auto* ev = static_cast<ip_event_got_ip_t*>(data);
    ESP_LOGI(TAG, "adres IP: " IPSTR, IP2STR(&ev->ip_info.ip));
    self->everHadIp_ = true;  // punkt dostępowy wyłączy tick() w zadaniu supla-device
    self->setLinkConnected(true, nullptr);
    self->setIpv4Addr(ev->ip_info.ip.addr);
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    auto* ev = static_cast<wifi_event_sta_disconnected_t*>(data);
    ESP_LOGW(TAG, "Wi-Fi rozłączone: powód %u (%s), sygnał %d dBm", (unsigned)ev->reason, m2s::wifi_reason_name(ev->reason), (int)ev->rssi);
    m2s::boot_note_wifi_disconnect(ev->reason, ev->rssi);
    self->setLinkConnected(false, "rozłączono");
    self->setIpv4Addr(0);
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    self->finishScan();
  }
}
