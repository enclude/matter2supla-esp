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
#include <freertos/FreeRTOS.h>
#include <mbedtls/sha256.h>
#include <nvs.h>
#include <string.h>
#include <supla-common/proto.h>
#include <supla/channels/channel.h>
#include <supla/device/register_device.h>
#include <supla/element.h>

namespace m2s {

static const char* TAG = "m2s_chdel";
static const char kNs[] = "m2s";
static const char kStateKey[] = "chst";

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

static ChState g_st = {};
static bool g_st_loaded = false;  // klucz był w NVS
static portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;

static bool state_save() {
  ChState copy;
  portENTER_CRITICAL(&g_lock);
  g_st.version = kStateVersion;
  copy = g_st;
  portEXIT_CRITICAL(&g_lock);
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  const bool ok = nvs_set_blob(h, kStateKey, &copy, sizeof(copy)) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  if (ok) g_st_loaded = true;
  else ESP_LOGE(TAG, "nie zapisano stanu kanałów (m2s/chst)");
  return ok;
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
  nvs_close(h);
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

// Element bez kanału: zapis przyjętych kanałów po udanej rejestracji.
class ChannelGuard : public Supla::Element {
 public:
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
    portEXIT_CRITICAL(&g_lock);
    ESP_LOGI(TAG, "rejestracja udana: kanały przyjęte przez serwer 0x%llx%s", (unsigned long long)sent, flags ? ", flagi usuwania kanałów wysłane" : "");
    if (changed || !g_st_loaded) state_save();
  }
};

void chdel_begin() { new ChannelGuard(); }

}  // namespace m2s
