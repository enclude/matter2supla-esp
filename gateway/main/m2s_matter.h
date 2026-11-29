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
};

// Temperatura w °C, wilgotność w %, CO2 w ppm, PM2.5 w ug/m3.
enum SensorValue { kSensorTemperature = 1, kSensorHumidity = 2, kSensorCo2 = 3, kSensorPm25 = 4, kSensorBool = 5, kSensorBattery = 6 };  // bateria: procent 0-100

enum LightValue { kLightLevel = 1, kLightMireds = 2, kLightHue = 3, kLightSaturation = 4, kLightColorMode = 5 };

// Jednostki jak w specyfikacji Matter: mV, mA, mW, mWh.
enum MeterValue { kMeterVoltage = 1, kMeterCurrent = 2, kMeterPower = 3, kMeterEnergy = 4 };

void matter_set_callbacks(const MatterCallbacks& callbacks);
esp_err_t matter_subscribe_onoff(uint64_t node, uint16_t endpoint);
// Subskrypcja pomiarów (klastry 0x0090 i 0x0091) na danym endpoincie.
esp_err_t matter_subscribe_meter(uint64_t node, uint16_t endpoint);
// Jedna subskrypcja pomiarów (atrybut MeasuredValue wszystkich klastrów, wszystkie endpointy węzła): temperatura, wilgotność, CO2, PM2.5.
// cluster: 0x0402 temperatura, 0x0405 wilgotność, 0x040D CO2, 0x042A PM2.5, 0x0045 BooleanState. Atrybut 0, wszystkie endpointy węzła.
// (Wildcard klastra z konkretnym atrybutem jest wg specyfikacji nieprawidłowy; urządzenia odpowiadają InvalidAction.)
esp_err_t matter_subscribe_sensor_cluster(uint64_t node, uint32_t cluster);
// Poziom baterii (PowerSource, BatPercentRemaining) wszystkich endpointów węzła; osobna subskrypcja, wołać z przerwą po matter_subscribe_sensors.
esp_err_t matter_subscribe_battery(uint64_t node);
esp_err_t matter_set_onoff(uint64_t node, uint16_t endpoint, bool on);
// Subskrypcja światła z regulacją bieli: OnOff, LevelControl (CurrentLevel), ColorControl (ColorTemperatureMireds).
esp_err_t matter_subscribe_light(uint64_t node, uint16_t endpoint, bool color = false);
// level 1-254 (zapala światło, jeśli było zgaszone) oraz temperatura w miredach (0 = bez zmiany barwy).
esp_err_t matter_set_light(uint64_t node, uint16_t endpoint, uint8_t level, uint16_t mireds);
// Kolor: odcień i nasycenie w skali Matter 0-254, potem poziom (jasność koloru).
esp_err_t matter_set_color(uint64_t node, uint16_t endpoint, uint8_t level, uint8_t hue, uint8_t saturation);

}  // namespace m2s
