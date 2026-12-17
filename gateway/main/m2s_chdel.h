// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Usuwanie pojedynczych kanałów SUPLA: stan rejestracji kanałów (NVS m2s/chst), raport konfliktu kanałów od serwera i flagi urządzenia.
// Opis mechanizmu: docs/dla-programistow/usuwanie-kanalow-supla.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

// Wczytuje stan z NVS. Wołać w supla_start po wczytaniu rejestru, przed utworzeniem kanałów.
void chdel_load();
// Tworzy element supla-device strażnika kanałów (resolver konfliktu, onRegistered). Wołać w zadaniu SUPLA przed SuplaDevice.begin().
void chdel_begin();

// Nowy kanał wstrzymany do udanej rejestracji (serwer blokuje dopisywanie kanałów po usunięciu kanału w SUPLA Cloud): bramka go nie
// tworzy w tym starcie, panel pokazuje „czeka na rejestrację w SUPLA”.
bool chdel_entry_held(int index);
// Nowy wpis rejestru (registry_add): kanał, którego serwer jeszcze nie przyjął.
void chdel_on_added(int index);
// Zmiana serwera albo konta SUPLA: przyjęte kanały nieznane do pierwszej udanej rejestracji.
void chdel_forget_registration();
// Zapis wycofania (channel_retire): lista usuniętych kanałów (m2s/chret), a dla usuniętego w panelu kanału przyjętego przez serwer
// także „czeka na usunięcie w SUPLA Cloud”.
void chdel_on_retired(int index, uint8_t reason, uint8_t kind, uint64_t node, uint16_t endpoint);
// Nagrobki ponownie użyte przez firmware sprzed usuwania kanałów (supla_start, po chdel_load): numery znikają z listy usuniętych
// kanałów i z „nowe” / „czeka na usunięcie w SUPLA Cloud”; czy serwer je ma, pokaże następna rejestracja.
void chdel_on_revived(uint64_t mask);
// Restart bramki po zmianie kanałów, ale nie przed zatwierdzeniem nowego firmware (restart w ciągu 90 s od aktualizacji wróciłby do
// poprzedniej wersji). automatic: restart z raportu konfliktu, liczony; po 2 takich restartach z rzędu bez udanej rejestracji bramka
// przestaje restartować się sama (komunikat w panelu).
void chdel_restart_deferred(bool automatic);

// Usunięty kanał (m2s/chret).
struct ChdelRetired {
  uint8_t number;
  uint8_t reason;  // kRetireCloud / kRetirePanel (m2s_supla.h)
  uint8_t kind;
  uint8_t reserved;
  uint32_t time;  // czas uniksowy (0 = zegar nieznany)
  uint64_t node;
  uint16_t endpoint;
  uint8_t reserved2[6];
};
int chdel_retired_list(ChdelRetired* out, int max);
// Wyłącznik flag usuwania kanałów (m2s/chdel): 1 włączone, 2 wyłączone, 0 domyślnie (w tej wersji wyłączone). Działa po restarcie.
bool chdel_set_switch(uint8_t value);

// Stan do panelu i danych diagnostycznych.
struct ChdelStatus {
  bool known;             // po udanej rejestracji w tej wersji (inaczej przyjęte kanały nieznane)
  bool hold_new;          // nowe kanały wstrzymane do udanej rejestracji
  bool flags_sent;        // flagi usuwania kanałów wysłane (serwer ich nie zdejmuje)
  bool flags_now;         // flagi dodane w tym starcie
  bool restarts_blocked;  // automatyczne restarty wstrzymane
  uint8_t switch_value;   // m2s/chdel: 0 domyślnie, 1 włączone, 2 wyłączone
  uint64_t registered, fresh, awaiting_cloud;
};
void chdel_status(ChdelStatus* out);

// Ostatni raport konfliktu kanałów od serwera (w RAM, do udanej rejestracji). Numery do 127: bit n w słowie n / 64.
struct ChdelReport {
  bool active;
  int64_t time;         // czas uniksowy (0 = zegar nieznany)
  uint32_t uptime_s;
  uint8_t size;
  uint8_t report[128];  // bajt na numer: bit 0 kanał jest na serwerze, bit 1 inny typ
  uint64_t missing_on_server[2], missing_on_device[2], invalid_type[2];
  uint64_t retired;      // wycofane automatycznie z tego raportu
  uint64_t unknown;      // brak na serwerze, ale bramka nie wie, czy serwer przyjął je kiedykolwiek
  uint64_t retire_all;   // serwer nie ma żadnego kanału bramki: czeka na potwierdzenie w panelu
  bool held;             // nowe kanały wstrzymane
  bool other_identity;   // raport od innego serwera albo dla innego GUID niż przyjęte kanały
};
bool chdel_report(ChdelReport* out);
// Potwierdzenie z panelu: wycofanie wszystkich kanałów, których brakuje na serwerze (retire_all). Zwraca liczbę wycofanych.
int chdel_retire_all_confirm();

}  // namespace m2s
