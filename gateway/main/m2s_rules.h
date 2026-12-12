// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Akcje lokalne z czujników: zmiana stanu czujnika zalania, ruchu albo otwarcia, albo przełącznika wirtualnego -> kanał bramki + akcja
// (LocalAction z m2s_remote.h), opcjonalnie pod warunkiem stanu innego czujnika albo przełącznika.
// Reguły działają w bramce, bez serwera SUPLA, i obowiązują od razu po zapisie.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr int kMaxSensorRules = 32;
// Zdarzenia czujnika: numery są zapisywane w NVS, więc nie wolno ich zmieniać.
constexpr uint8_t kSensorEvOn = 1;   // wartość 1: wykryto wodę / wykryto ruch / zamknięto
constexpr uint8_t kSensorEvOff = 2;  // wartość 0: woda ustąpiła / ruch ustał / otwarto
constexpr uint8_t kRuleEnabled = 0x01;

struct SensorRule {
  uint8_t src;     // kanał czujnika (źródło)
  uint8_t event;   // kSensorEvOn / kSensorEvOff
  int8_t dst;      // kanał docelowy
  uint8_t action;  // LocalAction
  uint8_t flags;   // kRuleEnabled
  uint8_t cond;        // warunek: numer kanału + 1 (czujnik dwustanowy albo przełącznik wirtualny); 0 = bez warunku
  uint8_t cond_state;  // wymagany stan kanału warunku: 1 albo 0
  uint8_t reserved;
};

void rules_load();
int rule_count();
bool rule_get(int index, SensorRule* out);
// Kanał może być źródłem reguły i warunkiem: czujnik zalania, ruchu albo otwarcia albo przełącznik wirtualny, nieodłączony.
bool rule_source_allowed(int channel);
// Czy jest co pokazać w panelu: istnieje reguła albo kanał, który może być źródłem.
bool rules_available();
// Nazwa zdarzenia dla rodzaju kanału źródłowego (np. „wykryto wodę”).
const char* rule_event_name(uint8_t kind, uint8_t event);
// Nazwa stanu kanału w warunku (np. „włączony”, „brak ruchu”); state: 1 albo 0.
const char* rule_state_name(uint8_t kind, uint8_t state);
// Dopisuje regułę (włączoną). cond = kanał warunku albo -1 (bez warunku); reguła zadziała tylko, gdy ten kanał ma stan cond_state.
// Zwraca indeks albo -1 (zły kanał lub akcja, duplikat, brak miejsca, przełącznik wirtualny sterujący przełącznikiem wirtualnym).
int rule_add(int src, uint8_t event, int dst, uint8_t action, int cond = -1, uint8_t cond_state = 1);
// Usuwa reguły, które używają kanału jako źródła, celu albo warunku (kanał po usuniętym przełączniku wirtualnym).
void rules_forget_channel(int channel);
bool rule_remove(int index);
bool rule_set_enabled(int index, bool enabled);
// Reguła zadziała: jest włączona, a źródło, cel i kanał warunku nadal istnieją i pasują do akcji.
bool rule_active(int index);
// Kiedy reguła ostatnio wykonała akcję (od startu bramki); false = jeszcze nie.
bool rule_last_fired(int index, uint32_t* seconds_ago);
// Akcja reguły czeka na urządzenie docelowe (ponawianie po nieudanym wykonaniu).
bool rule_pending(int index);
// Zleca jednorazowe wykonanie akcji reguły (próba z panelu lub konsoli); wykonuje ją zadanie SUPLA.
bool rule_test(int index);
// Wołane z pętli zadania SUPLA: wykrywa zmiany stanu czujników i wykonuje akcje.
void rules_tick(uint32_t now_ms);

}  // namespace m2s
