// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Zrzut węzła Matter (wszystkie endpointy, klastry i atrybuty) - materiał do dopisania obsługi nowego typu urządzenia.
// Format JSON zgodny ze zrzutami projektu matter2supla-linux-device (data.node.attributes, klucze "endpoint/klaster/atrybut"),
// czyli z komendą import_test_node matter-server. Klastry z danymi sieci i poświadczeniami oraz pola identyfikujące egzemplarz
// (numer seryjny, unikalny identyfikator, nazwa i miejsce nadane przez użytkownika) są pomijane już w bramce.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

enum class DumpState : uint8_t { None, Running, Done, Error };

struct DumpStatus {
  DumpState state;
  uint64_t node;
  uint32_t bytes;      // długość zrzutu (JSON)
  uint32_t attributes; // liczba zapisanych atrybutów
  uint32_t errors;     // atrybuty, których urządzenie nie podało (błąd odczytu)
  uint32_t redacted;   // pominięte ze względu na prywatność
  uint32_t took_ms;
  uint32_t age_s;      // ile sekund temu skończono
  bool truncated;      // zrzut nie zmieścił się w buforze
  uint32_t vendor_id, product_id;
  char product[64];
  char software[32];
  char error[80];
};

// Zaczyna odczyt w tle (od kilku sekund do ok. 1,5 min dla urządzeń na baterii). false, gdy odczyt już trwa albo brak pamięci.
bool dump_start(uint64_t node);
void dump_status(DumpStatus* out);
// Kopia zrzutu (JSON) do bufora; zwraca liczbę bajtów (0 = brak zrzutu). Bufor powinien mieć dump_capacity() bajtów.
size_t dump_copy(char* out, size_t max);
size_t dump_capacity();

}  // namespace m2s
