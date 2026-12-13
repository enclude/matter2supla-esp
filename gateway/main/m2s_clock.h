// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Zegar bramki: strefa czasowa (stała: Polska, z czasem letnim), synchronizacja z NTP i zastępczo z serwera SUPLA.
// Czas lokalny służy oknom godzinowym reguł (m2s_window.h) i panelowi.
#pragma once

#include <time.h>

namespace m2s {

// Strefa czasowa bramki w zapisie POSIX: czas środkowoeuropejski, letni od ostatniej niedzieli marca 2:00 do ostatniej niedzieli
// października 3:00.
extern const char kTimeZone[];

// Ustawia strefę czasową, uruchamia SNTP (pool.ntp.org) i zegar supla-device. Wołać w zadaniu SUPLA przed SuplaDevice.begin().
void clock_start();
// Czas lokalny bramki. false = zegar jeszcze nieustawiony (od włączenia nie było synchronizacji z NTP ani z serwerem SUPLA).
bool clock_local(struct tm* out);
// Skąd pochodzi czas: „NTP”, „serwer SUPLA” albo „zegar sprzed restartu” (ustawiony przed restartem programowym); nullptr = nieustawiony.
const char* clock_source();

}  // namespace m2s
