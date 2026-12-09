// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Tryb ratunkowy: radio Thread (RCP) nie odpowiedziało przy starcie, więc OpenThread nie jest zainicjowany i bramka nie może
// pracować. Zamiast pętli restartów bramka wystawia punkt dostępowy "Matter2Supla-XXXX" ze stroną, która mówi, co sprawdzić,
// i co kilka minut ponawia start (albo od razu, przyciskiem na stronie).
#pragma once

namespace m2s {

// Nie wraca: obsługuje stronę ratunkową do restartu. before_restart (może być nullptr) jest wołane tuż przed restartem
// (reset radia). Wymaga uruchomionego sterownika Wi-Fi; nie wymaga Matter, OpenThread ani supla-device.
[[noreturn]] void rescue_run(void (*before_restart)());

}  // namespace m2s
