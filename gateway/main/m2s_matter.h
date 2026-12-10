// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Cienka warstwa nad kontrolerem ESP-Matter: subskrypcja stanu OnOff i komendy On/Off.
#pragma once

#include <esp_err.h>
#include <stdint.h>

namespace m2s {

struct MatterCallbacks {
  // Nowy stan OnOff węzła (z raportu subskrypcji). Wołane z wątku stosu Matter.
  void (*on_onoff)(uint64_t node, uint16_t endpoint, bool on);
  // Subskrypcja węzła nawiązana (true) lub zerwana/nieudana (false).
  void (*on_online)(uint64_t node, bool online);
  // Pomiar z klastrów ElectricalPowerMeasurement/EnergyMeasurement. what: patrz MeterValue.
  void (*on_meter)(uint64_t node, uint16_t endpoint, int what, int64_t value);
  // Atrybuty światła: what = kLightLevel (LevelControl CurrentLevel 1-254) lub kLightMireds (ColorControl, temperatura w miredach).
  void (*on_light)(uint64_t node, uint16_t endpoint, int what, int64_t value);
  // Czujniki środowiskowe. what: SensorValue; valid = false, gdy urządzenie zgłasza wartość nieznaną (null).
  void (*on_sensor)(uint64_t node, uint16_t endpoint, int what, double value, bool valid);
  // Zdarzenie klastra Switch (0x003B) pilota: event = numer zdarzenia (1 InitialPress, 2 LongPress, 3 ShortRelease, 4 LongRelease,
  // 5 MultiPressOngoing, 6 MultiPressComplete), count = licznik naciśnięć (zdarzenia 5 i 6, w pozostałych 0).
  void (*on_switch)(uint64_t node, uint16_t endpoint, uint8_t event, uint8_t count);
  // Roleta (klaster WindowCovering 0x0102). what: CoverValue; value -1 = atrybut null (np. pozycja nieznana).
  void (*on_cover)(uint64_t node, uint16_t endpoint, int what, int32_t value);
};

// Temperatura w °C, wilgotność w %, CO2 w ppm, PM2.5 w ug/m3.
enum SensorValue { kSensorTemperature = 1, kSensorHumidity = 2, kSensorCo2 = 3, kSensorPm25 = 4, kSensorBool = 5, kSensorBattery = 6, kSensorOccupancy = 7 };  // bateria: procent 0-100

enum LightValue { kLightLevel = 1, kLightMireds = 2, kLightHue = 3, kLightSaturation = 4, kLightColorMode = 5 };

// Roleta: pozycja w setnych procenta (0 = otwarta, 10000 = zamknięta, jak w Matter i w SUPLA), ta sama pozycja z atrybutu w procentach
// (przeliczona na setne), OperationalStatus (bity 0-1 całość, 2-3 podnoszenie: 0 stoi, 1 otwiera, 2 zamyka) i FeatureMap klastra.
enum CoverValue { kCoverPosition100ths = 1, kCoverPositionPercent = 2, kCoverOperational = 3, kCoverFeatures = 4, kCoverConfigStatus = 5, kCoverMode = 6 };
// Komendy klastra WindowCovering.
enum CoverCommand { kCoverUpOrOpen = 0x00, kCoverDownOrClose = 0x01, kCoverStop = 0x02, kCoverGoToLiftPercentage = 0x05 };

// Jednostki jak w specyfikacji Matter: mV, mA, mW, mWh.
enum MeterValue { kMeterVoltage = 1, kMeterCurrent = 2, kMeterPower = 3, kMeterEnergy = 4 };

void matter_set_callbacks(const MatterCallbacks& callbacks);
esp_err_t matter_subscribe_onoff(uint64_t node, uint16_t endpoint);
// Gniazdko z licznikiem: jedna subskrypcja OnOff (wszystkie endpointy węzła) i pomiarów (klastry 0x0090 i 0x0091 na danym endpoincie).
// Obsługuje też przekaźnik tego węzła, więc osobnej subskrypcji OnOff się dla niego nie zakłada. Nic nie robi, gdy poprzednie
// żądanie dla tego węzła jeszcze czeka na połączenie.
esp_err_t matter_subscribe_meter(uint64_t node, uint16_t endpoint);
// Jedna subskrypcja pomiarów (atrybut MeasuredValue wszystkich klastrów, wszystkie endpointy węzła): temperatura, wilgotność, CO2, PM2.5.
// Jedna subskrypcja całego węzła (wszystkie endpointy, klastry i atrybuty): urządzenia dopuszczają niewiele subskrypcji na fabric
// (specyfikacja gwarantuje 3), więc osobne subskrypcje pomiarów, baterii i OnOff się nie mieszczą. Callback wybiera temperaturę (0x0402),
// wilgotność (0x0405), CO2 (0x040D), PM2.5 (0x042A), BooleanState (0x0045), baterię (PowerSource 0x002F/0x000C) i OnOff (0x0006).
esp_err_t matter_subscribe_node(uint64_t node);
// Pilot (Generic Switch): jedna subskrypcja zdarzeń klastra Switch ze wszystkich endpointów (pilne, czyli zgłaszane od razu) i poziomu
// baterii. Zdarzenia z raportu początkowego (zaległe naciśnięcia sprzed nawiązania subskrypcji) są pomijane. Nic nie robi, gdy
// subskrypcja tego węzła już działa albo jest w trakcie nawiązywania.
esp_err_t matter_subscribe_remote(uint64_t node);
// Zamyka wszystkie subskrypcje węzła (np. po usunięciu pilota).
void matter_unsubscribe(uint64_t node);
esp_err_t matter_set_onoff(uint64_t node, uint16_t endpoint, bool on);
// Subskrypcja rolety: wszystkie atrybuty klastra WindowCovering na endpoincie (pozycja, stan ruchu, FeatureMap).
esp_err_t matter_subscribe_cover(uint64_t node, uint16_t endpoint);
// Komenda rolety; percent100ths tylko dla kCoverGoToLiftPercentage (0 = otwarta, 10000 = zamknięta).
esp_err_t matter_cover_command(uint64_t node, uint16_t endpoint, CoverCommand command, uint16_t percent100ths = 0);
// Subskrypcja światła z regulacją bieli: OnOff, LevelControl (CurrentLevel), ColorControl (ColorTemperatureMireds).
esp_err_t matter_subscribe_light(uint64_t node, uint16_t endpoint, bool color = false);
// level 1-254 (zapala światło, jeśli było zgaszone) oraz temperatura w miredach (0 = bez zmiany barwy).
esp_err_t matter_set_light(uint64_t node, uint16_t endpoint, uint8_t level, uint16_t mireds);
// Sama temperatura bieli w miredach (bez zmiany jasności i bez zapalania zgaszonego światła).
esp_err_t matter_set_mireds(uint64_t node, uint16_t endpoint, uint16_t mireds);
// Kolor: odcień i nasycenie w skali Matter 0-254, potem poziom (jasność koloru).
esp_err_t matter_set_color(uint64_t node, uint16_t endpoint, uint8_t level, uint8_t hue, uint8_t saturation);
// Lokalizacja urządzenia (klaster Identify): sygnalizuje się przez `seconds` sekund.
esp_err_t matter_identify(uint64_t node, uint16_t endpoint, uint16_t seconds);

}  // namespace m2s
