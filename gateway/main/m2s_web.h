// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Strony własne w panelu supla-device: /matter (kanały, parowanie, sieć Thread) i /ota (aktualizacja firmware).
#pragma once

#include <esp_idf_web_server.h>

namespace m2s {

// Rejestruje strony i dodaje odnośniki do panelu głównego. Wołać przed uruchomieniem serwera WWW.
void web_register(Supla::EspIdfWebServer* server);
// Trwa aktualizacja firmware (pobieranie z adresu albo wgrywanie pliku z panelu).
bool web_update_busy();

}  // namespace m2s
