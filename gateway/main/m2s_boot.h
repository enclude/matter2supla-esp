// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Historia startów bramki w NVS: przyczyna resetu, jak daleko doszedł start (Wi-Fi) i jak długo bramka pracowała.
// Pozwala po fakcie ustalić, co działo się, gdy bramka była niedostępna (pętla restartów, spadki napięcia, brak Wi-Fi).
#pragma once

#include <stdint.h>

namespace m2s {

constexpr int kBootHistory = 16;
struct BootRecord {
  uint8_t reason;     // esp_reset_reason_t
  uint8_t wifi;       // 1 = bramka dostała adres IP z Wi-Fi
  uint16_t uptime_s;  // ostatni zapisany czas pracy (zapis po 10, 20, 30, 60, 120 i 300 s; 65535 = dłużej)
};

// Dopisuje bieżący start do historii i uruchamia zadanie, które uzupełnia jego wpis. Wołać po nvs_flash_init().
void boot_log_start();
// Kopiuje historię od najnowszego startu (indeks 0 = bieżący). Zwraca liczbę wpisów.
int boot_history(BootRecord* out, int max);
const char* reset_reason_name(uint8_t reason);

}  // namespace m2s
