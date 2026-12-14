// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Historia zużycia energii liczników (gniazdka z pomiarem) do wykresów w panelu: średnia moc co 5 minut z ostatnich 24 godzin i energia
// pobrana w kolejnych godzinach z ostatnich 7 dni. Tylko w RAM (PSRAM): restart bramki zaczyna historię od nowa.
#pragma once

#include <stdint.h>

namespace m2s {

// Wołane z pętli zadania SUPLA: co 10 s odczyt mocy i energii liczników.
void energy_tick(uint32_t now_ms);
// Czy bramka ma kanał licznika energii (nieodłączony).
bool energy_has_meters();
// Historia w JSON (dla /energia.json), wysyłana kawałkami przez out(ctx, tekst). Format: patrz m2s_energy.cpp.
void energy_json(void (*out)(void* ctx, const char* text), void* ctx);

}  // namespace m2s
