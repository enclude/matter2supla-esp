// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Progi pomiarów: wspólna część reguł powiadomień (m2s_notify.h) i reguł progowych akcji lokalnych (m2s_rules.h).
// Kody pomiarów, zakresy, histereza i automat progu z opcjonalnym czasem trwania („przez N minut”).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

// Kody pomiarów (NotifyRule::what, LevelRule::what): numery są zapisywane w NVS, więc nie wolno ich zmieniać.
// 1..4 to SensorValue z m2s_matter.h (temperatura, wilgotność, CO2, PM2.5). Pomiary licznika mają osobne kody,
// bo numery MeterValue (1..4) pokrywają się z SensorValue.
constexpr uint8_t kMeasurePower = 0x11;    // moc czynna, W
constexpr uint8_t kMeasureVoltage = 0x12;  // napięcie, V
constexpr uint8_t kMeasureCurrent = 0x13;  // natężenie, A
constexpr int kMeasureCount = 7;
extern const uint8_t kMeasures[kMeasureCount];  // wszystkie kody, w kolejności list wyboru panelu

// Kierunek progu: numery są zapisywane w NVS.
constexpr uint8_t kLevelAbove = 1;
constexpr uint8_t kLevelBelow = 2;
constexpr int kLevelMaxMinutes = 240;  // najdłuższy czas trwania „przez N minut”

const char* measure_name(int what);
const char* measure_unit(int what);
// Kanał (nieodłączony) mierzy daną wielkość / jakąkolwiek wielkość.
bool measure_allowed(int channel, int what);
bool measure_source(int channel);
// Wartość w setnych częściach jednostki jako tekst z jednostką, np. „21,5 °C”, „0,25 A”.
void measure_format(int32_t centi, int what, char* buf, size_t size);
// Liczba wpisana przez użytkownika (przecinek albo kropka) -> setne części jednostki. false = to nie liczba.
bool measure_parse(const char* text, int32_t* centi);
// Próg i czas trwania mieszczą się w zakresie dla danej wielkości (np. wilgotność 0-100 %, moc do 100 kW, czas 0-240 min).
bool level_valid(int what, uint8_t dir, int32_t level, int minutes);
// Histereza w setnych częściach jednostki: po zadziałaniu reguła uzbraja się ponownie dopiero po powrocie o tyle za próg.
// Czujniki środowiskowe: stała; moc, napięcie i natężenie: część progu z dolnym minimum.
int32_t level_hysteresis(int what, int32_t level);
// Opis progu, np. „moc czynna poniżej 5,0 W przez 3 min”.
void level_describe(int what, uint8_t dir, int32_t level, uint8_t minutes, char* buf, size_t size);

// Stan jednej reguły progowej (tylko w RAM).
constexpr int8_t kLevelUnknown = -1;  // brak punktu odniesienia (start bramki, nowa albo właśnie włączona reguła)
constexpr int8_t kLevelNormal = 0;    // wartość w normie: reguła uzbrojona
constexpr int8_t kLevelTiming = 1;    // wartość za progiem: trwa odliczanie czasu trwania
constexpr int8_t kLevelFired = 2;     // reguła zadziałała (albo wartość była za progiem już w punkcie odniesienia): czeka na powrót za histerezę
struct LevelState {
  int8_t state;
  uint32_t since_ms;  // kLevelTiming: od kiedy wartość jest za progiem
};

// Jeden krok automatu progu; true = reguła ma zadziałać teraz. valid = false: brak pomiaru (urządzenie nie odpowiada albo nie ma
// jeszcze danych) - nic nie wyzwala i zeruje odliczanie czasu trwania (po powrocie danych liczy się od nowa), reszta stanu zostaje.
// Pierwsza wartość jest punktem odniesienia. Przy minutes > 0 reguła działa dopiero, gdy kolejne odczyty są za progiem
// nieprzerwanie przez ten czas; jeden odczyt po drugiej stronie progu zeruje odliczanie.
bool level_step(LevelState* s, bool valid, int32_t value, int what, uint8_t dir, int32_t level, uint8_t minutes, uint32_t now_ms);

}  // namespace m2s
