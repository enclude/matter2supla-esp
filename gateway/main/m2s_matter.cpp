// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_matter.h"

#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_cluster_command.h>
#include <esp_matter_controller_subscribe_command.h>
#include <esp_matter_controller_write_command.h>
#include <esp_timer.h>

using namespace esp_matter::controller;

namespace m2s {

static const char* TAG = "m2s_matter";
static MatterCallbacks g_callbacks = {};
constexpr uint32_t kClusterOnOff = 0x0006;
constexpr uint32_t kAttrOnOff = 0x0000;
constexpr uint32_t kCmdOff = 0x00;
constexpr uint32_t kCmdOn = 0x01;
constexpr uint32_t kClusterPower = 0x0090;
constexpr uint32_t kClusterEnergy = 0x0091;
constexpr uint32_t kAnyAttribute = 0xFFFFFFFF;
constexpr uint32_t kClusterLevel = 0x0008;
constexpr uint32_t kAttrCurrentLevel = 0x0000;
constexpr uint32_t kCmdMoveToLevelWithOnOff = 0x04;
constexpr uint32_t kClusterColor = 0x0300;
constexpr uint32_t kAttrColorTempMireds = 0x0007;
constexpr uint32_t kCmdMoveToColorTemperature = 0x0A;
constexpr uint32_t kCmdMoveToHueAndSaturation = 0x06;
constexpr uint32_t kAttrCurrentHue = 0x0000;
constexpr uint32_t kAttrCurrentSaturation = 0x0001;
constexpr uint32_t kAttrColorMode = 0x0008;
constexpr uint32_t kClusterIdentify = 0x0003;
constexpr uint32_t kCmdIdentify = 0x00;

// Żądania subskrypcji gniazdek z licznikiem, które czekają na połączenie z węzłem. Bez tego ponawianie co 30 s (Thread składa się
// po starcie 70-100 s) ustawiało w kolejce kilka kompletów naraz i gniazdko dostawało zduplikowane subskrypcje na dwóch sesjach.
constexpr int64_t kMeterPendingTimeoutUs = 120 * 1000000LL;
struct MeterPending {
  uint64_t node;
  int64_t since_us;
};
static MeterPending g_meter_pending[16] = {};

// Zwraca false, gdy żądanie dla tego węzła jeszcze trwa. Wywoływane z blokadą stosu Matter.
static bool MeterPendingBegin(uint64_t node) {
  const int64_t now = esp_timer_get_time();
  MeterPending* slot = nullptr;
  for (auto& p : g_meter_pending) {
    if (p.node == node) {
      if (now - p.since_us < kMeterPendingTimeoutUs) return false;
      slot = &p;
      break;
    }
    if (p.node == 0 && slot == nullptr) slot = &p;
  }
  if (slot != nullptr) *slot = {node, now};
  return true;  // brak miejsca w tablicy: wysyłamy bez blokady, jak dawniej
}

static void MeterPendingEnd(uint64_t node) {
  for (auto& p : g_meter_pending)
    if (p.node == node) p = {};
}

static void ReportOnline(uint64_t node, bool online) {
  MeterPendingEnd(node);  // każda odpowiedź (nawiązanie, zakończenie, błąd połączenia) kończy oczekiwanie
  if (g_callbacks.on_online) g_callbacks.on_online(node, online);
}

void matter_set_callbacks(const MatterCallbacks& callbacks) {
  g_callbacks = callbacks;
}

esp_err_t matter_subscribe_onoff(uint64_t node, uint16_t endpoint) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  attribute_report_cb_t on_attr = [](uint64_t n, const chip::app::ConcreteDataAttributePath& path,
                                     chip::TLV::TLVReader* data, const chip::app::StatusIB& status) {
    if (data == nullptr || !status.IsSuccess()) return;
    if (path.mClusterId != kClusterOnOff || path.mAttributeId != kAttrOnOff) return;
    bool value = false;
    if (data->Get(value) == CHIP_NO_ERROR && g_callbacks.on_onoff) {
      g_callbacks.on_onoff(n, path.mEndpointId, value);
    }
  };
  auto* cmd = chip::Platform::New<subscribe_command>(
      node, endpoint, kClusterOnOff, kAttrOnOff, SUBSCRIBE_ATTRIBUTE,
      /*min_interval=*/static_cast<uint16_t>(0), /*max_interval=*/static_cast<uint16_t>(60),
      /*auto_resubscribe=*/true, on_attr, /*event_cb=*/event_report_cb_t(),
      /*established=*/+[](uint64_t n, uint32_t) { ReportOnline(n, true); },
      /*terminated=*/+[](uint64_t n, uint32_t) { ReportOnline(n, false); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { ReportOnline(id.GetNodeId(), false); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr) return ESP_ERR_NO_MEM;
  esp_err_t err = cmd->send_command();
  if (err != ESP_OK) ESP_LOGW(TAG, "subskrypcja węzła 0x%llx: %s", (unsigned long long)node, esp_err_to_name(err));
  return err;
}

static void OnMeterAttr(uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                        const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || !g_callbacks.on_meter) return;
  int64_t value = 0;
  if (path.mClusterId == kClusterPower) {
    int what = 0;
    switch (path.mAttributeId) {
      case 0x0004:  // Voltage
      case 0x000B:  // RMSVoltage
        what = kMeterVoltage;
        break;
      case 0x0005:  // ActiveCurrent
      case 0x000C:  // RMSCurrent
        what = kMeterCurrent;
        break;
      case 0x0008:  // ActivePower
        what = kMeterPower;
        break;
      default:
        return;
    }
    // Atrybut może mieć wartość null (brak pomiaru): wtedy Get() zwraca błąd i nic nie przekazujemy.
    if (data->Get(value) == CHIP_NO_ERROR) g_callbacks.on_meter(n, path.mEndpointId, what, value);
  } else if (path.mClusterId == kClusterEnergy && (path.mAttributeId == 0x0001 || path.mAttributeId == 0x0002)) {
    // CumulativeEnergyImported: struktura EnergyMeasurementStruct, pole 0 = energia w mWh (pole 4 to EndSystime, nie energia).
    // CumulativeEnergyExported (0x0002) bierzemy tylko od węzła, który nie podał energii pobranej: gniazdko SONOFF „Smart Plug”
    // (VID 4897, PID 219) zgłasza zużycie wyłącznie jako energię oddaną (FeatureMap bez ImportedEnergy, zrzut z 12.12.2026).
    static uint64_t imported[32];  // węzły z energią pobraną (tylko wątek Matter)
    static int imported_count = 0;
    bool has_imported = false;
    for (int i = 0; i < imported_count; i++) has_imported |= imported[i] == n;
    if (path.mAttributeId == 0x0002 && has_imported) return;
    if (data->GetType() != chip::TLV::kTLVType_Structure) return;
    if (path.mAttributeId == 0x0001 && !has_imported && imported_count < 32) imported[imported_count++] = n;
    chip::TLV::TLVReader inner;
    if (data->OpenContainer(inner) != CHIP_NO_ERROR) return;
    while (inner.Next() == CHIP_NO_ERROR) {
      if (inner.GetTag() == chip::TLV::ContextTag(0) && inner.Get(value) == CHIP_NO_ERROR) {
        g_callbacks.on_meter(n, path.mEndpointId, kMeterEnergy, value);
        break;
      }
    }
  }
}

// Gniazdko z licznikiem: jedna subskrypcja z trzema ścieżkami (OnOff na wszystkich endpointach, pomiary mocy i energii na endpoincie
// licznika). Urządzenia dopuszczają niewiele subskrypcji na fabric (specyfikacja gwarantuje 3); osobne subskrypcje przekaźnika, mocy
// i energii na GRILLPLATS zrywały się albo nie dochodziły wcale, a licznik pokazywał same zera.
esp_err_t matter_subscribe_meter(uint64_t node, uint16_t endpoint) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  if (!MeterPendingBegin(node)) return ESP_OK;  // poprzednie żądanie jeszcze czeka na połączenie
  chip::Platform::ScopedMemoryBufferWithSize<chip::app::AttributePathParams> attrs;
  chip::Platform::ScopedMemoryBufferWithSize<chip::app::EventPathParams> events;
  attrs.Alloc(3);
  if (!attrs.Get()) {
    MeterPendingEnd(node);
    return ESP_ERR_NO_MEM;
  }
  attrs[0] = chip::app::AttributePathParams(chip::kInvalidEndpointId, kClusterOnOff, kAttrOnOff);  // kInvalidEndpointId = każdy endpoint
  attrs[1] = chip::app::AttributePathParams(endpoint, kClusterPower);
  attrs[2] = chip::app::AttributePathParams(endpoint, kClusterEnergy);
  attribute_report_cb_t on_attr = [](uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                                     const chip::app::StatusIB& status) {
    if (path.mClusterId == kClusterOnOff) {
      bool on = false;
      if (data != nullptr && status.IsSuccess() && path.mAttributeId == kAttrOnOff && data->Get(on) == CHIP_NO_ERROR && g_callbacks.on_onoff)
        g_callbacks.on_onoff(n, path.mEndpointId, on);
      return;
    }
    OnMeterAttr(n, path, data, status);
  };
  auto* cmd = chip::Platform::New<subscribe_command>(
      node, std::move(attrs), std::move(events), /*min_interval=*/static_cast<uint16_t>(1), /*max_interval=*/static_cast<uint16_t>(60),
      /*auto_resubscribe=*/true, on_attr, /*event_cb=*/event_report_cb_t(),
      /*established=*/+[](uint64_t n, uint32_t) { ReportOnline(n, true); },
      /*terminated=*/+[](uint64_t n, uint32_t) { ReportOnline(n, false); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { ReportOnline(id.GetNodeId(), false); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr) {
    MeterPendingEnd(node);
    return ESP_ERR_NO_MEM;
  }
  esp_err_t err = cmd->send_command();
  if (err != ESP_OK) MeterPendingEnd(node);
  return err;
}

static void OnLightAttr(uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                        const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || !g_callbacks.on_light) return;
  if (path.mClusterId == kClusterOnOff && path.mAttributeId == kAttrOnOff) {
    bool on = false;
    if (data->Get(on) == CHIP_NO_ERROR && g_callbacks.on_onoff) g_callbacks.on_onoff(n, path.mEndpointId, on);
    return;
  }
  uint64_t value = 0;
  if (data->Get(value) != CHIP_NO_ERROR) {
    // Atrybut null: po odcięciu zasilania żarówka bywa bez zapamiętanego poziomu. Przyjmujemy pełną jasność, żeby kanał ruszył.
    if (path.mClusterId == kClusterLevel && path.mAttributeId == kAttrCurrentLevel) g_callbacks.on_light(n, path.mEndpointId, kLightLevel, 254);
    return;
  }
  if (path.mClusterId == kClusterLevel && path.mAttributeId == kAttrCurrentLevel) {
    g_callbacks.on_light(n, path.mEndpointId, kLightLevel, static_cast<int64_t>(value));
  } else if (path.mClusterId == kClusterColor && path.mAttributeId == kAttrColorTempMireds) {
    g_callbacks.on_light(n, path.mEndpointId, kLightMireds, static_cast<int64_t>(value));
  } else if (path.mClusterId == kClusterColor && path.mAttributeId == kAttrCurrentHue) {
    g_callbacks.on_light(n, path.mEndpointId, kLightHue, static_cast<int64_t>(value));
  } else if (path.mClusterId == kClusterColor && path.mAttributeId == kAttrCurrentSaturation) {
    g_callbacks.on_light(n, path.mEndpointId, kLightSaturation, static_cast<int64_t>(value));
  } else if (path.mClusterId == kClusterColor && path.mAttributeId == kAttrColorMode) {
    g_callbacks.on_light(n, path.mEndpointId, kLightColorMode, static_cast<int64_t>(value));
  }
}

static esp_err_t SubscribeAttribute(uint64_t node, uint16_t endpoint, uint32_t cluster, uint32_t attribute) {
  auto* cmd = chip::Platform::New<subscribe_command>(
      node, endpoint, cluster, attribute, SUBSCRIBE_ATTRIBUTE,
      /*min_interval=*/static_cast<uint16_t>(0), /*max_interval=*/static_cast<uint16_t>(60),
      /*auto_resubscribe=*/true, attribute_report_cb_t(OnLightAttr), /*event_cb=*/event_report_cb_t(),
      /*established=*/+[](uint64_t n, uint32_t) { ReportOnline(n, true); },
      /*terminated=*/+[](uint64_t n, uint32_t) { ReportOnline(n, false); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { ReportOnline(id.GetNodeId(), false); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr) return ESP_ERR_NO_MEM;
  return cmd->send_command();
}

// Liczba całkowita z TLV niezależnie od tego, czy atrybut jest ze znakiem (temperatura) czy bez (wilgotność, bateria).
static bool GetInteger(chip::TLV::TLVReader* data, int64_t& out) {
  if (data->GetType() == chip::TLV::kTLVType_UnsignedInteger) {
    uint64_t u = 0;
    if (data->Get(u) != CHIP_NO_ERROR) return false;
    out = static_cast<int64_t>(u);
    return true;
  }
  return data->Get(out) == CHIP_NO_ERROR;
}

static void OnSensorAttr(uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                         const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || !g_callbacks.on_sensor || path.mAttributeId != 0) return;
  int what = 0;
  double scale = 1.0;
  bool is_float = false;
  switch (path.mClusterId) {
    case 0x0402: what = kSensorTemperature; scale = 0.01; break;  // int16, 0,01 °C
    case 0x0405: what = kSensorHumidity; scale = 0.01; break;     // uint16, 0,01 %
    case 0x040D: what = kSensorCo2; is_float = true; break;       // float, ppm
    case 0x042A: what = kSensorPm25; is_float = true; break;      // float, ug/m3
    case 0x0406: {                                                // OccupancySensing: bit 0 = obecność/ruch
      uint64_t bits = 0;
      if (data->Get(bits) == CHIP_NO_ERROR) g_callbacks.on_sensor(n, path.mEndpointId, kSensorOccupancy, (bits & 1) ? 1.0 : 0.0, true);
      return;
    }
    case 0x0045: {                                                // BooleanState: true = wykryto (zalanie) lub zamknięte (kontaktron)
      bool b = false;
      if (data->Get(b) == CHIP_NO_ERROR) g_callbacks.on_sensor(n, path.mEndpointId, kSensorBool, b ? 1.0 : 0.0, true);
      return;
    }
    default: return;
  }
  double value = 0;
  bool ok;
  if (is_float) {
    float f = 0;
    ok = data->Get(f) == CHIP_NO_ERROR && f == f;  // NaN = brak pomiaru
    value = f;
  } else {
    int64_t raw = 0;
    ok = GetInteger(data, raw);  // null (np. czujnik jeszcze nie zmierzył) -> Get zwraca błąd
    value = raw * scale;
  }
  g_callbacks.on_sensor(n, path.mEndpointId, what, value, ok);
}

static void OnBatteryAttr(uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                          const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || !g_callbacks.on_sensor || path.mClusterId != 0x002F || path.mAttributeId != 0x000C) return;
  int64_t half_percent = 0;  // 0-200 w połówkach procenta, null = nieznany
  const bool ok = GetInteger(data, half_percent) && half_percent >= 0 && half_percent <= 200;
  g_callbacks.on_sensor(n, path.mEndpointId, kSensorBattery, ok ? half_percent / 2.0 : 0.0, ok);
}

// Bez automatycznego ponawiania: urządzenie zasilane z sieci nie ma klastra PowerSource i odpowiada InvalidAction. Po utracie węzła pętla
// subskrypcji w m2s_supla.cpp ponawia ją razem z pozostałymi.
static void OnNodeAttr(uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data, const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess()) return;
  if (path.mClusterId == 0x002F) {
    OnBatteryAttr(n, path, data, status);
  } else if (path.mClusterId == kClusterOnOff && path.mAttributeId == kAttrOnOff) {
    bool on = false;
    if (data->Get(on) == CHIP_NO_ERROR && g_callbacks.on_onoff) g_callbacks.on_onoff(n, path.mEndpointId, on);
  } else if (path.mClusterId == kClusterPower || path.mClusterId == kClusterEnergy) {
    OnMeterAttr(n, path, data, status);  // węzeł z czujnikiem i licznikiem jednocześnie
  } else {
    OnSensorAttr(n, path, data, status);
  }
}

esp_err_t matter_subscribe_node(uint64_t node) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  auto* cmd = chip::Platform::New<subscribe_command>(
      node, static_cast<uint16_t>(0xFFFF), kAnyAttribute, kAnyAttribute, SUBSCRIBE_ATTRIBUTE,
      /*min_interval=*/static_cast<uint16_t>(1), /*max_interval=*/static_cast<uint16_t>(300),
      /*auto_resubscribe=*/true, attribute_report_cb_t(OnNodeAttr), /*event_cb=*/event_report_cb_t(),
      /*established=*/+[](uint64_t n, uint32_t) { ReportOnline(n, true); },
      /*terminated=*/+[](uint64_t n, uint32_t) { ReportOnline(n, false); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { ReportOnline(id.GetNodeId(), false); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr) return ESP_ERR_NO_MEM;
  return cmd->send_command();
}

// ---- piloty (zdarzenia klastra Switch) -----------------------------------------------------------------------------------------
constexpr uint32_t kClusterSwitch = 0x003B;
constexpr int kMaxRemoteSubs = 8;
constexpr int64_t kPendingTimeoutUs = 120 * 1000000LL;
// Stan subskrypcji pilota. Bez automatycznego wznawiania: po zerwaniu subskrypcja kończy się, a pętla w m2s_remote.cpp zakłada nową,
// dzięki czemu każdy raport początkowy (z zaległymi zdarzeniami) da się odróżnić od bieżących naciśnięć.
struct RemoteSub {
  uint64_t node;
  bool pending, established, has_number;
  int64_t pending_since_us;
  uint64_t last_number;
};
static RemoteSub g_remote_subs[kMaxRemoteSubs] = {};

static RemoteSub* RemoteSubGet(uint64_t node, bool create) {
  for (auto& r : g_remote_subs)
    if (r.node == node) return &r;
  if (!create) return nullptr;
  for (auto& r : g_remote_subs) {
    if (r.node != 0) continue;
    r = RemoteSub{node, false, false, false, 0, 0};
    return &r;
  }
  return nullptr;
}

static void RemoteSubEnded(uint64_t node) {
  if (RemoteSub* r = RemoteSubGet(node, false)) r->pending = r->established = false;
  ReportOnline(node, false);
}

static void OnSwitchEvent(uint64_t n, const chip::app::EventHeader& header, chip::TLV::TLVReader* data, const chip::app::StatusIB* status) {
  if (data == nullptr || (status != nullptr && !status->IsSuccess()) || header.mPath.mClusterId != kClusterSwitch) return;
  RemoteSub* r = RemoteSubGet(n, false);
  if (r == nullptr) return;
  const bool repeated = r->has_number && header.mEventNumber <= r->last_number;
  if (!repeated) {
    r->has_number = true;
    r->last_number = header.mEventNumber;
  }
  uint64_t count = 0;
  if (data->GetType() == chip::TLV::kTLVType_Structure) {
    chip::TLV::TLVReader inner;
    if (data->OpenContainer(inner) == CHIP_NO_ERROR) {
      while (inner.Next() == CHIP_NO_ERROR)
        if (inner.GetTag() == chip::TLV::ContextTag(1) && inner.Get(count) != CHIP_NO_ERROR) count = 0;
    }
  }
  const char* note = !r->established ? " (zaległe, pominięte)" : (repeated ? " (powtórzone, pominięte)" : "");
  ESP_LOGI(TAG, "pilot 0x%llx ep %u: zdarzenie %u, licznik %u, nr %llu%s", (unsigned long long)n, (unsigned)header.mPath.mEndpointId,
           (unsigned)header.mPath.mEventId, (unsigned)count, (unsigned long long)header.mEventNumber, note);
  if (!r->established || repeated || !g_callbacks.on_switch) return;
  g_callbacks.on_switch(n, header.mPath.mEndpointId, static_cast<uint8_t>(header.mPath.mEventId), static_cast<uint8_t>(count > 255 ? 255 : count));
}

esp_err_t matter_subscribe_remote(uint64_t node) {
  if (node == 0) return ESP_ERR_INVALID_ARG;
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  RemoteSub* r = RemoteSubGet(node, true);
  if (r == nullptr) return ESP_ERR_NO_MEM;
  const int64_t now = esp_timer_get_time();
  if (r->established || (r->pending && now - r->pending_since_us < kPendingTimeoutUs)) return ESP_OK;
  chip::Platform::ScopedMemoryBufferWithSize<chip::app::AttributePathParams> attrs;
  chip::Platform::ScopedMemoryBufferWithSize<chip::app::EventPathParams> events;
  attrs.Alloc(1);
  events.Alloc(1);
  if (!attrs.Get() || !events.Get()) return ESP_ERR_NO_MEM;
  attrs[0] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), 0x002F, 0x000C);  // poziom baterii
  events[0] = chip::app::EventPathParams(chip::kInvalidEndpointId, kClusterSwitch, chip::kInvalidEventId, /*urgent=*/true);
  auto* cmd = chip::Platform::New<subscribe_command>(
      node, std::move(attrs), std::move(events), /*min_interval=*/static_cast<uint16_t>(0), /*max_interval=*/static_cast<uint16_t>(300),
      /*auto_resubscribe=*/false, attribute_report_cb_t(OnBatteryAttr), event_report_cb_t(OnSwitchEvent),
      /*established=*/+[](uint64_t n, uint32_t) {
        if (RemoteSub* s = RemoteSubGet(n, false)) {
          s->pending = false;
          s->established = true;
        }
        ReportOnline(n, true);
      },
      /*terminated=*/+[](uint64_t n, uint32_t) { RemoteSubEnded(n); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { RemoteSubEnded(id.GetNodeId()); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr) return ESP_ERR_NO_MEM;
  r->pending = true;
  r->pending_since_us = now;
  esp_err_t err = cmd->send_command();
  if (err != ESP_OK) r->pending = false;
  return err;
}

void matter_unsubscribe(uint64_t node) {
  if (node == 0) return;
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  if (RemoteSub* r = RemoteSubGet(node, false)) *r = RemoteSub{};
  send_shutdown_subscriptions(node);
}

esp_err_t matter_subscribe_light(uint64_t node, uint16_t endpoint, bool) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  // Jedna subskrypcja całego endpointu (wszystkie klastry i atrybuty) zamiast osobnej na każdy atrybut: kilka równoległych subskrypcji
  // do jednego węzła gubiło część raportów początkowych. OnLightAttr wybiera OnOff, poziom i barwę; zmiany zgłaszane są tylko przy zmianie.
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  return SubscribeAttribute(node, endpoint, kAnyAttribute, kAnyAttribute);
}

esp_err_t matter_set_color(uint64_t node, uint16_t endpoint, uint8_t level, uint8_t hue, uint8_t saturation) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  char json[112];
  snprintf(json, sizeof(json), "{\"0:U8\": %u, \"1:U8\": %u, \"2:U16\": 0, \"3:U8\": 1, \"4:U8\": 1}", (unsigned)hue, (unsigned)saturation);
  send_invoke_cluster_command(node, endpoint, kClusterColor, kCmdMoveToHueAndSaturation, json);
  snprintf(json, sizeof(json), "{\"0:U8\": %u, \"1:U16\": 0, \"2:U8\": 1, \"3:U8\": 1}", (unsigned)level);
  return send_invoke_cluster_command(node, endpoint, kClusterLevel, kCmdMoveToLevelWithOnOff, json);
}

esp_err_t matter_set_light(uint64_t node, uint16_t endpoint, uint8_t level, uint16_t mireds) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  char json[96];
  // OptionsMask/OptionsOverride = 1: wykonaj polecenie także przy zgaszonym świetle (wymagane przez żarówki IKEA).
  if (mireds != 0) {
    snprintf(json, sizeof(json), "{\"0:U16\": %u, \"1:U16\": 0, \"2:U8\": 1, \"3:U8\": 1}", (unsigned)mireds);
    send_invoke_cluster_command(node, endpoint, kClusterColor, kCmdMoveToColorTemperature, json);
  }
  snprintf(json, sizeof(json), "{\"0:U8\": %u, \"1:U16\": 0, \"2:U8\": 1, \"3:U8\": 1}", (unsigned)level);
  return send_invoke_cluster_command(node, endpoint, kClusterLevel, kCmdMoveToLevelWithOnOff, json);
}

esp_err_t matter_set_mireds(uint64_t node, uint16_t endpoint, uint16_t mireds) {
  if (node == 0 || mireds == 0) return ESP_ERR_INVALID_ARG;
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  char json[96];
  snprintf(json, sizeof(json), "{\"0:U16\": %u, \"1:U16\": 0, \"2:U8\": 1, \"3:U8\": 1}", (unsigned)mireds);
  return send_invoke_cluster_command(node, endpoint, kClusterColor, kCmdMoveToColorTemperature, json);
}

esp_err_t matter_set_onoff(uint64_t node, uint16_t endpoint, bool on) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  return send_invoke_cluster_command(node, endpoint, kClusterOnOff, on ? kCmdOn : kCmdOff, nullptr);
}

// ---- rolety (klaster WindowCovering 0x0102) -------------------------------------------------------------------------------
constexpr uint32_t kClusterCover = 0x0102;
constexpr uint32_t kAttrCoverLiftPercentage = 0x0008;     // CurrentPositionLiftPercentage, percent (nullable)
constexpr uint32_t kAttrCoverOperational = 0x000A;        // OperationalStatus, bitmap8
constexpr uint32_t kAttrCoverLiftPercent100ths = 0x000E;  // CurrentPositionLiftPercent100ths, percent100ths (nullable)
constexpr uint32_t kAttrCoverConfigStatus = 0x0007;       // ConfigStatus, bitmap8 (bit 0 = Operational; zgaszony w trakcie kalibracji)
constexpr uint32_t kAttrCoverMode = 0x0017;               // Mode, bitmap8 (bit 1 = CalibrationMode)
constexpr uint32_t kAttrFeatureMap = 0xFFFC;

static void OnCoverAttr(uint64_t n, const chip::app::ConcreteDataAttributePath& path, chip::TLV::TLVReader* data,
                        const chip::app::StatusIB& status) {
  if (data == nullptr || !status.IsSuccess() || !g_callbacks.on_cover || path.mClusterId != kClusterCover) return;
  int what = 0;
  switch (path.mAttributeId) {
    case kAttrCoverLiftPercent100ths: what = kCoverPosition100ths; break;
    case kAttrCoverLiftPercentage: what = kCoverPositionPercent; break;
    case kAttrCoverOperational: what = kCoverOperational; break;
    case kAttrFeatureMap: what = kCoverFeatures; break;
    case kAttrCoverConfigStatus: what = kCoverConfigStatus; break;
    case kAttrCoverMode: what = kCoverMode; break;
    default: return;
  }
  if (data->GetType() == chip::TLV::kTLVType_Null) {  // pozycja nieznana (np. roleta nieskalibrowana)
    if (what == kCoverPosition100ths || what == kCoverPositionPercent) g_callbacks.on_cover(n, path.mEndpointId, what, -1);
    return;
  }
  uint32_t value = 0;
  if (data->Get(value) != CHIP_NO_ERROR) return;
  if (what == kCoverPositionPercent) value = value > 100 ? 10000 : value * 100;
  if (what == kCoverPosition100ths && value > 10000) value = 10000;
  g_callbacks.on_cover(n, path.mEndpointId, what, static_cast<int32_t>(value));
}

esp_err_t matter_subscribe_cover(uint64_t node, uint16_t endpoint) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  // Cały klaster na endpoincie: raport początkowy niesie też FeatureMap (czy roleta zna swoją pozycję), dalej przychodzą tylko zmiany.
  auto* cmd = chip::Platform::New<subscribe_command>(
      node, endpoint, kClusterCover, kAnyAttribute, SUBSCRIBE_ATTRIBUTE,
      /*min_interval=*/static_cast<uint16_t>(0), /*max_interval=*/static_cast<uint16_t>(60),
      /*auto_resubscribe=*/true, attribute_report_cb_t(OnCoverAttr), /*event_cb=*/event_report_cb_t(),
      /*established=*/+[](uint64_t n, uint32_t) { ReportOnline(n, true); },
      /*terminated=*/+[](uint64_t n, uint32_t) { ReportOnline(n, false); },
      on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) { ReportOnline(id.GetNodeId(), false); }),
      /*keep_subscription=*/true);
  if (cmd == nullptr) return ESP_ERR_NO_MEM;
  esp_err_t err = cmd->send_command();
  if (err != ESP_OK) ESP_LOGW(TAG, "subskrypcja rolety 0x%llx: %s", (unsigned long long)node, esp_err_to_name(err));
  return err;
}

esp_err_t matter_cover_command(uint64_t node, uint16_t endpoint, CoverCommand command, uint16_t percent100ths) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  if (command == kCoverGoToLiftPercentage) {
    char json[32];
    snprintf(json, sizeof(json), "{\"0:U16\": %u}", (unsigned)(percent100ths > 10000 ? 10000 : percent100ths));
    return send_invoke_cluster_command(node, endpoint, kClusterCover, static_cast<uint32_t>(command), json);
  }
  return send_invoke_cluster_command(node, endpoint, kClusterCover, static_cast<uint32_t>(command), nullptr);
}

// Identify (klaster 0x0003, komenda 0): urządzenie miga/sygnalizuje się przez podaną liczbę sekund.
esp_err_t matter_identify(uint64_t node, uint16_t endpoint, uint16_t seconds) {
  if (node == 0) return ESP_ERR_INVALID_ARG;  // kanał odłączony (wolny)
  esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
  char json[32];
  snprintf(json, sizeof(json), "{\"0:U16\": %u}", (unsigned)seconds);
  return send_invoke_cluster_command(node, endpoint, kClusterIdentify, kCmdIdentify, json);
}

}  // namespace m2s
