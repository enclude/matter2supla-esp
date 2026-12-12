// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Licznik działających bramek: raz na dobę bramka zgłasza się na serwerze projektu (POST /api/ping), żeby autor widział, ile
// instalacji działa i na jakich wersjach. Wysyłane są wyłącznie: losowy identyfikator instalacji, wersja firmware i rodzaj płytki.
// Domyślnie włączone, wyłączane w panelu (/ota) albo z konsoli (m2s stats off).
//
// Identyfikator to 8 bajtów z generatora losowego układu (16 znaków szesnastkowych) w NVS (m2s/stat_id); nie pochodzi z adresu
// MAC, GUID SUPLA ani innych danych urządzenia. Wyłączenie kasuje go, ponowne włączenie tworzy nowy. Nie trafia do kopii zapasowej
// (m2s_backup.cpp), więc bramka odtworzona z kopii dostaje własny; samo ustawienie (m2s/stat_en) jest w kopii.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr size_t kStatsIdLen = 16;

struct StatsStatus {
  bool enabled;
  char id[kStatsIdLen + 1];  // "" gdy wyłączone
  bool has_ok;               // było udane zgłoszenie od startu bramki
  uint32_t ok_ago_s;
  bool has_try;              // była próba od startu bramki
  uint32_t try_ago_s;
  int last_http;             // kod HTTP ostatniej próby (0 = brak połączenia)
};

// Odczyt ustawienia i identyfikatora z NVS (utworzenie identyfikatora, gdy opcja jest włączona, a jeszcze go nie ma).
// Wołać przy starcie z zadania ze stosem w pamięci wewnętrznej.
// (Nazwa stats_init jest zajęta przez makro lwIP.)
void stats_start();
// Włączenie albo wyłączenie (zapis w NVS: tylko z zadania ze stosem w pamięci wewnętrznej, np. serwera WWW albo konsoli).
bool stats_set_enabled(bool on);
void stats_status(StatsStatus* out);
// Wysyłane wartości (do pokazania w panelu): wersja firmware ograniczona do dozwolonych znaków i rodzaj płytki.
const char* stats_version();
const char* stats_board();
// Zgłoszenie do licznika, najwyżej jedno na ok. 20 h od ostatniego udanego. Nie dotyka NVS, więc może być wołane z zadania ze
// stosem w PSRAM (cykl sprawdzania aktualizacji). Porażka jest cicha: wpis w logu, kolejna próba w następnym cyklu.
void stats_ping();

}  // namespace m2s
