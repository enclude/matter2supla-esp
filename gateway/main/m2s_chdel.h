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

}  // namespace m2s
