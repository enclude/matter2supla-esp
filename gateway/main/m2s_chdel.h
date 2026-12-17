// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Usuwanie pojedynczych kanałów SUPLA: stan rejestracji kanałów, raport konfliktu kanałów od serwera i flagi urządzenia.
// Opis mechanizmu: docs/dla-programistow/usuwanie-kanalow-supla.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

// Nowy kanał wstrzymany do udanej rejestracji (serwer blokuje dopisywanie kanałów po usunięciu kanału w SUPLA Cloud): bramka go nie
// tworzy w tym starcie, panel pokazuje „czeka na rejestrację w SUPLA”.
bool chdel_entry_held(int index);

}  // namespace m2s
