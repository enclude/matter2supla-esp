// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Raport pamięci do diagnostyki: zadania FreeRTOS (stos, najmniejszy zapas, położenie: pamięć wewnętrzna czy PSRAM) oraz rozkład
// zajętych bloków sterty wewnętrznej według rozmiaru. Służy do szukania tego, co da się przenieść do PSRAM.
#pragma once

#include <stddef.h>

namespace m2s {

// Wypełnia bufor tekstem raportu (zakończonym zerem), zwraca długość. Bufor najlepiej w PSRAM, ok. 8 KB.
size_t mem_report(char* buf, size_t cap);

// Wypisuje raport na konsolę (polecenie "m2s mem").
void mem_dump();

}  // namespace m2s
