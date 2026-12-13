// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_dump.h"

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_read_command.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "m2s_board.h"
#include "m2s_supla.h"

using namespace esp_matter;
using namespace esp_matter::controller;

namespace m2s {

namespace {

const char* TAG = "m2s_dump";
constexpr size_t kCap = 128 * 1024;    // cały zrzut (PSRAM)
constexpr size_t kScratch = 16 * 1024; // jeden atrybut
constexpr size_t kReserve = 10 * 1024;  // miejsce na zakończenie JSON i listę pominiętych
constexpr int kWaitMs = 90 * 1000;     // urządzenia na baterii odpowiadają po wybudzeniu

char* g_buf = nullptr;
size_t g_len = 0;
char* g_tmp = nullptr;
size_t g_tmp_len = 0;
bool g_tmp_over = false;
char g_redacted[4096];
size_t g_redacted_len = 0;
// Atrybuty, których urządzenie nie podało: ścieżka i kod statusu Matter (np. 0x86 = UnsupportedAttribute).
char g_failed[1024];
size_t g_failed_len = 0;
bool g_first = true;
bool g_active = false;  // callbacki zapisują tylko w trakcie odczytu
SemaphoreHandle_t g_mutex = nullptr;
DumpStatus g_st = {};
uint32_t g_start_ms = 0, g_done_ms = 0;
volatile int g_result = 0;  // 1 = koniec odczytu, 2 = błąd

// Klastry z danymi sieci i poświadczeniami (jak w matter2supla-linux-device, diagnostics.py) oraz UserLabel (65): etykiety nadane
// przez użytkownika w innych aplikacjach. FixedLabel (64) zostaje: to etykiety producenta (np. strona przycisku), przydatne w opisie.
bool redacted_cluster(uint32_t c) { return c == 31 || c == 49 || c == 51 || c == 53 || c == 54 || c == 55 || c == 62 || c == 63 || c == 65; }
// Pola identyfikujące egzemplarz albo nadane przez użytkownika: NodeLabel, Location, SerialNumber, UniqueID
// (BasicInformation i BridgedDeviceBasicInformation).
bool redacted_attr(uint32_t c, uint32_t a) { return (c == 40 || c == 57) && (a == 5 || a == 6 || a == 15 || a == 18); }

void tput(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void tput(const char* fmt, ...) {
  if (g_tmp_over) return;
  const size_t room = kScratch - g_tmp_len;
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(g_tmp + g_tmp_len, room, fmt, ap);
  va_end(ap);
  if (n < 0 || static_cast<size_t>(n) >= room) g_tmp_over = true;
  else g_tmp_len += n;
}

void tput_char(char c) {
  if (g_tmp_len + 1 >= kScratch) g_tmp_over = true;
  if (g_tmp_over) return;
  g_tmp[g_tmp_len++] = c;
  g_tmp[g_tmp_len] = 0;
}

void json_string(const char* s, size_t n) {
  tput_char('"');
  for (size_t i = 0; i < n; i++) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == '"' || c == '\\') {
      tput_char('\\');
      tput_char(static_cast<char>(c));
    } else if (c < 0x20) {
      tput("\\u%04x", c);
    } else {
      tput_char(static_cast<char>(c));
    }
  }
  tput_char('"');
}

// Ciągi bajtów jak w matter-server: base64.
void json_base64(const uint8_t* d, size_t n) {
  static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  tput_char('"');
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = (d[i] << 16) | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    tput_char(k[(v >> 18) & 63]);
    tput_char(k[(v >> 12) & 63]);
    tput_char(i + 1 < n ? k[(v >> 6) & 63] : '=');
    tput_char(i + 2 < n ? k[v & 63] : '=');
  }
  tput_char('"');
}

void tlv_value(chip::TLV::TLVReader& r, int depth) {
  using namespace chip::TLV;
  switch (r.GetType()) {
    case kTLVType_SignedInteger: {
      int64_t v = 0;
      if (r.Get(v) != CHIP_NO_ERROR) v = 0;
      tput("%lld", static_cast<long long>(v));
      break;
    }
    case kTLVType_UnsignedInteger: {
      uint64_t v = 0;
      if (r.Get(v) != CHIP_NO_ERROR) v = 0;
      tput("%llu", static_cast<unsigned long long>(v));
      break;
    }
    case kTLVType_Boolean: {
      bool v = false;
      if (r.Get(v) != CHIP_NO_ERROR) v = false;
      tput("%s", v ? "true" : "false");
      break;
    }
    case kTLVType_FloatingPointNumber: {
      double v = 0;
      if (r.Get(v) == CHIP_NO_ERROR && isfinite(v)) tput("%.9g", v);
      else tput("null");
      break;
    }
    case kTLVType_UTF8String: {
      chip::CharSpan s;
      if (r.Get(s) == CHIP_NO_ERROR) json_string(s.data(), s.size());
      else tput("null");
      break;
    }
    case kTLVType_ByteString: {
      chip::ByteSpan b;
      if (r.Get(b) == CHIP_NO_ERROR) json_base64(b.data(), b.size());
      else tput("null");
      break;
    }
    case kTLVType_Structure:
    case kTLVType_Array:
    case kTLVType_List: {
      const bool obj = r.GetType() == kTLVType_Structure;
      TLVType outer;
      if (depth > 10 || r.EnterContainer(outer) != CHIP_NO_ERROR) {
        tput("null");
        break;
      }
      tput_char(obj ? '{' : '[');
      bool first = true;
      while (r.Next() == CHIP_NO_ERROR) {
        if (!first) tput_char(',');
        first = false;
        if (obj) tput("\"%lu\":", static_cast<unsigned long>(TagNumFromTag(r.GetTag())));
        tlv_value(r, depth + 1);
      }
      if (r.ExitContainer(outer) != CHIP_NO_ERROR) g_tmp_over = true;
      tput_char(obj ? '}' : ']');
      break;
    }
    default:
      tput("null");
  }
}

void note_redacted(uint16_t ep, uint32_t cl, uint32_t at) {
  char p[40];
  const int n = snprintf(p, sizeof(p), "%s\"%u/%lu/%lu\"", g_redacted_len ? "," : "", ep, static_cast<unsigned long>(cl),
                         static_cast<unsigned long>(at));
  if (n > 0 && g_redacted_len + n < sizeof(g_redacted)) {
    memcpy(g_redacted + g_redacted_len, p, n + 1);
    g_redacted_len += n;
  }
}

void note_failed(uint16_t ep, uint32_t cl, uint32_t at, unsigned status) {
  char p[56];
  const int n = snprintf(p, sizeof(p), "%s\"%u/%lu/%lu:0x%02x\"", g_failed_len ? "," : "", ep, static_cast<unsigned long>(cl),
                         static_cast<unsigned long>(at), status);
  if (n > 0 && g_failed_len + n < sizeof(g_failed)) {
    memcpy(g_failed + g_failed_len, p, n + 1);
    g_failed_len += n;
  }
}

// Kanały, które bramka utworzyła dla tego węzła, z bieżącym stanem (online, wartości, brakujące pomiary): bez tego ze zrzutu
// nie widać, co bramka z urządzeniem zrobiła. Nazw kanałów tu nie ma.
size_t gateway_block(uint64_t node, char* out, size_t size) {
  size_t len = snprintf(out, size, "  \"gateway\": {\"board\": \"%s\", \"channels\": [", m2s_board()->name);
  bool first = true;
  for (int i = 0; i < registry_count(); i++) {
    const Entry* e = registry_get(i);
    if (!e || e->node != node) continue;
    char st[200];
    entry_describe(i, st, sizeof(st));
    for (char* c = st; *c; c++)
      if (*c == '"' || *c == '\\' || static_cast<unsigned char>(*c) < 0x20) *c = ' ';
    if (len + 420 >= size) break;
    len += snprintf(out + len, size - len, "%s\n    {\"channel\": %d, \"kind\": \"%s\", \"endpoint\": %u, \"detached\": %s, \"state\": \"%s\"}",
                    first ? "" : ",", i, kind_name(e->kind), e->endpoint, (e->flags & kEntryDetached) ? "true" : "false", st);
    first = false;
  }
  len += snprintf(out + len, size - len, "%s]},\n", first ? "" : "\n  ");
  return len;
}

void note_summary(uint32_t at, chip::TLV::TLVReader* data) {
  chip::TLV::TLVReader r;
  r.Init(*data);
  if (at == 2 || at == 4) {
    uint32_t v = 0;
    if (r.Get(v) == CHIP_NO_ERROR) (at == 2 ? g_st.vendor_id : g_st.product_id) = v;
  } else if (at == 3 || at == 10) {
    chip::CharSpan s;
    if (r.Get(s) != CHIP_NO_ERROR) return;
    char* out = at == 3 ? g_st.product : g_st.software;
    const size_t size = at == 3 ? sizeof(g_st.product) : sizeof(g_st.software);
    snprintf(out, size, "%.*s", static_cast<int>(s.size()), s.data());
  }
}

void on_attr(uint64_t node, const chip::app::ConcreteDataAttributePath& p, chip::TLV::TLVReader* data, const chip::app::StatusIB& status) {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (!g_active || node != g_st.node) {  // spóźnione odpowiedzi poprzedniego odczytu
    xSemaphoreGive(g_mutex);
    return;
  }
  const uint32_t cl = p.mClusterId, at = p.mAttributeId;
  if (data == nullptr || !status.IsSuccess()) {
    g_st.errors++;
    note_failed(p.mEndpointId, cl, at, static_cast<unsigned>(status.mStatus));
  } else if (redacted_cluster(cl) || redacted_attr(cl, at)) {
    g_st.redacted++;
    note_redacted(p.mEndpointId, cl, at);
  } else {
    if (p.mEndpointId == 0 && cl == 40) note_summary(at, data);
    g_tmp_len = 0;
    g_tmp_over = false;
    g_tmp[0] = 0;
    tput("\"%u/%lu/%lu\": ", p.mEndpointId, static_cast<unsigned long>(cl), static_cast<unsigned long>(at));
    chip::TLV::TLVReader r;
    r.Init(*data);
    tlv_value(r, 0);
    if (g_tmp_over || g_len + g_tmp_len + 16 + kReserve > kCap) {
      g_st.truncated = true;
      g_st.errors++;
    } else {
      g_len += snprintf(g_buf + g_len, kCap - g_len, "%s\n      %s", g_first ? "" : ",", g_tmp);
      g_first = false;
      g_st.attributes++;
    }
  }
  xSemaphoreGive(g_mutex);
}

void dump_task(void*) {
  const uint64_t node = g_st.node;
  {
    lock::ScopedChipStackLock lock(portMAX_DELAY);
    // Wszystkie endpointy, klastry i atrybuty (ścieżka z symbolami wieloznacznymi); odpowiedź przychodzi w częściach.
    auto* cmd = chip::Platform::New<read_command>(
        node, static_cast<uint16_t>(0xFFFF), static_cast<uint32_t>(0xFFFFFFFF), static_cast<uint32_t>(0xFFFFFFFF), READ_ATTRIBUTE,
        attribute_report_cb_t(on_attr), read_command::read_done_cb_t([](uint64_t n, const auto&, const auto&) {
          if (n == g_st.node) g_result = 1;
        }),
        event_report_cb_t(), on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) {
          if (id.GetNodeId() == g_st.node) g_result = 2;
        }),
        read_command::on_error_callback([](uint64_t n, CHIP_ERROR) {
          if (n == g_st.node) g_result = 2;
        }));
    if (cmd == nullptr || cmd->send_command() != ESP_OK) g_result = 2;
  }
  for (int t = 0; t < kWaitMs / 250 && g_result == 0; t++) vTaskDelay(pdMS_TO_TICKS(250));

  static char gw[3072];  // stan kanałów czytany poza muteksem zrzutu
  gw[0] = 0;
  gateway_block(node, gw, sizeof(gw));
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  g_active = false;
  const int result = g_result;
  if (g_st.attributes == 0) {
    g_len = 0;
    g_st.state = DumpState::Error;
    snprintf(g_st.error, sizeof(g_st.error), "%s", result == 0 ? "brak odpowiedzi (urządzenie na baterii: wybudź je przyciskiem)"
                                                   : "brak połączenia z urządzeniem");
  } else {
    g_len += snprintf(g_buf + g_len, kCap - g_len,
                      "\n    },\n    \"attribute_subscriptions\": []\n   }\n  },\n  \"complete\": %s,\n  \"truncated\": %s,\n"
                      "  \"read_errors\": %lu,\n  \"read_error_paths\": [%s],\n%s  \"redacted_paths\": [%s]\n}\n",
                      result == 1 ? "true" : "false", g_st.truncated ? "true" : "false", static_cast<unsigned long>(g_st.errors),
                      g_failed, gw, g_redacted);
    g_st.state = DumpState::Done;
    if (result != 1) snprintf(g_st.error, sizeof(g_st.error), "odczyt przerwany, zrzut niepełny");
  }
  g_done_ms = esp_log_timestamp();
  g_st.took_ms = g_done_ms - g_start_ms;
  g_st.bytes = g_len;
  xSemaphoreGive(g_mutex);
  ESP_LOGI(TAG, "zrzut węzła %llu: atrybutów %lu, pominiętych %lu, błędów %lu, %u B, %lu ms%s", static_cast<unsigned long long>(node),
           static_cast<unsigned long>(g_st.attributes), static_cast<unsigned long>(g_st.redacted), static_cast<unsigned long>(g_st.errors),
           static_cast<unsigned>(g_len), static_cast<unsigned long>(g_st.took_ms), result == 1 ? "" : " (niepełny)");
  vTaskDelete(nullptr);
}

}  // namespace

bool dump_start(uint64_t node) {
  if (node == 0) return false;
  if (g_mutex == nullptr) g_mutex = xSemaphoreCreateMutex();
  if (g_buf == nullptr) g_buf = static_cast<char*>(heap_caps_malloc(kCap, MALLOC_CAP_SPIRAM));
  if (g_tmp == nullptr) g_tmp = static_cast<char*>(heap_caps_malloc(kScratch, MALLOC_CAP_SPIRAM));
  if (g_mutex == nullptr || g_buf == nullptr || g_tmp == nullptr) return false;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (g_st.state == DumpState::Running) {
    xSemaphoreGive(g_mutex);
    return false;
  }
  g_st = {};
  g_st.state = DumpState::Running;
  g_st.node = node;
  g_redacted[0] = 0;
  g_redacted_len = 0;
  g_failed[0] = 0;
  g_failed_len = 0;
  g_first = true;
  g_result = 0;
  g_start_ms = esp_log_timestamp();
  g_len = snprintf(g_buf, kCap,
                   "{\n  \"m2s_esp\": \"%s\",\n  \"redacted\": true,\n  \"data\": {\n   \"node\": {\n    \"node_id\": %llu,\n"
                   "    \"date_commissioned\": \"1970-01-01T00:00:00.000000\",\n    \"last_interview\": \"1970-01-01T00:00:00.000000\",\n"
                   "    \"interview_version\": 6,\n    \"available\": true,\n    \"is_bridge\": false,\n    \"attributes\": {",
                   esp_app_get_description()->version, static_cast<unsigned long long>(node));
  g_active = true;
  xSemaphoreGive(g_mutex);
  if (xTaskCreate(dump_task, "m2s_dump", 8192, nullptr, 4, nullptr) != pdPASS) {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_active = false;
    g_len = 0;
    g_st.state = DumpState::Error;
    snprintf(g_st.error, sizeof(g_st.error), "nie uruchomiono zadania");
    xSemaphoreGive(g_mutex);
    return false;
  }
  return true;
}

void dump_status(DumpStatus* out) {
  if (g_mutex == nullptr) {
    *out = {};
    return;
  }
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  *out = g_st;
  if (g_st.state == DumpState::Running) out->bytes = g_len;
  out->age_s = (g_st.state == DumpState::Done || g_st.state == DumpState::Error) ? (esp_log_timestamp() - g_done_ms) / 1000 : 0;
  xSemaphoreGive(g_mutex);
}

size_t dump_copy(char* out, size_t max) {
  if (g_mutex == nullptr || max == 0) return 0;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  size_t n = 0;
  if (g_st.state == DumpState::Done && g_buf) {
    n = g_len < max ? g_len : max;
    memcpy(out, g_buf, n);
  }
  xSemaphoreGive(g_mutex);
  return n;
}

size_t dump_capacity() { return kCap; }

}  // namespace m2s
