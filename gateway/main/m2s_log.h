// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Dziennik bramki w pamięci (ostatnie wpisy logu ESP-IDF) do podglądu w panelu (/logi). Nie jest zapisywany na flash.
#pragma once

#include <stddef.h>

namespace m2s {

// Zaczyna przechwytywanie logu (dalej trafia też na konsolę szeregową). Wołać raz, możliwie wcześnie.
void log_capture_start();
// Kopiuje zawartość dziennika (od najstarszego wpisu) do out; zwraca liczbę bajtów (bez końcowego zera, którego nie dopisuje).
size_t log_copy(char* out, size_t max);
size_t log_capacity();

}  // namespace m2s
