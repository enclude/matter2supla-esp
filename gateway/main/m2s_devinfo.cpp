// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_devinfo.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_cluster_command.h>
#include <esp_matter_controller_read_command.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <mbedtls/sha256.h>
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
const char kKeyOta[] = "devota";  // DevOta: osobny klucz, żeby rekord DevInfo (i edytor kopii) zostały bez zmian
const char kKeyDac[] = "devdac";  // DevDac: odciski egzemplarzy (rozpoznanie urządzenia sparowanego ponownie)
constexpr int kMax = 48;              // jak liczba sesji CASE i zapamiętanych adresów
constexpr int kQueue = 16;            // węzły czekające na odczyt
constexpr int kWaitMs = 30 * 1000;    // odpowiedź (urządzenie właśnie nawiązało subskrypcję, więc nie śpi)
constexpr int64_t kStartDelayUs = 45 * 1000000LL;  // po starcie bramki najpierw subskrypcje (wiele sesji CASE naraz)

DevInfo* g_list = nullptr;  // PSRAM
int g_count = 0;
DevOta* g_ota = nullptr;  // PSRAM
int g_ota_count = 0;
DevDac* g_dac = nullptr;  // PSRAM
int g_dac_count = 0;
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
DevOta g_cur_ota;
uint32_t g_cur_icd_features = 0;
int g_cur_icd_mode = -1;  // OperatingMode ICD Management: 0 SIT, 1 LIT, -1 nie odczytano
volatile int g_result = 0;  // 1 = koniec odczytu, 2 = błąd

int find(uint64_t node);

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
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size = sizeof(DevOta) * kMax;
  if (nvs_get_blob(h, kKeyOta, g_ota, &size) == ESP_OK && size % sizeof(DevOta) == 0) g_ota_count = size / sizeof(DevOta);
  size = sizeof(DevDac) * kMax;
  if (nvs_get_blob(h, kKeyDac, g_dac, &size) == ESP_OK && size % sizeof(DevDac) == 0) g_dac_count = size / sizeof(DevDac);
  nvs_close(h);
}

void save_dac() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  const esp_err_t err = g_dac_count > 0 ? nvs_set_blob(h, kKeyDac, g_dac, g_dac_count * sizeof(DevDac)) : nvs_erase_key(h, kKeyDac);
  if (err == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

int find_dac(uint64_t node) {
  for (int i = 0; i < g_dac_count; i++)
    if (g_dac[i].node == node) return i;
  return -1;
}

void save_ota() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kKeyOta, g_ota, g_ota_count * sizeof(DevOta)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

int find_ota(uint64_t node) {
  for (int i = 0; i < g_ota_count; i++)
    if (g_ota[i].node == node) return i;
  return -1;
}

// Zapis danych OTA węzła; true, gdy coś się zmieniło. Lista klastrów, która tym razem nie przyszła, zostaje z poprzedniego odczytu.
bool store_ota(DevOta d) {
  int i = find_ota(d.node);
  if (i >= 0 && !(d.flags & kDevOtaServerList) && (g_ota[i].flags & kDevOtaServerList))
    d.flags |= g_ota[i].flags & (kDevOtaServerList | kDevOtaRequestor | kDevOtaIcd | kDevOtaLit);
  if (i >= 0 && !(d.flags & kDevOtaVersion) && (g_ota[i].flags & kDevOtaVersion)) {
    d.flags |= kDevOtaVersion;
    d.version = g_ota[i].version;
  }
  if (i >= 0) {
    if (memcmp(&g_ota[i], &d, sizeof(d)) == 0) return false;
  } else if (g_ota_count < kMax) {
    i = g_ota_count++;
  } else {
    // Komplet: wypada wpis węzła, którego nie ma już na liście opisów (albo pierwszy).
    i = 0;
    for (int k = 0; k < g_ota_count; k++)
      if (find(g_ota[k].node) < 0) {
        i = k;
        break;
      }
  }
  g_ota[i] = d;
  return true;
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

// Lista klastrów endpointu 0 (Descriptor.ServerList): OTA Requestor i ICD Management.
void on_server_list(chip::TLV::TLVReader* data) {
  if (data->GetType() != chip::TLV::kTLVType_Array) return;
  chip::TLV::TLVReader inner;
  if (data->OpenContainer(inner) != CHIP_NO_ERROR) return;
  g_cur_ota.flags |= kDevOtaServerList;
  while (inner.Next() == CHIP_NO_ERROR) {
    uint32_t cluster = 0;
    if (inner.Get(cluster) != CHIP_NO_ERROR) continue;
    if (cluster == 0x002A) g_cur_ota.flags |= kDevOtaRequestor;
    if (cluster == 0x0046) g_cur_ota.flags |= kDevOtaIcd;
  }
}

void on_attr(uint64_t node, const chip::app::ConcreteDataAttributePath& p, chip::TLV::TLVReader* data, const chip::app::StatusIB& status) {
  if (node != g_cur.node || p.mEndpointId != 0 || data == nullptr || !status.IsSuccess()) return;
  if (p.mClusterId == 0x001D && p.mAttributeId == 0x0001) {
    on_server_list(data);
    return;
  }
  if (p.mClusterId == 0x0046) {
    uint32_t v = 0;
    if (data->Get(v) != CHIP_NO_ERROR) return;
    if (p.mAttributeId == 0xFFFC) g_cur_icd_features = v;
    if (p.mAttributeId == 0x0007) g_cur_icd_mode = static_cast<int>(v);
    return;
  }
  if (p.mClusterId != 0x0028) return;
  switch (p.mAttributeId) {
    case 1: copy_str(g_cur.vendor, sizeof(g_cur.vendor), data); g_cur_fields |= 1; break;
    case 3: copy_str(g_cur.product, sizeof(g_cur.product), data); g_cur_fields |= 2; break;
    case 10: copy_str(g_cur.software, sizeof(g_cur.software), data); break;
    case 9: {
      uint32_t v = 0;
      if (data->Get(v) == CHIP_NO_ERROR) {
        g_cur_ota.version = v;
        g_cur_ota.flags |= kDevOtaVersion;
      }
      break;
    }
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
  g_cur_ota = {};
  g_cur_ota.node = node;
  g_cur_icd_features = 0;
  g_cur_icd_mode = -1;
  g_result = 0;
  {
    lock::ScopedChipStackLock lock(portMAX_DELAY);
    // Jeden odczyt, cztery ścieżki na endpoincie 0: cały BasicInformation, ServerList z Descriptor, FeatureMap i OperatingMode klastra
    // ICD Management. Urządzenie bez ICD Management odpowiada na dwie ostatnie statusem błędu ścieżki, a reszta odczytu przechodzi.
    chip::Platform::ScopedMemoryBufferWithSize<chip::app::AttributePathParams> attrs;
    chip::Platform::ScopedMemoryBufferWithSize<chip::app::EventPathParams> events;
    attrs.Alloc(4);
    if (!attrs.Get()) return false;
    attrs[0] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), 0x0028);
    attrs[1] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), 0x001D, 0x0001);
    attrs[2] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), 0x0046, 0xFFFC);
    attrs[3] = chip::app::AttributePathParams(static_cast<chip::EndpointId>(0), 0x0046, 0x0007);
    auto* cmd = chip::Platform::New<read_command>(
        node, std::move(attrs), std::move(events),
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

// ---- odcisk egzemplarza (DAC) ----------------------------------------------------------------------------------------------
// CertificateChainRequest (klaster Operational Credentials 0x003E, polecenie 0x02, CertificateType 1 = DAC) nie wymaga trybu parowania
// (fail-safe), więc działa także na urządzeniach sparowanych dawno temu. Odpowiedź CertificateChainResponse: pole 0 = certyfikat DER.
// Jedno pobranie naraz: wołają je zadanie odczytów i parowanie (m2s_pair), wynik w zmiennych poniżej.
constexpr uint32_t kClusterOpCreds = 0x003E;
constexpr uint32_t kCmdCertChainRequest = 0x02;
SemaphoreHandle_t g_fetch_mutex = nullptr;
volatile uint32_t g_fetch_gen = 0;
volatile int g_fetch_result = 0;  // 0 w toku, 1 odcisk w g_fetch_fp, 2 błąd
uint8_t g_fetch_fp[8];

// Wątek Matter: odpowiedź na CertificateChainRequest.
void on_cert_chain(uint32_t gen, const chip::app::StatusIB& st, chip::TLV::TLVReader* data) {
  if (gen != g_fetch_gen) return;
  if (!st.IsSuccess() || data == nullptr || data->GetType() != chip::TLV::kTLVType_Structure) {
    g_fetch_result = 2;
    return;
  }
  chip::TLV::TLVReader r;
  r.Init(*data);
  chip::TLV::TLVType outer;
  if (r.EnterContainer(outer) == CHIP_NO_ERROR) {
    while (r.Next() == CHIP_NO_ERROR) {
      if (chip::TLV::TagNumFromTag(r.GetTag()) != 0) continue;
      chip::ByteSpan cert;
      uint8_t sha[32];
      // Certyfikat X.509 w DER ma kilkaset bajtów; krótsza odpowiedź to nie certyfikat.
      if (r.Get(cert) != CHIP_NO_ERROR || cert.size() < 64 || mbedtls_sha256(cert.data(), cert.size(), sha, 0) != 0) break;
      memcpy(g_fetch_fp, sha, sizeof(g_fetch_fp));
      __sync_synchronize();  // odcisk zapisany przed wynikiem, który czyta zadanie czekające
      g_fetch_result = 1;
      return;
    }
  }
  g_fetch_result = 2;
}

// Wątek wywołujący (nie stos Matter): pobiera DAC węzła i liczy odcisk. true i odcisk w fp, gdy urządzenie podało certyfikat.
bool fetch_fp(uint64_t node, int wait_ms, uint8_t* fp) {
  xSemaphoreTake(g_fetch_mutex, portMAX_DELAY);
  const uint32_t gen = ++g_fetch_gen;
  g_fetch_result = 0;
  {
    lock::ScopedChipStackLock lock(portMAX_DELAY);
    auto* cmd = chip::Platform::New<cluster_command>(
        node, static_cast<uint16_t>(0), kClusterOpCreds, kCmdCertChainRequest, "{\"0:U8\":1}", chip::NullOptional,
        custom_command_callback::on_success_callback_t(
            [gen](void*, const chip::app::ConcreteCommandPath&, const chip::app::StatusIB& st, chip::TLV::TLVReader* data) {
              on_cert_chain(gen, st, data);
            }),
        custom_command_callback::on_error_callback_t([gen](void*, CHIP_ERROR) {
          if (gen == g_fetch_gen) g_fetch_result = 2;
        }),
        on_connect_failure_cb_t([gen](void*, const chip::ScopedNodeId&, CHIP_ERROR) {
          if (gen == g_fetch_gen) g_fetch_result = 2;
        }));
    if (cmd == nullptr || cmd->send_command() != ESP_OK) g_fetch_result = 2;
  }
  for (int t = 0; t < wait_ms / 250 && g_fetch_result == 0; t++) vTaskDelay(pdMS_TO_TICKS(250));
  const bool ok = g_fetch_result == 1;
  if (ok) memcpy(fp, g_fetch_fp, sizeof(g_fetch_fp));
  g_fetch_gen = gen + 1;  // spóźniona odpowiedź nie trafi do następnego pobrania
  xSemaphoreGive(g_fetch_mutex);
  return ok;
}

// Pod g_mutex. true, gdy coś się zmieniło. Przy komplecie wypada odcisk węzła, którego nie ma na liście opisów (albo pierwszy).
bool store_dac(uint64_t node, const uint8_t* fp) {
  int i = find_dac(node);
  if (i >= 0 && memcmp(g_dac[i].fp, fp, sizeof(g_dac[i].fp)) == 0) return false;
  if (i < 0 && g_dac_count < kMax) {
    i = g_dac_count++;
  } else if (i < 0) {
    i = 0;
    for (int k = 0; k < g_dac_count; k++)
      if (find(g_dac[k].node) < 0) {
        i = k;
        break;
      }
  }
  g_dac[i].node = node;
  memcpy(g_dac[i].fp, fp, sizeof(g_dac[i].fp));
  return true;
}

// Pobranie i zapis odcisku; true, gdy odcisk węzła jest zapisany.
bool fetch_and_store_dac(uint64_t node, int wait_ms) {
  uint8_t fp[8];
  const bool got = fetch_fp(node, wait_ms, fp);
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (got && store_dac(node, fp)) save_dac();
  const bool known = find_dac(node) >= 0;
  xSemaphoreGive(g_mutex);
  if (got) ESP_LOGI(TAG, "węzeł %llu: odcisk certyfikatu urządzenia %02x%02x%02x%02x%02x%02x%02x%02x", (unsigned long long)node, fp[0], fp[1],
                    fp[2], fp[3], fp[4], fp[5], fp[6], fp[7]);
  else ESP_LOGW(TAG, "węzeł %llu: nie odczytano certyfikatu urządzenia%s", (unsigned long long)node, known ? " (zostaje zapisany wcześniej)" : "");
  return known;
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
    DevOta o = g_cur_ota;
    if (ok) {
      const DevInfo d = g_cur;
      changed = store(d);
      if (changed) save();
      // LIT: tryb pracy odczytany wprost, a bez atrybutu OperatingMode sama funkcja LITS (bit 2 FeatureMap ICD Management).
      if ((o.flags & kDevOtaIcd) && (g_cur_icd_mode == 1 || (g_cur_icd_mode < 0 && (g_cur_icd_features & 0x4)))) o.flags |= kDevOtaLit;
      if (store_ota(o)) {
        save_ota();
        changed = true;
      }
      bool done = false;
      for (int i = 0; i < g_done_len && !done; i++) done = g_done[i] == node;
      if (!done && g_done_len < kMax) g_done[g_done_len++] = node;
    }
    // Odcisk egzemplarza: raz na węzeł (DAC się nie zmienia), także dla urządzeń sparowanych przed tą funkcją.
    const bool need_dac = ok && find_dac(node) < 0;
    xSemaphoreGive(g_mutex);
    if (ok) {
      ESP_LOGI(TAG, "węzeł %llu: %s %s (VID 0x%04x, PID 0x%04x), fw %s (%lu)%s%s%s", (unsigned long long)node, g_cur.vendor, g_cur.product,
               g_cur.vendor_id, g_cur.product_id, g_cur.software[0] ? g_cur.software : "?", (unsigned long)o.version,
               (o.flags & kDevOtaRequestor) ? ", OTA Requestor" : "", (o.flags & kDevOtaLit) ? ", LIT" : "", changed ? "" : " (bez zmian)");
    } else {
      ESP_LOGW(TAG, "węzeł %llu: nie odczytano marki i modelu (ponowienie przy następnym połączeniu)", (unsigned long long)node);
    }
    if (need_dac) fetch_and_store_dac(node, kWaitMs);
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
  g_ota = static_cast<DevOta*>(heap_caps_calloc(kMax, sizeof(DevOta), MALLOC_CAP_SPIRAM));
  g_dac = static_cast<DevDac*>(heap_caps_calloc(kMax, sizeof(DevDac), MALLOC_CAP_SPIRAM));
  if (g_list == nullptr || g_ota == nullptr || g_dac == nullptr) return;
  g_fetch_mutex = xSemaphoreCreateMutex();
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

bool devinfo_ota(uint64_t node, DevOta* out) {
  if (g_mutex == nullptr) return false;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const int i = find_ota(node);
  if (i >= 0) *out = g_ota[i];
  xSemaphoreGive(g_mutex);
  return i >= 0;
}

void devinfo_refresh(uint64_t node) {
  if (g_mutex == nullptr || node == 0) return;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int i = 0; i < g_done_len; i++)
    if (g_done[i] == node) {
      g_done[i] = g_done[--g_done_len];
      break;
    }
  xSemaphoreGive(g_mutex);
  devinfo_request(node);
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
    const int k = find_ota(d.node);
    char ota[64] = "";
    if (k >= 0)
      snprintf(ota, sizeof(ota), " (%lu)%s%s", (unsigned long)g_ota[k].version,
               !(g_ota[k].flags & kDevOtaServerList) ? "" : (g_ota[k].flags & kDevOtaRequestor) ? ", OTA Requestor" : ", bez OTA Requestor",
               (g_ota[k].flags & kDevOtaLit) ? ", LIT" : "");
    const int f = find_dac(d.node);
    char fp[32] = "";
    if (f >= 0)
      snprintf(fp, sizeof(fp), ", odcisk %02x%02x%02x%02x%02x%02x%02x%02x", g_dac[f].fp[0], g_dac[f].fp[1], g_dac[f].fp[2], g_dac[f].fp[3],
               g_dac[f].fp[4], g_dac[f].fp[5], g_dac[f].fp[6], g_dac[f].fp[7]);
    printf("wezel %llu: %s %s, VID 0x%04x, PID 0x%04x, fw %s%s%s%s\n", (unsigned long long)d.node, d.vendor, d.product, d.vendor_id, d.product_id,
           d.software[0] ? d.software : "?", ota, fp, done_this_boot(d.node) ? "" : " (nieodczytane od startu)");
  }
  printf("razem: %d, w kolejce: %d\n", g_count, g_queue_len);
  xSemaphoreGive(g_mutex);
}

bool devinfo_dac_fetch(uint64_t node, int wait_ms) {
  if (g_mutex == nullptr || node == 0) return false;
  return fetch_and_store_dac(node, wait_ms);
}

int devinfo_same_device(uint64_t node, uint64_t* out, int max) {
  if (g_mutex == nullptr || node == 0) return 0;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  int n = 0;
  const int self = find_dac(node);
  for (int i = 0; self >= 0 && i < g_dac_count && n < max; i++) {
    if (i == self || g_dac[i].node == node || memcmp(g_dac[i].fp, g_dac[self].fp, sizeof(g_dac[i].fp)) != 0) continue;
    int k = n++;  // malejąco po numerze: najnowszy węzeł tego urządzenia pierwszy
    for (; k > 0 && out[k - 1] < g_dac[i].node; k--) out[k] = out[k - 1];
    out[k] = g_dac[i].node;
  }
  xSemaphoreGive(g_mutex);
  return n;
}

void devinfo_dac_forget(uint64_t node) {
  if (g_mutex == nullptr || node == 0) return;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const int i = find_dac(node);
  if (i >= 0) {
    g_dac[i] = g_dac[--g_dac_count];
    save_dac();
  }
  xSemaphoreGive(g_mutex);
}

}  // namespace m2s
