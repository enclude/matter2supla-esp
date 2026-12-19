// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Kopia zapasowa konfiguracji bramki: eksport wpisów NVS do pliku i odtworzenie ich na świeżo zainstalowanej bramce.
//
// Plik (bez szyfrowania): nagłówek 64 B (magia "M2SBAK1", wersja formatu, wersja firmware), wpisy
// (ns_len, ns, key_len, key, typ NVS, długość u32, dane; ns_len = 0 kończy listę) i SHA-256 wszystkiego, co przed nim.
// Pomijane są: przestrzeń "phy" (kalibracja radia konkretnego układu) i dzienniki diagnostyczne bramki.
//
// Import ma dwa etapy, żeby nie pisać po NVS pod pracującym Matter i Thread: plik trafia do nieużywanej partycji OTA
// ("poczekalnia", dane od przesunięcia 4096, znacznik w sektorze 0), a wpisy są odtwarzane przy następnym starcie,
// zaraz po nvs_flash_init(), zanim cokolwiek otworzy NVS.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr size_t kBackupMaxSize = 256 * 1024;
constexpr size_t kBackupVersionLen = 32;

// Eksport: kolejne porcje pliku trafiają do write(); zwrócenie false przerywa. Wynik false = plik niekompletny (bez sumy).
typedef bool (*BackupWrite)(void* ctx, const uint8_t* data, size_t len);
bool backup_export(BackupWrite write, void* ctx);

// Poczekalnia. Funkcje zwracają nullptr przy powodzeniu albo komunikat błędu dla panelu.
const char* backup_stage_begin(size_t size);
const char* backup_stage_write(size_t offset, const uint8_t* data, size_t len);
// Sprawdza plik w poczekalni (struktura, suma) i podaje wersję firmware, z której pochodzi.
const char* backup_stage_verify(size_t size, char version[kBackupVersionLen]);
// Zapisuje znacznik: kopia zostanie odtworzona przy następnym starcie.
const char* backup_stage_commit(size_t size);

// Czyszczenie do stanu początkowego: do poczekalni trafia plik z samymi wpisami Wi-Fi, hasła panelu i ustawień tego
// egzemplarza, ze znacznikiem. Przy następnym starcie backup_apply_pending() kasuje NVS i zapisuje tylko te wpisy,
// więc bramka nie ma sieci Thread, urządzeń ani konta SUPLA i przyjmie kopię zapasową.
const char* backup_stage_reset();

// Wywoływane raz, zaraz po nvs_flash_init(). Jeśli w poczekalni czeka sprawdzona kopia, kasuje NVS i odtwarza wpisy.
void backup_apply_pending();
constexpr int kBackupSkipped = -2;  // błąd przed kasowaniem NVS
// Liczba wpisów odtworzonych przy tym starcie (0 = nie odtwarzano), -1 = błąd zapisu, kBackupSkipped = pominięto.
int backup_restored();
// true: przy tym starcie wykonano czyszczenie do stanu początkowego (a nie odtworzenie kopii).
bool backup_was_reset();
// true: odtwarzanie przy tym starcie nie powiodło się, ale konto SUPLA (GUID, AuthKey, e-mail, serwer) zostało zachowane.
bool backup_identity_kept();

}  // namespace m2s
