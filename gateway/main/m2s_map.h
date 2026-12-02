// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Mapa sieci Thread: routery (urządzenia zasilane z sieci), jakość łączy między nimi i urządzenia podrzędne (zwykle na baterii)
// z ich routerem. Dane z diagnostyki sieci Thread (OpenThread mesh diagnostics), węzły Matter dopasowane po adresach z serwera SRP.
#pragma once

#include <stdint.h>

namespace m2s {

constexpr int kMapMaxRouters = 32;
constexpr int kMapMaxChildren = 64;

struct MapRouter {
  uint16_t rloc16;
  uint8_t id;
  bool self, leader, border_router;
  bool missing;        // router jest w tablicy tras bramki, ale nie odpowiedział na diagnostykę (wyłączony, poza zasięgiem)
  uint8_t ext[8];
  uint8_t lq[63];      // lq[id]: jakość łącza (0-3) widziana przez ten router od routera o numerze id; 0 = brak łącza
  int8_t rssi;         // średni sygnał od bramki do tego routera (dBm), gdy jest jej sąsiadem; 0 = nieznany
  uint64_t node;       // węzeł Matter (0 = nieznany)
};

struct MapChild {
  uint16_t rloc16;
  uint16_t parent;     // RLOC16 routera-rodzica
  uint8_t lq;          // jakość łącza widziana przez rodzica (0-3)
  bool sleepy;         // radio wyłączone między transmisjami (urządzenie na baterii)
  int8_t rssi;         // średni sygnał, gdy rodzicem jest bramka; 0 = nieznany
  uint64_t node;
};

enum class MapState : uint8_t { None, Running, Done, Error };

struct MapResult {
  MapState state;
  char error[64];
  uint32_t taken_ms;   // czas zakończenia (esp_log_timestamp)
  uint32_t duration_ms;
  int routers;
  int children;
  bool children_partial;  // nie wszystkie routery podały adresy urządzeń podrzędnych (bez nich brak numeru węzła)
  int missing;            // routery bez odpowiedzi (wpisy z missing = true)
  MapRouter router[kMapMaxRouters];
  MapChild child[kMapMaxChildren];
};

// Zaczyna zbieranie mapy w tle (kilka do kilkunastu sekund). false, gdy zbieranie już trwa.
bool map_start();
// Kopia ostatniego wyniku (także w trakcie zbierania: state = Running i poprzednie dane). Wynik ma ok. 8 KB.
void map_get(MapResult* out);

}  // namespace m2s
