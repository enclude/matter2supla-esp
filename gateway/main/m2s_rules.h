// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Akcje lokalne z czujników: zmiana stanu czujnika zalania, ruchu albo otwarcia, albo kanału wirtualnego -> kanał bramki + akcja
// (LocalAction z m2s_remote.h), opcjonalnie pod warunkiem stanu innego czujnika albo przełącznika.
// Reguły progowe (LevelRule, osobna lista): pomiar kanału (moc, napięcie, natężenie, temperatura...) powyżej albo poniżej progu,
// opcjonalnie nieprzerwanie przez N minut -> kanał bramki + akcja. Automat progu jest wspólny z powiadomieniami (m2s_level.h).
// Reguła czujnika i reguła progowa może mieć własne okno godzinowe (m2s_window.h): zadziała tylko w tych godzinach (czas lokalny bramki).
// Reguły działają w bramce, bez serwera SUPLA, i obowiązują od razu po zapisie.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "m2s_level.h"
#include "m2s_window.h"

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
  uint8_t cond;        // warunek: numer kanału + 1 (czujnik dwustanowy albo kanał wirtualny); 0 = bez warunku
  uint8_t cond_state;  // wymagany stan kanału warunku: 1 albo 0
  uint8_t window;      // okno godzinowe: numer rekordu w blobie "rwin" + 1; 0 = bez okna (dawniej „reserved”, zawsze 0)
};

void rules_load();
int rule_count();
bool rule_get(int index, SensorRule* out);
// Kanał może być źródłem reguły i warunkiem: czujnik zalania, ruchu albo otwarcia albo kanał wirtualny (przełącznik, światło), nieodłączony.
bool rule_source_allowed(int channel);
// Czy jest co pokazać w panelu: istnieje reguła (czujnika albo progowa) albo kanał, który może być źródłem.
bool rules_available();
// Nazwa zdarzenia dla rodzaju kanału źródłowego (np. „wykryto wodę”).
const char* rule_event_name(uint8_t kind, uint8_t event);
// Nazwa stanu kanału w warunku (np. „włączony”, „brak ruchu”); state: 1 albo 0.
const char* rule_state_name(uint8_t kind, uint8_t state);
// Dopisuje regułę (włączoną). cond = kanał warunku albo -1 (bez warunku); reguła zadziała tylko, gdy ten kanał ma stan cond_state.
// win = okno godzinowe albo nullptr (zawsze). Reguły różniące się tylko oknem są różnymi regułami (np. rano i wieczorem).
// Zwraca indeks albo -1 (zły kanał lub akcja, złe okno, duplikat, brak miejsca, kanał wirtualny sterujący kanałem wirtualnym).
int rule_add(int src, uint8_t event, int dst, uint8_t action, int cond = -1, uint8_t cond_state = 1, const RuleWindow* win = nullptr);
// Okno godzinowe reguły: false = reguła bez okna. Uszkodzony zapis okna: true i *out z days = 0 (reguła nie zadziała).
bool rule_window(int index, RuleWindow* out);
// Ustawia albo zmienia okno godzinowe reguły (nullptr = bez okna). false: złe okno, zmiana dałaby duplikat innej reguły, błąd zapisu.
bool rule_set_window(int index, const RuleWindow* win);
// Usuwa reguły czujników i reguły progowe, które używają kanału jako źródła, celu albo warunku (kanał po usuniętym kanale wirtualnym).
void rules_forget_channel(int channel);
bool rule_remove(int index);
bool rule_set_enabled(int index, bool enabled);
// Reguła zadziała: jest włączona, a źródło, cel i kanał warunku nadal istnieją i pasują do akcji.
bool rule_active(int index);
// Kiedy reguła ostatnio wykonała akcję (od startu bramki); false = jeszcze nie.
bool rule_last_fired(int index, uint32_t* seconds_ago);
// Akcja reguły czeka na urządzenie docelowe (ponawianie po nieudanym wykonaniu).
bool rule_pending(int index);
// Zleca jednorazowe wykonanie akcji reguły (próba z panelu lub konsoli); wykonuje ją zadanie SUPLA. Pomija warunek i okno godzinowe.
bool rule_test(int index);
// Okno godzinowe dopuszcza teraz regułę: 1 = tak (także reguła bez okna), 0 = poza oknem, -1 = zegar bramki nieustawiony albo okno
// uszkodzone (reguła z oknem nie zadziała).
int window_allows_now(const RuleWindow* win);
// Wołane z pętli zadania SUPLA: wykrywa zmiany stanu czujników i przejścia pomiarów przez progi, wykonuje akcje.
void rules_tick(uint32_t now_ms);

// ---- reguły progowe ----
constexpr int kMaxLevelRules = 16;
// Zapisywana w NVS (blob "lrules", 16 B na regułę): układu pól nie wolno zmieniać.
struct LevelRule {
  uint8_t src;      // kanał z pomiarem (źródło)
  uint8_t what;     // kod pomiaru (m2s_level.h)
  uint8_t dir;      // kLevelAbove / kLevelBelow
  uint8_t minutes;  // czas trwania: wartość za progiem nieprzerwanie przez tyle minut; 0 = od razu
  int32_t level;    // próg w setnych częściach jednostki
  int8_t dst;       // kanał docelowy
  uint8_t action;   // LocalAction
  uint8_t flags;    // kRuleEnabled
  uint8_t cond;        // warunek jak w SensorRule: numer kanału + 1; 0 = bez warunku
  uint8_t cond_state;  // wymagany stan kanału warunku: 1 albo 0
  uint8_t window;      // okno godzinowe: numer rekordu w blobie "lwin" + 1; 0 = bez okna (dawniej reserved[0], zawsze 0)
  uint8_t reserved[2];
};

int level_rule_count();
bool level_rule_get(int index, LevelRule* out);
// Dopisuje regułę (włączoną). level w setnych częściach jednostki, minutes 0..kLevelMaxMinutes, cond = kanał warunku albo -1.
// Zwraca indeks albo -1 (kanał nie mierzy tej wielkości, próg albo czas poza zakresem, zła akcja lub warunek, duplikat, brak miejsca).
// win = okno godzinowe albo nullptr; sprawdzane w chwili zadziałania (po upływie czasu trwania), jak warunek.
int level_rule_add(int src, int what, uint8_t dir, int32_t level, int minutes, int dst, uint8_t action, int cond = -1, uint8_t cond_state = 1,
                   const RuleWindow* win = nullptr);
bool level_rule_window(int index, RuleWindow* out);
bool level_rule_set_window(int index, const RuleWindow* win);
bool level_rule_remove(int index);
// Po włączeniu bieżąca wartość jest tylko punktem odniesienia.
bool level_rule_set_enabled(int index, bool enabled);
// Reguła zadziała: jest włączona, a źródło, cel i kanał warunku nadal istnieją i pasują do pomiaru i akcji.
bool level_rule_active(int index);
bool level_rule_last_fired(int index, uint32_t* seconds_ago);
// Akcja reguły czeka na urządzenie docelowe (ponawianie po nieudanym wykonaniu).
bool level_rule_pending(int index);
// Trwa odliczanie czasu trwania (wartość jest za progiem); *seconds_left = ile zostało do zadziałania.
bool level_rule_timing(int index, uint32_t* seconds_left);
// Zleca jednorazowe wykonanie akcji reguły (próba z panelu lub konsoli); wykonuje ją zadanie SUPLA. Pomija próg, czas, warunek i okno.
bool level_rule_test(int index);

}  // namespace m2s
