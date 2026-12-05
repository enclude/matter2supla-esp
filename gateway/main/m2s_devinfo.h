// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Marka i model urządzeń Matter (klaster BasicInformation 0x0028 na endpoincie 0: VendorName, VendorID, ProductName, ProductID,
// SoftwareVersionString). Odczyt w tle po nawiązaniu subskrypcji węzła (raz na start bramki dla każdego węzła), wynik w NVS, żeby był
// widoczny także wtedy, gdy urządzenie jest offline. Tylko do wyświetlania (panel, konsola, dane diagnostyczne).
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

// Uruchamia zadanie odczytów (raz, przy starcie).
void devinfo_start();
// Węzeł połączony: zaplanuj odczyt, jeśli w tym starcie bramki jeszcze go nie było. Wołane z dowolnego wątku (także stosu Matter).
void devinfo_request(uint64_t node);
// Zapisane dane węzła; false, gdy brak.
bool devinfo_get(uint64_t node, DevInfo* out);
// Krótki opis „SONOFF MINI-RBS, fw 1.0.3” (bez ucieczki HTML); pusty, gdy brak danych.
void devinfo_text(uint64_t node, char* buf, size_t size);
// Wszystkie wpisy na konsolę (m2s info).
void devinfo_dump();

}  // namespace m2s
