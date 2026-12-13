// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Rejestr DCL i plik aktualizacji w partycji flash.
//
// Własny kod (nie komponent esp_matter_ota_provider z ESP-Matter), bo komponent:
// - nie zapisuje pliku: czyta go z HTTPS w trakcie wysyłki BDX, więc połączenie z serwerem producenta trwa tyle, co pobieranie przez
//   Thread (urządzenie bateryjne: kilkanaście minut i więcej), a każde przerwanie zaczyna pobieranie z internetu od nowa;
// - nie sprawdza rozmiaru ani sumy z DCL (otaFileSize, otaChecksum) i nie pomija wersji z pustym otaUrl;
// - odpowiada na QueryImage dopiero po zapytaniach do DCL (kilka sekund na C6), a urządzenie czeka na odpowiedź ok. 2 s.
// Z ESP-Matter i connectedhomeip pochodzą: klient HTTPS (esp_http_client z pakietem certyfikatów), parser nagłówka pliku OTA
// (chip::OTAImageHeaderParser) i układ zapytań do DCL (te same ścieżki REST co w esp_matter_ota_candidates.cpp).

#include "otap.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha512.h>
#include <nvs.h>

#include <lib/core/OTAImageHeader.h>
#include <platform/CHIPDeviceLayer.h>

static const char* TAG = "otap_store";

namespace otap {
namespace {

constexpr char kDclUrl[] = "https://on.dcl.csa-iot.org/dcl/model/versions";
constexpr size_t kJsonMax = 8192;          // odpowiedź DCL (lista wersji albo opis jednej wersji)
constexpr int kMaxDetailQueries = 10;      // najwyżej tyle wersji sprawdzanych od najnowszej
constexpr int kMaxRedirects = 5;
constexpr size_t kChunk = 4096;
constexpr uint32_t kSector = 4096;
constexpr uint32_t kMetaMagic = 0x4f544131;   // "OTA1"

const esp_partition_t* g_part = nullptr;
StoredFile g_file = {};

volatile bool g_job_running = false;
volatile uint32_t g_job_done = 0, g_job_total = 0;
struct JobArgs {
  uint16_t vid, pid;
  uint32_t current;
  job_done_cb done;
};
JobArgs g_job;

struct Meta {
  uint32_t magic;
  StoredFile file;
};

void meta_save(const StoredFile* f) {
  nvs_handle_t h;
  if (nvs_open("otap", NVS_READWRITE, &h) != ESP_OK) return;
  if (f == nullptr) {
    nvs_erase_key(h, "file");
  } else {
    Meta m = {kMetaMagic, *f};
    nvs_set_blob(h, "file", &m, sizeof(m));
  }
  nvs_commit(h);
  nvs_close(h);
}

bool sha256_of_partition(uint32_t size, uint8_t out[32]) {
  uint8_t* buf = static_cast<uint8_t*>(malloc(kChunk));
  if (!buf) return false;
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);
  bool ok = true;
  for (uint32_t off = 0; off < size && ok; off += kChunk) {
    const uint32_t n = std::min<uint32_t>(kChunk, size - off);
    ok = esp_partition_read(g_part, off, buf, n) == ESP_OK;
    if (ok) mbedtls_sha256_update(&ctx, buf, n);
  }
  mbedtls_sha256_finish(&ctx, out);
  mbedtls_sha256_free(&ctx);
  free(buf);
  return ok;
}

// --- HTTP ---

esp_http_client_handle_t http_open(const char* url, const char* accept, int* status) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 2048;   // długie adresy po przekierowaniu (np. podpisane adresy S3)
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.disable_auto_redirect = true;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return nullptr;
  esp_http_client_set_header(c, "Accept", accept);
  for (int redirects = 0;; redirects++) {
    if (esp_http_client_open(c, 0) != ESP_OK || esp_http_client_fetch_headers(c) < 0) {
      *status = -1;
      break;
    }
    *status = esp_http_client_get_status_code(c);
    const bool redirect = *status == 301 || *status == 302 || *status == 303 || *status == 307 || *status == 308;
    if (!redirect) return c;
    if (redirects >= kMaxRedirects || esp_http_client_set_redirection(c) != ESP_OK) break;
    esp_http_client_flush_response(c, nullptr);
    ESP_LOGI(TAG, "przekierowanie (HTTP %d)", *status);
  }
  esp_http_client_cleanup(c);
  return nullptr;
}

// GET z odpowiedzią JSON. Zwraca status HTTP (-1 = błąd połączenia); przy 200 *out to sparsowany JSON (do zwolnienia cJSON_Delete).
int http_get_json(const char* url, cJSON** out) {
  *out = nullptr;
  int status = -1;
  esp_http_client_handle_t c = http_open(url, "application/json", &status);
  if (!c) return status;
  if (status == 200) {
    char* buf = static_cast<char*>(malloc(kJsonMax));
    int len = 0;
    if (buf) {
      while (len < (int)kJsonMax - 1) {
        const int n = esp_http_client_read(c, buf + len, kJsonMax - 1 - len);
        if (n <= 0) break;
        len += n;
      }
      buf[len] = 0;
      *out = cJSON_ParseWithLength(buf, len);
      if (!*out) ESP_LOGW(TAG, "niepoprawny JSON z %s (%d B)", url, len);
      free(buf);
    }
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  return status;
}

// Liczba z JSON: DCL podaje część pól jako liczby, a otaFileSize jako napis ("858117").
bool json_u32(const cJSON* item, uint32_t* out) {
  if (cJSON_IsNumber(item) && item->valuedouble >= 0 && item->valuedouble <= UINT32_MAX) {
    *out = static_cast<uint32_t>(item->valuedouble);
    return true;
  }
  const char* s = cJSON_GetStringValue(item);
  if (s && *s) {
    char* end = nullptr;
    const unsigned long long v = strtoull(s, &end, 10);
    if (*end == 0 && v <= UINT32_MAX) {
      *out = static_cast<uint32_t>(v);
      return true;
    }
  }
  return false;
}

// --- DCL ---

// Wybór wersji: najnowsza z softwareVersionValid = true, niepustym otaUrl i obecną wersją urządzenia w zakresie
// minApplicableSoftwareVersion..maxApplicableSoftwareVersion. Zwraca kNoUpdate, kReady (candidate wypełniony) albo kError.
LookupResult dcl_lookup(uint16_t vid, uint16_t pid, uint32_t current, Candidate* cand) {
  char url[160];
  snprintf(url, sizeof(url), "%s/%u/%u", kDclUrl, vid, pid);
  cJSON* root = nullptr;
  const int status = http_get_json(url, &root);
  if (status == 404) {
    ESP_LOGI(TAG, "DCL: model %04x/%04x nie ma wpisów wersji", vid, pid);
    return LookupResult::kNoUpdate;
  }
  if (status != 200 || !root) {
    ESP_LOGW(TAG, "DCL: lista wersji %04x/%04x niedostępna (HTTP %d)", vid, pid, status);
    cJSON_Delete(root);
    return LookupResult::kError;
  }
  const cJSON* list = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "modelVersions"), "softwareVersions");
  uint32_t versions[64];
  int count = 0;
  const cJSON* it = nullptr;
  cJSON_ArrayForEach(it, list) {
    uint32_t v;
    if (count < (int)(sizeof(versions) / sizeof(versions[0])) && json_u32(it, &v) && v > current) versions[count++] = v;
  }
  cJSON_Delete(root);
  std::sort(versions, versions + count, [](uint32_t a, uint32_t b) { return a > b; });
  ESP_LOGI(TAG, "DCL: model %04x/%04x, wersji nowszych niż %" PRIu32 ": %d", vid, pid, current, count);
  bool error = false;
  for (int i = 0; i < count && i < kMaxDetailQueries; i++) {
    snprintf(url, sizeof(url), "%s/%u/%u/%" PRIu32, kDclUrl, vid, pid, versions[i]);
    const int st = http_get_json(url, &root);
    const cJSON* mv = root ? cJSON_GetObjectItemCaseSensitive(root, "modelVersion") : nullptr;
    if (st != 200 || !mv) {
      ESP_LOGW(TAG, "DCL: opis wersji %" PRIu32 " niedostępny (HTTP %d)", versions[i], st);
      cJSON_Delete(root);
      error = true;
      continue;
    }
    const char* vstr = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(mv, "softwareVersionString"));
    const char* ota_url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(mv, "otaUrl"));
    const char* sum = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(mv, "otaChecksum"));
    uint32_t vmin = 0, vmax = 0, size = 0, sum_type = 0;
    const bool valid = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(mv, "softwareVersionValid"));
    const bool has_range = json_u32(cJSON_GetObjectItemCaseSensitive(mv, "minApplicableSoftwareVersion"), &vmin) &&
                           json_u32(cJSON_GetObjectItemCaseSensitive(mv, "maxApplicableSoftwareVersion"), &vmax);
    json_u32(cJSON_GetObjectItemCaseSensitive(mv, "otaFileSize"), &size);
    json_u32(cJSON_GetObjectItemCaseSensitive(mv, "otaChecksumType"), &sum_type);
    const char* why = nullptr;
    if (!valid) why = "softwareVersionValid = false";
    else if (!ota_url || !*ota_url) why = "brak pliku (pusty otaUrl)";
    else if (strncmp(ota_url, "https://", 8) != 0 || strlen(ota_url) >= sizeof(cand->url)) why = "nieobsługiwany otaUrl";
    else if (!has_range || current < vmin || current > vmax) why = "wersja urządzenia poza zakresem min/maxApplicableSoftwareVersion";
    if (why) {
      ESP_LOGI(TAG, "DCL: wersja %" PRIu32 " (%s) pominięta: %s", versions[i], vstr ? vstr : "?", why);
      cJSON_Delete(root);
      continue;
    }
    memset(cand, 0, sizeof(*cand));
    cand->vid = vid;
    cand->pid = pid;
    cand->version = versions[i];
    snprintf(cand->version_str, sizeof(cand->version_str), "%s", vstr ? vstr : "");
    cand->min_applicable = vmin;
    cand->max_applicable = vmax;
    snprintf(cand->url, sizeof(cand->url), "%s", ota_url);
    cand->size = size;
    cand->checksum_type = static_cast<uint8_t>(sum_type);
    size_t olen = 0;
    if (sum && *sum &&
        mbedtls_base64_decode(cand->checksum, sizeof(cand->checksum), &olen, reinterpret_cast<const unsigned char*>(sum),
                              strlen(sum)) == 0) {
      cand->checksum_len = static_cast<uint8_t>(olen);
    }
    cJSON_Delete(root);
    ESP_LOGI(TAG, "DCL: wybrana wersja %" PRIu32 " (%s), plik %" PRIu32 " B, suma typu %u", cand->version, cand->version_str,
             cand->size, cand->checksum_type);
    return LookupResult::kReady;
  }
  return error ? LookupResult::kError : LookupResult::kNoUpdate;
}

// --- Pobieranie do partycji ---

struct Hasher {
  uint8_t type;   // 1 = SHA-256, 7 = SHA-384, 8 = SHA-512 (rejestr IANA "Named Information Hash Algorithm")
  mbedtls_sha256_context sha256;   // zawsze: SHA-256 całego pliku do kontroli przy starcie
  mbedtls_sha512_context sha512;
  void start(uint8_t t) {
    type = t;
    mbedtls_sha256_init(&sha256);
    mbedtls_sha256_starts(&sha256, 0);
    mbedtls_sha512_init(&sha512);
    if (type == 7 || type == 8) mbedtls_sha512_starts(&sha512, type == 7);
  }
  void update(const uint8_t* d, size_t n) {
    mbedtls_sha256_update(&sha256, d, n);
    if (type == 7 || type == 8) mbedtls_sha512_update(&sha512, d, n);
  }
  // own_sha256 = SHA-256 pliku; zwraca true, gdy suma z DCL się zgadza (albo nie da się jej sprawdzić - wtedy ostrzeżenie).
  bool finish(const Candidate& c, uint8_t own_sha256[32]) {
    uint8_t other[64];
    mbedtls_sha256_finish(&sha256, own_sha256);
    if (type == 7 || type == 8) mbedtls_sha512_finish(&sha512, other);
    mbedtls_sha256_free(&sha256);
    mbedtls_sha512_free(&sha512);
    if (c.checksum_len == 0) {
      ESP_LOGW(TAG, "DCL nie podaje sumy pliku: pomijam kontrolę sumy (urządzenie i tak sprawdza podpis pliku)");
      return true;
    }
    if (type == 1) return c.checksum_len == 32 && memcmp(own_sha256, c.checksum, 32) == 0;
    if (type == 7) return c.checksum_len == 48 && memcmp(other, c.checksum, 48) == 0;
    if (type == 8) return c.checksum_len == 64 && memcmp(other, c.checksum, 64) == 0;
    ESP_LOGW(TAG, "nieobsługiwany typ sumy %u: pomijam kontrolę sumy (urządzenie i tak sprawdza podpis pliku)", type);
    return true;
  }
};

bool download(const Candidate& cand) {
  const uint32_t cap = g_part->size;
  if (cand.size > cap) {
    ESP_LOGE(TAG, "plik %" PRIu32 " B nie mieści się w partycji (%" PRIu32 " B)", cand.size, cap);
    return false;
  }
  // Stary plik przestaje być ważny przed pierwszym zapisem do partycji.
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  g_file.valid = false;
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();
  meta_save(nullptr);

  ESP_LOGI(TAG, "pobieranie %s", cand.url);
  int status = -1;
  esp_http_client_handle_t c = http_open(cand.url, "application/octet-stream", &status);
  if (!c || status != 200) {
    ESP_LOGE(TAG, "pobieranie nieudane (HTTP %d)", status);
    if (c) esp_http_client_cleanup(c);
    return false;
  }
  const int64_t content_length = esp_http_client_get_content_length(c);
  if (cand.size && content_length > 0 && content_length != cand.size) {
    ESP_LOGE(TAG, "serwer podaje %" PRId64 " B, DCL %" PRIu32 " B", content_length, cand.size);
    esp_http_client_cleanup(c);
    return false;
  }
  const uint32_t expected = cand.size ? cand.size : (content_length > 0 ? static_cast<uint32_t>(content_length) : 0);
  g_job_total = expected;
  g_job_done = 0;

  uint8_t* buf = static_cast<uint8_t*>(malloc(kChunk));
  Hasher hasher;
  hasher.start(cand.checksum_type);
  chip::OTAImageHeaderParser parser;
  parser.Init();
  bool header_ok = false, ok = buf != nullptr;
  uint32_t off = 0, erased = 0, next_log = 0;
  const int64_t t0 = esp_timer_get_time();
  while (ok) {
    const int n = esp_http_client_read(c, reinterpret_cast<char*>(buf), kChunk);
    if (n < 0) {
      ESP_LOGE(TAG, "błąd odczytu po %" PRIu32 " B", off);
      ok = false;
      break;
    }
    if (n == 0) {
      if (!esp_http_client_is_complete_data_received(c)) {
        ESP_LOGE(TAG, "połączenie przerwane po %" PRIu32 " B", off);
        ok = false;
      }
      break;
    }
    if (off + n > cap) {
      ESP_LOGE(TAG, "plik większy niż partycja (%" PRIu32 " B)", cap);
      ok = false;
      break;
    }
    while (erased < off + n) {   // kasowanie flash sektor po sektorze, tuż przed zapisem
      if (esp_partition_erase_range(g_part, erased, kSector) != ESP_OK) {
        ok = false;
        break;
      }
      erased += kSector;
    }
    if (!ok || esp_partition_write(g_part, off, buf, n) != ESP_OK) {
      ESP_LOGE(TAG, "błąd zapisu flash na %" PRIu32, off);
      ok = false;
      break;
    }
    hasher.update(buf, n);
    if (!header_ok) {
      chip::OTAImageHeader header;
      chip::ByteSpan chunk(buf, n);
      const CHIP_ERROR err = parser.AccumulateAndDecode(chunk, header);
      if (err == CHIP_NO_ERROR) {
        header_ok = true;
        ESP_LOGI(TAG, "nagłówek pliku: VID %04x PID %04x wersja %" PRIu32 " (%.*s), dane %" PRIu64 " B", header.mVendorId,
                 header.mProductId, header.mSoftwareVersion, (int)header.mSoftwareVersionString.size(),
                 header.mSoftwareVersionString.data(), header.mPayloadSize);
        if (header.mVendorId != cand.vid || header.mProductId != cand.pid || header.mSoftwareVersion != cand.version) {
          ESP_LOGE(TAG, "nagłówek pliku nie zgadza się z wpisem DCL (VID/PID/wersja)");
          ok = false;
        }
        parser.Clear();
      } else if (err != CHIP_ERROR_BUFFER_TOO_SMALL) {
        ESP_LOGE(TAG, "to nie jest plik OTA Matter (błąd nagłówka %" CHIP_ERROR_FORMAT ")", err.Format());
        ok = false;
      }
    }
    off += n;
    g_job_done = off;
    if (off >= next_log) {
      ESP_LOGI(TAG, "pobrano %" PRIu32 " / %" PRIu32 " KB", off / 1024, expected / 1024);
      next_log += 128 * 1024;
    }
  }
  if (parser.IsInitialized()) parser.Clear();
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  free(buf);
  StoredFile f = {};
  const bool sum_ok = hasher.finish(cand, f.sha256);
  if (ok && !header_ok) {
    ESP_LOGE(TAG, "plik krótszy niż nagłówek OTA");
    ok = false;
  }
  if (ok && cand.size && off != cand.size) {
    ESP_LOGE(TAG, "rozmiar %" PRIu32 " B, DCL podaje %" PRIu32 " B", off, cand.size);
    ok = false;
  }
  if (ok && !sum_ok) {
    ESP_LOGE(TAG, "suma kontrolna pliku nie zgadza się z DCL (otaChecksum)");
    ok = false;
  }
  if (!ok) return false;
  f.valid = true;
  f.vid = cand.vid;
  f.pid = cand.pid;
  f.version = cand.version;
  memcpy(f.version_str, cand.version_str, sizeof(f.version_str));
  f.min_applicable = cand.min_applicable;
  f.max_applicable = cand.max_applicable;
  f.size = off;
  meta_save(&f);
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  g_file = f;
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();
  ESP_LOGI(TAG, "plik gotowy: %04x/%04x wersja %" PRIu32 " (%s), %" PRIu32 " B, suma zgodna, %d s", f.vid, f.pid, f.version,
           f.version_str, f.size, (int)((esp_timer_get_time() - t0) / 1000000));
  return true;
}

void job_task(void*) {
  const JobArgs a = g_job;
  static Candidate cand;   // duża struktura poza stosem zadania (zadania nie biegną równolegle)
  LookupResult r = dcl_lookup(a.vid, a.pid, a.current, &cand);
  if (r == LookupResult::kReady) {
    const StoredFile f = store_file();
    const bool have = f.valid && f.vid == cand.vid && f.pid == cand.pid && f.version == cand.version &&
                      (cand.size == 0 || f.size == cand.size);
    if (have) {
      ESP_LOGI(TAG, "ten plik jest już w pamięci, bez pobierania");
    } else if (!download(cand)) {
      r = LookupResult::kError;
    }
  }
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  a.done(a.vid, a.pid, a.current, r, r == LookupResult::kReady ? &cand : nullptr);
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();
  g_job_running = false;
  vTaskDelete(nullptr);
}

}  // namespace

esp_err_t store_init() {
  g_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x40), "otafile");
  if (!g_part) {
    ESP_LOGE(TAG, "brak partycji otafile");
    return ESP_ERR_NOT_FOUND;
  }
  ESP_LOGI(TAG, "partycja na plik: %" PRIu32 " KB od 0x%" PRIx32, g_part->size / 1024, g_part->address);
  nvs_handle_t h;
  Meta m = {};
  size_t len = sizeof(m);
  bool have = false;
  if (nvs_open("otap", NVS_READONLY, &h) == ESP_OK) {
    have = nvs_get_blob(h, "file", &m, &len) == ESP_OK && len == sizeof(m) && m.magic == kMetaMagic && m.file.valid &&
           m.file.size > 0 && m.file.size <= g_part->size;
    nvs_close(h);
  }
  if (!have) {
    ESP_LOGI(TAG, "brak zapisanego pliku");
    return ESP_OK;
  }
  uint8_t sha[32];
  if (!sha256_of_partition(m.file.size, sha) || memcmp(sha, m.file.sha256, sizeof(sha)) != 0) {
    ESP_LOGW(TAG, "zapisany plik uszkodzony (suma się nie zgadza): usunięty z listy");
    meta_save(nullptr);
    return ESP_OK;
  }
  g_file = m.file;
  ESP_LOGI(TAG, "zapisany plik: %04x/%04x wersja %" PRIu32 " (%s), %" PRIu32 " B, dla wersji %" PRIu32 "-%" PRIu32, g_file.vid,
           g_file.pid, g_file.version, g_file.version_str, g_file.size, g_file.min_applicable, g_file.max_applicable);
  return ESP_OK;
}

StoredFile store_file() {
  return g_file;
}

uint32_t store_capacity() {
  return g_part ? g_part->size : 0;
}

esp_err_t store_read(uint32_t offset, void* buf, size_t len) {
  if (!g_part || !g_file.valid || offset + len > g_file.size) return ESP_ERR_INVALID_ARG;
  return esp_partition_read(g_part, offset, buf, len);
}

esp_err_t store_erase() {
  if (g_job_running) return ESP_ERR_INVALID_STATE;
  g_file.valid = false;
  meta_save(nullptr);
  return ESP_OK;
}

esp_err_t store_job_start(uint16_t vid, uint16_t pid, uint32_t current, job_done_cb done) {
  if (g_job_running || !g_part) return ESP_ERR_INVALID_STATE;
  g_job = {vid, pid, current, done};
  g_job_running = true;
  g_job_done = g_job_total = 0;
  if (xTaskCreate(job_task, "otap_job", 8192, nullptr, 5, nullptr) != pdPASS) {
    g_job_running = false;
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

bool store_job_running() {
  return g_job_running;
}

void store_job_progress(uint32_t* done_bytes, uint32_t* total_bytes) {
  *done_bytes = g_job_done;
  *total_bytes = g_job_total;
}

}  // namespace otap
