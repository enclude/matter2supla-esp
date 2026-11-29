// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Klient SUPLA: kanały sterowane przez Matter i rejestr urządzeń zapisany w NVS.
#pragma once

#include <esp_err.h>
#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr int kMaxEntries = 32;
constexpr uint8_t kKindRelay = 1;
constexpr uint8_t kKindMeter = 2;
constexpr uint8_t kKindClimate = 5;  // temperatura + wilgotność (jeden kanał SUPLA)
constexpr uint8_t kKindThermo = 6;   // sama temperatura
constexpr uint8_t kKindCo2 = 7;      // CO2 w ppm (kanał pomiarowy ogólnego przeznaczenia)
constexpr uint8_t kKindPm25 = 8;     // pył PM2.5 w µg/m3 (kanał pomiarowy ogólnego przeznaczenia)
constexpr uint8_t kKindMotion = 10;   // czujnik ruchu (OccupancySensing)
constexpr uint8_t kKindContact = 11;  // czujnik otwarcia drzwi/okna (BooleanState, true = zamknięte)
constexpr uint8_t kKindLeak = 9;     // czujnik zalania (BooleanState, true = wykryto wodę)
constexpr uint8_t kKindRgbLight = 4;  // światło kolorowe (biel + kolor HS)
constexpr uint8_t kKindLight = 3;  // światło z regulacją bieli (OnOff + LevelControl + ColorControl)

struct Entry {
  uint64_t node;
  uint16_t endpoint;
  uint8_t kind;  // 1 = przekaźnik OnOff, 2 = licznik energii (klastry 0x0090/0x0091), 3 = światło z regulacją bieli
  uint8_t reserved;
  uint32_t reserved2;
};

// Rejestr urządzeń (kolejność = numery kanałów SUPLA; wolno tylko dopisywać na końcu).
int registry_count();
const Entry* registry_get(int index);
bool registry_add(uint64_t node, uint16_t endpoint, uint8_t kind);

// Uruchamia zadanie supla-device. Wołać po starcie kontrolera Matter.
void supla_start();

// Konfiguracja konta (zapis w NVS, skutkuje po restarcie).
bool supla_set_server(const char* server);
bool supla_set_email(const char* email);
// Krótki opis stanu kanału (do panelu WWW).
void entry_describe(int index, char* buf, size_t size);
void supla_print_status();
// Wejście w tryb konfiguracji (punkt dostępowy i panel), jak po przytrzymaniu przycisku w supla-device.
void supla_request_config_mode();

}  // namespace m2s
