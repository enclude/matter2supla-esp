// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Klient SUPLA: kanały sterowane przez Matter i rejestr urządzeń zapisany w NVS.
#pragma once

#include <esp_err.h>
#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr int kMaxEntries = 64;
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
constexpr uint8_t kKindLightGroup = 12;     // grupa świateł z regulacją bieli: jeden kanał SUPLA, wiele żarówek (endpoint wpisu = numer grupy)
constexpr uint8_t kKindRgbLightGroup = 13;  // grupa świateł kolorowych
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

// Grupy świateł: jednorodne (same żarówki z bielą albo same RGB), jedna grupa = jeden kanał SUPLA. Członkowie zapisani w NVS; zmiana składu
// działa po restarcie bramki. Numeracja grup od 0; kanał grupy powstaje przy jej utworzeniu (kanałów SUPLA nie wolno usuwać).
constexpr int kMaxGroups = 16;
constexpr int kMaxMembers = 8;
struct GroupMember {
  uint64_t node;
  uint16_t endpoint;
  uint16_t reserved;
};
struct Group {
  uint8_t kind;  // kKindLight albo kKindRgbLight: rodzaj członków
  uint8_t count;
  uint8_t reserved[2];
  GroupMember m[kMaxMembers];
};
int group_count();
const Group* group_get(int index);
// Tworzy pustą grupę i dopisuje jej kanał na końcu rejestru. Zwraca numer grupy albo -1.
int group_create(uint8_t member_kind);
// Dodaje żarówkę do grupy (rodzaj musi się zgadzać z rodzajem grupy). Zwraca true, gdy dodano (false: duplikat, pełna grupa, zły rodzaj).
bool group_add_member(int group, uint64_t node, uint16_t endpoint, uint8_t member_kind);
// Zamienia kanał pojedynczego światła w kanał nowej grupy (ten sam numer i typ kanału SUPLA) z tą żarówką jako pierwszym członkiem.
// Zwraca numer grupy (od 0) albo -1. Działa po restarcie bramki.
int group_from_channel(int index);

// Uruchamia zadanie supla-device. Wołać po starcie kontrolera Matter.
void supla_start();

// Konfiguracja konta (zapis w NVS, skutkuje po restarcie).
bool supla_set_server(const char* server);
bool supla_set_email(const char* email);
// Krótki opis stanu kanału (do panelu WWW).
void entry_describe(int index, char* buf, size_t size);
// Światła: liczba żarówek kanału (1 dla pojedynczej, wiele dla grupy), 0 dla pozostałych rodzajów.
int entry_member_count(int index);
// Opis i kolor wskaźnika (0xRRGGBB, -1 gdy brak) jednej żarówki kanału; zwraca false poza zakresem.
bool entry_member_info(int index, int member, uint64_t* node, uint16_t* endpoint, char* desc, size_t size, int32_t* color);
// Kolor wskaźnika całego kanału światła (0xRRGGBB), -1 gdy zgaszone, bez danych albo kanał nie jest światłem.
int32_t entry_color(int index);
// Lokalizacja: urządzenia kanału sygnalizują się przez 10 s (member -1 = wszystkie żarówki kanału). Zwraca false, gdy kanał nie jest sterowalny.
bool entry_identify(int index, int member);
void supla_print_status();
// Wejście w tryb konfiguracji (punkt dostępowy i panel), jak po przytrzymaniu przycisku w supla-device.
void supla_request_config_mode();

}  // namespace m2s
