// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Historia startów bramki w NVS: przyczyna resetu, jak daleko doszedł start (Wi-Fi) i jak długo bramka pracowała.
// Pozwala po fakcie ustalić, co działo się, gdy bramka była niedostępna (pętla restartów, spadki napięcia, brak Wi-Fi).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr int kBootHistory = 16;
struct BootRecord {
  uint8_t reason;     // esp_reset_reason_t
  uint8_t wifi;       // 1 = bramka dostała adres IP z Wi-Fi
  uint16_t uptime_s;  // ostatni zapisany czas pracy (zapis po 10, 20, 30, 60, 120 i 300 s; 65535 = dłużej)
  uint8_t disc_count;   // liczba rozłączeń Wi-Fi w tym starcie (najwyżej 255)
  uint8_t disc_reason;  // powód ostatniego rozłączenia (wifi_err_reason_t), 0 = nie było
  int8_t disc_rssi;     // siła sygnału przy ostatnim rozłączeniu w dBm, 0 = nieznana
  int8_t rssi;          // siła sygnału połączonej sieci w dBm (ostatni pomiar), 0 = nieznana
};

// Dopisuje bieżący start do historii i uruchamia zadanie, które uzupełnia jego wpis. Wołać po nvs_flash_init().
void boot_log_start();
// Kopiuje historię od najnowszego startu (indeks 0 = bieżący). Zwraca liczbę wpisów.
int boot_history(BootRecord* out, int max);
const char* reset_reason_name(uint8_t reason);
// Zgłoszenie rozłączenia Wi-Fi (z obsługi zdarzenia WIFI_EVENT_STA_DISCONNECTED).
void boot_note_wifi_disconnect(uint8_t reason, int8_t rssi);
const char* wifi_reason_name(uint8_t reason);
// Znacznik etapu startu (stały napis); trafia do zapisanego dziennika startu bez Wi-Fi.
void boot_stage(const char* stage);
// Zapisany w NVS wycinek dziennika z ostatniego startu, w którym bramka nie dostała adresu z sieci (początek i koniec logu
// po 30, 60, 120 i 300 s pracy bez Wi-Fi). Zwraca liczbę bajtów, 0 = brak.
size_t boot_fail_log(char* out, size_t max);
// Dziennik zapisany przy ostatnim restarcie programowym (esp_restart). Zwraca liczbę bajtów, 0 = brak.
size_t boot_restart_log(char* out, size_t max);

}  // namespace m2s
