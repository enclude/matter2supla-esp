// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Dostawca OTA urządzeń Matter: wspólne definicje modułów.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <esp_err.h>

namespace otap {

// --- Wersja z rejestru DCL wybrana dla zapytania urządzenia (otap_store.cpp) ---
struct Candidate {
  uint16_t vid;
  uint16_t pid;
  uint32_t version;             // softwareVersion
  char version_str[65];         // softwareVersionString
  uint32_t min_applicable;      // minApplicableSoftwareVersion
  uint32_t max_applicable;      // maxApplicableSoftwareVersion
  char url[257];                // otaUrl (DCL: do 256 znaków)
  uint32_t size;                // otaFileSize (0 = DCL nie podaje)
  uint8_t checksum[64];         // otaChecksum po zdekodowaniu base64
  uint8_t checksum_len;
  uint8_t checksum_type;        // otaChecksumType (rejestr IANA: 1 = SHA-256, 7 = SHA-384, 8 = SHA-512)
};

// Plik zapisany w partycji "otafile" (opis w NVS). Zostaje po aktualizacji: kolejne urządzenie tego modelu dostaje go od razu.
struct StoredFile {
  bool valid;
  uint16_t vid;
  uint16_t pid;
  uint32_t version;
  char version_str[65];
  uint32_t min_applicable;
  uint32_t max_applicable;
  uint32_t size;
  uint8_t sha256[32];
};

// Wynik sprawdzenia DCL dla modelu i wersji urządzenia.
enum class LookupResult : uint8_t {
  kNoUpdate,   // brak nowszej wersji z plikiem (otaUrl) dla tej wersji urządzenia
  kReady,      // plik pobrany i sprawdzony (StoredFile)
  kError,      // błąd sieci, DCL, pobierania albo kontroli pliku
};

// Partycja i opis pliku. Wołane przy starcie (sprawdza zapisany plik).
esp_err_t store_init();
// Opis zapisanego pliku (kopiuje). Wymaga blokady stosu CHIP albo braku zadania pobierania.
StoredFile store_file();
// Rozmiar partycji na plik w bajtach.
uint32_t store_capacity();
// Odczyt fragmentu zapisanego pliku (dla BDX).
esp_err_t store_read(uint32_t offset, void* buf, size_t len);
// Usunięcie zapisanego pliku (polecenie konsoli, pod blokadą stosu CHIP). Nie wolno w trakcie pobierania ani wysyłki.
esp_err_t store_erase();

// Zadanie w tle: zapytanie DCL o (vid, pid) dla urządzenia w wersji current, wybór wersji, pobranie pliku do partycji i kontrola.
// Po zakończeniu woła done (pod blokadą stosu CHIP). Zwraca ESP_ERR_INVALID_STATE, gdy poprzednie zadanie jeszcze trwa.
typedef void (*job_done_cb)(uint16_t vid, uint16_t pid, uint32_t current, LookupResult result, const Candidate* candidate);
esp_err_t store_job_start(uint16_t vid, uint16_t pid, uint32_t current, job_done_cb done);
bool store_job_running();
// Postęp bieżącego pobierania (do polecenia "otap status").
void store_job_progress(uint32_t* done_bytes, uint32_t* total_bytes);

// --- Dostawca (otap_provider.cpp) ---
// Rejestruje delegata klastra 0x0029 na endpoincie i obsługę BDX. Po esp_matter::start, pod blokadą stosu CHIP.
esp_err_t provider_init(uint16_t endpoint);
// Delegat klastra OTA Software Update Provider (przekazywany przy tworzeniu klastra).
void* provider_delegate();
// Stan na konsolę. Pod blokadą stosu CHIP (polecenia konsoli działają w wątku Matter i ją już mają).
void provider_print_status();

// --- Adresy IPv6 (otap_net.cpp) ---
// Filtr adresów ogłaszanych w mDNS (bez adresów spoza link-local, ULA i globalnych). Po esp_matter::start, pod blokadą stosu CHIP.
void net_init();
// Sprawdzenie adresów po zmianie adresu IP: ostrzeżenie o nieprawidłowym prefiksie z routera i o braku adresu osiągalnego z Thread.
void net_check();
// Adresy IPv6 z rodzajem na konsolę (polecenie "otap status").
void net_print_status();

// --- Kod parowania (otap_code.cpp) ---
// Dostawca danych parowania z losowym kodem (NVS). Przed esp_matter::start.
void code_init();
// Wypisuje kod QR i kod ręczny na konsolę. Pod blokadą stosu CHIP (jak provider_print_status).
void code_print();

}  // namespace otap
