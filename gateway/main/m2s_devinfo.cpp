// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_devinfo.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_read_command.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <stdio.h>
#include <string.h>

using namespace esp_matter;
using namespace esp_matter::controller;

namespace m2s {

namespace {

const char* TAG = "m2s_devinfo";
const char kNs[] = "m2s";
const char kKey[] = "devinfo";
constexpr int kMax = 48;              // jak liczba sesji CASE i zapamiętanych adresów
constexpr int kQueue = 16;            // węzły czekające na odczyt
constexpr int kWaitMs = 30 * 1000;    // odpowiedź (urządzenie właśnie nawiązało subskrypcję, więc nie śpi)
constexpr int64_t kStartDelayUs = 45 * 1000000LL;  // po starcie bramki najpierw subskrypcje (wiele sesji CASE naraz)

DevInfo* g_list = nullptr;  // PSRAM
int g_count = 0;
uint32_t g_seq = 0;
uint64_t g_queue[kQueue];
int g_queue_len = 0;
uint64_t g_done[kMax];  // węzły odczytane w tym starcie bramki
int g_done_len = 0;
SemaphoreHandle_t g_mutex = nullptr;
bool g_running = false;           // zadanie odczytów działa (pod g_mutex)
constexpr int kIdleExit = 30;     // po tylu pustych przebiegach (co 2 s, czyli ok. minuta) zadanie się kończy

// Wynik bieżącego odczytu (wypełniany w wątku Matter).
DevInfo g_cur;
uint8_t g_cur_fields = 0;
volatile int g_result = 0;  // 1 = koniec odczytu, 2 = błąd

void load() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t size = sizeof(DevInfo) * kMax;
  if (nvs_get_blob(h, kKey, g_list, &size) == ESP_OK && size % sizeof(DevInfo) == 0) g_count = size / sizeof(DevInfo);
  nvs_close(h);
  for (int i = 0; i < g_count; i++) {
    if (g_list[i].seq > g_seq) g_seq = g_list[i].seq;
    g_list[i].vendor[sizeof(g_list[i].vendor) - 1] = 0;
    g_list[i].product[sizeof(g_list[i].product) - 1] = 0;
    g_list[i].software[sizeof(g_list[i].software) - 1] = 0;
  }
}

void save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kKey, g_list, g_count * sizeof(DevInfo)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

int find(uint64_t node) {
  for (int i = 0; i < g_count; i++)
    if (g_list[i].node == node) return i;
  return -1;
}

bool done_this_boot(uint64_t node) {
  for (int i = 0; i < g_done_len; i++)
    if (g_done[i] == node) return true;
  return false;
}

// Zapis wyniku: aktualizacja wpisu albo nowy (przy komplecie usuwany najstarszy). true, gdy coś się zmieniło.
bool store(const DevInfo& d) {
  int i = find(d.node);
  if (i >= 0) {
    DevInfo& o = g_list[i];
    if (o.vendor_id == d.vendor_id && o.product_id == d.product_id && strcmp(o.vendor, d.vendor) == 0 && strcmp(o.product, d.product) == 0 &&
        strcmp(o.software, d.software) == 0)
      return false;
  } else if (g_count < kMax) {
    i = g_count++;
  } else {
    i = 0;
    for (int k = 1; k < g_count; k++)
      if (g_list[k].seq < g_list[i].seq) i = k;
  }
  g_list[i] = d;
  g_list[i].seq = ++g_seq;
  return true;
}

void copy_str(char* out, size_t size, chip::TLV::TLVReader* data) {
  chip::TLV::TLVReader r;
  r.Init(*data);
  chip::CharSpan s;
  if (r.Get(s) != CHIP_NO_ERROR) return;
  // Bez znaków sterujących; ucięcie tylko na granicy znaku UTF-8.
  size_t n = s.size() < size - 1 ? s.size() : size - 1;
  while (n > 0 && n < s.size() && (static_cast<unsigned char>(s.data()[n]) & 0xC0) == 0x80) n--;
  for (size_t k = 0; k < n; k++) {
    const char c = s.data()[k];
    out[k] = static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
  }
  out[n] = 0;
}

void on_attr(uint64_t node, const chip::app::ConcreteDataAttributePath& p, chip::TLV::TLVReader* data, const chip::app::StatusIB& status) {
  if (node != g_cur.node || p.mEndpointId != 0 || p.mClusterId != 0x0028 || data == nullptr || !status.IsSuccess()) return;
  switch (p.mAttributeId) {
    case 1: copy_str(g_cur.vendor, sizeof(g_cur.vendor), data); g_cur_fields |= 1; break;
    case 3: copy_str(g_cur.product, sizeof(g_cur.product), data); g_cur_fields |= 2; break;
    case 10: copy_str(g_cur.software, sizeof(g_cur.software), data); break;
    case 2:
    case 4: {
      chip::TLV::TLVReader r;
      r.Init(*data);
      uint16_t v = 0;
      if (r.Get(v) == CHIP_NO_ERROR) (p.mAttributeId == 2 ? g_cur.vendor_id : g_cur.product_id) = v;
      g_cur_fields |= p.mAttributeId == 2 ? 4 : 8;
      break;
    }
    default: break;
  }
}

bool read_node(uint64_t node) {
  g_cur = {};
  g_cur.node = node;
  g_cur_fields = 0;
  g_result = 0;
  {
    lock::ScopedChipStackLock lock(portMAX_DELAY);
    auto* cmd = chip::Platform::New<read_command>(
        node, static_cast<uint16_t>(0), static_cast<uint32_t>(0x0028), static_cast<uint32_t>(0xFFFFFFFF), READ_ATTRIBUTE,
        attribute_report_cb_t(on_attr), read_command::read_done_cb_t([](uint64_t n, const auto&, const auto&) {
          if (n == g_cur.node) g_result = 1;
        }),
        event_report_cb_t(), on_connect_failure_cb_t([](void*, const chip::ScopedNodeId& id, CHIP_ERROR) {
          if (id.GetNodeId() == g_cur.node) g_result = 2;
        }),
        read_command::on_error_callback([](uint64_t n, CHIP_ERROR) {
          if (n == g_cur.node) g_result = 2;
        }));
    if (cmd == nullptr || cmd->send_command() != ESP_OK) g_result = 2;
  }
  for (int t = 0; t < kWaitMs / 250 && g_result == 0; t++) vTaskDelay(pdMS_TO_TICKS(250));
  if (g_result == 0) g_cur.node = 0;  // spóźnione odpowiedzi nie nadpiszą następnego odczytu
  return g_result == 1 && (g_cur_fields & 3) != 0;
}

// Stos 8 KB jak w zadaniu zrzutu (m2s_dump): wysłanie odczytu zestawia sesję CASE w tym zadaniu, a 4 KB kończyło się przepełnieniem stosu.
// Stos musi być w pamięci wewnętrznej (CASE czyta NVS z flash), więc zadanie kończy się po minucie bez pracy i startuje ponownie przy
// następnym żądaniu (devinfo_request) - odczyty są prawie wyłącznie po starcie bramki, a 8 KB wraca na stertę.
void task(void*) {
  while (esp_timer_get_time() < kStartDelayUs) vTaskDelay(pdMS_TO_TICKS(1000));
  int idle = 0;
  for (;;) {
    uint64_t node = 0;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    if (g_queue_len > 0) {
      node = g_queue[0];
      memmove(g_queue, g_queue + 1, (g_queue_len - 1) * sizeof(g_queue[0]));
      g_queue_len--;
    } else if (idle >= kIdleExit) {
      g_running = false;  // pod blokadą: devinfo_request zobaczy to i uruchomi zadanie od nowa
      xSemaphoreGive(g_mutex);
      vTaskDelete(nullptr);
    }
    xSemaphoreGive(g_mutex);
    if (node == 0) {
      idle++;
      vTaskDelay(pdMS_TO_TICKS(2000));
      continue;
    }
    idle = 0;
    const bool ok = read_node(node);
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    bool changed = false;
    if (ok) {
      const DevInfo d = g_cur;
      changed = store(d);
      if (changed) save();
      if (g_done_len < kMax) g_done[g_done_len++] = node;
    }
    xSemaphoreGive(g_mutex);
    if (ok) {
      ESP_LOGI(TAG, "węzeł %llu: %s %s (VID 0x%04x, PID 0x%04x), fw %s%s", (unsigned long long)node, g_cur.vendor, g_cur.product, g_cur.vendor_id,
               g_cur.product_id, g_cur.software[0] ? g_cur.software : "?", changed ? "" : " (bez zmian)");
    } else {
      ESP_LOGW(TAG, "węzeł %llu: nie odczytano marki i modelu (ponowienie przy następnym połączeniu)", (unsigned long long)node);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));  // odstęp między odczytami
  }
}

// Wywoływane przy starcie albo pod g_mutex.
void start_task() {
  g_running = xTaskCreate(task, "m2s_devinfo", 8192, nullptr, 3, nullptr) == pdPASS;
  if (!g_running) ESP_LOGE(TAG, "nie uruchomiono zadania");
}

}  // namespace

void devinfo_start() {
  if (g_mutex != nullptr) return;
  g_list = static_cast<DevInfo*>(heap_caps_calloc(kMax, sizeof(DevInfo), MALLOC_CAP_SPIRAM));
  if (g_list == nullptr) return;
  g_mutex = xSemaphoreCreateMutex();
  load();
  ESP_LOGI(TAG, "zapisane opisy urządzeń: %d", g_count);
  start_task();
}

void devinfo_request(uint64_t node) {
  if (g_mutex == nullptr || node == 0) return;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  bool queued = done_this_boot(node);
  for (int i = 0; i < g_queue_len && !queued; i++) queued = g_queue[i] == node;
  if (!queued && g_queue_len < kQueue) g_queue[g_queue_len++] = node;
  if (!queued && !g_running) start_task();
  xSemaphoreGive(g_mutex);
}

bool devinfo_get(uint64_t node, DevInfo* out) {
  if (g_mutex == nullptr) return false;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const int i = find(node);
  if (i >= 0) *out = g_list[i];
  xSemaphoreGive(g_mutex);
  return i >= 0;
}

void devinfo_text(uint64_t node, char* buf, size_t size) {
  buf[0] = 0;
  DevInfo d;
  if (!devinfo_get(node, &d)) return;
  size_t n = 0;
  if (d.vendor[0]) n += snprintf(buf + n, size - n, "%s", d.vendor);
  if (d.product[0] && n < size) n += snprintf(buf + n, size - n, "%s%s", n ? " " : "", d.product);
  if (n == 0 && n < size) n += snprintf(buf, size, "VID 0x%04x, PID 0x%04x", d.vendor_id, d.product_id);
  if (d.software[0] && n < size) snprintf(buf + n, size - n, ", fw %s", d.software);
}

void devinfo_dump() {
  if (g_mutex == nullptr) {
    printf("devinfo: nie uruchomiono\n");
    return;
  }
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int i = 0; i < g_count; i++) {
    const DevInfo& d = g_list[i];
    printf("wezel %llu: %s %s, VID 0x%04x, PID 0x%04x, fw %s%s\n", (unsigned long long)d.node, d.vendor, d.product, d.vendor_id, d.product_id,
           d.software[0] ? d.software : "?", done_this_boot(d.node) ? "" : " (nieodczytane od startu)");
  }
  printf("razem: %d, w kolejce: %d\n", g_count, g_queue_len);
  xSemaphoreGive(g_mutex);
}

}  // namespace m2s
