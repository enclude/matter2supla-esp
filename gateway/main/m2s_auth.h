// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hasło panelu WWW (logowanie HTTP Basic, użytkownik "admin"). Bez hasła każda strona przekierowuje na /haslo.
#pragma once

#include <stdbool.h>

namespace m2s {

void auth_init();
bool auth_has_password();
// Ustawia hasło (min. 8 znaków). Pusty napis kasuje hasło (panel wymaga wtedy ustawienia nowego).
bool auth_set_password(const char* password);

}  // namespace m2s
