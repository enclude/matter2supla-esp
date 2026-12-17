// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Stan rejestracji kanałów w NVS (m2s/chst, 40 B):
// - registered: numery kanałów przyjęte przez serwer przy ostatniej udanej rejestracji (serwer ma dokładnie te kanały),
// - identity: pierwsze 8 B SHA-256(nazwa serwera małymi literami, tylko [a-z0-9.-], najwyżej 100 znaków; bajt 0; GUID 16 B) - ten sam
//   wzór co w wersji Linux (matter2supla-linux-device, m2s_device.cpp). registered dotyczy tylko tej tożsamości: brak kanału w raporcie
//   innego serwera nie znaczy, że ktoś go usunął,
// - fresh: nowe kanały, których serwer jeszcze nie przyjął; hold_new: serwer blokuje dopisywanie kanałów (po usunięciu kanału
//   w SUPLA Cloud z flagą 0x2000), więc nowe kanały czekają do udanej rejestracji,
// - awaiting_cloud: kanały usunięte w panelu bramki, które serwer jeszcze ma (bramka jest w SUPLA offline do usunięcia ich w Cloud),
// - flags_sent: bramka wysłała flagi usuwania kanałów (serwer ich nigdy nie zdejmuje).
// Brak klucza (bramka sprzed tej wersji) = stan nieznany: do pierwszej udanej rejestracji nic nie dzieje się automatycznie.

#include "m2s_chdel.h"

#include "m2s_supla.h"

#include <SuplaDevice.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <time.h>
#include <mbedtls/sha256.h>
#include <nvs.h>
#include <string.h>
#include <supla-common/proto.h>
#include <supla/channels/channel.h>
#include <supla/device/channel_conflict_resolver.h>
#include <supla/device/register_device.h>
#include <supla/element.h>

#include <atomic>

namespace m2s {

static const char* TAG = "m2s_chdel";
static const char kNs[] = "m2s";
static const char kStateKey[] = "chst";
static const char kRetiredKey[] = "chret";
static const char kSwitchKey[] = "chdel";  // wyłącznik flag: 0 domyślnie (w tej wersji wyłączone), 1 włączone, 2 wyłączone
constexpr int kMaxRetired = 64;
constexpr uint8_t kMaxAutoRestarts = 2;

constexpr uint8_t kStateVersion = 1;
constexpr uint8_t kHoldNew = 0x01;
constexpr uint8_t kFlagsSent = 0x02;
constexpr uint8_t kIdentitySet = 0x04;
constexpr int32_t kDeletionFlags = SUPLA_DEVICE_FLAG_ALWAYS_ALLOW_CHANNEL_DELETION | SUPLA_DEVICE_FLAG_BLOCK_ADDING_CHANNELS_AFTER_DELETION;

struct ChState {
  uint8_t version;
  uint8_t flags;  // kHoldNew, kFlagsSent, kIdentitySet
  uint8_t loops;  // automatyczne restarty z rzędu bez udanej rejestracji
  uint8_t reserved[5];
  uint8_t identity[8];
  uint64_t registered;
  uint64_t fresh;
  uint64_t awaiting_cloud;
};
static_assert(sizeof(ChState) == 40, "rozmiar m2s/chst");

static_assert(sizeof(ChdelRetired) == 24, "rozmiar rekordu m2s/chret");

static ChState g_st = {};
static bool g_st_loaded = false;  // klucz był w NVS
static portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
static ChdelRetired g_retired[kMaxRetired];
static int g_retired_count = 0;
static ChdelReport g_report = {};
static bool g_restarts_blocked = false;
static uint8_t g_switch = 0;
static bool g_flags_now = false;
static std::atomic<bool> g_restart_pending{false};
// Zapis m2s/chst i m2s/chret: kopia stanu i zapis w NVS pod jednym muteksem (zapis do flash nie może być w sekcji krytycznej g_lock),
// żeby zapis z zadania SUPLA (onRegistered) i z parowania albo panelu (chdel_on_added) nie zapisał w NVS starszej kopii jako ostatniej.
static SemaphoreHandle_t save_mutex() {
  static StaticSemaphore_t buf;
  static SemaphoreHandle_t m = xSemaphoreCreateMutexStatic(&buf);  // przy pierwszym użyciu (statyczne lokalne: inicjalizacja bezpieczna wątkowo)
  return m;
}

static bool state_save() {
  xSemaphoreTake(save_mutex(), portMAX_DELAY);
  ChState copy;
  portENTER_CRITICAL(&g_lock);
  g_st.version = kStateVersion;
  copy = g_st;
  portEXIT_CRITICAL(&g_lock);
  nvs_handle_t h;
  bool ok = nvs_open(kNs, NVS_READWRITE, &h) == ESP_OK;
  if (ok) {
    ok = nvs_set_blob(h, kStateKey, &copy, sizeof(copy)) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
  }
  if (ok) g_st_loaded = true;
  xSemaphoreGive(save_mutex());
  if (!ok) ESP_LOGE(TAG, "nie zapisano stanu kanałów (m2s/chst)");
  return ok;
}

static void retired_save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  const esp_err_t err = g_retired_count > 0 ? nvs_set_blob(h, kRetiredKey, g_retired, g_retired_count * sizeof(ChdelRetired)) : nvs_erase_key(h, kRetiredKey);
  if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) nvs_commit(h);
  nvs_close(h);
}

void chdel_load() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  ChState st = {};
  size_t len = sizeof(st);
  if (nvs_get_blob(h, kStateKey, &st, &len) == ESP_OK && len == sizeof(st) && st.version == kStateVersion) {
    g_st = st;
    g_st_loaded = true;
  }
  size_t rlen = sizeof(g_retired);
  if (nvs_get_blob(h, kRetiredKey, g_retired, &rlen) == ESP_OK) g_retired_count = static_cast<int>(rlen / sizeof(ChdelRetired));
  const bool has_switch = nvs_get_u8(h, kSwitchKey, &g_switch) == ESP_OK;
  nvs_close(h);
  if (!has_switch) {
    // Pierwszy start tej wersji: bramka z kanałami (z terenu) dostaje wyłącznik „wyłączone”, żeby przyszła wersja z flagami domyślnie
    // włączonymi nie włączyła ich jej bez decyzji właściciela.
    g_switch = registry_count() > 0 ? 2 : 0;
    if (g_switch != 0) chdel_set_switch(g_switch);
  }
  ESP_LOGI(TAG, "stan kanałów: %s, przyjęte 0x%llx, nowe 0x%llx, czekają na Cloud 0x%llx%s%s", g_st_loaded ? "zapisany" : "nieznany",
           (unsigned long long)g_st.registered, (unsigned long long)g_st.fresh, (unsigned long long)g_st.awaiting_cloud,
           (g_st.flags & kHoldNew) ? ", nowe kanały wstrzymane" : "", (g_st.flags & kFlagsSent) ? ", flagi wysłane" : "");
}

bool chdel_entry_held(int index) {
  if (index < 0 || index >= 64 || !(g_st.flags & kHoldNew) || !((g_st.fresh >> index) & 1)) return false;
  return !entry_retired(registry_get(index));
}

void chdel_on_added(int index) {
  if (index < 0 || index >= 64) return;
  portENTER_CRITICAL(&g_lock);
  g_st.fresh |= 1ULL << index;
  portEXIT_CRITICAL(&g_lock);
  state_save();
}

void chdel_forget_registration() {
  portENTER_CRITICAL(&g_lock);
  g_st.registered = 0;
  g_st.awaiting_cloud = 0;
  g_st.flags &= static_cast<uint8_t>(~(kHoldNew | kIdentitySet));
  memset(g_st.identity, 0, sizeof(g_st.identity));
  portEXIT_CRITICAL(&g_lock);
  state_save();
  ESP_LOGI(TAG, "zmiana serwera albo konta SUPLA: przyjęte kanały nieznane do pierwszej udanej rejestracji");
}

void chdel_on_retired(int index, uint8_t reason, uint8_t kind, uint64_t node, uint16_t endpoint) {
  if (index < 0 || index >= 64) return;
  const time_t now = time(nullptr);
  ChdelRetired r = {static_cast<uint8_t>(index), reason, kind, 0, now > 1700000000 ? static_cast<uint32_t>(now) : 0, node, endpoint, {}};
  xSemaphoreTake(save_mutex(), portMAX_DELAY);
  int at = g_retired_count;
  for (int i = 0; i < g_retired_count; i++)
    if (g_retired[i].number == index) at = i;
  if (at == kMaxRetired) {  // nie powinno się zdarzyć (64 numery): najstarszy wypada
    memmove(g_retired, g_retired + 1, (kMaxRetired - 1) * sizeof(ChdelRetired));
    at = kMaxRetired - 1;
  }
  g_retired[at] = r;
  if (at == g_retired_count) g_retired_count++;
  retired_save();
  xSemaphoreGive(save_mutex());
  const uint64_t bit = 1ULL << index;
  portENTER_CRITICAL(&g_lock);
  // Usunięty w panelu, a serwer go przyjął: bramka czeka na usunięcie w Cloud (do tego czasu konflikt „brak na urządzeniu”). Stan
  // nieznany (przed pierwszą udaną rejestracją w tej wersji): zachowawczo jak przyjęty, chyba że to nowy kanał, którego serwer jeszcze
  // nie przyjął. Jeśli serwer go jednak nie miał, pierwsza udana rejestracja zdejmie „czeka na Cloud”.
  const bool accepted = (g_st.registered & bit) || (!(g_st.flags & kIdentitySet) && !(g_st.fresh & bit));
  if (reason == kRetirePanel && accepted) g_st.awaiting_cloud |= bit;
  g_st.fresh &= ~bit;
  if (reason == kRetireCloud) g_st.registered &= ~bit;
  portEXIT_CRITICAL(&g_lock);
  state_save();
}

void chdel_on_revived(uint64_t mask) {
  xSemaphoreTake(save_mutex(), portMAX_DELAY);
  int n = 0;
  for (int i = 0; i < g_retired_count; i++)
    if (g_retired[i].number >= 64 || !((mask >> g_retired[i].number) & 1)) g_retired[n++] = g_retired[i];
  const bool list_changed = n != g_retired_count;
  g_retired_count = n;
  if (list_changed) retired_save();
  xSemaphoreGive(save_mutex());
  portENTER_CRITICAL(&g_lock);
  const bool changed = ((g_st.fresh | g_st.awaiting_cloud) & mask) != 0;
  g_st.fresh &= ~mask;
  g_st.awaiting_cloud &= ~mask;
  portEXIT_CRITICAL(&g_lock);
  if (changed && g_st_loaded) state_save();
  ESP_LOGW(TAG, "kanały przywrócone po starszym firmware: 0x%llx", (unsigned long long)mask);
}

bool chdel_set_switch(uint8_t value) {
  if (value > 2) return false;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  const bool ok = nvs_set_u8(h, kSwitchKey, value) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  if (ok) g_switch = value;
  ESP_LOGI(TAG, "wyłącznik flag usuwania kanałów: %u%s", (unsigned)value, ok ? " (działa po restarcie)" : " - błąd zapisu");
  return ok;
}

int chdel_retired_list(ChdelRetired* out, int max) {
  int n = 0;
  for (int i = 0; i < g_retired_count && n < max; i++) out[n++] = g_retired[i];
  return n;
}

void chdel_status(ChdelStatus* out) {
  portENTER_CRITICAL(&g_lock);
  out->known = (g_st.flags & kIdentitySet) != 0;
  out->hold_new = (g_st.flags & kHoldNew) != 0;
  out->flags_sent = (g_st.flags & kFlagsSent) != 0;
  out->registered = g_st.registered;
  out->fresh = g_st.fresh;
  out->awaiting_cloud = g_st.awaiting_cloud;
  portEXIT_CRITICAL(&g_lock);
  out->flags_now = g_flags_now;
  out->restarts_blocked = g_restarts_blocked;
  out->switch_value = g_switch;
}

bool chdel_report(ChdelReport* out) {
  portENTER_CRITICAL(&g_lock);
  *out = g_report;
  portEXIT_CRITICAL(&g_lock);
  return out->active;
}

static void restart_task(void*) {
  // Nowe firmware czeka na zatwierdzenie (app_main.cpp, 90 s po starcie): restart wcześniej to powrót do poprzedniej wersji.
  for (;;) {
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK || state != ESP_OTA_IMG_PENDING_VERIFY) break;
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
  ESP_LOGW(TAG, "restart bramki po zmianie kanałów SUPLA");
  vTaskDelay(pdMS_TO_TICKS(1500));
  esp_restart();
}

void chdel_restart_deferred(bool automatic) {
  if (automatic) {
    if (g_st.loops >= kMaxAutoRestarts) {
      g_restarts_blocked = true;
      ESP_LOGE(TAG, "%u restarty z rzędu bez udanej rejestracji w SUPLA: koniec automatycznych restartów (zobacz panel, Zaawansowane)",
               (unsigned)g_st.loops);
      return;
    }
    portENTER_CRITICAL(&g_lock);
    g_st.loops++;
    portEXIT_CRITICAL(&g_lock);
    state_save();
  }
  if (g_restart_pending.exchange(true)) return;
  // 4096 B jak inne zadania restartu: esp_restart() wykonuje w tym zadaniu procedury zamykania (dziennik restartu, zapis czujników, Wi-Fi).
  if (xTaskCreate(restart_task, "m2s_chrst", 4096, nullptr, 5, nullptr) != pdPASS) g_restart_pending.store(false);
}

static void set_hold_new() {
  portENTER_CRITICAL(&g_lock);
  g_st.flags |= kHoldNew;
  portEXIT_CRITICAL(&g_lock);
  state_save();
}

int chdel_retire_all_confirm() {
  ChdelReport r;
  if (!chdel_report(&r) || r.retire_all == 0) return 0;
  int n = 0;
  for (int i = 0; i < 64; i++)
    if (((r.retire_all >> i) & 1) && channel_retire(i, kRetireCloud)) n++;
  portENTER_CRITICAL(&g_lock);
  g_report.retire_all = 0;
  g_report.retired |= r.retire_all;
  portEXIT_CRITICAL(&g_lock);
  if (n > 0) {
    set_hold_new();
    chdel_restart_deferred(false);
  }
  return n;
}

// Skrót serwera i GUID z konfiguracji supla-device (po SuplaDevice.begin()).
static void identity_hash(uint8_t out[8]) {
  char server[101] = {};
  size_t n = 0;
  const char* src = Supla::RegisterDevice::getServerName();
  for (size_t i = 0; src && src[i] && n < 100; i++) {
    char c = src[i];
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-') server[n++] = c;
  }
  uint8_t digest[32];
  const uint8_t zero = 0;
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);
  mbedtls_sha256_update(&ctx, reinterpret_cast<const uint8_t*>(server), n);
  mbedtls_sha256_update(&ctx, &zero, 1);
  mbedtls_sha256_update(&ctx, reinterpret_cast<const uint8_t*>(Supla::RegisterDevice::getGUID()), SUPLA_GUID_SIZE);
  mbedtls_sha256_finish(&ctx, digest);
  mbedtls_sha256_free(&ctx);
  memcpy(out, digest, 8);
}

// Numery kanałów utworzonych w tym starcie (wysyłanych do serwera).
static uint64_t sent_mask() {
  uint64_t mask = 0;
  for (auto* ch = Supla::Channel::Begin(); ch != nullptr; ch = ch->next()) {
    const int n = ch->getChannelNumber();
    if (n >= 0 && n < 64) mask |= 1ULL << n;
  }
  return mask;
}

static void log_numbers(const char* what, const uint64_t* words, int count) {
  char buf[200];
  size_t n = 0;
  buf[0] = 0;
  for (int i = 0; i < count * 64 && n + 6 < sizeof(buf); i++)
    if ((words[i / 64] >> (i % 64)) & 1) n += snprintf(buf + n, sizeof(buf) - n, "%s%d", n ? ", " : "", i);
  if (n) ESP_LOGW(TAG, "konflikt kanałów: %s: %s", what, buf);
}

// Element bez kanału: resolver konfliktu kanałów i zapis przyjętych kanałów po udanej rejestracji.
class ChannelGuard : public Supla::Element, public Supla::Device::ChannelConflictResolver {
 public:
  void onInit() override {
    // addChannelConflictResolver, nie setChannelConflictResolver (ten czyści listę resolverów). Resolver działa zawsze, także bez flag.
    SuplaDevice.addChannelConflictResolver(this);
    // Flagi urządzenia (jak multi_ds_handler_base.cpp): każdy kanał usuwalny w Cloud, a po usunięciu serwer nie dopisze go z powrotem
    // jako nowego. Serwer łączy flagi z zapisanymi i nigdy ich nie zdejmuje, więc tylko gdy: właściciel je włączył, firmware jest
    // zatwierdzone (po nieudanej aktualizacji wróciłoby starsze, bez resolvera), numeracja się zgadza i bramka ma tożsamość SUPLA.
    esp_ota_img_states_t state = ESP_OTA_IMG_VALID;
    const bool pending = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
    const char* why = g_switch != 1 ? "wyłączone (Zaawansowane, Usuwanie kanałów SUPLA)"
                      : pending ? "nowe firmware jeszcze niezatwierdzone (flagi po następnym starcie)"
                      : !channel_numbering_ok() ? "numeracja kanałów niezgodna z rejestrem"
                      : supla_identity_missing() ? "brak tożsamości SUPLA" : nullptr;
    if (why) {
      ESP_LOGI(TAG, "flagi usuwania kanałów nie są wysyłane: %s", why);
      return;
    }
    SuplaDevice.addFlags(kDeletionFlags);
    g_flags_now = true;
    ESP_LOGW(TAG, "flagi usuwania kanałów 0x%x wysyłane do SUPLA (serwer ich nie zdejmie)", (unsigned)kDeletionFlags);
  }

  // Raport przychodzi z odpowiedzią na rejestrację (protokół >= 25): bajt na numer kanału, do najwyższego numeru znanego serwerowi.
  // Listy liczymy sami z surowego raportu i kanałów utworzonych w tym starcie, jak w wersji Linux (supla_status.py, evaluate_report).
  bool onChannelConflictReport(uint8_t* report, uint8_t size, bool invalidType, bool missingOnServer, bool missingOnDevice) override {
    if (SuplaDevice.getCurrentStatus() != STATUS_CHANNEL_CONFLICT) {
      ESP_LOGI(TAG, "raport kanałów przy rejestracji bez konfliktu (rozmiar %u): pominięty", (unsigned)size);
      return false;
    }
    if (g_restart_pending.load()) {
      // Wycofanie już zapisane, bramka czeka na restart (np. na zatwierdzenie nowego firmware): kolejne próby rejestracji w tym starcie
      // wysyłają jeszcze stare kanały, więc ich raporty niczego nowego nie mówią.
      ESP_LOGI(TAG, "raport konfliktu kanałów pominięty: bramka czeka na restart");
      return false;
    }
    if (report == nullptr) size = 0;
    ChdelReport r = {};
    r.active = true;
    const time_t now = time(nullptr);
    r.time = now > 1700000000 ? now : 0;
    r.uptime_s = static_cast<uint32_t>(esp_timer_get_time() / 1000000);
    r.size = size;
    memcpy(r.report, report ? report : r.report, size < sizeof(r.report) ? size : sizeof(r.report));
    const uint64_t local = sent_mask();
    for (int i = 0; i < size && i < 128; i++) {
      const bool on_server = report[i] & CHANNEL_REPORT_CHANNEL_REGISTERED;
      const bool on_device = i < 64 && ((local >> i) & 1);
      const uint64_t bit = 1ULL << (i % 64);
      if (on_device && !on_server) r.missing_on_server[i / 64] |= bit;
      else if (!on_device && on_server) r.missing_on_device[i / 64] |= bit;
      else if (on_device && (report[i] & CHANNEL_REPORT_INCORRECT_CHANNEL_TYPE)) r.invalid_type[i / 64] |= bit;
    }
    // Raport sięga tylko do najwyższego numeru znanego serwerowi: wyższych numerów serwer nie ma.
    for (int i = size; i < 64; i++)
      if ((local >> i) & 1) r.missing_on_server[0] |= 1ULL << i;
    uint8_t id[8];
    identity_hash(id);
    portENTER_CRITICAL(&g_lock);
    const ChState st = g_st;
    portEXIT_CRITICAL(&g_lock);
    const bool same = (st.flags & kIdentitySet) && memcmp(st.identity, id, sizeof(id)) == 0;
    r.other_identity = (st.flags & kIdentitySet) && !same && st.registered != 0;
    const uint64_t registered = same ? st.registered : 0;
    const uint64_t missing = r.missing_on_server[0];
    uint64_t retire = missing & registered;
    const uint64_t hold = missing & st.fresh & ~registered;
    r.unknown = missing & ~retire & ~hold;
    if (!channel_numbering_ok()) {
      // Numery kanałów niezgodne z rejestrem: raport nie mówi wtedy nic pewnego o kanałach bramki.
      r.unknown = missing;
      retire = 0;
    }
    bool restart = false;
    if (retire != 0 && (local & ~retire & ~st.fresh) == 0) {
      // Serwer nie ma żadnego dotychczasowego kanału bramki: nie wycofujemy wszystkiego naraz bez potwierdzenia w panelu.
      r.retire_all = retire;
    } else if (retire != 0) {
      for (int i = 0; i < 64; i++)
        if (((retire >> i) & 1) && channel_retire(i, kRetireCloud)) r.retired |= 1ULL << i;
      // Po usunięciu kanału w Cloud serwer blokuje dopisywanie kanałów do udanej rejestracji: nowe kanały czekają.
      set_hold_new();
      r.held = (st.fresh & local) != 0;
      restart = r.retired != 0;
    } else if (hold != 0) {
      r.held = true;
      if (!(st.flags & kHoldNew)) {
        set_hold_new();
        restart = true;
      }
    }
    ESP_LOGW(TAG, "konflikt kanałów: raport %u B (supla-device: brak na serwerze %d, brak w bramce %d, zły typ %d)", (unsigned)size,
             missingOnServer, missingOnDevice, invalidType);
    log_numbers("brak na serwerze", r.missing_on_server, 2);
    log_numbers("brak w bramce", r.missing_on_device, 2);
    log_numbers("inny typ", r.invalid_type, 2);
    log_numbers("usunięte w SUPLA Cloud - wycofane", &r.retired, 1);
    log_numbers("usunięte w SUPLA Cloud - czekają na potwierdzenie w panelu", &r.retire_all, 1);
    log_numbers("brak na serwerze, stan nieznany - bez zmian", &r.unknown, 1);
    if (r.other_identity) ESP_LOGW(TAG, "konflikt kanałów: raport od innego serwera albo dla innego GUID niż przyjęte kanały - bez zmian");
    if (r.held) ESP_LOGW(TAG, "konflikt kanałów: nowe kanały wstrzymane do udanej rejestracji");
    portENTER_CRITICAL(&g_lock);
    g_report = r;
    portEXIT_CRITICAL(&g_lock);
    if (restart) chdel_restart_deferred(true);
    // Niczego nie rozwiązujemy w biegu (usuwanie obiektów kanałów jest ryzykowne): zapis w NVS i restart bramki.
    return false;
  }

  void onRegistered(Supla::Protocol::SuplaSrpc* srpc) override {
    Supla::Element::onRegistered(srpc);
    uint8_t id[8];
    identity_hash(id);
    const uint64_t sent = sent_mask();
    const bool flags = (Supla::RegisterDevice::getRegDevHeaderPtr()->Flags & kDeletionFlags) == kDeletionFlags;
    portENTER_CRITICAL(&g_lock);
    const ChState before = g_st;
    memcpy(g_st.identity, id, sizeof(id));
    g_st.flags |= kIdentitySet;
    // Udana rejestracja: serwer ma dokładnie wysłane kanały (usunięte w panelu też już usunięto w Cloud), blokada dopisywania zdjęta.
    g_st.registered = sent;
    g_st.awaiting_cloud = 0;
    g_st.fresh &= ~sent;
    g_st.flags &= static_cast<uint8_t>(~kHoldNew);
    if (flags) g_st.flags |= kFlagsSent;
    g_st.loops = 0;
    const bool changed = memcmp(&before, &g_st, sizeof(g_st)) != 0;
    // Nowe kanały wstrzymane w tym starcie: serwer zdjął blokadę, więc restart, żeby je dopisać.
    const bool held = (before.flags & kHoldNew) && (before.fresh & ~sent) != 0;
    g_report.active = false;
    portEXIT_CRITICAL(&g_lock);
    ESP_LOGI(TAG, "rejestracja udana: kanały przyjęte przez serwer 0x%llx%s", (unsigned long long)sent, flags ? ", flagi usuwania kanałów wysłane" : "");
    if (changed || !g_st_loaded) state_save();
    if (held) {
      ESP_LOGI(TAG, "nowe kanały czekały na udaną rejestrację: restart, żeby je dopisać");
      chdel_restart_deferred(false);
    }
  }
};

void chdel_begin() { new ChannelGuard(); }

}  // namespace m2s
