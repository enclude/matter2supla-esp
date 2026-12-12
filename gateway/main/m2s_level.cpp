// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_level.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "m2s_matter.h"
#include "m2s_supla.h"

namespace m2s {

const uint8_t kMeasures[kMeasureCount] = {kSensorTemperature, kSensorHumidity, kSensorCo2, kSensorPm25, kMeasurePower, kMeasureVoltage, kMeasureCurrent};

const char* measure_name(int what) {
  switch (what) {
    case kSensorTemperature: return "temperatura";
    case kSensorHumidity: return "wilgotność";
    case kSensorCo2: return "CO2";
    case kSensorPm25: return "pył PM2.5";
    case kMeasurePower: return "moc czynna";
    case kMeasureVoltage: return "napięcie";
    case kMeasureCurrent: return "natężenie";
    default: return "-";
  }
}

const char* measure_unit(int what) {
  switch (what) {
    case kSensorTemperature: return "°C";
    case kSensorHumidity: return "%";
    case kSensorCo2: return "ppm";
    case kSensorPm25: return "µg/m³";
    case kMeasurePower: return "W";
    case kMeasureVoltage: return "V";
    case kMeasureCurrent: return "A";
    default: return "";
  }
}

bool measure_allowed(int channel, int what) {
  const Entry* e = registry_get(channel);
  if (!e || (e->flags & kEntryDetached)) return false;
  switch (what) {
    case kSensorTemperature: return e->kind == kKindClimate || e->kind == kKindThermo;
    case kSensorHumidity: return e->kind == kKindClimate;
    case kSensorCo2: return e->kind == kKindCo2;
    case kSensorPm25: return e->kind == kKindPm25;
    case kMeasurePower:
    case kMeasureVoltage:
    case kMeasureCurrent: return e->kind == kKindMeter;
    default: return false;
  }
}

bool measure_source(int channel) {
  for (const uint8_t w : kMeasures)
    if (measure_allowed(channel, w)) return true;
  return false;
}

void measure_format(int32_t v, int what, char* buf, size_t size) {
  const long a = labs(static_cast<long>(v));
  const char* sign = v < 0 ? "-" : "";
  if (what == kSensorCo2 || what == kSensorHumidity) snprintf(buf, size, "%ld %s", (long)((v + (v >= 0 ? 50 : -50)) / 100), measure_unit(what));
  else if (what == kMeasureCurrent) snprintf(buf, size, "%s%ld,%02ld %s", sign, a / 100, a % 100, measure_unit(what));
  else snprintf(buf, size, "%s%ld,%ld %s", sign, a / 100, (a % 100) / 10, measure_unit(what));
}

bool measure_parse(const char* text, int32_t* centi) {
  char tmp[24];
  size_t n = 0;
  for (; text[n] && n + 1 < sizeof(tmp); n++) tmp[n] = text[n] == ',' ? '.' : text[n];
  if (text[n]) return false;  // za długie
  tmp[n] = 0;
  char* end = nullptr;
  const double value = strtod(tmp, &end);
  if (end == tmp || !isfinite(value) || value < -1.0e6 || value > 1.0e6) return false;
  while (*end == ' ') end++;
  if (*end) return false;
  *centi = static_cast<int32_t>(value * 100.0 + (value >= 0 ? 0.5 : -0.5));
  return true;
}

bool level_valid(int what, uint8_t dir, int32_t level, int minutes) {
  if ((dir != kLevelAbove && dir != kLevelBelow) || minutes < 0 || minutes > kLevelMaxMinutes) return false;
  switch (what) {
    case kSensorTemperature: return level >= -10000 && level <= 100000;   // -100..1000 °C
    case kSensorHumidity: return level >= 0 && level <= 10000;            // 0..100 %
    case kSensorCo2: return level >= 0 && level <= 10000000;              // do 100 000 ppm
    case kSensorPm25: return level >= 0 && level <= 1000000;              // do 10 000 µg/m³
    case kMeasurePower: return level >= -10000000 && level <= 10000000;   // -100..100 kW (ujemna = oddawanie)
    case kMeasureVoltage: return level >= 0 && level <= 100000;           // do 1000 V
    case kMeasureCurrent: return level >= 0 && level <= 100000;           // do 1000 A
    default: return false;
  }
}

int32_t level_hysteresis(int what, int32_t level) {
  const int32_t a = level < 0 ? -level : level;
  switch (what) {
    case kSensorTemperature: return 50;
    case kSensorHumidity: return 200;
    case kSensorCo2: return 5000;
    // Licznik: ten sam typ reguły obsługuje „poniżej 5 W” (koniec prania) i „powyżej 2000 W” (przeciążenie), więc histereza rośnie z progiem.
    case kMeasurePower: return a / 20 > 100 ? a / 20 : 100;     // 5 % progu, co najmniej 1 W
    case kMeasureVoltage: return a / 100 > 100 ? a / 100 : 100;  // 1 % progu, co najmniej 1 V
    case kMeasureCurrent: return a / 20 > 5 ? a / 20 : 5;       // 5 % progu, co najmniej 0,05 A
    default: return 200;
  }
}

void level_describe(int what, uint8_t dir, int32_t level, uint8_t minutes, char* buf, size_t size) {
  char lv[32], dur[24] = "";
  measure_format(level, what, lv, sizeof(lv));
  if (minutes > 0) snprintf(dur, sizeof(dur), " przez %u min", (unsigned)minutes);
  snprintf(buf, size, "%s %s %s%s", measure_name(what), dir == kLevelAbove ? "powyżej" : "poniżej", lv, dur);
}

bool level_step(LevelState* s, bool valid, int32_t v, int what, uint8_t dir, int32_t level, uint8_t minutes, uint32_t now) {
  if (!valid) {
    if (s->state == kLevelTiming) s->state = kLevelNormal;
    return false;
  }
  const bool above = dir == kLevelAbove;
  const int32_t h = level_hysteresis(what, level);
  const bool beyond = above ? v > level : v < level;
  switch (s->state) {
    case kLevelNormal:
      if (!beyond) return false;
      if (minutes == 0) {
        s->state = kLevelFired;
        return true;
      }
      s->state = kLevelTiming;
      s->since_ms = now;
      return false;
    case kLevelTiming:
      if (!beyond) {
        s->state = kLevelNormal;
        return false;
      }
      if (now - s->since_ms < minutes * 60000u) return false;
      s->state = kLevelFired;
      return true;
    case kLevelFired:
      if (above ? v < level - h : v > level + h) s->state = kLevelNormal;
      return false;
    default:
      s->state = beyond ? kLevelFired : kLevelNormal;
      return false;
  }
}

}  // namespace m2s
