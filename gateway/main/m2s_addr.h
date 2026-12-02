// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Zapamiętane adresy urządzeń Matter (zapasowe rozwiązywanie adresów).
//
// Bramka znajduje urządzenia przez DNS-SD, a wpisy DNS-SD powstają z rejestracji SRP urządzeń w border routerze na bramce. Serwer SRP
// trzyma rejestracje tylko w RAM, więc po restarcie bramki każde urządzenie musi zarejestrować się od nowa; część urządzeń (np. gniazdko
// GRILLPLATS) tego nie robi i zostaje offline, choć działa w sieci Thread. Ten moduł zapisuje w NVS adres i port każdego węzła widzianego
// w SRP, a gdy węzła w SRP brakuje, podaje zapisany adres do resolvera adresów CHIP. Urządzenie, które nie zmieniło adresu (nie
// restartowało się razem z bramką), jest wtedy znowu osiągalne.
#pragma once

#include <stdint.h>

namespace m2s {

// Uruchamia zadanie, które co kilka sekund czyta rejestracje SRP, aktualizuje pamięć adresów i uzupełnia brakujące węzły.
void addr_start();
// Wypisuje na konsolę zapamiętane adresy i stan (konsola: m2s addr).
void addr_dump();
// true, gdy węzeł jest teraz osiągany z zapamiętanego adresu (brak go w SRP).
bool addr_is_fallback(uint64_t node);
// Skrócony identyfikator fabric bramki (0, dopóki nieznany).
uint64_t addr_own_cfid();
// Węzeł, którego zapamiętany adres IPv6 (16 bajtów) jest równy podanemu; 0, gdy brak.
uint64_t addr_find_node(const uint8_t* addr);

}  // namespace m2s
