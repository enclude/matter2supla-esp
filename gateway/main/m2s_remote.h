// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Piloty Matter (Generic Switch, np. IKEA BILRESA) i akcje lokalne: gest pilota -> kanał bramki + akcja. Pilot nie ma kanału SUPLA;
// reguły działają w bramce, bez serwera SUPLA, i obowiązują od razu po zapisie.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr int kMaxRemotes = 8;
constexpr int kMaxRemoteEps = 9;
constexpr int kMaxRemoteRules = 15;
constexpr uint8_t kRemoteDual = 1;   // przycisk podwójny: endpointy I, O
constexpr uint8_t kRemoteWheel = 2;  // pokrętło: 3 x (w prawo, w lewo, wciśnięcie)

// Akcje lokalne: numery są zapisywane w NVS, więc nie wolno ich zmieniać ani używać ponownie.
enum LocalAction : uint8_t {
  kActNone = 0,
  kActOn = 1,
  kActOff = 2,
  kActToggle = 3,
  kActBrighter = 4,
  kActDimmer = 5,
  kActFull = 6,
  kActWarmer = 7,
  kActColder = 8,
  kActWhiteNext = 9,
  kActIdentify = 10,  // lokalizuj: urządzenia kanału sygnalizują się przez 10 s
  kActCount
};
const char* action_name(uint8_t action);
// Akcja krokowa (powtarzana przy przytrzymaniu i mnożona przez ząbki pokrętła).
bool action_is_step(uint8_t action);

struct RemoteRule {
  int8_t channel;  // numer kanału bramki albo -1 (brak)
  uint8_t action;  // LocalAction
};

struct Remote {
  uint64_t node;
  uint8_t type;      // kRemoteDual / kRemoteWheel
  uint8_t ep_count;
  uint8_t eps[kMaxRemoteEps];  // endpointy Switch w kolejności rosnącej
  uint8_t reserved;
  RemoteRule rule[kMaxRemoteRules];  // przycisk podwójny: 6 gestów; pokrętło: 3 części x 5 gestów
  char name[66];
};

void remotes_load();
int remote_count();
const Remote* remote_get(int index);
// Liczba gestów pilota danego typu i nazwa gestu (np. „I krótko”, „Kanał 2: obrót w prawo”).
int remote_gesture_count(uint8_t type);
void remote_gesture_name(uint8_t type, int gesture, char* buf, size_t size);
// Dopisuje pilota po sparowaniu (eps: endpointy z klastrem Switch, rosnąco). Zwraca indeks albo -1 (nieznany układ, brak miejsca).
int remote_add(uint64_t node, const uint8_t* eps, int ep_count);
bool remote_has_node(uint64_t node);
// Ustawia wszystkie reguły pilota naraz (jeden zapis). Reguły niepasujące do rodzaju kanału są zapisywane jako „brak”.
bool remote_set_rules(int index, const RemoteRule* rules, int count);
bool remote_set_name(int index, const char* name);
// Kopiuje akcje wszystkich gestów z pilota from do pilota to (ten sam rodzaj pilota), np. do nowego pilota w miejsce zepsutego.
// Nazwę przenosi tylko wtedy, gdy pilot docelowy jej nie ma. Jeden zapis; działa od razu.
bool remote_copy(int to, int from);
// Ten sam pilot sparowany ponownie (nowy węzeł): pilot old_node dostaje nowy węzeł i endpointy, akcje i nazwa zostają. Układ
// endpointów musi dawać ten sam rodzaj pilota. Zwraca indeks albo -1 (brak pilota old_node, inny rodzaj, błąd zapisu).
int remote_replace_node(uint64_t old_node, uint64_t new_node, const uint8_t* eps, int ep_count);
// Usuwa pilota z bramki (bez rozparowania: węzeł trafia na listę zapasowych).
bool remote_remove(int index);

// Stan do panelu: bateria w procentach (-1 = nieznana), online, ostatni gest (-1 = brak) i ile sekund temu.
int remote_battery(int index);
bool remote_online(int index);
int remote_last_gesture(int index, uint32_t* seconds_ago);

// Zgłoszenia z wątku stosu Matter.
void remote_on_switch(uint64_t node, uint16_t endpoint, uint8_t event, uint8_t count);
void remote_on_online(uint64_t node, bool online);
void remote_on_battery(uint64_t node, int percent);
// Wołane z pętli zadania SUPLA: wykonuje gesty z kolejki, powtarza kroki przy przytrzymaniu, ponawia subskrypcje pilotów.
void remotes_tick(uint32_t now_ms);

}  // namespace m2s
