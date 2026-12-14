// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Sekcja „Router graniczny Thread” danych diagnostycznych (/dev/diag.txt): stan routera granicznego, prefiksy, routery i prefiksy
// z ogłoszeń RA w sieci Wi-Fi, trasy i prefiksy w danych sieci Thread, serwer SRP i DNS-SD oraz test, czy moduł aktualizacji urządzeń
// (dostawca OTA) jest widoczny w mDNS i czy jego adresy mają trasę z sieci Thread. Do zgłoszeń typu „urządzenie Thread nie łączy się
// z modułem na Wi-Fi”: adresy są anonimizowane w /dev, więc rodzaj adresu i wynik dopasowania tras bramka wypisuje sama.
#pragma once

namespace m2s {

// Wypisuje sekcję wierszami (każdy zakończony \n). Blokuje do ok. 5 s (zapytanie mDNS o moduł aktualizacji).
void brdiag_write(void (*out)(void* ctx, const char* line), void* ctx);

}  // namespace m2s
