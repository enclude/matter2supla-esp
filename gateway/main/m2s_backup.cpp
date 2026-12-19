// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_backup.h"

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <stdlib.h>
#include <string.h>

namespace m2s {

static const char* TAG = "m2s_backup";

constexpr char kFileMagic[8] = {'M', '2', 'S', 'B', 'A', 'K', '1', 0};
constexpr char kMarkMagic[8] = {'M', '2', 'S', 'P', 'E', 'N', 'D', '1'};
constexpr uint32_t kFormat = 1;
constexpr size_t kHeader = 64, kSha = 32, kNameMax = 15;
constexpr size_t kStageData = 4096;      // dane pliku w poczekalni zaczynają się za sektorem znacznika
constexpr size_t kValueMax = 64 * 1024;  // największy pojedynczy wpis

struct Marker {
  char magic[8];
  uint32_t size;
  uint8_t sha[kSha];
};

static int g_restored = 0;
static bool g_was_reset = false;
static bool g_identity_kept = false;
// Bajt nagłówka z rodzajem pliku: 0 = kopia z panelu, 1 = plik czyszczenia (tylko wpisy zachowywane przy czyszczeniu).
constexpr size_t kKindOffset = kHeader - 1;
constexpr uint8_t kKindReset = 1;

static bool skipped(const char* ns, const char* key) {
  if (strcmp(ns, "phy") == 0) return true;
  if (strcmp(ns, "m2s") != 0) return false;
  // stat_id: identyfikator licznika bramek (m2s_stats) należy do tej instalacji; bramka odtworzona z kopii tworzy własny.
  return strcmp(key, "bootlog") == 0 || strcmp(key, "bootlog2") == 0 || strcmp(key, "bootfail") == 0 || strcmp(key, "rstlog") == 0 ||
         strcmp(key, "stat_id") == 0;
}

// Czyszczenie do stanu początkowego zostawia tylko to, co należy do tego egzemplarza i miejsca, a nie do konfiguracji:
// Wi-Fi (ustawienia SUPLA i stan sterownika Wi-Fi), hasło panelu, tryb anteny, ustawienie licznika bramek i dzienniki startów.
// Znika wszystko inne, także konto SUPLA (GUID, AuthKey, e-mail, serwer), więc bramka zachowuje się jak świeżo zainstalowana.
static bool kept_on_reset(const char* ns, const char* key) {
  if (strcmp(ns, "nvs.net80211") == 0) return true;
  if (strcmp(ns, "supla") == 0) return strcmp(key, "wifissid") == 0 || strcmp(key, "wifipasswd") == 0 || strcmp(key, "wifi_cfg") == 0;
  if (strcmp(ns, "m2s") != 0) return false;
  static const char* const kKeep[] = {"pwhash", "pwsalt", "rant", "stat_en", "stat_id", "bootlog", "bootlog2", "bootfail", "rstlog"};
  for (const char* k : kKeep)
    if (strcmp(key, k) == 0) return true;
  return false;
}

static bool exported(const char* ns, const char* key) { return !skipped(ns, key); }

static size_t int_size(uint8_t type) {
  switch (type) {
    case NVS_TYPE_U8:
    case NVS_TYPE_I8:
      return 1;
    case NVS_TYPE_U16:
    case NVS_TYPE_I16:
      return 2;
    case NVS_TYPE_U32:
    case NVS_TYPE_I32:
      return 4;
    case NVS_TYPE_U64:
    case NVS_TYPE_I64:
      return 8;
    default:
      return 0;
  }
}

// ---- eksport ---------------------------------------------------------------------------------------------------------------

namespace {
struct Out {
  BackupWrite write;
  void* ctx;
  mbedtls_sha256_context sha;
  uint8_t* buf;  // porcja wyjściowa (PSRAM)
  size_t used;
  bool ok;
};
constexpr size_t kOutBuf = 2048;

bool out_flush(Out& o) {
  if (o.ok && o.used) o.ok = o.write(o.ctx, o.buf, o.used);
  o.used = 0;
  return o.ok;
}
void out_put(Out& o, const void* data, size_t len, bool hash = true) {
  if (hash) mbedtls_sha256_update(&o.sha, static_cast<const unsigned char*>(data), len);
  const uint8_t* p = static_cast<const uint8_t*>(data);
  while (len && o.ok) {
    const size_t n = len < kOutBuf - o.used ? len : kOutBuf - o.used;
    memcpy(o.buf + o.used, p, n);
    o.used += n;
    p += n;
    len -= n;
    if (o.used == kOutBuf) out_flush(o);
  }
}
}  // namespace

// Odczyt wartości wpisu do bufora (powiększanego w razie potrzeby). Liczby zapisujemy tak, jak leżą w pamięci (little endian).
static bool read_value(nvs_handle_t h, const nvs_entry_info_t& info, uint8_t** buf, size_t* cap, size_t* len) {
  size_t need = int_size(info.type);
  if (info.type == NVS_TYPE_STR) {
    if (nvs_get_str(h, info.key, nullptr, &need) != ESP_OK) return false;
  } else if (info.type == NVS_TYPE_BLOB) {
    if (nvs_get_blob(h, info.key, nullptr, &need) != ESP_OK) return false;
  } else if (need == 0) {
    return false;
  }
  if (need > kValueMax) return false;
  if (need > *cap) {
    uint8_t* bigger = static_cast<uint8_t*>(heap_caps_realloc(*buf, need, MALLOC_CAP_SPIRAM));
    if (!bigger) return false;
    *buf = bigger;
    *cap = need;
  }
  esp_err_t err = ESP_FAIL;
  switch (info.type) {
    case NVS_TYPE_U8: err = nvs_get_u8(h, info.key, *buf); break;
    case NVS_TYPE_I8: err = nvs_get_i8(h, info.key, reinterpret_cast<int8_t*>(*buf)); break;
    case NVS_TYPE_U16: err = nvs_get_u16(h, info.key, reinterpret_cast<uint16_t*>(*buf)); break;
    case NVS_TYPE_I16: err = nvs_get_i16(h, info.key, reinterpret_cast<int16_t*>(*buf)); break;
    case NVS_TYPE_U32: err = nvs_get_u32(h, info.key, reinterpret_cast<uint32_t*>(*buf)); break;
    case NVS_TYPE_I32: err = nvs_get_i32(h, info.key, reinterpret_cast<int32_t*>(*buf)); break;
    case NVS_TYPE_U64: err = nvs_get_u64(h, info.key, reinterpret_cast<uint64_t*>(*buf)); break;
    case NVS_TYPE_I64: err = nvs_get_i64(h, info.key, reinterpret_cast<int64_t*>(*buf)); break;
    case NVS_TYPE_STR:
      err = nvs_get_str(h, info.key, reinterpret_cast<char*>(*buf), &need);
      if (err == ESP_OK && need > 0) need--;  // bez końcowego zera
      break;
    case NVS_TYPE_BLOB: err = nvs_get_blob(h, info.key, *buf, &need); break;
    default: break;
  }
  *len = need;
  return err == ESP_OK;
}

typedef bool (*EntryFilter)(const char* ns, const char* key);

static bool export_entries(BackupWrite write, void* ctx, EntryFilter filter, uint8_t kind) {
  Out o = {};
  o.write = write;
  o.ctx = ctx;
  o.ok = true;
  o.buf = static_cast<uint8_t*>(heap_caps_malloc(kOutBuf, MALLOC_CAP_SPIRAM));
  size_t cap = 4096;
  uint8_t* val = static_cast<uint8_t*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
  if (!o.buf || !val) {
    free(o.buf);
    free(val);
    return false;
  }
  mbedtls_sha256_init(&o.sha);
  mbedtls_sha256_starts(&o.sha, 0);

  uint8_t header[kHeader] = {};
  memcpy(header, kFileMagic, sizeof(kFileMagic));
  memcpy(header + 8, &kFormat, 4);
  strlcpy(reinterpret_cast<char*>(header + 12), esp_app_get_description()->version, kBackupVersionLen);
  header[kKindOffset] = kind;
  out_put(o, header, sizeof(header));

  int count = 0;
  nvs_iterator_t it = nullptr;
  esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, nullptr, NVS_TYPE_ANY, &it);
  while (err == ESP_OK && o.ok) {
    nvs_entry_info_t info;
    nvs_entry_info(it, &info);
    const size_t ns_len = strlen(info.namespace_name), key_len = strlen(info.key);
    if (filter(info.namespace_name, info.key) && ns_len >= 1 && ns_len <= kNameMax && key_len >= 1 && key_len <= kNameMax) {
      nvs_handle_t h;
      size_t len = 0;
      if (nvs_open(info.namespace_name, NVS_READONLY, &h) == ESP_OK) {
        // Wpis mógł zniknąć między iteracją a odczytem (np. skasowany klucz): pomijamy go.
        if (read_value(h, info, &val, &cap, &len)) {
          const uint8_t n = static_cast<uint8_t>(ns_len), k = static_cast<uint8_t>(key_len), t = static_cast<uint8_t>(info.type);
          const uint32_t l = static_cast<uint32_t>(len);
          out_put(o, &n, 1);
          out_put(o, info.namespace_name, ns_len);
          out_put(o, &k, 1);
          out_put(o, info.key, key_len);
          out_put(o, &t, 1);
          out_put(o, &l, 4);
          out_put(o, val, len);
          count++;
        }
        nvs_close(h);
      }
    }
    err = nvs_entry_next(&it);
  }
  nvs_release_iterator(it);
  const bool complete = err == ESP_ERR_NVS_NOT_FOUND && o.ok;
  if (complete) {
    const uint8_t end = 0;
    out_put(o, &end, 1);
    uint8_t sha[kSha];
    mbedtls_sha256_finish(&o.sha, sha);
    out_put(o, sha, sizeof(sha), false);
    out_flush(o);
  }
  mbedtls_sha256_free(&o.sha);
  free(o.buf);
  free(val);
  ESP_LOGI(TAG, "%s: %d wpisów, %s", kind == kKindReset ? "plik czyszczenia" : "eksport kopii", count, complete && o.ok ? "ok" : "przerwany");
  return complete && o.ok;
}

bool backup_export(BackupWrite write, void* ctx) { return export_entries(write, ctx, exported, 0); }

// ---- sprawdzenie i odtworzenie pliku -----------------------------------------------------------------------------------------

// Przechodzi po wpisach pliku trzymanego w pamięci. apply == nullptr: tylko sprawdzenie struktury i sumy.
// Zwraca liczbę wpisów albo -1 (plik błędny lub apply zwróciło false).
typedef bool (*EntryFn)(void* ctx, const char* ns, const char* key, uint8_t type, const uint8_t* data, size_t len);
static int walk(const uint8_t* f, size_t size, EntryFn apply, void* ctx) {
  if (size < kHeader + 1 + kSha || memcmp(f, kFileMagic, sizeof(kFileMagic)) != 0) return -1;
  uint32_t format;
  memcpy(&format, f + 8, 4);
  if (format != kFormat) return -1;
  uint8_t sha[kSha];
  if (mbedtls_sha256(f, size - kSha, sha, 0) != 0 || memcmp(sha, f + size - kSha, kSha) != 0) return -1;
  const size_t end = size - kSha;
  size_t pos = kHeader;
  int count = 0;
  while (true) {
    if (pos >= end) return -1;
    const size_t ns_len = f[pos++];
    if (ns_len == 0) return pos == end ? count : -1;
    char ns[kNameMax + 1] = {}, key[kNameMax + 1] = {};
    if (ns_len > kNameMax || pos + ns_len + 1 > end) return -1;
    memcpy(ns, f + pos, ns_len);
    pos += ns_len;
    const size_t key_len = f[pos++];
    if (key_len == 0 || key_len > kNameMax || pos + key_len + 5 > end) return -1;
    memcpy(key, f + pos, key_len);
    pos += key_len;
    const uint8_t type = f[pos++];
    uint32_t len;
    memcpy(&len, f + pos, 4);
    pos += 4;
    if (len > kValueMax || pos + len > end) return -1;
    const size_t fixed = int_size(type);
    if (fixed ? len != fixed : (type != NVS_TYPE_STR && type != NVS_TYPE_BLOB)) return -1;
    if (memchr(ns, 0, ns_len) || memchr(key, 0, key_len)) return -1;
    if (apply && !apply(ctx, ns, key, type, f + pos, len)) return -1;
    pos += len;
    count++;
  }
}

namespace {
struct Restore {
  nvs_handle_t handle;
  char ns[kNameMax + 1];
  bool open;
  char* str;  // bufor na napis z końcowym zerem
};
}  // namespace

static bool restore_entry(void* ctx, const char* ns, const char* key, uint8_t type, const uint8_t* data, size_t len) {
  Restore& r = *static_cast<Restore*>(ctx);
  if (!r.open || strcmp(r.ns, ns) != 0) {
    if (r.open) {
      nvs_commit(r.handle);
      nvs_close(r.handle);
      r.open = false;
    }
    if (nvs_open(ns, NVS_READWRITE, &r.handle) != ESP_OK) return false;
    strlcpy(r.ns, ns, sizeof(r.ns));
    r.open = true;
  }
  esp_err_t err = ESP_FAIL;
  uint64_t v = 0;
  if (int_size(type)) memcpy(&v, data, len);
  switch (type) {
    case NVS_TYPE_U8: err = nvs_set_u8(r.handle, key, static_cast<uint8_t>(v)); break;
    case NVS_TYPE_I8: err = nvs_set_i8(r.handle, key, static_cast<int8_t>(v)); break;
    case NVS_TYPE_U16: err = nvs_set_u16(r.handle, key, static_cast<uint16_t>(v)); break;
    case NVS_TYPE_I16: err = nvs_set_i16(r.handle, key, static_cast<int16_t>(v)); break;
    case NVS_TYPE_U32: err = nvs_set_u32(r.handle, key, static_cast<uint32_t>(v)); break;
    case NVS_TYPE_I32: err = nvs_set_i32(r.handle, key, static_cast<int32_t>(v)); break;
    case NVS_TYPE_U64: err = nvs_set_u64(r.handle, key, v); break;
    case NVS_TYPE_I64: err = nvs_set_i64(r.handle, key, static_cast<int64_t>(v)); break;
    case NVS_TYPE_STR:
      memcpy(r.str, data, len);
      r.str[len] = 0;
      err = nvs_set_str(r.handle, key, r.str);
      break;
    case NVS_TYPE_BLOB: err = nvs_set_blob(r.handle, key, data, len); break;
    default: break;
  }
  if (err != ESP_OK) ESP_LOGE(TAG, "odtwarzanie %s/%s: %s", ns, key, esp_err_to_name(err));
  return err == ESP_OK;
}

// ---- konto SUPLA przy nieudanym odtwarzaniu ---------------------------------------------------------------------------------
// GUID i AuthKey to tożsamość bramki w SUPLA Cloud; e-mail i serwer wskazują konto. Gdy odtwarzanie kopii się nie uda, NVS jest
// czyszczone, ale te cztery wpisy wracają: bramka po ustawieniu Wi-Fi łączy się jako to samo urządzenie (z reakcjami,
// powiadomieniami i scenami w Cloud), a nie jako nowe.

namespace {
constexpr size_t kIdentityCount = 4, kIdentityMax = 256;
const char* const kIdentityKey[kIdentityCount] = {"guid", "authkey", "email", "suplaserver"};
constexpr bool kIdentityBlob[kIdentityCount] = {true, true, false, false};
struct Identity {
  bool has[kIdentityCount];
  size_t len[kIdentityCount];                  // napis: bez końcowego zera
  char value[kIdentityCount][kIdentityMax + 1];  // napis: z końcowym zerem
  bool complete() const { return has[0] && has[1]; }
};
}  // namespace

static int identity_slot(const char* ns, const char* key) {
  if (strcmp(ns, "supla") != 0) return -1;
  for (size_t i = 0; i < kIdentityCount; i++)
    if (strcmp(key, kIdentityKey[i]) == 0) return static_cast<int>(i);
  return -1;
}

// Wpisy konta z pliku kopii (walk() z tą funkcją niczego nie zapisuje).
static bool identity_collect(void* ctx, const char* ns, const char* key, uint8_t type, const uint8_t* data, size_t len) {
  Identity& id = *static_cast<Identity*>(ctx);
  const int i = identity_slot(ns, key);
  if (i < 0 || len > kIdentityMax || type != (kIdentityBlob[i] ? NVS_TYPE_BLOB : NVS_TYPE_STR)) return true;
  memcpy(id.value[i], data, len);
  id.value[i][len] = 0;
  id.len[i] = len;
  id.has[i] = true;
  return true;
}

// Wpisy konta z bieżącego NVS (przed skasowaniem).
static void identity_read(Identity* id) {
  nvs_handle_t h;
  if (nvs_open("supla", NVS_READONLY, &h) != ESP_OK) return;
  for (size_t i = 0; i < kIdentityCount; i++) {
    size_t len = kIdentityMax + 1;
    const esp_err_t err = kIdentityBlob[i] ? nvs_get_blob(h, kIdentityKey[i], id->value[i], &len)
                                           : nvs_get_str(h, kIdentityKey[i], id->value[i], &len);
    if (err != ESP_OK || len > kIdentityMax + (kIdentityBlob[i] ? 0 : 1)) continue;
    if (!kIdentityBlob[i] && len > 0) len--;
    id->value[i][len] = 0;
    id->len[i] = len;
    id->has[i] = true;
  }
  nvs_close(h);
}

static bool identity_write(const Identity& id) {
  nvs_handle_t h;
  if (nvs_open("supla", NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok = true;
  for (size_t i = 0; i < kIdentityCount; i++) {
    if (!id.has[i]) continue;
    const esp_err_t err = kIdentityBlob[i] ? nvs_set_blob(h, kIdentityKey[i], id.value[i], id.len[i]) : nvs_set_str(h, kIdentityKey[i], id.value[i]);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "zapis supla/%s: %s", kIdentityKey[i], esp_err_to_name(err));
      ok = false;
    }
  }
  ok = nvs_commit(h) == ESP_OK && ok;
  nvs_close(h);
  return ok;
}

// ---- poczekalnia -------------------------------------------------------------------------------------------------------------

static const esp_partition_t* stage_partition() { return esp_ota_get_next_update_partition(nullptr); }

static uint8_t* stage_load(const esp_partition_t* part, size_t size) {
  uint8_t* f = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM));
  if (f && esp_partition_read(part, kStageData, f, size) != ESP_OK) {
    free(f);
    f = nullptr;
  }
  return f;
}

const char* backup_stage_begin(size_t size) {
  if (size < kHeader + 1 + kSha || size > kBackupMaxSize) return "To nie jest plik kopii zapasowej (zły rozmiar).";
  const esp_partition_t* part = stage_partition();
  if (!part || part->size < kStageData + kBackupMaxSize) return "Brak partycji na plik kopii.";
  // Tuż po aktualizacji druga partycja OTA trzyma poprzednie firmware, do którego bramka może jeszcze wrócić.
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY)
    return "Bramka potwierdza jeszcze nowe firmware (90 s po aktualizacji): spróbuj za 2 minuty.";
  const size_t erase = (kStageData + size + 4095) & ~static_cast<size_t>(4095);
  if (esp_partition_erase_range(part, 0, erase) != ESP_OK) return "Nie można przygotować miejsca na plik kopii.";
  return nullptr;
}

const char* backup_stage_write(size_t offset, const uint8_t* data, size_t len) {
  const esp_partition_t* part = stage_partition();
  if (!part || offset + len > kBackupMaxSize) return "Plik kopii za duży.";
  if (esp_partition_write(part, kStageData + offset, data, len) != ESP_OK) return "Błąd zapisu pliku kopii.";
  return nullptr;
}

const char* backup_stage_verify(size_t size, char version[kBackupVersionLen]) {
  const esp_partition_t* part = stage_partition();
  if (!part) return "Brak partycji na plik kopii.";
  uint8_t* f = stage_load(part, size);
  if (!f) return "Brak pamięci.";
  const int count = walk(f, size, nullptr, nullptr);
  if (count >= 0) {
    memcpy(version, f + 12, kBackupVersionLen);
    version[kBackupVersionLen - 1] = 0;
  }
  free(f);
  if (count < 0) return "Plik kopii jest uszkodzony albo niekompletny (zła suma kontrolna lub struktura).";
  if (count == 0) return "Plik kopii jest pusty.";
  return nullptr;
}

const char* backup_stage_commit(size_t size) {
  const esp_partition_t* part = stage_partition();
  if (!part) return "Brak partycji na plik kopii.";
  Marker m = {};
  memcpy(m.magic, kMarkMagic, sizeof(kMarkMagic));
  m.size = static_cast<uint32_t>(size);
  if (esp_partition_read(part, kStageData + size - kSha, m.sha, kSha) != ESP_OK) return "Błąd odczytu pliku kopii.";
  if (esp_partition_write(part, 0, &m, sizeof(m)) != ESP_OK) return "Nie można zapisać znacznika kopii.";
  ESP_LOGW(TAG, "kopia zapasowa (%u B) czeka na odtworzenie przy następnym starcie", static_cast<unsigned>(size));
  return nullptr;
}

namespace {
struct StageOut {
  size_t written;
  bool ok;
};
}  // namespace

// Plik czyszczenia ma kilka KB (Wi-Fi, hasło, dzienniki); 32 KB to duży zapas. Tylko tyle poczekalni jest skasowane.
constexpr size_t kResetMaxSize = 32 * 1024;

static bool stage_out(void* ctx, const uint8_t* data, size_t len) {
  StageOut& s = *static_cast<StageOut*>(ctx);
  s.ok = s.ok && s.written + len <= kResetMaxSize && backup_stage_write(s.written, data, len) == nullptr;
  if (s.ok) s.written += len;
  return s.ok;
}

const char* backup_stage_reset() {
  if (const char* e = backup_stage_begin(kResetMaxSize)) return e;
  StageOut s = {0, true};
  if (!export_entries(stage_out, &s, kept_on_reset, kKindReset) || !s.ok) return "Nie można przygotować czyszczenia (błąd zapisu).";
  char version[kBackupVersionLen];
  // Ponowne sprawdzenie zapisanego pliku. Pusty plik (bramka bez żadnych ustawień Wi-Fi) też zostaje odrzucony.
  if (backup_stage_verify(s.written, version)) return "Nie można przygotować czyszczenia (plik w poczekalni nie przeszedł sprawdzenia).";
  return backup_stage_commit(s.written);
}

// ---- start -------------------------------------------------------------------------------------------------------------------

int backup_restored() { return g_restored; }
bool backup_was_reset() { return g_was_reset; }
bool backup_identity_kept() { return g_identity_kept; }

void backup_apply_pending() {
  const esp_partition_t* part = stage_partition();
  Marker m;
  if (!part || esp_partition_read(part, 0, &m, sizeof(m)) != ESP_OK || memcmp(m.magic, kMarkMagic, sizeof(kMarkMagic)) != 0) return;
  ESP_LOGW(TAG, "w poczekalni jest kopia zapasowa (%u B): odtwarzanie", static_cast<unsigned>(m.size));
  uint8_t* f = nullptr;
  int count = -1;
  if (m.size >= kHeader + 1 + kSha && m.size <= kBackupMaxSize) f = stage_load(part, m.size);
  if (f && memcmp(f + m.size - kSha, m.sha, kSha) == 0) count = walk(f, m.size, nullptr, nullptr);
  const bool reset = count > 0 && f[kKindOffset] == kKindReset;
  if (count <= 0) {
    // Plik nie przeszedł ponownego sprawdzenia: NVS zostaje nietknięte.
    ESP_LOGE(TAG, "kopia w poczekalni jest błędna: pomijam, konfiguracja bez zmian");
    free(f);
    esp_partition_erase_range(part, 0, 4096);
    g_restored = -1;
    return;
  }
  // Konto SUPLA na wypadek nieudanego odtwarzania: z pliku, a gdy go tam nie ma, bieżące (tylko przy kopii z panelu; czyszczenie do
  // stanu początkowego celowo usuwa konto).
  Identity* from_file = static_cast<Identity*>(heap_caps_calloc(1, sizeof(Identity), MALLOC_CAP_SPIRAM));
  Identity* current = static_cast<Identity*>(heap_caps_calloc(1, sizeof(Identity), MALLOC_CAP_SPIRAM));
  Restore r = {};
  r.str = static_cast<char*>(heap_caps_malloc(kValueMax + 1, MALLOC_CAP_SPIRAM));
  if (!from_file || !current || !r.str) {
    ESP_LOGE(TAG, "brak pamięci na odtworzenie: konfiguracja bez zmian, ponowię przy następnym starcie");
    free(from_file);
    free(current);
    free(r.str);
    free(f);
    g_restored = -1;
    return;
  }
  if (from_file) walk(f, m.size, identity_collect, from_file);
  if (current && !reset) identity_read(current);
  // Od tego miejsca przerwa w zasilaniu nie szkodzi: znacznik zostaje do końca, więc odtwarzanie powtórzy się przy następnym starcie.
  esp_err_t deinit_err = nvs_flash_deinit();
  bool ok = deinit_err == ESP_OK && nvs_flash_erase() == ESP_OK && nvs_flash_init() == ESP_OK;
  if (ok) ok = walk(f, m.size, restore_entry, &r) == count;
  if (r.open) {
    nvs_commit(r.handle);
    nvs_close(r.handle);
  }
  free(r.str);
  free(f);
  if (!ok) {
    // Np. brak miejsca w NVS: lepsza czysta bramka niż konfiguracja odtworzona w połowie. Zostaje tylko konto SUPLA (GUID, AuthKey,
    // e-mail, serwer), żeby bramka nie wróciła do SUPLA Cloud jako nowe urządzenie.
    ESP_LOGE(TAG, "odtwarzanie kopii nieudane: konfiguracja wyczyszczona");
    if (deinit_err == ESP_OK) {
      nvs_flash_deinit();
      const esp_err_t erase_err = nvs_flash_erase();
      const esp_err_t init_err = erase_err == ESP_OK ? nvs_flash_init() : erase_err;
      const Identity* keep = from_file->complete() ? from_file : (!reset && current->complete() ? current : nullptr);
      if (init_err == ESP_OK && keep && identity_write(*keep)) {
        g_identity_kept = true;
        ESP_LOGW(TAG, "zachowano konto SUPLA (GUID i AuthKey %s)", keep == from_file ? "z kopii" : "sprzed odtwarzania");
      } else if (keep) {
        ESP_LOGE(TAG, "nie udało się przywrócić NVS i konta SUPLA");
      }
    }
  } else {
    if (reset) ESP_LOGW(TAG, "bramka przywrócona do stanu początkowego (zachowane wpisy: %d)", count);
    else ESP_LOGW(TAG, "odtworzono kopię zapasową: %d wpisów", count);
  }
  free(from_file);
  free(current);
  esp_partition_erase_range(part, 0, 4096);
  g_restored = ok ? count : -1;
  g_was_reset = ok && reset;
}

}  // namespace m2s
