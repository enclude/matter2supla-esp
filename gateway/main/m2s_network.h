// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Interfejs Wi-Fi dla supla-device na sterowniku Wi-Fi uruchomionym przez ESP-Matter (nie inicjalizuje własnego).
// Zapewnia: zapis i zastosowanie SSID/hasła z panelu WWW, skanowanie sieci w trybie konfiguracji i punkt dostępowy (AP)
// z panelem pod adresem 192.168.4.1, gdy Wi-Fi nie łączy się albo gdy użytkownik wejdzie w tryb konfiguracji.
#pragma once

#include <esp_event.h>
#include <supla/network/netif_wifi.h>

class M2sNetwork : public Supla::Wifi {
 public:
  M2sNetwork();
  void setup() override;
  void disable() override {}
  bool getMacAddr(uint8_t* out) override;
  Supla::Client* createClient() override;
  void setConfigMode() override;
  void setNormalMode() override;
  void startConfigModeScan() override;
  bool isConfigModeScanInProgress() const override { return scanInProgress_; }

  // Czy Wi-Fi (STA) ma zapisane dane sieci i czy jest połączone.
  static bool StationConfigured();
  // Odczytuje dane sieci zapisane w sterowniku Wi-Fi (np. przez ESP-Matter); czeka chwilę na jego uruchomienie.
  static bool ReadStationCredentials(char* ssid, size_t ssidSize, char* password, size_t passwordSize);

 private:
  static void OnEvent(void* arg, esp_event_base_t base, int32_t id, void* data);
  void applyCredentials();
  void finishScan();
  void disableForeignAp();
  void startAp();
  void stopAp();
  bool registered_ = false;
  bool scanInProgress_ = false;
  bool apActive_ = false;
};

namespace m2s {
// Włącza punkt dostępowy "Matter2Supla-XXXX" z serwerem DHCP (192.168.4.1). Wymaga uruchomionego sterownika Wi-Fi.
void ap_start();
}  // namespace m2s
