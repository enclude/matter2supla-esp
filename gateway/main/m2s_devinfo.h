// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Marka i model urządzeń Matter (klaster BasicInformation 0x0028 na endpoincie 0: VendorName, VendorID, ProductName, ProductID,
// SoftwareVersionString). Odczyt w tle po nawiązaniu subskrypcji węzła (raz na start bramki dla każdego węzła), wynik w NVS, żeby był
// widoczny także wtedy, gdy urządzenie jest offline. Tylko do wyświetlania (panel, konsola, dane diagnostyczne).
// Ten sam odczyt daje dane do aktualizacji urządzeń (m2s_ota): liczbowy SoftwareVersion (0x0028/0x0009), listę klastrów endpointu 0
// (czy jest OTA Requestor 0x002A i ICD Management 0x0046) oraz tryb ICD (LIT). Zapisane pod osobnym kluczem NVS (DevOta), żeby
// nie zmieniać układu rekordu DevInfo, który czyta też edytor kopii zapasowej (webflasher/site/file.js).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

struct DevInfo {
  uint64_t node;
  uint32_t seq;  // kolejność zapisu (po przekroczeniu limitu wypada najstarszy wpis)
  uint16_t vendor_id, product_id;
  char vendor[24];
  char product[32];
  char software[24];
};

// Dane do aktualizacji OTA (klucz NVS m2s/devota, tablica rekordów po 16 B). Układu pól nie wolno zmieniać.
struct DevOta {
  uint64_t node;
  uint32_t version;  // SoftwareVersion (gdy kDevOtaVersion)
  uint8_t flags;     // kDevOta*
  uint8_t reserved[3];
};
static_assert(sizeof(DevOta) == 16, "układ rekordu DevOta jest zapisany w NVS");
constexpr uint8_t kDevOtaVersion = 0x01;     // odczytano SoftwareVersion
constexpr uint8_t kDevOtaServerList = 0x02;  // odczytano listę klastrów endpointu 0: bity poniżej są wiarygodne
constexpr uint8_t kDevOtaRequestor = 0x04;   // klaster OTA Requestor (0x002A) na endpoincie 0
constexpr uint8_t kDevOtaIcd = 0x08;         // klaster ICD Management (0x0046) na endpoincie 0
constexpr uint8_t kDevOtaLit = 0x10;         // urządzenie z długim uśpieniem (LIT): OperatingMode = LIT albo funkcja LITS bez odczytu trybu

// Uruchamia zadanie odczytów (raz, przy starcie).
void devinfo_start();
// Węzeł połączony: zaplanuj odczyt, jeśli w tym starcie bramki jeszcze go nie było. Wołane z dowolnego wątku (także stosu Matter).
void devinfo_request(uint64_t node);
// Zapisane dane węzła; false, gdy brak.
bool devinfo_get(uint64_t node, DevInfo* out);
// Dane do aktualizacji OTA; false, gdy brak.
bool devinfo_ota(uint64_t node, DevOta* out);
// Ponowny odczyt węzła (np. po aktualizacji firmware), także gdy w tym starcie już był odczytany.
void devinfo_refresh(uint64_t node);
// Krótki opis „SONOFF MINI-RBS, fw 1.0.3” (bez ucieczki HTML); pusty, gdy brak danych.
void devinfo_text(uint64_t node, char* buf, size_t size);
// Wszystkie wpisy na konsolę (m2s info).
void devinfo_dump();

}  // namespace m2s
