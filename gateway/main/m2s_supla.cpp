// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_auth.h"
#include "m2s_chdel.h"
#include "m2s_clock.h"
#include "m2s_devinfo.h"
#include "m2s_energy.h"
#include "m2s_level.h"
#include "m2s_notify.h"
#include "m2s_ota.h"
#include "m2s_supla.h"

#include <SuplaDevice.h>
#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <nvs.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <supla/control/lighting_pwm_base.h>
#include <supla/control/roller_shutter.h>
#include <supla/control/virtual_relay.h>
#include <supla/sensor/electricity_meter.h>
#include <supla/sensor/binary_base.h>
#include <supla/sensor/general_purpose_measurement.h>
#include <supla/sensor/therm_hygro_meter.h>
#include <supla/sensor/thermometer.h>
#include <math.h>
#include <supla/device/sw_update.h>
#include <supla/storage/storage.h>
#include <supla/time.h>
#include <supla/channels/channel.h>
#include <esp_idf_web_server.h>
#include <supla/actions.h>
#include <supla/network/html/device_info.h>
#include <supla/network/html/protocol_parameters.h>
#include <supla/network/html/wifi_parameters.h>

#include <atomic>

#include "m2s_config.h"
#include "m2s_matter.h"
#include "m2s_network.h"
#include "m2s_remote.h"
#include "m2s_rules.h"
#include "m2s_web.h"

extern const uint8_t suplaOrgCertPemStart[] asm("_binary_supla_org_cert_pem_start");

// Aktualizacje oprogramowania przez SUPLA są wyłączone (OTA bramki będzie osobnym mechanizmem).
Supla::Device::SwUpdate* Supla::Device::SwUpdate::Create(SuplaDeviceClass*, const char*, Supla::SwUpdateMode) {
  return nullptr;
}

namespace m2s {

static const char* TAG = "m2s_supla";
constexpr unsigned char kSuplaProtoVersion = 28;  // SuplaDevice.begin(): co najmniej 25 (raport konfliktu kanałów)
static const char kNs[] = "m2s";
static const char kKey[] = "devs";

static Entry g_entries[kMaxEntries];
static int g_count = 0;
static M2sConfig* g_config = nullptr;

// ---- rejestr -------------------------------------------------------------------------------------------------------

static void registry_load() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t len = sizeof(g_entries);
  if (nvs_get_blob(h, kKey, g_entries, &len) == ESP_OK) g_count = static_cast<int>(len / sizeof(Entry));
  nvs_close(h);
}

static bool registry_save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  const bool ok = nvs_set_blob(h, kKey, g_entries, g_count * sizeof(Entry)) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

// Nagrobek (kEntryDetached | kEntryRetired) przejęty przez firmware sprzed usuwania kanałów (<= 0.1.38): jego virtual_create bierze
// pierwszy odłączony wpis tego samego rodzaju i zdejmuje tylko kEntryDetached, więc zostaje sam kEntryRetired. Starsze firmware
// utworzyło pod tym numerem zwykły kanał i zarejestrowało go w SUPLA: numer nie jest już usunięty (inaczej kanał by nie powstał,
// a serwer zgłosiłby konflikt „brak w bramce”). Zwraca numery przywróconych kanałów.
static uint64_t registry_revive_legacy() {
  uint64_t revived = 0;
  for (int i = 0; i < g_count && i < 64; i++) {
    if ((g_entries[i].flags & (kEntryDetached | kEntryRetired)) != kEntryRetired) continue;
    g_entries[i].flags &= static_cast<uint8_t>(~kEntryRetired);
    revived |= 1ULL << i;
    ESP_LOGW(TAG, "kanał %d (%s): usunięty z SUPLA, ale ponownie użyty przez starsze firmware - przywrócony", i, kind_name(g_entries[i].kind));
  }
  if (revived != 0 && !registry_save()) ESP_LOGE(TAG, "nie zapisano rejestru po przywróceniu kanałów");
  return revived;
}

int registry_count() { return g_count; }
const Entry* registry_get(int index) { return (index >= 0 && index < g_count) ? &g_entries[index] : nullptr; }

int active_count() {
  int n = 0;
  for (int i = 0; i < g_count; i++) n += !(g_entries[i].flags & kEntryRetired);
  return n;
}

bool registry_add(uint64_t node, uint16_t endpoint, uint8_t kind, uint32_t extra) {
  // Nagrobek nie blokuje ponownego dodania: urządzenie wraca pod nowym numerem (usunięty numer nie wraca).
  for (int i = 0; i < g_count; i++) {
    if (g_entries[i].flags & kEntryRetired) continue;
    if (g_entries[i].node == node && g_entries[i].endpoint == endpoint && g_entries[i].kind == kind) return false;
  }
  if (g_count >= kMaxEntries) return false;
  g_entries[g_count] = Entry{node, endpoint, kind, 0, extra};
  g_count++;
  if (!registry_save()) return false;
  chdel_on_added(g_count - 1);  // serwer jeszcze go nie przyjął
  return true;
}

// ---- grupy świateł -------------------------------------------------------------------------------------------------------
static Group g_groups[kMaxGroups];
static int g_group_count = 0;
static const char* kGroupKey = "groups";

static void groups_load() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t len = sizeof(g_groups);
  if (nvs_get_blob(h, kGroupKey, g_groups, &len) == ESP_OK) g_group_count = static_cast<int>(len / sizeof(Group));
  nvs_close(h);
}

static bool groups_save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  const bool ok = nvs_set_blob(h, kGroupKey, g_groups, g_group_count * sizeof(Group)) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

int group_count() { return g_group_count; }
const Group* group_get(int index) { return (index >= 0 && index < g_group_count) ? &g_groups[index] : nullptr; }
constexpr uint8_t kGroupRetired = 0x01;  // Group::reserved[0]
bool group_retired(int index) { return index >= 0 && index < g_group_count && (g_groups[index].reserved[0] & kGroupRetired); }

int group_create(uint8_t member_kind) {
  if ((member_kind != kKindLight && member_kind != kKindRgbLight) || g_group_count >= kMaxGroups) return -1;
  const int index = g_group_count;
  g_groups[index] = Group{member_kind, 0, {0, 0}, {}};
  g_group_count++;
  if (!groups_save() || !registry_add(0, static_cast<uint16_t>(index), member_kind == kKindRgbLight ? kKindRgbLightGroup : kKindLightGroup)) {
    g_group_count--;
    return -1;
  }
  return index;
}

// Pojedyncze światło i grupa świateł mają w SUPLA kanał tego samego typu (MatterLight, biel albo RGB), więc wpis rejestru można
// przepisać w miejscu: numer kanału, typ, nazwa i historia w SUPLA zostają, a za kanałem stoi teraz grupa z tą żarówką.
int group_from_channel(int index) {
  if (index < 0 || index >= g_count || g_group_count >= kMaxGroups) return -1;
  Entry& e = g_entries[index];
  if ((e.kind != kKindLight && e.kind != kKindRgbLight) || (e.flags & kEntryDetached)) return -1;
  const int g = g_group_count;
  g_groups[g] = Group{e.kind, 1, {0, 0}, {}};
  g_groups[g].m[0] = GroupMember{e.node, e.endpoint, 0};
  g_group_count++;
  if (!groups_save()) {
    g_group_count--;
    return -1;
  }
  const Entry old = e;
  e = Entry{0, static_cast<uint16_t>(g), old.kind == kKindRgbLight ? kKindRgbLightGroup : kKindLightGroup, 0, 0};
  if (!registry_save()) {
    e = old;
    g_group_count--;
    groups_save();
    return -1;
  }
  ESP_LOGI(TAG, "kanał %d (węzeł %llu/%u) zamieniony w grupę %d", index, (unsigned long long)old.node, (unsigned)old.endpoint, g + 1);
  return g;
}

bool group_add_member(int group, uint64_t node, uint16_t endpoint, uint8_t member_kind) {
  if (group < 0 || group >= g_group_count || g_groups[group].kind != member_kind || group_retired(group)) return false;
  Group& g = g_groups[group];
  for (int k = 0; k < g.count; k++)
    if (g.m[k].node == node && g.m[k].endpoint == endpoint) return false;
  if (g.count >= kMaxMembers) return false;
  g.m[g.count++] = GroupMember{node, endpoint, 0};
  return groups_save();
}

bool group_remove_member(int group, int member) {
  if (group < 0 || group >= g_group_count) return false;
  Group& g = g_groups[group];
  if (member < 0 || member >= g.count) return false;
  const Group old = g;
  for (int k = member; k + 1 < g.count; k++) g.m[k] = g.m[k + 1];
  g.count--;
  g.m[g.count] = GroupMember{};
  if (!groups_save()) {
    g = old;
    return false;
  }
  ESP_LOGI(TAG, "grupa %d: usunięto żarówkę %llu/%u", group + 1, (unsigned long long)old.m[member].node, (unsigned)old.m[member].endpoint);
  return true;
}

// ---- żarówki bez grupy ---------------------------------------------------------------------------------------------------------
// Żarówka usunięta z ostatniej grupy nie ma kanału, więc znikałaby z panelu; zapamiętujemy ją (węzeł, endpoint, rodzaj), żeby można ją
// było przypisać do grupy z powrotem bez ponownego parowania.
static const char kLooseKey[] = "loose";
constexpr int kMaxLoose = 16;

static bool bulb_in_use(uint64_t node, uint16_t endpoint) {
  for (int i = 0; i < g_count; i++) {
    const Entry& e = g_entries[i];
    if ((e.kind == kKindLight || e.kind == kKindRgbLight) && e.node == node && e.endpoint == endpoint && !(e.flags & kEntryDetached)) return true;
  }
  for (int g = 0; g < g_group_count; g++)
    for (int k = 0; k < g_groups[g].count; k++)
      if (g_groups[g].m[k].node == node && g_groups[g].m[k].endpoint == endpoint) return true;
  return false;
}

int loose_bulbs(LooseBulb* out, int max) {
  LooseBulb all[kMaxLoose] = {};
  size_t len = sizeof(all);
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_blob(h, kLooseKey, all, &len) != ESP_OK) len = 0;
  nvs_close(h);
  int n = 0;
  for (size_t i = 0; i < len / sizeof(LooseBulb) && n < max; i++)
    if (all[i].node != 0 && !bulb_in_use(all[i].node, all[i].endpoint)) out[n++] = all[i];
  return n;
}

static void loose_add(uint64_t node, uint16_t endpoint, uint8_t kind) {
  LooseBulb list[kMaxLoose] = {};
  int n = loose_bulbs(list, kMaxLoose);  // bez żarówek już w użyciu
  for (int i = 0; i < n; i++)
    if (list[i].node == node && list[i].endpoint == endpoint) return;
  if (n == kMaxLoose) {  // pełna lista: najstarsza wypada
    memmove(list, list + 1, (kMaxLoose - 1) * sizeof(LooseBulb));
    n--;
  }
  list[n++] = LooseBulb{node, endpoint, kind, 0, 0};
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kLooseKey, list, n * sizeof(LooseBulb)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

int groups_assign(const BulbAssign* list, int n, char* msg, size_t msg_size) {
  static Group next[kMaxGroups];
  memcpy(next, g_groups, sizeof(next));
  int changes = 0;
  for (int b = 0; b < n; b++) {
    const BulbAssign& a = list[b];
    if (a.node == 0 || (a.kind != kKindLight && a.kind != kKindRgbLight)) continue;
    for (int g = 0; g < g_group_count; g++) {
      Group& grp = next[g];
      if (grp.kind != a.kind || (grp.reserved[0] & kGroupRetired)) continue;
      int at = -1;
      for (int k = 0; k < grp.count; k++)
        if (grp.m[k].node == a.node && grp.m[k].endpoint == a.endpoint) at = k;
      const bool want = (a.mask >> g) & 1;
      if (want && at < 0) {
        if (grp.count >= kMaxMembers) {
          snprintf(msg, msg_size, "Nie zmieniono: grupa %d jest pełna (najwyżej %d żarówek).", g + 1, kMaxMembers);
          return -1;
        }
        grp.m[grp.count++] = GroupMember{a.node, a.endpoint, 0};
        changes++;
      } else if (!want && at >= 0) {
        for (int k = at; k + 1 < grp.count; k++) grp.m[k] = grp.m[k + 1];
        grp.count--;
        grp.m[grp.count] = GroupMember{};
        changes++;
      }
    }
  }
  if (changes == 0) {
    snprintf(msg, msg_size, "Przypisanie do grup bez zmian.");
    return 0;
  }
  static Group old[kMaxGroups];
  memcpy(old, g_groups, sizeof(old));
  memcpy(g_groups, next, sizeof(g_groups));
  if (!groups_save()) {
    memcpy(g_groups, old, sizeof(g_groups));
    snprintf(msg, msg_size, "Nie udało się zapisać grup.");
    return -1;
  }
  for (int b = 0; b < n; b++)
    if (list[b].node != 0 && !bulb_in_use(list[b].node, list[b].endpoint)) loose_add(list[b].node, list[b].endpoint, list[b].kind);
  snprintf(msg, msg_size, "Zapisano przypisanie do grup (zmiany: %d). Bramka restartuje się.", changes);
  ESP_LOGI(TAG, "%s", msg);
  return changes;
}

// ---- kanały wirtualne (rejestr) -------------------------------------------------------------------------------------------

int virtual_count() {
  int n = 0;
  for (int i = 0; i < g_count; i++) n += is_virtual_kind(g_entries[i].kind) && !(g_entries[i].flags & kEntryDetached);
  return n;
}

int virtual_create(uint8_t kind, const char* name, bool* restart) {
  *restart = false;
  if (!is_virtual_kind(kind) || virtual_count() >= kMaxVirtual) return -1;
  // Wolny kanał musi być tego samego rodzaju: typu kanału SUPLA nie wolno zmieniać. total = numer kolejny w tym rodzaju.
  int index = -1, total = 0;
  for (int i = 0; i < g_count; i++) {
    if (g_entries[i].kind != kind) continue;
    total++;
    if (index < 0 && (g_entries[i].flags & kEntryDetached) && !(g_entries[i].flags & kEntryRetired)) index = i;  // usunięty z SUPLA nie wraca
  }
  if (index >= 0) {
    g_entries[index].flags &= ~kEntryDetached;
    if (!registry_save()) {
      g_entries[index].flags |= kEntryDetached;
      return -1;
    }
  } else {
    if (!registry_add(0, static_cast<uint16_t>(total), kind)) return -1;
    index = g_count - 1;
    *restart = true;
  }
  channel_set_name(index, name ? name : "");
  return index;
}

// Usuwa wszystko, co odnosi się do kanału: reguły czujników i progowe, akcje pilotów, reguły powiadomień o kanale.
static void forget_channel_refs(int index) {
  rules_forget_channel(index);
  for (int r = 0; r < remote_count(); r++) {
    RemoteRule rules[kMaxRemoteRules];
    memcpy(rules, remote_get(r)->rule, sizeof(rules));
    bool changed = false;
    for (auto& x : rules)
      if (x.channel == index) { x = RemoteRule{-1, kActNone}; changed = true; }
    if (changed) remote_set_rules(r, rules, kMaxRemoteRules);
  }
  for (int i = notify_rule_count() - 1; i >= 0; i--) {
    NotifyRule nr;
    if (notify_rule_get(i, &nr) && (nr.type == kNotifySensor || nr.type == kNotifyLevel) && nr.src == index) notify_rule_remove(i);
  }
}

bool virtual_remove(int index) {
  if (index < 0 || index >= g_count || !is_virtual_kind(g_entries[index].kind) || (g_entries[index].flags & kEntryDetached)) return false;
  g_entries[index].flags |= kEntryDetached;
  if (!registry_save()) {
    g_entries[index].flags &= ~kEntryDetached;
    return false;
  }
  // Wolny kanał dostanie kiedyś nowy kanał wirtualny: nic, co odnosiło się do starego, nie może przejść na nowy.
  forget_channel_refs(index);
  channel_set_name(index, "");
  return true;
}

// ---- nazwy kanałów w panelu ---------------------------------------------------------------------------------------------------
// Każda nazwa w osobnym kluczu NVS "cn<nr>". Do SUPLA trafia tylko jako nazwa początkowa kanału (patrz final_caption); nazwy nadanej
// w aplikacji albo w SUPLA Cloud nie zmienia.
constexpr size_t kNameMax = kChannelNameMax;  // bajty UTF-8 z zakończeniem (32 znaki z polskimi literami)
static char (*g_names)[kNameMax] = nullptr;

static void names_load() {
  g_names = static_cast<char (*)[kNameMax]>(heap_caps_calloc(kMaxEntries, kNameMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_names) return;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  for (int i = 0; i < kMaxEntries; i++) {
    char key[8];
    snprintf(key, sizeof(key), "cn%d", i);
    size_t len = kNameMax;
    if (nvs_get_str(h, key, g_names[i], &len) != ESP_OK) g_names[i][0] = 0;
  }
  nvs_close(h);
}

const char* channel_name(int index) { return (g_names && index >= 0 && index < kMaxEntries) ? g_names[index] : ""; }

void clean_name(const char* name, char* out, size_t size) {
  // Bez znaków sterujących i skrajnych spacji; skrócenie na granicy znaku UTF-8.
  size_t n = 0;
  while (*name == ' ') name++;
  for (const char* p = name; *p && n < size - 1; p++) out[n++] = (static_cast<unsigned char>(*p) < 0x20 || *p == 0x7f) ? ' ' : *p;
  if (name[n] != 0) {  // ucięto: bez urwanego znaku wielobajtowego na końcu
    size_t lead = n;
    while (lead > 0 && (static_cast<unsigned char>(out[lead - 1]) & 0xC0) == 0x80) lead--;
    if (lead > 0) {
      const unsigned char c = static_cast<unsigned char>(out[lead - 1]);
      const size_t need = c >= 0xF0 ? 4 : (c >= 0xE0 ? 3 : (c >= 0xC0 ? 2 : 1));
      if (n - (lead - 1) < need) n = lead - 1;
    }
  }
  out[n] = 0;
  while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
  memset(out + n, 0, size - n);
}

bool channel_set_name(int index, const char* name) {
  if (!g_names || index < 0 || index >= g_count) return false;
  char clean[kNameMax] = {};
  clean_name(name, clean, sizeof(clean));
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
  char key[8];
  snprintf(key, sizeof(key), "cn%d", index);
  esp_err_t err = clean[0] ? nvs_set_str(h, key, clean) : nvs_erase_key(h, key);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(h);
  nvs_close(h);
  if (err != ESP_OK) return false;
  memcpy(g_names[index], clean, kNameMax);
  return true;
}

const char* kind_name(uint8_t kind) {
  switch (kind) {
    case kKindMeter: return "licznik energii";
    case kKindLightGroup: return "grupa świateł (biel)";
    case kKindRgbLightGroup: return "grupa świateł (RGB)";
    case kKindLight: return "światło (biel)";
    case kKindRgbLight: return "światło RGB";
    case kKindClimate: return "temperatura i wilgotność";
    case kKindThermo: return "temperatura";
    case kKindCo2: return "CO2";
    case kKindPm25: return "pył PM2.5";
    case kKindLeak: return "czujnik zalania";
    case kKindMotion: return "czujnik ruchu";
    case kKindContact: return "czujnik otwarcia";
    case kKindCover: return "roleta";
    case kKindCoverRelays: return "roleta (2 przekaźniki)";
    case kKindRelay: return "przekaźnik";
    case kKindVirtual: return "przełącznik wirtualny";
    case kKindVirtualDimmer: return "ściemniacz wirtualny";
    case kKindVirtualLight: return "żarówka wirtualna (biel)";
    case kKindVirtualRgb: return "żarówka wirtualna RGB";
    default: return "nieznany rodzaj";
  }
}

const char* kind_short_name(uint8_t kind) {
  switch (kind) {
    case kKindRelay: return "przekaźnik";
    case kKindMeter: return "licznik";
    case kKindLight: return "światło";
    case kKindRgbLight: return "światło RGB";
    case kKindClimate: return "klimat";
    case kKindThermo: return "temperatura";
    case kKindCo2: return "CO2";
    case kKindPm25: return "PM2.5";
    case kKindLeak: return "zalanie";
    case kKindMotion: return "ruch";
    case kKindContact: return "otwarcie";
    case kKindCover:
    case kKindCoverRelays: return "roleta";
    default: return kind_name(kind);
  }
}

const char* kind_caption_suffix(uint8_t kind) { return kind == kKindMeter ? "- licznik" : kind_short_name(kind); }

void name_with_suffix(const char* name, const char* suffix, char* out, size_t size) {
  // Nazwa skrócona tak, żeby dopisek się zmieścił; skracanie na granicy znaku UTF-8 (clean_name).
  const size_t extra = suffix && suffix[0] ? strlen(suffix) + 1 : 0;
  if (extra + 1 >= size) {
    clean_name(name, out, size);
    return;
  }
  clean_name(name, out, size - extra);
  if (extra && out[0]) {
    const size_t n = strlen(out);
    snprintf(out + n, size - n, " %s", suffix);
  } else if (extra) {
    clean_name(suffix, out, size);
  }
}

// ---- nazwy początkowe kanałów w SUPLA ------------------------------------------------------------------------------------------
// supla-device wysyła nazwę początkową po każdej rejestracji (Channel::onRegistered, SUPLA_DCS_CALL_SET_CHANNEL_CAPTION), a serwer
// ustawia ją tylko kanałowi bez nazwy, czyli w praktyce przy pierwszej rejestracji kanału; nazwy nadanej w SUPLA nie zmienia.
// Zasada: (a) nazwa kanału z panelu bramki; (b) dla licznika energii bez własnej nazwy: nazwa kanału przekaźnika tego samego urządzenia
// z panelu z dopiskiem, np. „Lampa salon - licznik”; (c) model urządzenia z rodzajem kanału, np. „KAJPLATS E27 WS G60 clear 470lm światło”,
// „GRILLPLATS Plug - licznik” (sam model, bez producenta; producent tylko wtedy, gdy urządzenie nie podaje modelu); (d) gdy modelu nie
// znamy: „Matter <węzeł> <rodzaj>” jak dawniej. Protokół przyjmuje do 400 bajtów (SUPLA_CAPTION_MAXSIZE 401); bramka trzyma się limitu
// nazw z panelu (71 bajtów UTF-8, kNameMax), skracając nazwę (nie dopisek) na granicy znaku.
static char (*g_captions)[kNameMax] = nullptr;

// Nazwa z modelu urządzenia (c); false, gdy modelu nie znamy.
static bool model_caption(uint64_t node, uint8_t kind, char* out, size_t size) {
  DevInfo d;
  if (node == 0 || !devinfo_get(node, &d) || (d.product[0] == 0 && d.vendor[0] == 0)) return false;
  const char* model = d.product[0] ? d.product : d.vendor;
  // Model zaczynający się od nazwy producenta („IKEA of Sweden X”): bez tego przedrostka.
  const size_t vn = strlen(d.vendor);
  if (d.product[0] && vn && strncasecmp(model, d.vendor, vn) == 0 && model[vn] == ' ' && model[vn + 1]) model += vn + 1;
  name_with_suffix(model, kind_caption_suffix(kind), out, size);
  return out[0] != 0;
}

const char* channel_initial_caption(int index) { return (g_captions && index >= 0 && index < g_count) ? g_captions[index] : ""; }

// ---- odłączanie i zamiana urządzeń ------------------------------------------------------------------------------------
// Typu kanału SUPLA pod istniejącym numerem nie wolno zmieniać (konflikt kanałów; usuwanie kanałów: channel_retire), ale urządzenie
// za kanałem można zmienić: wpis rejestru
// jest przepisywany w miejscu, a numer kanału, nazwa i historia w SUPLA zostają. Zmiany działają po restarcie bramki.

static bool is_group_kind(uint8_t kind) { return kind == kKindLightGroup || kind == kKindRgbLightGroup; }

bool node_in_use(uint64_t node) {
  if (node == 0) return false;
  for (int i = 0; i < g_count; i++)
    if (!is_group_kind(g_entries[i].kind) && g_entries[i].node == node && !(g_entries[i].flags & kEntryDetached)) return true;
  for (int g = 0; g < g_group_count; g++)
    for (int k = 0; k < g_groups[g].count; k++)
      if (g_groups[g].m[k].node == node) return true;
  return remote_has_node(node);  // pilot: bez kanału, ale w użyciu (akcje lokalne)
}

int node_detach(uint64_t node) {
  if (node == 0) return 0;
  int changed = 0;
  bool entries_changed = false, groups_changed = false;
  static LooseBulb removed[kMaxGroups * kMaxMembers];
  int nremoved = 0;
  for (int i = 0; i < g_count; i++) {
    Entry& e = g_entries[i];
    if (is_group_kind(e.kind) || e.node != node || (e.flags & kEntryDetached)) continue;
    e.flags |= kEntryDetached;
    entries_changed = true;
    changed++;
  }
  for (int g = 0; g < g_group_count; g++) {
    Group& grp = g_groups[g];
    for (int k = 0; k < grp.count;) {
      if (grp.m[k].node != node) {
        k++;
        continue;
      }
      removed[nremoved++] = LooseBulb{node, grp.m[k].endpoint, grp.kind, 0, 0};
      for (int j = k; j + 1 < grp.count; j++) grp.m[j] = grp.m[j + 1];
      grp.count--;
      grp.m[grp.count] = GroupMember{};
      groups_changed = true;
      changed++;
    }
  }
  if (entries_changed) registry_save();
  if (groups_changed) groups_save();
  // Żarówka usunięta z grup zostaje do ponownego przypisania (Zaawansowane, „Grupy świateł”).
  for (int r = 0; r < nremoved; r++)
    if (!bulb_in_use(removed[r].node, removed[r].endpoint)) loose_add(removed[r].node, removed[r].endpoint, removed[r].kind);
  ESP_LOGI(TAG, "węzeł %llu odłączony (kanały i członkostwa: %d)", (unsigned long long)node, changed);
  return changed;
}

int node_replace(uint64_t old_node, uint64_t new_node, const FoundChannel* found, int found_count, char* msg, size_t msg_size) {
  // old_node == new_node: ponowne podłączenie odłączonego urządzenia do jego dawnych kanałów.
  if (old_node == 0 || new_node == 0) {
    snprintf(msg, msg_size, "Nieprawidłowe numery węzłów.");
    return -1;
  }
  // Najpierw samo dopasowanie (bez zmian): każda pozycja starego węzła dostaje kanał tego samego rodzaju z nowego urządzenia,
  // przy kilku kandydatach z tym samym numerem endpointu.
  constexpr int kMax = kMaxEntries + kMaxGroups * kMaxMembers;
  struct Target { int entry, group, member; uint8_t kind; uint16_t endpoint; int match; };
  static Target t[kMax];
  int n = 0;
  for (int i = 0; i < g_count && n < kMax; i++)
    if (!is_group_kind(g_entries[i].kind) && g_entries[i].node == old_node)
      t[n++] = Target{i, -1, -1, g_entries[i].kind, g_entries[i].endpoint, -1};
  for (int g = 0; g < g_group_count; g++)
    for (int k = 0; k < g_groups[g].count && n < kMax; k++)
      if (g_groups[g].m[k].node == old_node) t[n++] = Target{-1, g, k, g_groups[g].kind, g_groups[g].m[k].endpoint, -1};
  if (n == 0) {
    snprintf(msg, msg_size, "Węzeł %llu nie ma kanałów ani miejsca w grupie.", (unsigned long long)old_node);
    return -1;
  }
  bool used[16] = {};
  if (found_count > 16) found_count = 16;
  for (int pass = 0; pass < 2; pass++)
    for (int x = 0; x < n; x++) {
      if (t[x].match >= 0) continue;
      for (int f = 0; f < found_count; f++) {
        if (used[f] || found[f].kind != t[x].kind || (pass == 0 && found[f].endpoint != t[x].endpoint)) continue;
        t[x].match = f;
        used[f] = true;
        break;
      }
    }
  for (int x = 0; x < n; x++) {
    if (t[x].match >= 0) continue;
    snprintf(msg, msg_size, "Nowe urządzenie nie ma kanału rodzaju „%s”, który miało stare (endpoint %u). Nic nie zmieniono.",
             kind_name(t[x].kind), (unsigned)t[x].endpoint);
    return -1;
  }
  const bool any_entry = [&] { for (int x = 0; x < n; x++) if (t[x].entry >= 0) return true; return false; }();
  const bool any_group = [&] { for (int x = 0; x < n; x++) if (t[x].group >= 0) return true; return false; }();
  for (int x = 0; x < n; x++) {
    const FoundChannel& f = found[t[x].match];
    if (t[x].entry >= 0) {
      Entry& e = g_entries[t[x].entry];
      e.node = new_node;
      e.endpoint = f.endpoint;
      if (e.kind == kKindCoverRelays) e.reserved2 = f.endpoint2;  // endpoint przekaźnika „dół”
      e.flags &= ~kEntryDetached;
    } else {
      g_groups[t[x].group].m[t[x].member].node = new_node;
      g_groups[t[x].group].m[t[x].member].endpoint = f.endpoint;
    }
  }
  if ((any_entry && !registry_save()) || (any_group && !groups_save())) {
    snprintf(msg, msg_size, "Nie udało się zapisać rejestru.");
    return -1;
  }
  int unused = 0;
  for (int f = 0; f < found_count; f++) unused += !used[f];
  if (old_node == new_node)
    snprintf(msg, msg_size, "Węzeł %llu podłączony ponownie (kanały: %d).", (unsigned long long)new_node, n);
  else
    snprintf(msg, msg_size, "Węzeł %llu zastąpił węzeł %llu (kanały i miejsca w grupach: %d%s).", (unsigned long long)new_node,
             (unsigned long long)old_node, n, unused ? "; pozostałe funkcje nowego urządzenia pominięto" : "");
  ESP_LOGI(TAG, "%s", msg);
  return n;
}

// Licznik numerów węzłów w NVS: urządzenie sparowane bez kanału (nieudane rozpoznanie, odrzucona zamiana) zajmuje swój numer w fabric,
// więc kolejny nie może dostać tego samego, choć w rejestrze go nie ma.
static const char kNodeKey[] = "lastnode";

uint64_t node_id_next() {
  uint64_t max_node = 1233;
  for (int i = 0; i < g_count; i++)
    if (g_entries[i].node > max_node) max_node = g_entries[i].node;
  for (int g = 0; g < g_group_count; g++)
    for (int k = 0; k < g_groups[g].count; k++)
      if (g_groups[g].m[k].node > max_node) max_node = g_groups[g].m[k].node;
  for (int r = 0; r < remote_count(); r++)
    if (remote_get(r)->node > max_node) max_node = remote_get(r)->node;
  nvs_handle_t h;
  uint64_t last = 0;
  if (nvs_open(kNs, NVS_READONLY, &h) == ESP_OK) {
    nvs_get_u64(h, kNodeKey, &last);
    nvs_close(h);
  }
  return (last > max_node ? last : max_node) + 1;
}

static const char kSpareKey[] = "spare";
constexpr int kMaxSpare = 8;

int spare_list(uint64_t* out, int max) {
  uint64_t all[kMaxSpare] = {};
  size_t len = sizeof(all);
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_blob(h, kSpareKey, all, &len) != ESP_OK) len = 0;
  nvs_close(h);
  int n = 0;
  for (size_t i = 0; i < len / sizeof(uint64_t) && n < max; i++)
    if (all[i] != 0 && !node_in_use(all[i])) out[n++] = all[i];
  return n;
}

void spare_add(uint64_t node) {
  uint64_t list[kMaxSpare] = {};
  int n = spare_list(list, kMaxSpare);  // bez węzłów już w użyciu
  for (int i = 0; i < n; i++)
    if (list[i] == node) return;
  if (n == kMaxSpare) {  // pełna lista: najstarszy wypada
    memmove(list, list + 1, (kMaxSpare - 1) * sizeof(uint64_t));
    n--;
  }
  list[n++] = node;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kSpareKey, list, n * sizeof(uint64_t)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

void node_id_commit(uint64_t node) {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  uint64_t last = 0;
  nvs_get_u64(h, kNodeKey, &last);
  if (node > last && nvs_set_u64(h, kNodeKey, node) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

// ---- kanał przekaźnika sterowany przez Matter ----------------------------------------------------------------------

// Stan zgłoszony przez Matter trafia do kanału wyłącznie w wątku supla-device (flagi atomowe), a polecenia z serwera SUPLA
// są wysyłane do urządzenia tylko wtedy, gdy faktycznie przyszły z serwera. Dzięki temu start supla-device (który
// domyślnie ustawia stan początkowy przekaźnika) nie wyłącza gniazdka.
class MatterRelay : public Supla::Control::VirtualRelay {
 public:
  MatterRelay(uint64_t node, uint16_t endpoint) : node_(node), endpoint_(endpoint) {}

  uint64_t node() const { return node_; }
  uint16_t endpoint() const { return endpoint_; }
  void setFromMatter(bool on) {
    pendingState_.store(on ? 1 : 0);
    lastReported_.store(on ? 1 : 0);
  }
  int lastReported() const { return lastReported_.load(); }
  bool online() const { return online_.load(); }
  void setOnline(bool online) {
    pendingOnline_.store(online ? 1 : 0);
    online_.store(online);
  }

  void turnOn(_supla_int_t duration = 0) override {
    Supla::Control::VirtualRelay::turnOn(duration);
    if (fromServer_) matter_set_onoff(node_, endpoint_, true);
  }
  void turnOff(_supla_int_t duration = 0) override {
    Supla::Control::VirtualRelay::turnOff(duration);
    if (fromServer_) matter_set_onoff(node_, endpoint_, false);
  }

  // Akcja lokalna (pilot): polecenie prosto do urządzenia; stan kanału wraca raportem subskrypcji. Przy szybkich przełączeniach
  // punktem wyjścia jest stan z ostatniego lokalnego polecenia, bo raport mógł jeszcze nie dotrzeć.
  bool localSet(bool on) {
    localState_ = on;
    localMs_ = millis();
    localValid_ = true;
    return matter_set_onoff(node_, endpoint_, on) == ESP_OK;
  }
  bool localToggle() {
    const bool recent = localValid_ && millis() - localMs_ < 2000;
    return localSet(!(recent ? localState_ : lastReported() == 1));
  }

  int32_t handleNewValueFromServer(TSD_SuplaChannelNewValue* newValue) override {
    fromServer_ = true;
    int32_t result = Supla::Control::VirtualRelay::handleNewValueFromServer(newValue);
    fromServer_ = false;
    return result;
  }

  void iterateAlways() override {
    Supla::Control::VirtualRelay::iterateAlways();
    int8_t online = pendingOnline_.exchange(-1);
    if (online == 0) {
      getChannel()->setStateOffline();
    } else if (online == 1) {
      getChannel()->setStateOnline();
    }
    int8_t reported = pendingState_.exchange(-1);
    if (reported >= 0) {
      // Stan z urządzenia: ustawiamy wartość kanału bezpośrednio, bez wysyłania polecenia z powrotem do Matter.
      state = (reported == 1);
      channel.setNewValue(state);
      channel.setStateOnline();
    }
  }

 private:
  uint64_t node_;
  uint16_t endpoint_;
  bool fromServer_ = false;
  bool localState_ = false, localValid_ = false;
  uint32_t localMs_ = 0;
  std::atomic<int8_t> pendingState_{-1};
  std::atomic<int8_t> pendingOnline_{-1};
  std::atomic<int8_t> lastReported_{-1};
  std::atomic<bool> online_{false};
};

// ---- kanały wirtualne --------------------------------------------------------------------------------------------------

// Wspólna część kanałów wirtualnych (przełącznik i światła): stan dla reguł i panelu, akcje lokalne, zlecenia z innych zadań.
class VirtualChannel {
 public:
  virtual ~VirtualChannel() = default;
  // 1 / 0 (włączony / wyłączony), -1 przed pierwszym obiegiem pętli albo gdy kanał jest usunięty. Z dowolnego zadania.
  int value() const { return value_.load(); }
  // Zlecenie akcji z innego zadania (panel); wykonuje je zadanie SUPLA w iterateAlways.
  void request(int8_t action) { request_.store(action); }
  // Akcja lokalna; amount = krok w procentach dla akcji krokowych. Wołać tylko z zadania SUPLA.
  virtual bool localAction(uint8_t action, int amount) = 0;
  // Opis stanu do panelu i konsoli. Z dowolnego zadania.
  virtual void describe(char* buf, size_t size) const = 0;
  // Suwaki panelu WWW (wołać tylko z zadania SUPLA): jasność 1-100 i biel 0-100 (0 = ciepła). Przełącznik ich nie ma.
  virtual bool panelLevel(int) { return false; }
  virtual bool panelWhite(int) { return false; }
  // Stan do panelu: włączony 1/0, jasność, biel; -1 = brak (rodzaj bez tej wielkości albo bez danych). Z dowolnego zadania.
  virtual void panelState(int* on, int* level, int* white) const {
    *on = value();
    *level = *white = -1;
  }

 protected:
  std::atomic<int8_t> value_{-1};
  std::atomic<int8_t> request_{-1};
};

// ---- przełącznik wirtualny ---------------------------------------------------------------------------------------------

// Stany wszystkich przełączników w jednym kluczu NVS (bit = numer kanału). Czyta i zapisuje tylko zadanie SUPLA.
static const char kVirtualKey[] = "vstate";
static uint64_t g_virtual_saved = 0;

static void virtual_state_load() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  nvs_get_u64(h, kVirtualKey, &g_virtual_saved);
  nvs_close(h);
}

static void virtual_state_save(int index, bool on) {
  const uint64_t bit = 1ULL << index, v = on ? (g_virtual_saved | bit) : (g_virtual_saved & ~bit);
  if (v == g_virtual_saved) return;
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_u64(h, kVirtualKey, v) == ESP_OK && nvs_commit(h) == ESP_OK) g_virtual_saved = v;
  nvs_close(h);
}

// Kanał-przekaźnik bez urządzenia. Stan zmienia serwer SUPLA (także licznik czasu „włącz na...”), akcja lokalna albo panel.
// Start supla-device ustawia przekaźnik w stan początkowy; właściwy stan (zapisany w NVS) wraca przy pierwszym obiegu pętli,
// i dopiero od niego zmiany są zapamiętywane. Zapis do NVS jest odroczony o 2 s, żeby seria przełączeń dała jeden zapis.
class VirtualSwitch : public Supla::Control::VirtualRelay, public VirtualChannel {
 public:
  explicit VirtualSwitch(int index) : index_(index) {}

  void describe(char* buf, size_t size) const override {
    const int v = value();
    snprintf(buf, size, "%s", v < 0 ? "brak danych" : (v ? "włączony" : "wyłączony"));
  }

  void turnOn(_supla_int_t duration = 0) override {
    Supla::Control::VirtualRelay::turnOn(duration);
    changed();
  }
  void turnOff(_supla_int_t duration = 0) override {
    Supla::Control::VirtualRelay::turnOff(duration);
    changed();
  }
  bool localAction(uint8_t action, int) override {
    if (!ready_ || removed_) return false;
    if (action != kActOn && action != kActOff && action != kActToggle) return false;
    if (action == kActToggle) action = state ? kActOff : kActOn;
    if (action == kActOn) turnOn(); else turnOff();
    return true;
  }

  void iterateAlways() override {
    Supla::Control::VirtualRelay::iterateAlways();
    const bool removed = (registry_get(index_)->flags & kEntryDetached) != 0;
    if (!ready_ || removed != removed_) {
      // Start: stan z NVS. Kanał przejęty przez nowy przełącznik (po usuniętym): zaczyna jako wyłączony.
      state = !ready_ && !removed && ((g_virtual_saved >> index_) & 1);
      channel.setNewValue(state);
      if (ready_) virtual_state_save(index_, false);
      ready_ = true;
      removed_ = removed;
      if (removed) channel.setStateOffline(); else channel.setStateOnline();
      value_.store(removed ? -1 : (state ? 1 : 0));
    }
    const int8_t req = request_.exchange(-1);
    if (req >= 0) localAction(static_cast<uint8_t>(req), 0);
    if (dirty_ && millis() - dirtyMs_ > 2000) {
      dirty_ = false;
      virtual_state_save(index_, state);
    }
  }

 private:
  void changed() {
    if (!ready_ || removed_) return;
    value_.store(state ? 1 : 0);
    dirty_ = true;
    dirtyMs_ = millis();
  }

  int index_;
  bool ready_ = false, removed_ = false, dirty_ = false;
  uint32_t dirtyMs_ = 0;
};

// Licznik jednofazowy: napięcie, prąd, moc czynna i energia pobrana z gniazdka. Wartości wpadają z wątku Matter do zmiennych
// atomowych, a do kanału trafiają w wątku supla-device (readValuesFromDevice). Brak świeżych danych albo węzła = kanał offline.
class MatterMeter : public Supla::Sensor::ElectricityMeter {
 public:
  MatterMeter(uint64_t node, uint16_t endpoint) : node_(node), endpoint_(endpoint) {
    extChannel.setFlag(SUPLA_CHANNEL_FLAG_PHASE2_UNSUPPORTED);
    extChannel.setFlag(SUPLA_CHANNEL_FLAG_PHASE3_UNSUPPORTED);
  }

  uint64_t node() const { return node_; }
  uint16_t endpoint() const { return endpoint_; }
  void setOnline(bool online) { online_.store(online); }
  bool online() const { return online_.load(); }
  void describe(char* buf, size_t size) const {
    if (seen_.load() == 0) {  // subskrypcja działa, ale urządzenie nie przysłało jeszcze żadnego pomiaru
      snprintf(buf, size, "brak pomiarów");
      return;
    }
    snprintf(buf, size, "%.1f V, %.3f A, %.1f W, %.3f kWh", voltage_mV_.load() / 1000.0, current_mA_.load() / 1000.0,
             power_mW_.load() / 1000.0, energy_mWh_.load() / 1000000.0);
    describeMissing(buf, size);
  }
  // Dopisuje wielkości, których urządzenie nie przysłało (dane diagnostyczne: po tym widać, dlaczego kanał czeka albo pokazuje 0).
  void describeMissing(char* buf, size_t size) const {
    static const char* const kNames[] = {"napięcia", "natężenia", "mocy", "energii"};
    static const int kIds[] = {kMeterVoltage, kMeterCurrent, kMeterPower, kMeterEnergy};
    const uint32_t seen = seen_.load();
    bool first = true;
    for (int i = 0; i < 4; i++) {
      if (seen & (1u << kIds[i])) continue;
      const size_t len = strlen(buf);
      if (len + 24 >= size) return;
      snprintf(buf + len, size - len, "%s%s", first ? "; urządzenie nie podało: " : ", ", kNames[i]);
      first = false;
    }
  }

  void setValue(int what, int64_t value) {
    switch (what) {
      case kMeterVoltage: voltage_mV_.store(value); break;
      case kMeterCurrent: current_mA_.store(value); break;
      case kMeterPower: power_mW_.store(value); break;
      case kMeterEnergy: energy_mWh_.store(value); break;
      default: return;
    }
    if (seen_.fetch_or(1u << what) == 0) firstSeenMs_.store(millis());
    lastUpdateMs_.store(millis());
  }

  // Pomiar do reguł progowych w setnych częściach jednostki (W, V, A); what = kMeasurePower / kMeasureVoltage / kMeasureCurrent.
  // false, gdy gniazdko nie przysłało jeszcze tej wielkości.
  bool measure(int what, int32_t* centi) const {
    const int id = what == kMeasurePower ? kMeterPower : (what == kMeasureVoltage ? kMeterVoltage : kMeterCurrent);
    if (!(seen_.load() & (1u << id))) return false;
    int64_t v = (id == kMeterPower ? power_mW_ : (id == kMeterVoltage ? voltage_mV_ : current_mA_)).load() / 10;  // mW, mV, mA -> setne
    if (id == kMeterCurrent && v < 0) v = -v;  // jak w kanale SUPLA: natężenie bez znaku
    if (v > INT32_MAX) v = INT32_MAX;
    if (v < -INT32_MAX) v = -INT32_MAX;
    *centi = static_cast<int32_t>(v);
    return true;
  }

  // Energia pobrana w mWh (historia zużycia w panelu); false, gdy gniazdko jej jeszcze nie przysłało.
  bool energy(int64_t* mWh) const {
    if (!(seen_.load() & (1u << kMeterEnergy))) return false;
    *mWh = energy_mWh_.load();
    return true;
  }

  void readValuesFromDevice() override {
    const uint32_t all = (1u << kMeterVoltage) | (1u << kMeterCurrent) | (1u << kMeterPower) | (1u << kMeterEnergy);
    // Gniazdko zgłasza tylko zmiany wartości, więc wieku danych nie wolno traktować jak utraty łączności; o offline decyduje subskrypcja.
    // Komplet wielkości przychodzi w pierwszym raporcie subskrypcji; czekamy na niego, żeby licznik energii nie zaczynał od zera.
    // Urządzenie, które którejś wielkości nie podaje wcale (gniazdko SONOFF „Smart Plug” ma energię null, dopóki niczego nie zmierzy),
    // po kMissingGraceMs i tak jest online, a brakująca wielkość ma wartość 0: wcześniej taki kanał zostawał offline na stałe.
    const uint32_t seen = seen_.load() & all;
    const bool fresh = online_.load() && seen != 0 && (seen == all || millis() - firstSeenMs_.load() >= kMissingGraceMs);
    if (!fresh) {
      getChannel()->setStateOffline();
      return;
    }
    int64_t v = voltage_mV_.load() / 10;  // mV -> 0,01 V
    if (v < 0) v = 0;
    if (v > 65535) v = 65535;
    int64_t a = current_mA_.load();  // mA -> 0,001 A
    if (a < 0) a = -a;
    int64_t e = energy_mWh_.load() / 10;  // mWh -> 0,00001 kWh
    if (e < 0) e = 0;
    setVoltage(0, static_cast<unsigned _supla_int16_t>(v));
    setCurrent(0, static_cast<unsigned _supla_int_t>(a));
    setPowerActive(0, power_mW_.load() * 100);  // mW -> 0,00001 W
    setFwdActEnergy(0, static_cast<unsigned _supla_int64_t>(e));
    getChannel()->setStateOnline();
  }

 private:
  static constexpr uint32_t kStaleMs = 180000;
  uint64_t node_;
  uint16_t endpoint_;
  std::atomic<bool> online_{false};
  std::atomic<int64_t> voltage_mV_{0}, current_mA_{0}, power_mW_{0}, energy_mWh_{0};
  std::atomic<uint32_t> seen_{0};
  std::atomic<uint32_t> lastUpdateMs_{0};
  std::atomic<uint32_t> firstSeenMs_{0};
  static constexpr uint32_t kMissingGraceMs = 60000;
};

// Światło z regulacją bieli (KAJPLATS WS): kanał ściemniacza z temperaturą barwową (DIMMER_CCT). Do światła trafiają tylko polecenia
// z serwera SUPLA; stan z urządzenia wraca do kanału, ale nie jest odsyłany z powrotem (wartości pośrednie podczas płynnego przejścia
// są ignorowane przez chwilę po poleceniu, żeby suwak w aplikacji nie skakał).
class MatterLight : public Supla::Control::LightingPwmBase {
 public:
  static constexpr int kMiredsWarm = 454;  // 2200 K, biel ciepła (SUPLA 0)
  static constexpr int kMiredsCold = 153;  // 6500 K, biel zimna (SUPLA 100)
  static constexpr uint32_t kHoldOffMs = 3000;

  static constexpr int kMaxLightMembers = 8;

  // Jedna żarówka to grupa z jednym członkiem. Stan kanału jest agregatem stanów członków (patrz recompute), a komenda z serwera
  // SUPLA idzie do wszystkich członków, którzy odpowiadają.
  explicit MatterLight(bool rgb) : rgb_(rgb) {
    if (rgb) {
      channel.setFuncList(SUPLA_RGBW_BIT_FUNC_DIMMER | SUPLA_RGBW_BIT_FUNC_RGB_LIGHTING | SUPLA_RGBW_BIT_FUNC_DIMMER_AND_RGB_LIGHTING |
                          SUPLA_RGBW_BIT_FUNC_DIMMER_CCT | SUPLA_RGBW_BIT_FUNC_DIMMER_CCT_AND_RGB);
      channel.setDefault(SUPLA_CHANNELFNC_DIMMER_CCT_AND_RGB);
    } else {
      channel.setFuncList(SUPLA_RGBW_BIT_FUNC_DIMMER | SUPLA_RGBW_BIT_FUNC_DIMMER_CCT);
      channel.setDefault(SUPLA_CHANNELFNC_DIMMER_CCT);
    }
    channel.setStateOffline();
  }

  bool addMember(uint64_t node, uint16_t endpoint) {
    if (count_ >= kMaxLightMembers) return false;
    m_[count_].node = node;
    m_[count_].endpoint = endpoint;
    count_++;
    return true;
  }
  int memberCount() const { return count_; }
  uint64_t memberNode(int i) const { return m_[i].node; }
  uint16_t memberEndpoint(int i) const { return m_[i].endpoint; }
  bool memberOnline(int i) const { return m_[i].online.load(); }
  bool rgb() const { return rgb_; }
  bool hasNode(uint64_t node) const {
    for (int i = 0; i < count_; i++)
      if (m_[i].node == node) return true;
    return false;
  }
  // Raporty z wątku stosu Matter: zapisują stan konkretnego członka (węzeł i endpoint).
  void setOnline(uint64_t node, bool online) {
    for (int i = 0; i < count_; i++)
      if (m_[i].node == node) m_[i].online.store(online);
    revision_.fetch_add(1);
  }
  void setOnOff(uint64_t node, uint16_t ep, bool on) { if (Member* m = find(node, ep)) { m->on.store(on ? 1 : 0); touch(*m, kSeenOnOff); } }
  void setLevel(uint64_t node, uint16_t ep, int level) { if (Member* m = find(node, ep)) { m->level.store(level); touch(*m, kSeenLevel); } }
  void setMireds(uint64_t node, uint16_t ep, int mireds) { if (Member* m = find(node, ep)) { m->mireds.store(mireds); touch(*m, kSeenMireds); } }
  void setHue(uint64_t node, uint16_t ep, int hue) { if (Member* m = find(node, ep)) { m->hue.store(hue); touch(*m, kSeenHue); } }
  void setSaturation(uint64_t node, uint16_t ep, int sat) { if (Member* m = find(node, ep)) { m->sat.store(sat); touch(*m, kSeenSat); } }
  void setColorMode(uint64_t node, uint16_t ep, int mode) { if (Member* m = find(node, ep)) { m->mode.store(mode); touch(*m, kSeenMode); } }
  void describe(char* buf, size_t size) const {
    int online = 0;
    for (int i = 0; i < count_; i++) online += m_[i].online.load() ? 1 : 0;
    if (online == 0) { snprintf(buf, size, "offline"); return; }
    if ((seen_.load() & (kSeenOnOff | kSeenLevel)) != (kSeenOnOff | kSeenLevel)) { snprintf(buf, size, "brak danych"); return; }
    const bool color = rgb_ && (seen_.load() & kSeenMode) && colorMode_.load() != 2;
    int n = text(buf, size, on_.load(), brightness(), temperature(), color, hue_.load(), sat_.load());
    if (count_ > 1 && n > 0 && static_cast<size_t>(n) < size) snprintf(buf + n, size - n, " (%d/%d online)", online, count_);
  }
  // Kolor wskaźnika (0xRRGGBB): barwa koloru albo odcień bieli; -1 gdy zgaszone albo bez danych.
  int32_t color() const {
    if (!online_.load() || !on_.load() || (seen_.load() & (kSeenOnOff | kSeenLevel)) != (kSeenOnOff | kSeenLevel)) return -1;
    const bool color = rgb_ && (seen_.load() & kSeenMode) && colorMode_.load() != 2;
    return swatch(color, hue_.load(), sat_.load(), mireds_.load());
  }
  // Opis i kolor pojedynczej żarówki (członka) kanału.
  bool memberInfo(int i, char* buf, size_t size, int32_t* rgbOut) const {
    if (i < 0 || i >= count_) return false;
    const Member& m = m_[i];
    *rgbOut = -1;
    if (!m.online.load()) { snprintf(buf, size, "offline"); return true; }
    const uint32_t s = m.seen.load();
    if ((s & (kSeenOnOff | kSeenLevel)) != (kSeenOnOff | kSeenLevel)) { snprintf(buf, size, "brak danych"); return true; }
    const bool color = rgb_ && (s & kSeenMode) && m.mode.load() != 2;
    int b = (m.level.load() * 100 + 127) / 254;
    b = b < 1 ? 1 : (b > 100 ? 100 : b);
    int t = ((kMiredsWarm - m.mireds.load()) * 100 + (kMiredsWarm - kMiredsCold) / 2) / (kMiredsWarm - kMiredsCold);
    t = t < 0 ? 0 : (t > 100 ? 100 : t);
    text(buf, size, m.on.load() != 0, b, t, color, m.hue.load(), m.sat.load());
    if (m.on.load()) *rgbOut = swatch(color, m.hue.load(), m.sat.load(), m.mireds.load());
    return true;
  }
  // Stan do panelu WWW (suwaki): włączone 1/0, jasność 1-100, biel 0-100 (0 = ciepła); -1 = bez danych.
  void panelState(int* on, int* level, int* white) const {
    const uint32_t s = seen_.load();
    if (!online_.load() || (s & (kSeenOnOff | kSeenLevel)) != (kSeenOnOff | kSeenLevel)) {
      *on = *level = *white = -1;
      return;
    }
    *on = localIsOn() ? 1 : 0;
    *level = (localBrightValid_ && millis() - localBrightMs_ < 3000) ? localBright_ : brightness();
    *white = (localTempValid_ && millis() - localTempMs_ < 3000) ? localTemp_ : ((s & kSeenMireds) ? temperature() : -1);
  }
  bool identifyAll(int member) {
    bool any = false;
    for (int i = 0; i < count_; i++) {
      if (member >= 0 && member != i) continue;
      matter_identify(m_[i].node, m_[i].endpoint, 10);
      any = true;
    }
    return any;
  }

  // ---- akcje lokalne (pilot), wołane z zadania SUPLA ----
  // Akcja zmienia tylko stan docelowy kanału; polecenia do żarówek (wszyscy odpowiadający członkowie) wysyła flushLocal() po krótkim
  // zbieraniu, więc seria zdarzeń pilota (wciśnięcie i obrót, paczka ząbków) daje jedno polecenie z wartością końcową zamiast
  // kilku jedno po drugim. Stan kanału wraca raportami subskrypcji. Kolejne kroki (przytrzymanie, obrót pokrętła) liczone są od
  // ostatnio wybranej wartości, bo raport mógł jeszcze nie dotrzeć.
  bool localOnOff(bool on) {
    localOnMs_ = millis();
    localOn_ = on;
    localOnValid_ = true;
    pendOn_ = on ? 1 : 0;
    if (!on) {
      localBrightValid_ = false;
      pendLevel_ = 0;
    }
    return localQueued();
  }
  bool localToggle() { return localOnOff(!localIsOn()); }
  // Jasność: delta w procentach (ujemna nie gasi: minimum 1 %, a zgaszone światło zostaje zgaszone); absolute > 0 ustawia wprost.
  bool localBrightness(int delta, int absolute) {
    const uint32_t now = millis();
    const int base = (localBrightValid_ && now - localBrightMs_ < 3000) ? localBright_ : (localIsOn() ? brightness() : 0);
    int target = absolute > 0 ? absolute : base + delta;
    if (absolute <= 0 && delta < 0 && base <= 0) return false;
    target = target < 1 ? 1 : (target > 100 ? 100 : target);
    // Bez zmiany (np. dalszy obrót pokrętła przy 100 % albo 1 %): nic nie wysyłamy, zapamiętana wartość zostaje ważna.
    if (target == base && localIsOn()) {
      localBright_ = target;
      localBrightMs_ = now;
      localBrightValid_ = true;
      return true;
    }
    int level = (target * 254 + 50) / 100;
    if (level < 1) level = 1;
    pendLevel_ = level;
    pendOn_ = 1;
    localBright_ = target;
    localBrightMs_ = now;
    localBrightValid_ = true;
    localOn_ = true;
    localOnMs_ = now;
    localOnValid_ = true;
    return localQueued();
  }
  // Temperatura bieli w skali SUPLA (0 = ciepła, 100 = zimna): delta w procentach albo next = kolejna z trzech (ciepła, neutralna, zimna);
  // absolute >= 0 ustawia wprost (suwak panelu).
  bool localWhite(int delta, bool next, int absolute = -1) {
    const uint32_t now = millis();
    const int base = (localTempValid_ && now - localTempMs_ < 3000) ? localTemp_ : temperature();
    int target = absolute >= 0 ? absolute : (next ? (base < 25 ? 50 : (base < 75 ? 100 : 0)) : base + delta);
    target = target < 0 ? 0 : (target > 100 ? 100 : target);
    if (target == base) {  // skraj zakresu bieli: bez polecenia
      localTemp_ = target;
      localTempMs_ = now;
      localTempValid_ = true;
      return true;
    }
    pendMireds_ = static_cast<uint16_t>(kMiredsWarm - (target * (kMiredsWarm - kMiredsCold) + 50) / 100);
    localTemp_ = target;
    localTempMs_ = now;
    localTempValid_ = true;
    return localQueued();
  }

  void setRGBCCTValueOnDevice(uint32_t[5], int) override {}

  int32_t handleNewValueFromServer(TSD_SuplaChannelNewValue* newValue) override {
    before_ = requested;
    int32_t result = LightingPwmBase::handleNewValueFromServer(newValue);
    commandPending_ = true;
    return result;
  }

  void iterateAlways() override {
    LightingPwmBase::iterateAlways();
    const uint32_t now = millis();
    recompute();
    if (onlineChanged_.exchange(false) && !online_.load()) getChannel()->setStateOffline();
    if (commandPending_) {
      commandPending_ = false;
      pendOn_ = -1;  // polecenie z SUPLA zastępuje niewysłane akcje pilota
      pendLevel_ = 0;
      pendMireds_ = 0;
      if (online_.load()) sendCommand(now);
    }
    flushLocal(now);
    if (!online_.load() || (seen_.load() & (kSeenOnOff | kSeenLevel)) != (kSeenOnOff | kSeenLevel)) return;
    getChannel()->setStateOnline();
    const uint32_t rev = revision_.load();
    if (holdOff_) {
      if (static_cast<int32_t>(now - holdOffUntilMs_) < 0) return;
      holdOff_ = false;
    } else if (rev == appliedRevision_) {
      return;
    }
    appliedRevision_ = rev;
    if (rgb_ && (seen_.load() & kSeenMode) && colorMode_.load() != 2) {
      // Tryb koloru (HS/XY): jasność należy do koloru, biel zgaszona.
      const int cb = on_.load() ? brightness() : 0;
      int r, g, b;
      hsToRgb(hue_.load(), sat_.load(), r, g, b);
      if (cb == requested.colorBrightness && r == requested.red && g == requested.green && b == requested.blue && requested.whiteBrightness == 0) return;
      deviceMode_ = 2;
      LightingPwmBase::setRGBCCT(r, g, b, cb, 0, requested.whiteTemperature, false, true);
      return;
    }
    deviceMode_ = 1;
    const int wb = on_.load() ? brightness() : 0;
    const int wt = temperature();
    if (rgb_ && requested.colorBrightness != 0 && wb == requested.whiteBrightness && wt == requested.whiteTemperature) {
      LightingPwmBase::setRGBCCT(-1, -1, -1, 0, wb, wt, false, true);
      return;
    }
    if (wb == requested.whiteBrightness && (wt == requested.whiteTemperature || (seen_.load() & kSeenMireds) == 0)) return;
    LightingPwmBase::setRGBCCT(-1, -1, -1, -1, wb, (seen_.load() & kSeenMireds) ? wt : requested.whiteTemperature, false, true);
  }

 private:
  static constexpr uint32_t kSeenOnOff = 1, kSeenLevel = 2, kSeenMireds = 4, kSeenHue = 8, kSeenSat = 16, kSeenMode = 32;

  // Odcień/nasycenie Matter (0-254) <-> RGB (kolor pełnej jasności; jasność przenosi osobno colorBrightness).
  static void hsToRgb(int hue254, int sat254, int& r, int& g, int& b) {
    const float h = hue254 * 360.0f / 254.0f / 60.0f, s = sat254 / 254.0f;
    const int i = static_cast<int>(h) % 6;
    const float f = h - static_cast<int>(h), p = 1 - s, q = 1 - s * f, t = 1 - s * (1 - f);
    float rf, gf, bf;
    switch (i) {
      case 0: rf = 1; gf = t; bf = p; break;
      case 1: rf = q; gf = 1; bf = p; break;
      case 2: rf = p; gf = 1; bf = t; break;
      case 3: rf = p; gf = q; bf = 1; break;
      case 4: rf = t; gf = p; bf = 1; break;
      default: rf = 1; gf = p; bf = q; break;
    }
    r = static_cast<int>(rf * 255 + 0.5f); g = static_cast<int>(gf * 255 + 0.5f); b = static_cast<int>(bf * 255 + 0.5f);
  }
  static int text(char* buf, size_t size, bool on, int bright, int temp, bool color, int hue254, int sat254) {
    if (!on) return snprintf(buf, size, "zgaszone");
    if (color) {
      int r, g, b;
      hsToRgb(hue254, sat254, r, g, b);
      return snprintf(buf, size, "świeci %d%%, kolor #%02X%02X%02X (odcień %d°, nasycenie %d%%)", bright, r, g, b, hue254 * 360 / 254, sat254 * 100 / 254);
    }
    return snprintf(buf, size, "świeci %d%%, biel %d%% (%d K)", bright, temp, 1000000 / (kMiredsWarm - temp * (kMiredsWarm - kMiredsCold) / 100));
  }
  // Kolor wskaźnika: w trybie koloru odcień pełnej jasności, w trybie bieli przybliżony odcień temperatury barwowej.
  static int32_t swatch(bool color, int hue254, int sat254, int mireds) {
    int r, g, b;
    if (color) {
      hsToRgb(hue254, sat254, r, g, b);
    } else {
      const float k = 10000.0f / (mireds > 0 ? mireds : 1);  // kelwiny / 100
      float rf = k <= 66 ? 255 : 329.7f * powf(k - 60, -0.1332f);
      float gf = k <= 66 ? 99.47f * logf(k) - 161.12f : 288.12f * powf(k - 60, -0.0755f);
      float bf = k >= 66 ? 255 : (k <= 19 ? 0 : 138.52f * logf(k - 10) - 305.04f);
      auto cl = [](float v) { return v < 0 ? 0 : (v > 255 ? 255 : static_cast<int>(v + 0.5f)); };
      r = cl(rf); g = cl(gf); b = cl(bf);
    }
    return (r << 16) | (g << 8) | b;
  }
  static void rgbToHs(int r, int g, int b, int& hue254, int& sat254) {
    const int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    const float d = static_cast<float>(mx - mn);
    float h = 0;
    if (d > 0) {
      if (mx == r) h = (g - b) / d + (g < b ? 6 : 0);
      else if (mx == g) h = (b - r) / d + 2;
      else h = (r - g) / d + 4;
    }
    hue254 = static_cast<int>(h * 60.0f / 360.0f * 254.0f + 0.5f) % 255;
    sat254 = mx == 0 ? 0 : static_cast<int>(d / mx * 254.0f + 0.5f);
  }
  // 0 = zgaś, 1 = biel, 2 = kolor. Gdy serwer ustawił obie części, wygrywa ta, którą właśnie zmieniono.
  int commandedMode() const {
    const bool white = requested.whiteBrightness > 0, color = requested.colorBrightness > 0;
    if (!white && !color) return 0;
    if (white && color) {
      const bool colorChanged = requested.colorBrightness != before_.colorBrightness || requested.red != before_.red ||
                                requested.green != before_.green || requested.blue != before_.blue;
      const bool whiteChanged = requested.whiteBrightness != before_.whiteBrightness || requested.whiteTemperature != before_.whiteTemperature;
      if (colorChanged != whiteChanged) return colorChanged ? 2 : 1;
      return deviceMode_ == 2 ? 2 : 1;
    }
    return color ? 2 : 1;
  }

  struct Member {
    uint64_t node = 0;
    uint16_t endpoint = 0;
    std::atomic<bool> online{false};
    std::atomic<int> on{0}, level{1}, mireds{kMiredsWarm}, hue{0}, sat{0}, mode{2};
    std::atomic<uint32_t> seen{0};
  };

  Member* find(uint64_t node, uint16_t ep) {
    for (int i = 0; i < count_; i++)
      if (m_[i].node == node && m_[i].endpoint == ep) return &m_[i];
    return nullptr;
  }
  void touch(Member& m, uint32_t what) {
    m.seen.fetch_or(what);
    revision_.fetch_add(1);
  }

  // Agregat stanu grupy (wywoływany z zadania SUPLA): online, gdy odpowiada choć jeden członek; włączona, gdy świeci choć jeden; jasność
  // i biel to średnie z odpowiadających członków (jasność liczona ze świecących, jeśli jacyś świecą); tryb koloru, gdy kolor ma większość.
  void recompute() {
    bool anyOnline = false;
    int nOn = 0, lvlSum = 0, lvlN = 0, onLvlSum = 0, onLvlN = 0, mirSum = 0, mirN = 0, nMode = 0, nColor = 0;
    uint32_t seen = 0;
    const Member* colorMember = nullptr;
    for (int i = 0; i < count_; i++) {
      const Member& m = m_[i];
      if (!m.online.load()) continue;
      anyOnline = true;
      const uint32_t s = m.seen.load();
      if ((s & (kSeenOnOff | kSeenLevel)) == (kSeenOnOff | kSeenLevel)) {
        seen |= kSeenOnOff | kSeenLevel;
        const int lvl = m.level.load();
        lvlSum += lvl; lvlN++;
        if (m.on.load()) { nOn++; onLvlSum += lvl; onLvlN++; }
      }
      if (s & kSeenMireds) { seen |= kSeenMireds; mirSum += m.mireds.load(); mirN++; }
      if (s & kSeenMode) {
        nMode++;
        if (m.mode.load() != 2) { nColor++; if (!colorMember) colorMember = &m; }
      }
    }
    if (online_.exchange(anyOnline) && !anyOnline) onlineChanged_.store(true);
    on_.store(nOn > 0 ? 1 : 0);
    level_.store(onLvlN ? onLvlSum / onLvlN : (lvlN ? lvlSum / lvlN : 1));
    if (mirN) mireds_.store(mirSum / mirN);
    if (nMode) {
      seen |= kSeenMode;
      const bool colorMode = colorMember && nColor * 2 > nMode;
      colorMode_.store(colorMode ? colorMember->mode.load() : 2);
      if (colorMode) { hue_.store(colorMember->hue.load()); sat_.store(colorMember->sat.load()); }
    }
    seen_.store(seen);
  }

  template <typename F>
  void forOnline(F f) {
    for (int i = 0; i < count_; i++)
      if (m_[i].online.load()) f(m_[i]);
  }
  int brightness() const {
    int b = (level_.load() * 100 + 127) / 254;
    return b < 1 ? 1 : (b > 100 ? 100 : b);
  }
  int temperature() const {
    int t = ((kMiredsWarm - mireds_.load()) * 100 + (kMiredsWarm - kMiredsCold) / 2) / (kMiredsWarm - kMiredsCold);
    return t < 0 ? 0 : (t > 100 ? 100 : t);
  }
  void sendCommand(uint32_t now) {
    const int mode = rgb_ ? commandedMode() : 1;
    if (mode == 2) {
      int level = (requested.colorBrightness * 254 + 50) / 100;
      if (level < 1) level = 1;
      int h, s;
      rgbToHs(requested.red, requested.green, requested.blue, h, s);
      forOnline([&](Member& m) { matter_set_color(m.node, m.endpoint, static_cast<uint8_t>(level), static_cast<uint8_t>(h), static_cast<uint8_t>(s)); });
      deviceMode_ = 2;
      holdOff_ = true;
      holdOffUntilMs_ = now + kHoldOffMs;
      return;
    }
    if (mode == 1) deviceMode_ = 1;
    const int b = mode == 0 ? 0 : requested.whiteBrightness;
    if (b <= 0) {
      forOnline([&](Member& m) { matter_set_onoff(m.node, m.endpoint, false); });
    } else {
      int level = (b * 254 + 50) / 100;
      if (level < 1) level = 1;
      uint16_t mireds = static_cast<uint16_t>(kMiredsWarm - (requested.whiteTemperature * (kMiredsWarm - kMiredsCold) + 50) / 100);
      forOnline([&](Member& m) { matter_set_light(m.node, m.endpoint, static_cast<uint8_t>(level), mireds); });
    }
    holdOff_ = true;
    holdOffUntilMs_ = now + kHoldOffMs;
  }

  Member m_[kMaxLightMembers];
  int count_ = 0;
  const bool rgb_;
  RequestedState before_;
  int deviceMode_ = 1;
  std::atomic<bool> online_{false};
  std::atomic<bool> onlineChanged_{false};
  std::atomic<int> on_{0}, level_{1}, mireds_{kMiredsWarm}, hue_{0}, sat_{0}, colorMode_{2};
  std::atomic<uint32_t> seen_{0}, revision_{0};
  uint32_t appliedRevision_ = 0;
  uint32_t holdOffUntilMs_ = 0;
  bool holdOff_ = false;
  bool commandPending_ = false;
  bool localIsOn() const { return (localOnValid_ && millis() - localOnMs_ < 2000) ? localOn_ : on_.load() != 0; }
  bool localOn_ = false, localOnValid_ = false, localBrightValid_ = false, localTempValid_ = false;
  int localBright_ = 0, localTemp_ = 0;
  uint32_t localOnMs_ = 0, localBrightMs_ = 0, localTempMs_ = 0;
  // Niewysłane akcje pilota: pendOn_ -1 = bez zmiany, 0 = zgaś, 1 = zapal; pendLevel_ i pendMireds_ 0 = bez zmiany.
  static constexpr uint32_t kLocalCollectMs = 60;  // zbieranie zdarzeń jednego gestu (pilot wysyła je co ok. 10 ms)
  static constexpr uint32_t kLocalGapMs = 200;     // najmniejszy odstęp między poleceniami do żarówek
  int pendOn_ = -1, pendLevel_ = 0;
  uint16_t pendMireds_ = 0;
  uint32_t pendSinceMs_ = 0, localSentMs_ = 0;
  bool pendActive_ = false;
  bool localQueued() {
    if (!pendActive_) {
      pendActive_ = true;
      pendSinceMs_ = millis();
    }
    bool any = false;
    forOnline([&](Member&) { any = true; });
    return any;
  }
  void flushLocal(uint32_t now) {
    if (!pendActive_ || now - pendSinceMs_ < kLocalCollectMs || now - localSentMs_ < kLocalGapMs) return;
    const int on = pendOn_, level = pendLevel_;
    const uint16_t mireds = pendMireds_;
    pendActive_ = false;
    pendOn_ = -1;
    pendLevel_ = 0;
    pendMireds_ = 0;
    localSentMs_ = now;
    const bool color = rgb_ && (seen_.load() & kSeenMode) && colorMode_.load() != 2;
    forOnline([&](Member& m) {
      if (mireds != 0) matter_set_mireds(m.node, m.endpoint, mireds);
      if (on == 0) matter_set_onoff(m.node, m.endpoint, false);
      else if (level > 0 && color) matter_set_color(m.node, m.endpoint, static_cast<uint8_t>(level), static_cast<uint8_t>(m.hue.load()), static_cast<uint8_t>(m.sat.load()));
      else if (level > 0) matter_set_light(m.node, m.endpoint, static_cast<uint8_t>(level), 0);
      else if (on == 1) matter_set_onoff(m.node, m.endpoint, true);
    });
    ESP_LOGI(TAG, "kanał %d, akcje pilota: %s%s, poziom %d, biel %u", getChannelNumber(), on == 0 ? "zgaś" : (on == 1 ? "zapal" : "bez zmiany"),
             level > 0 ? " z jasnością" : "", level, (unsigned)mireds);
  }
};

// ---- światła wirtualne -------------------------------------------------------------------------------------------------

// Stan światła wirtualnego w NVS: osobny klucz "vl<nr kanału>" (blob tej wielkości; inna długość = brak stanu). Czyta i zapisuje
// tylko zadanie SUPLA. Układu pól nie wolno zmieniać.
struct VirtualLightState {
  uint8_t red = 0, green = 255, blue = 0;  // kolor pełnej jasności (jak stan początkowy supla-device)
  uint8_t colorBrightness = 0;             // 0-100, 0 = kolor zgaszony
  uint8_t whiteBrightness = 0;             // 0-100, 0 = biel zgaszona
  uint8_t whiteTemperature = 0;            // 0 = ciepła, 100 = zimna
  uint8_t lastColor = 100, lastWhite = 100;  // ostatnia niezerowa jasność: do niej wraca „włącz”
  uint8_t parts = 1;                       // co świeciło ostatnio: bit 0 biel, bit 1 kolor („włącz” z akcji lokalnej zapala to samo)
  uint8_t reserved[3] = {0, 0, 0};
};
static_assert(sizeof(VirtualLightState) == 12, "zapis w NVS");

// Kanał światła bez urządzenia: ściemniacz (kanał DIMMER), żarówka z regulacją bieli albo żarówka RGB (kanały jak MatterLight).
// Stan trzyma supla-device (requested); zmienia go serwer SUPLA, akcja lokalna albo panel. Start supla-device zostawia światło
// zgaszone; właściwy stan (zapisany w NVS) wraca przy pierwszym obiegu pętli, zanim reguły zobaczą jakąkolwiek wartość, więc
// restart niczego nie wyzwala. Zmiany wykrywa porównanie stanu w pętli (polecenia z serwera, ściemnianie przytrzymaniem i akcje
// lokalne idą różnymi drogami), a zapis do NVS jest odroczony o 2 s od ostatniej zmiany, żeby ruch suwaka dał jeden zapis.
class VirtualLight : public Supla::Control::LightingPwmBase, public VirtualChannel {
 public:
  VirtualLight(int index, uint8_t kind) : index_(index), kind_(kind) {
    if (kind == kKindVirtualDimmer) {
      // Jak Supla::Control::DimmerBase: kanał samego ściemniacza.
      channel.setType(SUPLA_CHANNELTYPE_DIMMER);
      channel.setDefaultFunction(SUPLA_CHANNELFNC_DIMMER);
    } else if (kind == kKindVirtualRgb) {
      channel.setFuncList(SUPLA_RGBW_BIT_FUNC_DIMMER | SUPLA_RGBW_BIT_FUNC_RGB_LIGHTING | SUPLA_RGBW_BIT_FUNC_DIMMER_AND_RGB_LIGHTING |
                          SUPLA_RGBW_BIT_FUNC_DIMMER_CCT | SUPLA_RGBW_BIT_FUNC_DIMMER_CCT_AND_RGB);
      channel.setDefault(SUPLA_CHANNELFNC_DIMMER_CCT_AND_RGB);
    } else {
      channel.setFuncList(SUPLA_RGBW_BIT_FUNC_DIMMER | SUPLA_RGBW_BIT_FUNC_DIMMER_CCT);
      channel.setDefault(SUPLA_CHANNELFNC_DIMMER_CCT);
    }
    load();
  }

  void setRGBCCTValueOnDevice(uint32_t[5], int) override {}

  // Części, których rodzaj nie ma, są zawsze zerowe (ściemniacz: bez bieli i koloru, żarówka z bielą: bez koloru).
  void setRGBCCT(int red, int green, int blue, int colorBrightness, int whiteBrightness, int whiteTemperature, bool toggle = false,
                 bool instant = false) override {
    if (kind_ != kKindVirtualRgb) {
      red = green = blue = 0;
      colorBrightness = 0;
    }
    if (kind_ == kKindVirtualDimmer) whiteTemperature = 0;
    LightingPwmBase::setRGBCCT(red, green, blue, colorBrightness, whiteBrightness, whiteTemperature, toggle, instant);
  }

  int32_t handleNewValueFromServer(TSD_SuplaChannelNewValue* newValue) override {
    if (!ready_ || removed_) return 0;
    return LightingPwmBase::handleNewValueFromServer(newValue);
  }

  void describe(char* buf, size_t size) const override {
    if (value() < 0) {
      snprintf(buf, size, "brak danych");
      return;
    }
    const uint64_t v = shown_.load();
    const int r = v & 0xFF, g = (v >> 8) & 0xFF, b = (v >> 16) & 0xFF, cb = (v >> 24) & 0xFF, wb = (v >> 32) & 0xFF, wt = (v >> 40) & 0xFF;
    const bool dimmer = kind_ == kKindVirtualDimmer;
    if (wb == 0 && cb == 0) {
      snprintf(buf, size, dimmer ? "wyłączony" : "wyłączona");
      return;
    }
    if (dimmer) {
      snprintf(buf, size, "włączony, %d%%", wb);
      return;
    }
    char white[48] = "", color[32] = "";
    if (wb > 0)
      snprintf(white, sizeof(white), ", %d%%, biel %d%% (%d K)", wb, wt,
               1000000 / (MatterLight::kMiredsWarm - wt * (MatterLight::kMiredsWarm - MatterLight::kMiredsCold) / 100));
    if (cb > 0) snprintf(color, sizeof(color), ", kolor #%02X%02X%02X %d%%", r, g, b, cb);
    snprintf(buf, size, "włączona%s%s", white, color);
  }

  void panelState(int* on, int* level, int* white) const override {
    *on = value();
    *level = *white = -1;
    if (*on < 0) return;
    const uint64_t v = shown_.load();
    const int cb = (v >> 24) & 0xFF, wb = (v >> 32) & 0xFF;
    *level = wb > cb ? wb : cb;
    if (*level == 0) *level = lastNonZero.whiteBrightness;  // zgaszone: suwak na jasności, do której wróci „włącz”
    if (kind_ != kKindVirtualDimmer) *white = (v >> 40) & 0xFF;
  }
  bool panelLevel(int level) override {
    if (!ready_ || removed_) return false;
    level = level < 1 ? 1 : (level > 100 ? 100 : level);
    const bool rgb = kind_ == kKindVirtualRgb;
    const int wb = requested.whiteBrightness, cb = rgb ? requested.colorBrightness : 0;
    const bool on = wb > 0 || cb > 0;
    const bool color = on ? cb > 0 : (rgb && (parts_ & 2));
    const bool white = on ? wb > 0 : (!color || (parts_ & 1));
    setRGBCCT(-1, -1, -1, color ? level : -1, white ? level : -1, -1);
    return true;
  }
  bool panelWhite(int t) override {
    if (!ready_ || removed_ || kind_ == kKindVirtualDimmer) return false;
    t = t < 0 ? 0 : (t > 100 ? 100 : t);
    if (t != requested.whiteTemperature) setRGBCCT(-1, -1, -1, -1, -1, t);
    return true;
  }

  bool localAction(uint8_t action, int amount) override {
    if (!ready_ || removed_) return false;
    const bool rgb = kind_ == kKindVirtualRgb;
    const int wb = requested.whiteBrightness, cb = rgb ? requested.colorBrightness : 0;
    const bool on = wb > 0 || cb > 0;
    // Części, których dotyczy akcja: świecące, a przy zgaszonym świetle te, które świeciły ostatnio (domyślnie biel).
    const bool color = on ? cb > 0 : (rgb && (parts_ & 2));
    const bool white = on ? wb > 0 : (!color || (parts_ & 1));
    if (action == kActToggle) action = on ? kActOff : kActOn;
    switch (action) {
      case kActOn:
        if (!on) setRGBCCT(-1, -1, -1, color ? lastNonZero.colorBrightness : -1, white ? lastNonZero.whiteBrightness : -1, -1);
        return true;
      case kActOff:
        setRGBCCT(-1, -1, -1, 0, 0, -1);
        return true;
      case kActBrighter:
      case kActDimmer:
      case kActFull: {
        // Jak w prawdziwym świetle: „ciemniej” nie gasi (minimum 1 %) i nie zapala zgaszonego, „jaśniej” i „100 %” zapalają.
        if (action == kActDimmer && !on) return true;
        auto step = [&](int base) {
          const int t = action == kActFull ? 100 : base + (action == kActBrighter ? amount : -amount);
          return t < 1 ? 1 : (t > 100 ? 100 : t);
        };
        setRGBCCT(-1, -1, -1, color ? step(cb) : -1, white ? step(wb) : -1, -1);
        return true;
      }
      case kActWarmer:
      case kActColder:
      case kActWhiteNext: {
        if (kind_ == kKindVirtualDimmer) return false;
        // Skala SUPLA: 0 = ciepła, 100 = zimna; „następna” = kolejna z trzech (ciepła, neutralna, zimna). Nie zapala światła.
        const int base = requested.whiteTemperature;
        int t = action == kActWhiteNext ? (base < 25 ? 50 : (base < 75 ? 100 : 0)) : base + (action == kActColder ? amount : -amount);
        t = t < 0 ? 0 : (t > 100 ? 100 : t);
        if (t != base) setRGBCCT(-1, -1, -1, -1, -1, t);
        return true;
      }
      default: return false;
    }
  }

  void iterateAlways() override {
    LightingPwmBase::iterateAlways();
    const bool removed = (registry_get(index_)->flags & kEntryDetached) != 0;
    if (!ready_ || removed != removed_) {
      // Start: stan z NVS. Usunięcie i przejęcie kanału przez nowe światło (po usuniętym): stan początkowy, zapis skasowany.
      if (ready_) {
        saved_ = VirtualLightState{};
        erase();
      }
      apply(removed ? VirtualLightState{} : saved_);
      ready_ = true;
      removed_ = removed;
      dirty_ = false;
      if (removed) channel.setStateOffline(); else channel.setStateOnline();
      current_ = snapshot();
      publish();
    }
    if (removed_) {
      request_.store(-1);
      return;
    }
    const int8_t req = request_.exchange(-1);
    if (req >= 0) localAction(static_cast<uint8_t>(req), 0);
    const VirtualLightState now = snapshot();
    if (memcmp(&now, &current_, sizeof(now)) != 0) {
      current_ = now;
      parts_ = now.parts;
      publish();
      dirty_ = true;
      dirtyMs_ = millis();
    }
    if (dirty_ && millis() - dirtyMs_ > 2000) {
      dirty_ = false;
      save();
    }
  }

 private:
  // Bieżący stan z supla-device. parts zmienia się tylko, gdy coś świeci (zgaszone światło pamięta, co świeciło ostatnio).
  VirtualLightState snapshot() const {
    VirtualLightState s;
    s.red = requested.red;
    s.green = requested.green;
    s.blue = requested.blue;
    s.colorBrightness = requested.colorBrightness;
    s.whiteBrightness = requested.whiteBrightness;
    s.whiteTemperature = requested.whiteTemperature;
    s.lastColor = lastNonZero.colorBrightness;
    s.lastWhite = lastNonZero.whiteBrightness;
    s.parts = (s.whiteBrightness > 0 || s.colorBrightness > 0) ? static_cast<uint8_t>((s.whiteBrightness > 0 ? 1 : 0) | (s.colorBrightness > 0 ? 2 : 0)) : parts_;
    return s;
  }
  void apply(const VirtualLightState& s) {
    auto pct = [](uint8_t v) { return v > 100 ? 100 : v; };
    setRGBCCT(s.red, s.green, s.blue, pct(s.colorBrightness), pct(s.whiteBrightness), pct(s.whiteTemperature), false, true);
    // setRGBCCT zapamiętuje tylko niezerową jasność, więc ostatnie jasności zgaszonego światła wracają osobno.
    if (s.lastColor >= 1 && s.lastColor <= 100) lastNonZero.colorBrightness = s.lastColor;
    if (s.lastWhite >= 1 && s.lastWhite <= 100) lastNonZero.whiteBrightness = s.lastWhite;
    parts_ = (s.parts & 3) ? (s.parts & 3) : 1;
    channel.setNewValue(requested.red, requested.green, requested.blue, requested.colorBrightness, requested.whiteBrightness, requested.whiteTemperature);
  }
  void publish() {
    const VirtualLightState& s = current_;
    shown_.store(static_cast<uint64_t>(s.red) | (static_cast<uint64_t>(s.green) << 8) | (static_cast<uint64_t>(s.blue) << 16) |
                 (static_cast<uint64_t>(s.colorBrightness) << 24) | (static_cast<uint64_t>(s.whiteBrightness) << 32) |
                 (static_cast<uint64_t>(s.whiteTemperature) << 40));
    value_.store(removed_ ? -1 : ((s.whiteBrightness > 0 || s.colorBrightness > 0) ? 1 : 0));
  }
  void key(char* buf, size_t size) const { snprintf(buf, size, "vl%d", index_); }
  void load() {
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
    char k[8];
    key(k, sizeof(k));
    VirtualLightState s;
    size_t len = sizeof(s);
    if (nvs_get_blob(h, k, &s, &len) == ESP_OK && len == sizeof(s)) saved_ = s;
    nvs_close(h);
  }
  void save() {
    if (memcmp(&current_, &saved_, sizeof(saved_)) == 0) return;
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    char k[8];
    key(k, sizeof(k));
    if (nvs_set_blob(h, k, &current_, sizeof(current_)) == ESP_OK && nvs_commit(h) == ESP_OK) saved_ = current_;
    nvs_close(h);
  }
  void erase() {
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    char k[8];
    key(k, sizeof(k));
    if (nvs_erase_key(h, k) == ESP_OK) nvs_commit(h);
    nvs_close(h);
  }

  const int index_;
  const uint8_t kind_;
  uint8_t parts_ = 1;
  bool ready_ = false, removed_ = false, dirty_ = false;
  uint32_t dirtyMs_ = 0;
  VirtualLightState saved_, current_;  // saved_: to, co jest w NVS (albo stan początkowy, gdy klucza nie ma)
  std::atomic<uint64_t> shown_{0};
};

// ---- rolety ----------------------------------------------------------------------------------------------------------------
// Konwencja pozycji jest w obu systemach ta sama: 0 = otwarta (podniesiona), 100 % = zamknięta. Matter: Percent100ths 0 = MIN_OPEN,
// 10000 = MAX_CLOSED (connectedhomeip WindowCoveringCluster.h); SUPLA: RollerShutterInterface „0 = open; 100 = closed”
// (roller_shutter_interface.h) i TDSC_RollerShutterValue „0% (open) - 100% (closed)” (proto.h). Przeliczenie: SUPLA = (Matter + 50) / 100.

// Kierunek ruchu z OperationalStatus (bity 2-3 podnoszenie, a gdy zero, bity 0-1 całość): 1 = otwiera, 2 = zamyka.
static Supla::Control::Directions cover_direction(int op) {
  int lift = (op >> 2) & 3;
  if (lift == 0) lift = op & 3;
  return lift == 1 ? Supla::Control::Directions::UP_DIR
                   : (lift == 2 ? Supla::Control::Directions::DOWN_DIR : Supla::Control::Directions::STOP_DIR);
}

static void cover_position_text(char* buf, size_t size, int pos, Supla::Control::Directions dir) {
  const char* move = dir == Supla::Control::Directions::UP_DIR ? ", otwiera się" : (dir == Supla::Control::Directions::DOWN_DIR ? ", zamyka się" : "");
  if (pos < 0) snprintf(buf, size, "pozycja nieznana%s", move);
  else if (pos == 0) snprintf(buf, size, "otwarta%s", move);
  else if (pos >= 100) snprintf(buf, size, "zamknięta%s", move);
  else snprintf(buf, size, "zamknięta w %d%%%s", pos, move);
}

// Roleta Matter (klaster WindowCovering, np. Sonoff MINI-RBS): pozycję, kalibrację i czasy przejazdu prowadzi samo urządzenie, więc kanał
// ma flagę TIME_SETTING_NOT_AVAILABLE (Cloud nie pyta o czasy). Kalibrację uruchamia się przyciskiem na urządzeniu (Sonoff: sparowanego przez Matter
// nie da się kalibrować z kontrolera; zapis Mode bit 1 tylko zostawiał MINI-RBS w stanie „nie gotowy”), więc kanał nie ma flagi CALCFG_RECALIBRATE,
// a polecenie kalibracji z Cloud jest odrzucane. W trakcie kalibracji (ConfigStatus bez bitu Operational albo Mode z bitem 1) kanał ma flagę „kalibracja w toku”. Polecenia z serwera SUPLA trafiają do
// urządzenia w zadaniu SUPLA (iterateAlways); stan wraca raportami subskrypcji (atomowo z wątku Matter). Do urządzenia idą wyłącznie
// polecenia, które przyszły z serwera (konfiguracja kanału przy rejestracji też woła stop(), a tego nie przekazujemy).
class MatterCover : public Supla::Control::RollerShutterInterface {
 public:
  static constexpr int kNoCommand = -100;
  static constexpr uint32_t kFeaturePositionAwareLift = 0x4;  // PA_LF: GoToLiftPercentage i bieżąca pozycja
  static constexpr int32_t kModeCalibration = 0x2;            // Mode: CalibrationMode
  static constexpr int32_t kConfigOperational = 0x1;          // ConfigStatus: Operational

  MatterCover(uint64_t node, uint16_t endpoint) : RollerShutterInterface(false), node_(node), endpoint_(endpoint) {
    channel.setFlag(SUPLA_CHANNEL_FLAG_TIME_SETTING_NOT_AVAILABLE);
    channel.setFlag(SUPLA_CHANNEL_FLAG_RS_SBS_AND_STOP_ACTIONS);
    // Kierunek silnika i przyciski ustawia się w samym urządzeniu; bramka ich nie obsługuje, więc Cloud ich nie pokazuje.
    setRsConfigMotorUpsideDownEnabled(false);
    setRsConfigButtonsUpsideDownEnabled(false);
    setRsConfigTimeMarginEnabled(false);
    channel.setStateOffline();
  }

  uint64_t node() const { return node_; }
  uint16_t endpoint() const { return endpoint_; }
  bool online() const { return online_.load(); }
  void setOnline(bool online) {
    online_.store(online);
    pendingOnline_.store(online ? 1 : 0);
  }
  // Raporty z wątku stosu Matter.
  void setFromMatter(int what, int32_t value) {
    switch (what) {
      case kCoverPosition100ths: pos100ths_.store(value); break;
      case kCoverPositionPercent: if (!has100ths_.load()) posPercent_.store(value); return;
      case kCoverOperational: operational_.store(value < 0 ? 0 : value); break;
      case kCoverFeatures: features_.store(value); return;
      case kCoverConfigStatus: configStatus_.store(value); return;
      case kCoverMode: mode_.store(value); return;
      default: return;
    }
    if (what == kCoverPosition100ths) has100ths_.store(true);
    seen_.store(true);
  }
  void describe(char* buf, size_t size) const {
    if (!online_.load()) { snprintf(buf, size, "offline"); return; }
    if (!seen_.load()) { snprintf(buf, size, "brak danych"); return; }
    if (isCalibrationInProgress()) { snprintf(buf, size, "kalibracja w toku"); return; }
    cover_position_text(buf, size, devicePosition(), cover_direction(operational_.load()));
  }

  // Panel WWW (wołać z zadania SUPLA): cel jak z serwera (0 = otwórz, 100 = zamknij, STOP_REQUEST, 1-99 = pozycja).
  void panelCommand(int target) { pendingCommand_ = target; }
  // Pozycja 0-100 (0 = otwarta) albo -1; czy urządzenie umie jechać do pozycji pośredniej. Z dowolnego zadania.
  int panelPosition() const { return online_.load() && seen_.load() ? devicePosition() : -1; }
  bool panelCanPosition() const {
    const int32_t f = features_.load();
    return f < 0 || (f & kFeaturePositionAwareLift);
  }

  // Kalibracja tylko przyciskiem na urządzeniu; polecenie z Cloud (np. przy fladze zapamiętanej z wcześniejszej wersji) odrzucamy.
  int handleCalcfgFromServer(TSD_DeviceCalCfgRequest* request) override {
    if (request && request->Command == SUPLA_CALCFG_CMD_RECALIBRATE) {
      ESP_LOGW("m2s_supla", "roleta %llu/%u: kalibracja z SUPLA nieobsługiwana (kalibruje się przyciskiem na urządzeniu)", (unsigned long long)node_,
               (unsigned)endpoint_);
      return SUPLA_CALCFG_RESULT_NOT_SUPPORTED;
    }
    return RollerShutterInterface::handleCalcfgFromServer(request);
  }
  void triggerCalibration() override {}
  bool isCalibrationInProgress() const override {
    if (!online_.load()) return false;
    const int32_t cs = configStatus_.load(), mode = mode_.load();
    return (mode >= 0 && (mode & kModeCalibration)) || (cs >= 0 && !(cs & kConfigOperational));
  }

  int32_t handleNewValueFromServer(TSD_SuplaChannelNewValue* newValue) override {
    fromServer_ = true;
    int32_t result = RollerShutterInterface::handleNewValueFromServer(newValue);
    fromServer_ = false;
    return result;
  }
  void setTargetPosition(int newPosition, int newTilt = UNKNOWN_POSITION) override {
    RollerShutterInterface::setTargetPosition(newPosition, newTilt);
    if (fromServer_) pendingCommand_ = newPosition;
  }

  void iterateAlways() override {
    const int8_t online = pendingOnline_.exchange(-1);
    if (online == 0) getChannel()->setStateOffline();
    if (online_.load() && seen_.load()) {
      // Stan z urządzenia: pozycja i kierunek ruchu (inMove() jest potrzebne poleceniom „zamknij albo stop” i „krok po kroku”).
      setCurrentPosition(devicePosition());
      currentDirection = cover_direction(operational_.load());
      getChannel()->setStateOnline();
    }
    const int command = pendingCommand_;
    pendingCommand_ = kNoCommand;
    if (command != kNoCommand && online_.load()) sendCommand(command);
    RollerShutterInterface::iterateAlways();
  }

 private:
  // Pozycja w skali SUPLA 0-100 albo -1 (nieznana: null w Matter albo urządzenie bez pozycjonowania).
  int devicePosition() const {
    int32_t p = has100ths_.load() ? pos100ths_.load() : posPercent_.load();
    if (p < 0) return UNKNOWN_POSITION;
    if (p > 10000) p = 10000;
    return (p + 50) / 100;
  }
  void sendCommand(int target) {
    esp_err_t err = ESP_OK;
    if (target == STOP_REQUEST) {
      err = matter_cover_command(node_, endpoint_, kCoverStop);
    } else if (target == MOVE_UP_POSITION || target == 0) {
      err = matter_cover_command(node_, endpoint_, kCoverUpOrOpen);
    } else if (target == MOVE_DOWN_POSITION || target == 100) {
      err = matter_cover_command(node_, endpoint_, kCoverDownOrClose);
    } else if (target > 0 && target < 100) {
      const int32_t f = features_.load();
      if (f >= 0 && !(f & kFeaturePositionAwareLift)) {
        ESP_LOGW("m2s_supla", "roleta %llu/%u nie obsługuje ustawiania pozycji (FeatureMap 0x%lx)", (unsigned long long)node_, (unsigned)endpoint_,
                 (unsigned long)f);
        return;
      }
      err = matter_cover_command(node_, endpoint_, kCoverGoToLiftPercentage, static_cast<uint16_t>(target * 100));
    } else {
      return;  // np. samo nachylenie (bez obsługi)
    }
    if (err != ESP_OK) ESP_LOGW("m2s_supla", "roleta %llu/%u: polecenie %d nie wysłane (%s)", (unsigned long long)node_, (unsigned)endpoint_, target, esp_err_to_name(err));
  }

  uint64_t node_;
  uint16_t endpoint_;
  bool fromServer_ = false;
  int pendingCommand_ = kNoCommand;
  std::atomic<bool> online_{false}, seen_{false}, has100ths_{false};
  std::atomic<int8_t> pendingOnline_{-1};
  std::atomic<int32_t> pos100ths_{-1}, posPercent_{-1}, operational_{0}, features_{-1}, configStatus_{-1}, mode_{-1};
};

// Roleta na dwóch przekaźnikach Matter (podwójny przekaźnik, endpoint „góra” i „dół”): silnik czasowy RollerShutter z supla-device, czyli
// pozycja liczona z czasów otwierania i zamykania ustawionych w SUPLA Cloud, kalibracja przejazdem do krańca, odwrócenie silnika i margines
// czasu jak w zwykłym sterowniku rolet. Zamiast GPIO polecenia OnOff do urządzenia Matter.
// - Całą logikę (RollerShutter::onTimer) wykonuje zadanie SUPLA w iterateAlways, a nie zegar supla-device (zadanie esp_timer):
//   polecenia Matter idą tylko z zadania SUPLA, a polecenia z serwera i liczenie pozycji nie ścigają się między wątkami.
// - Blokada: przekaźnik włączamy dopiero, gdy drugi potwierdził raportem, że jest wyłączony; bez potwierdzenia w ciągu 3 s ruch jest
//   przerywany. Oba włączone naraz (np. przyciski na urządzeniu bez blokady) = natychmiastowe wyłączenie obu.
// - Zmiana przekaźnika nie przez bramkę (przycisk na urządzeniu, przekaźnik włączony po restarcie bramki) jest traktowana jak ruch w tę
//   stronę albo stop, więc pozycja dalej się liczy, a limit czasu ruchu wyłącza zapomniany przekaźnik.
// - Bez pamięci stanu supla-device (bramka jej nie ma) pozycja i czasy przejazdu są zapisywane w NVS po zatrzymaniu („rc<nr kanału>”),
//   żeby po restarcie bramki nie trzeba było kalibrować.
class MatterRelayCover : public Supla::Control::RollerShutter {
 public:
  static constexpr uint32_t kInterlockMs = 3000;  // czas na potwierdzenie wyłączenia drugiego przekaźnika
  static constexpr uint32_t kResendMs = 3000;     // ponowienie polecenia bez potwierdzenia
  static constexpr uint32_t kEchoMs = 5000;       // raport zgodny z naszym poleceniem w tym czasie = odpowiedź na polecenie

  MatterRelayCover(int index, uint64_t node, uint16_t epUp, uint16_t epDown)
      : RollerShutter(-1, -1, true, false), index_(index), node_(node) {
    ep_[0] = epUp;
    ep_[1] = epDown;
    setRsConfigButtonsUpsideDownEnabled(false);  // bez przycisków SUPLA
    channel.setStateOffline();
  }

  uint64_t node() const { return node_; }
  uint16_t endpointUp() const { return ep_[0]; }
  uint16_t endpointDown() const { return ep_[1]; }
  bool online() const { return online_.load(); }
  void setOnline(bool online) {
    online_.store(online);
    pendingOnline_.store(online ? 1 : 0);
  }
  // Raport OnOff z wątku stosu Matter.
  void setRelayFromMatter(uint16_t endpoint, bool on) {
    for (int r = 0; r < 2; r++)
      if (ep_[r] == endpoint) reported_[r].store(on ? 1 : 0);
  }
  void describe(char* buf, size_t size) const {
    if (!online_.load()) { snprintf(buf, size, "offline"); return; }
    if (openingTimeMs == 0 || closingTimeMs == 0) {
      snprintf(buf, size, "ustaw czasy otwierania i zamykania w SUPLA Cloud");
      return;
    }
    cover_position_text(buf, size, getCurrentPosition(), currentDirection);
    const size_t len = strlen(buf);
    if (getCurrentPosition() < 0 && len + 32 < size) snprintf(buf + len, size - len, " (kalibracja przy ruchu)");
  }

  // Pozycja i czasy przejazdu z NVS (przed SuplaDevice.begin()); czasy z serwera nadpiszą je, a gdy będą inne, roleta wymaga kalibracji.
  void restoreState() {
    Saved v = {};
    if (!loadSaved(&v)) return;
    closingTimeMs = v.closingMs;
    openingTimeMs = v.openingMs;
    if (v.position >= 0 && v.position <= 100 && v.closingMs && v.openingMs) setCurrentPosition(v.position);
    saved_ = v;
    ESP_LOGI("m2s_supla", "roleta (kanał %d): odtworzono pozycję %d, czasy %lu/%lu ms", index_, (int)v.position, (unsigned long)v.openingMs,
             (unsigned long)v.closingMs);
  }

  void onInit() override { RollerShutterInterface::onInit(); }  // bez GPIO
  void onTimer() override {}                                     // logika w iterateAlways (zadanie SUPLA)

  void iterateAlways() override {
    const uint32_t now = millis();
    const int8_t online = pendingOnline_.exchange(-1);
    if (online == 0) {
      getChannel()->setStateOffline();
      // Bez łączności nie da się sterować: odrzucamy zaległy cel. Jeśli roleta była w ruchu, pozycja jest niepewna.
      if (inMove()) setCalibrationNeeded();
      setTargetPosition(STOP_REQUEST);
      for (int r = 0; r < 2; r++) { reported_[r].store(-1); prev_[r] = -1; sent_[r] = -1; }
      waiting_ = false;
    } else if (online == 1) {
      getChannel()->setStateOnline();
    }
    if (online_.load()) {
      handleReports(now);
      RollerShutter::onTimer();
      driveRelays(now);
    } else {
      RollerShutter::onTimer();  // isOutputReady() == false: tylko wyłącza przekaźniki logicznie
    }
    saveIfChanged(now);
    RollerShutterInterface::iterateAlways();
  }

 protected:
  bool isOutputReady() const override { return online_.load(); }
  void relayUpOn() override { want_[0] = true; }
  void relayUpOff() override { want_[0] = false; }
  void relayDownOn() override { want_[1] = true; }
  void relayDownOff() override { want_[1] = false; }

 private:
  struct Saved {
    uint32_t magic;
    uint32_t closingMs, openingMs;
    int8_t position;
    uint8_t reserved[3];
  };
  static constexpr uint32_t kSavedMagic = 0x4D325243;  // "M2RC"

  void send(int r, bool on, uint32_t now) {
    sent_[r] = on ? 1 : 0;
    sentMs_[r] = now;
    if (matter_set_onoff(node_, ep_[r], on) != ESP_OK)
      ESP_LOGW("m2s_supla", "roleta (kanał %d): polecenie %s dla ep %u nie wysłane", index_, on ? "ON" : "OFF", (unsigned)ep_[r]);
  }

  // Zmiany zgłoszone przez urządzenie, które nie są odpowiedzią na nasze polecenie.
  void handleReports(uint32_t now) {
    const int8_t rep0 = reported_[0].load(), rep1 = reported_[1].load();
    if (rep0 == 1 && rep1 == 1) {  // oba włączone: natychmiast wyłączamy oba
      if (now - bothOnMs_ > 1000) {
        bothOnMs_ = now;
        ESP_LOGW("m2s_supla", "roleta (kanał %d): oba przekaźniki włączone, wyłączam", index_);
        send(0, false, now);
        send(1, false, now);
        stop();
      }
      prev_[0] = rep0;
      prev_[1] = rep1;
      return;
    }
    for (int r = 0; r < 2; r++) {
      const int8_t rep = r == 0 ? rep0 : rep1;
      if (rep == prev_[r]) continue;
      prev_[r] = rep;
      if (rep < 0) continue;
      if (sent_[r] == rep && now - sentMs_[r] < kEchoMs) continue;  // potwierdzenie naszego polecenia
      // Przekaźnik „góra” przy odwróconym silniku zamyka (jak w RollerShutter::startOpening/startClosing).
      const bool up = (r == 0) != (rsConfig.motorUpsideDown == 2);
      if (rep == 1 && !want_[r]) {
        ESP_LOGI("m2s_supla", "roleta (kanał %d): przekaźnik ep %u włączony poza bramką, ruch %s", index_, (unsigned)ep_[r], up ? "w górę" : "w dół");
        sent_[r] = 1;
        sentMs_[r] = now;
        if (up) moveUp(); else moveDown();
      } else if (rep == 0 && want_[r]) {
        ESP_LOGI("m2s_supla", "roleta (kanał %d): przekaźnik ep %u wyłączony poza bramką, stop", index_, (unsigned)ep_[r]);
        sent_[r] = 0;
        sentMs_[r] = now;
        stop();
      }
    }
  }

  void driveRelays(uint32_t now) {
    // Najpierw wyłączenia (blokada), potem ewentualne włączenie.
    for (int r = 0; r < 2; r++) {
      if (want_[r]) continue;
      const int8_t rep = reported_[r].load();
      if (sent_[r] == 1 || (rep == 1 && (sent_[r] != 0 || now - sentMs_[r] > kResendMs))) send(r, false, now);
    }
    for (int r = 0; r < 2; r++) {
      if (!want_[r]) continue;
      const int o = 1 - r;
      if (want_[o] || reported_[o].load() != 0) {
        if (!waiting_) {
          waiting_ = true;
          waitSinceMs_ = now;
        } else if (now - waitSinceMs_ > kInterlockMs) {
          waiting_ = false;
          ESP_LOGW("m2s_supla", "roleta (kanał %d): brak potwierdzenia wyłączenia ep %u, ruch przerwany", index_, (unsigned)ep_[o]);
          stop();
        }
        return;
      }
      waiting_ = false;
      const int8_t rep = reported_[r].load();
      if (sent_[r] != 1) {
        send(r, true, now);
        lastMovementStartTime = now;  // czas ruchu liczony od faktycznego polecenia (po blokadzie), nie od decyzji
      } else if (rep != 1 && now - sentMs_[r] > kResendMs) {
        send(r, true, now);
      }
    }
  }

  bool loadSaved(Saved* v) {
    char key[8];
    snprintf(key, sizeof(key), "rc%d", index_);
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = sizeof(*v);
    const bool ok = nvs_get_blob(h, key, v, &len) == ESP_OK && len == sizeof(*v) && v->magic == kSavedMagic;
    nvs_close(h);
    return ok;
  }

  // Zapis po zatrzymaniu (najwyżej co 10 s), gdy zmieniła się pozycja albo czasy przejazdu.
  void saveIfChanged(uint32_t now) {
    if (inMove() || now - lastSaveMs_ < 10000) return;
    Saved v = {kSavedMagic, closingTimeMs, openingTimeMs, static_cast<int8_t>(getCurrentPosition()), {0, 0, 0}};
    if (v.closingMs == saved_.closingMs && v.openingMs == saved_.openingMs && v.position == saved_.position && saved_.magic == kSavedMagic) return;
    if (saved_.magic != kSavedMagic && v.closingMs == 0 && v.openingMs == 0) return;  // nic do zapamiętania (czasy jeszcze nieustawione)
    lastSaveMs_ = now;
    char key[8];
    snprintf(key, sizeof(key), "rc%d", index_);
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, key, &v, sizeof(v)) == ESP_OK && nvs_commit(h) == ESP_OK) saved_ = v;
    nvs_close(h);
  }

  const int index_;
  uint64_t node_;
  uint16_t ep_[2];
  bool want_[2] = {false, false};
  int8_t sent_[2] = {-1, -1};
  uint32_t sentMs_[2] = {0, 0};
  int8_t prev_[2] = {-1, -1};
  bool waiting_ = false;
  uint32_t waitSinceMs_ = 0, bothOnMs_ = 0, lastSaveMs_ = 0;
  Saved saved_ = {};
  std::atomic<bool> online_{false};
  std::atomic<int8_t> pendingOnline_{-1};
  std::atomic<int8_t> reported_[2] = {{-1}, {-1}};
};

// ---- czujniki środowiskowe --------------------------------------------------------------------------------------------
// Wspólna część: stan online węzła i ostatnie pomiary (atomowo, bo raporty przychodzą z wątku stosu Matter). Kanał jest offline, dopóki
// węzeł nie odpowiada albo nie przyszedł żaden pomiar; wiek danych nie ma znaczenia, bo czujniki zgłaszają tylko zmiany.
struct SensorBase {
  virtual ~SensorBase() {}
  uint64_t node_ = 0;
  uint16_t endpoint_ = 0;
  std::atomic<bool> online_{false};
  std::atomic<uint32_t> seen_{0};
  std::atomic<int> battery_{-1};  // procent 0-100, -1 = brak (urządzenie zasilane z sieci)
  std::atomic<int32_t> temp_{INT32_MIN}, humi_{INT32_MIN}, value_{INT32_MIN};  // setne części jednostki; INT32_MIN = brak
  // Stan odtworzony z zapisu po restarcie bramki: pokazywany jako aktualny, dopóki urządzenie nie odpowie (wtedy jego raport go
  // nadpisuje), najwyżej przez kRestoreGraceMs i tylko gdy nie jest starszy niż doba (patrz sensors_tick).
  std::atomic<bool> restored_{false};
  std::atomic<bool> restoreVisible_{false};
  bool online() const { return online_.load() || (restored_.load() && restoreVisible_.load()); }
  void setOnline(bool o) {
    online_.store(o);
    if (o) restored_.store(false);
  }
  void setSensor(int what, double v, bool valid) {
    const int32_t x = valid ? static_cast<int32_t>(lround(v * 100.0)) : INT32_MIN;
    if (what == kSensorTemperature) temp_.store(x);
    else if (what == kSensorHumidity) humi_.store(x);
    else value_.store(x);
    seen_.fetch_or(1u << what);
  }
  virtual bool hasData() const = 0;
  void describe(char* buf, size_t size) const {
    if (!online()) { snprintf(buf, size, "offline"); return; }
    if (!hasData()) { snprintf(buf, size, "brak danych"); return; }
    describeValues(buf, size);
    const int b = battery_.load();
    size_t len = strlen(buf);
    if (b >= 0 && len + 16 < size) snprintf(buf + len, size - len, ", bateria %d%%", b);
    len = strlen(buf);
    if (!online_.load() && len + 24 < size) snprintf(buf + len, size - len, " (zapisany stan)");
  }
  virtual void describeValues(char* buf, size_t size) const = 0;
  void applyOnline(Supla::Channel* ch) {
    const int b = battery_.load();
    if (b >= 0) {
      ch->setBatteryPowered(true);
      ch->setBatteryLevel(b);
    }
    if (online() && hasData()) ch->setStateOnline(); else ch->setStateOffline();
  }
};

class MatterClimate : public Supla::Sensor::ThermHygroMeter, public SensorBase {
 public:
  MatterClimate(uint64_t node, uint16_t endpoint) { node_ = node; endpoint_ = endpoint; }
  bool hasData() const override { return temp_.load() != INT32_MIN; }
  double getTemp() override { return hasData() ? temp_.load() / 100.0 : TEMPERATURE_NOT_AVAILABLE; }
  double getHumi() override { return humi_.load() != INT32_MIN ? humi_.load() / 100.0 : HUMIDITY_NOT_AVAILABLE; }
  void iterateAlways() override { applyOnline(getChannel()); ThermHygroMeter::iterateAlways(); }
  void describeValues(char* buf, size_t size) const override {
    if (humi_.load() != INT32_MIN) snprintf(buf, size, "%.1f °C, %.0f %%", temp_.load() / 100.0, humi_.load() / 100.0);
    else snprintf(buf, size, "%.1f °C", temp_.load() / 100.0);
  }
};

class MatterThermo : public Supla::Sensor::Thermometer, public SensorBase {
 public:
  MatterThermo(uint64_t node, uint16_t endpoint) { node_ = node; endpoint_ = endpoint; }
  bool hasData() const override { return temp_.load() != INT32_MIN; }
  double getValue() override { return hasData() ? temp_.load() / 100.0 : TEMPERATURE_NOT_AVAILABLE; }
  void iterateAlways() override { applyOnline(getChannel()); Thermometer::iterateAlways(); }
  void describeValues(char* buf, size_t size) const override { snprintf(buf, size, "%.1f °C", temp_.load() / 100.0); }
};

// CO2 (ppm) i PM2.5 (ug/m3) jako kanał pomiarowy ogólnego przeznaczenia.
class MatterGpm : public Supla::Sensor::GeneralPurposeMeasurement, public SensorBase {
 public:
  MatterGpm(uint64_t node, uint16_t endpoint, bool co2) : GeneralPurposeMeasurement(nullptr, false), co2_(co2) {
    node_ = node;
    endpoint_ = endpoint;
    setDefaultUnitAfterValue(co2 ? "ppm" : "µg/m³");
    setDefaultValuePrecision(co2 ? 0 : 1);
  }
  bool hasData() const override { return value_.load() != INT32_MIN; }
  double getValue() override { return hasData() ? value_.load() / 100.0 : NAN; }
  void iterateAlways() override { applyOnline(getChannel()); GeneralPurposeMeasurement::iterateAlways(); }
  void describeValues(char* buf, size_t size) const override { snprintf(buf, size, co2_ ? "%.0f ppm" : "%.1f µg/m³", value_.load() / 100.0); }

 private:
  const bool co2_;
};

// Czujniki binarne: zalanie (IKEA KLIPPBOK), ruch (np. MYGGSPRAY), otwarcie drzwi/okna (np. MYGGBETT). Stan prawda/fałsz z jednego atrybutu.
class MatterBinary : public Supla::Sensor::BinaryBase, public SensorBase {
 public:
  MatterBinary(uint64_t node, uint16_t endpoint, uint8_t kind) : kind_(kind) {
    node_ = node;
    endpoint_ = endpoint;
    channel.setDefaultFunction(kind == kKindMotion ? SUPLA_CHANNELFNC_MOTION_SENSOR
                               : kind == kKindContact ? SUPLA_CHANNELFNC_OPENINGSENSOR_DOOR
                                                      : SUPLA_CHANNELFNC_FLOOD_SENSOR);
  }
  bool hasData() const override { return value_.load() != INT32_MIN; }
  bool getValue() override { return hasData() && value_.load() > 0; }
  void iterateAlways() override { applyOnline(getChannel()); BinaryBase::iterateAlways(); }
  void describeValues(char* buf, size_t size) const override {
    const bool on = value_.load() > 0;
    if (kind_ == kKindMotion) snprintf(buf, size, on ? "RUCH" : "brak ruchu");
    else if (kind_ == kKindContact) snprintf(buf, size, on ? "zamknięte" : "OTWARTE");
    else snprintf(buf, size, on ? "WYKRYTO WODĘ" : "sucho");
  }

 private:
  const uint8_t kind_;
};

static SensorBase* g_sensors[kMaxEntries] = {};
// Element supla-device każdego wpisu (nullptr: kanał usunięty, wstrzymany albo jeszcze nieutworzony) i wynik sprawdzenia numeracji.
static Supla::Element* g_elements[kMaxEntries] = {};
static bool g_numbering_ok = true;

static MatterRelay* g_relays[kMaxEntries] = {};
static VirtualChannel* g_virtuals[kMaxEntries] = {};  // przełączniki i światła wirtualne
static MatterLight* g_lights[kMaxEntries] = {};
static MatterMeter* g_meters[kMaxEntries] = {};
static MatterCover* g_covers[kMaxEntries] = {};
static MatterRelayCover* g_relay_covers[kMaxEntries] = {};

// Polecenia panelu czekają w kolejce na zadanie SUPLA (elementy supla-device i polecenia Matter obsługuje tylko ono).
namespace {
struct PanelRequest {
  int8_t channel;
  uint8_t cmd;
  int16_t value;
};
}  // namespace
static QueueHandle_t g_panel_queue = nullptr;
static void panel_tick();
static std::atomic<bool> g_subscribed[kMaxEntries] = {};  // subskrypcja wpisu działa (węzeł odpowiada)

// ---- zapamiętany stan czujników ----------------------------------------------------------------------------------------
// Po restarcie bramki subskrypcje wracają po ok. 1,5-2 min (Thread, SRP, sesje), a do tego czasu czujniki byłyby w SUPLA offline.
// Ostatnie wartości czujników trzymamy więc w NVS i odtwarzamy przy starcie. Zapis: przy każdym esp_restart (procedura zamykania,
// znacznik "planned") i okresowo co 5 min, jeśli coś się zmieniło (inaczej najwyżej raz na godzinę), żeby nie zużywać flasha.
// Stan starszy niż doba nie jest pokazywany; bez zegara (NTP) pokazujemy od razu tylko stan zapisany tuż przed restartem.
// Gniazdek, świateł i licznika świadomie nie odtwarzamy: ich stan mógł się zmienić (np. zanik prądu), a polecenia i tak nie dojdą.
static constexpr uint32_t kStateMagic = 0x4D325353;  // "M2SS"
static constexpr uint8_t kStateVersion = 1;
static constexpr int64_t kStateMaxAgeS = 24 * 3600;
static constexpr uint32_t kRestoreGraceMs = 10 * 60 * 1000;
static constexpr uint32_t kSaveEveryMs = 5 * 60 * 1000;
static constexpr uint32_t kSaveUnchangedMs = 60 * 60 * 1000;
static const char kStateKey[] = "sstate";

struct SavedHeader {
  uint32_t magic;
  uint8_t version;
  uint8_t planned;  // zapis tuż przed restartem programowym
  uint16_t count;
};
struct SavedSensor {
  uint64_t node;
  uint16_t endpoint;
  uint8_t kind;
  int8_t battery;
  int32_t temp, humi, value;
  int64_t valid_at;  // czas uniksowy, kiedy stan był ostatnio potwierdzony przez urządzenie (0 = nieznany)
};

static int64_t g_valid_at[kMaxEntries] = {};
static uint32_t g_state_hash = 0;
static uint32_t g_state_saved_ms = 0;
static bool g_state_ready = false;  // czujniki utworzone, można zapisywać

static bool clock_now(int64_t* now) {
  const time_t t = time(nullptr);
  if (t < 1700000000) return false;  // zegar jeszcze nie zsynchronizowany
  *now = t;
  return true;
}

static void sensors_save(bool planned) {
  if (!g_state_ready) return;
  const size_t max = sizeof(SavedHeader) + kMaxEntries * sizeof(SavedSensor);
  uint8_t* buf = static_cast<uint8_t*>(calloc(1, max));
  if (!buf) return;
  auto* h = reinterpret_cast<SavedHeader*>(buf);
  auto* r = reinterpret_cast<SavedSensor*>(buf + sizeof(SavedHeader));
  uint32_t hash = 2166136261u;  // FNV-1a z samych wartości (bez czasów), żeby wykryć zmianę
  int n = 0;
  for (int i = 0; i < g_count; i++) {
    SensorBase* s = g_sensors[i];
    if (!s || !s->hasData()) continue;
    SavedSensor& x = r[n++];
    x.node = g_entries[i].node;
    x.endpoint = g_entries[i].endpoint;
    x.kind = g_entries[i].kind;
    x.battery = static_cast<int8_t>(s->battery_.load());
    x.temp = s->temp_.load();
    x.humi = s->humi_.load();
    x.value = s->value_.load();
    for (size_t k = 0; k < offsetof(SavedSensor, valid_at); k++) hash = (hash ^ reinterpret_cast<uint8_t*>(&x)[k]) * 16777619u;
    x.valid_at = g_valid_at[i];
  }
  const uint32_t now_ms = millis();
  if (!planned && hash == g_state_hash && now_ms - g_state_saved_ms < kSaveUnchangedMs) {
    free(buf);
    return;
  }
  h->magic = kStateMagic;
  h->version = kStateVersion;
  h->planned = planned ? 1 : 0;
  h->count = static_cast<uint16_t>(n);
  nvs_handle_t nh;
  if (nvs_open(kNs, NVS_READWRITE, &nh) == ESP_OK) {
    if (nvs_set_blob(nh, kStateKey, buf, sizeof(SavedHeader) + n * sizeof(SavedSensor)) == ESP_OK && nvs_commit(nh) == ESP_OK) {
      g_state_hash = hash;
      g_state_saved_ms = now_ms;
      ESP_LOGI(TAG, "zapisano stan %d czujników%s", n, planned ? " (przed restartem)" : "");
    }
    nvs_close(nh);
  }
  free(buf);
}

static void sensors_save_on_shutdown() { sensors_save(true); }

static void sensors_restore() {
  nvs_handle_t nh;
  if (nvs_open(kNs, NVS_READONLY, &nh) != ESP_OK) return;
  size_t len = 0;
  uint8_t* buf = nullptr;
  if (nvs_get_blob(nh, kStateKey, nullptr, &len) == ESP_OK && len >= sizeof(SavedHeader) && (buf = static_cast<uint8_t*>(malloc(len))) != nullptr &&
      nvs_get_blob(nh, kStateKey, buf, &len) != ESP_OK) {
    free(buf);
    buf = nullptr;
  }
  nvs_close(nh);
  if (!buf) return;
  const auto* h = reinterpret_cast<const SavedHeader*>(buf);
  const auto* r = reinterpret_cast<const SavedSensor*>(buf + sizeof(SavedHeader));
  int restored = 0;
  if (h->magic == kStateMagic && h->version == kStateVersion && len == sizeof(SavedHeader) + h->count * sizeof(SavedSensor)) {
    for (int k = 0; k < h->count; k++) {
      for (int i = 0; i < g_count; i++) {
        SensorBase* s = g_sensors[i];
        const Entry& e = g_entries[i];
        if (!s || (e.flags & kEntryDetached) || e.node != r[k].node || e.endpoint != r[k].endpoint || e.kind != r[k].kind) continue;
        s->temp_.store(r[k].temp);
        s->humi_.store(r[k].humi);
        s->value_.store(r[k].value);
        if (r[k].battery >= 0) s->battery_.store(r[k].battery);
        g_valid_at[i] = r[k].valid_at;
        s->restoreVisible_.store(h->planned != 0);  // bez zegara wiek znamy tylko dla zapisu tuż przed restartem
        s->restored_.store(true);
        restored++;
      }
    }
  }
  ESP_LOGI(TAG, "odtworzono stan %d czujników z zapisu%s", restored, h->planned ? " sprzed restartu" : "");
  free(buf);
}

// Wywoływane w pętli supla-device: sprawdza wiek odtworzonych stanów, odnotowuje potwierdzone stany i zapisuje okresowo.
static void sensors_tick(uint32_t now_ms) {
  if (!g_state_ready) return;
  int64_t now = 0;
  const bool clock = clock_now(&now);
  for (int i = 0; i < g_count; i++) {
    SensorBase* s = g_sensors[i];
    if (!s) continue;
    if (s->restored_.load()) {
      bool drop = now_ms > kRestoreGraceMs;  // urządzenie nie odezwało się po starcie: offline jak dawniej
      if (clock && g_valid_at[i] != 0) {
        if (now - g_valid_at[i] <= kStateMaxAgeS) s->restoreVisible_.store(true);
        else drop = true;
      }
      if (drop) {
        s->restoreVisible_.store(false);
        s->restored_.store(false);
        ESP_LOGI(TAG, "kanał %d: zapisany stan wygasł", i);
      }
    } else if (clock && s->online_.load() && s->hasData()) {
      g_valid_at[i] = now;
    }
  }
  static uint32_t last_check_ms = 0;
  if (now_ms - last_check_ms >= kSaveEveryMs) {
    last_check_ms = now_ms;
    sensors_save(false);
  }
}

static void OnOnOff(uint64_t node, uint16_t endpoint, bool on) {
  for (int i = 0; i < g_count; i++) {
    if (g_relays[i] && g_relays[i]->node() == node && g_relays[i]->endpoint() == endpoint) g_relays[i]->setFromMatter(on);
    if (g_lights[i]) g_lights[i]->setOnOff(node, endpoint, on);
    if (g_relay_covers[i] && g_relay_covers[i]->node() == node) g_relay_covers[i]->setRelayFromMatter(endpoint, on);
  }
}

static void OnLight(uint64_t node, uint16_t endpoint, int what, int64_t value) {
  for (int i = 0; i < g_count; i++) {
    if (!g_lights[i]) continue;
    if (what == kLightLevel) g_lights[i]->setLevel(node, endpoint, static_cast<int>(value));
    if (what == kLightMireds) g_lights[i]->setMireds(node, endpoint, static_cast<int>(value));
    if (what == kLightHue) g_lights[i]->setHue(node, endpoint, static_cast<int>(value));
    if (what == kLightSaturation) g_lights[i]->setSaturation(node, endpoint, static_cast<int>(value));
    if (what == kLightColorMode) g_lights[i]->setColorMode(node, endpoint, static_cast<int>(value));
  }
}

static void OnSensor(uint64_t node, uint16_t endpoint, int what, double value, bool valid) {
  if (what == kSensorBattery && valid) {
    remote_on_battery(node, static_cast<int>(value + 0.5));
    notify_on_battery(node, static_cast<int>(value + 0.5));
    ota_on_battery(node, static_cast<int>(value + 0.5));
  }
  for (int i = 0; i < g_count; i++) {
    SensorBase* s = g_sensors[i];
    if (!s || s->node_ != node) continue;
    if (what == kSensorBattery) {
      if (valid) s->battery_.store(static_cast<int>(value + 0.5));
      continue;
    }
    // Każdy rodzaj czujnika bierze tylko swój pomiar. Temperaturę i wilgotność łączy jeden kanał, więc endpoint nie jest rozstrzygający.
    const uint8_t kind = g_entries[i].kind;
    const bool mine = (what == kSensorTemperature && (kind == kKindClimate || kind == kKindThermo)) || (what == kSensorHumidity && kind == kKindClimate) ||
                      (what == kSensorBool && (kind == kKindLeak || kind == kKindContact)) || (what == kSensorOccupancy && kind == kKindMotion) || (what == kSensorCo2 && kind == kKindCo2) || (what == kSensorPm25 && kind == kKindPm25);
    if (mine) s->setSensor(what, value, valid);
  }
}

static void OnMeter(uint64_t node, uint16_t endpoint, int what, int64_t value) {
  for (int i = 0; i < g_count; i++) {
    if (g_meters[i] && g_meters[i]->node() == node && g_meters[i]->endpoint() == endpoint) g_meters[i]->setValue(what, value);
  }
}

static void OnCover(uint64_t node, uint16_t endpoint, int what, int32_t value) {
  for (int i = 0; i < g_count; i++)
    if (g_covers[i] && g_covers[i]->node() == node && g_covers[i]->endpoint() == endpoint) g_covers[i]->setFromMatter(what, value);
}

// Zdarzenie pilota: akcje lokalne, a dla aktualizacji urządzenia na baterii (LIT) sygnał, że urządzenie nie śpi.
static void OnSwitch(uint64_t node, uint16_t endpoint, uint8_t event, uint8_t count) {
  ota_on_activity(node);
  remote_on_switch(node, endpoint, event, count);
}

static void OnOnline(uint64_t node, bool online) {
  remote_on_online(node, online);
  notify_on_online(node, online);
  if (online) devinfo_request(node);  // marka i model (raz na start bramki; odczyt w osobnym zadaniu)
  ota_on_online(node, online);  // także budzenie aktualizacji urządzenia LIT (ota_on_activity)
  for (int i = 0; i < g_count; i++) {
    if (g_lights[i]) {   // światło (też grupa): stan online liczony per członek
      g_lights[i]->setOnline(node, online);
      continue;
    }
    if (g_entries[i].node != node) continue;
    if (g_relays[i]) g_relays[i]->setOnline(online);
    if (g_meters[i]) g_meters[i]->setOnline(online);
    if (g_sensors[i]) g_sensors[i]->setOnline(online);
    if (g_covers[i]) g_covers[i]->setOnline(online);
    if (g_relay_covers[i]) g_relay_covers[i]->setOnline(online);
    g_subscribed[i].store(online);
  }
  // Do dziennika tylko zmiana stanu: każda subskrypcja węzła zgłasza go osobno, a wypisywanie spowalniało wątek Matter przy starcie.
  static struct { uint64_t node; int8_t online; } last[32] = {};
  int slot = -1;
  for (int k = 0; k < 32 && slot < 0; k++)
    if (last[k].node == node) slot = k;
  for (int k = 0; k < 32 && slot < 0; k++)
    if (last[k].node == 0) slot = k;
  if (slot >= 0 && last[slot].node == node && last[slot].online == (online ? 1 : 0)) return;
  if (slot >= 0) last[slot] = {node, static_cast<int8_t>(online ? 1 : 0)};
  ESP_LOGI(TAG, "węzeł 0x%llx: %s", (unsigned long long)node, online ? "online" : "offline");
}

// ---- zadanie supla-device --------------------------------------------------------------------------------------------

// Nazwa kanału przekaźnika z panelu dla licznika energii tego samego urządzenia (gniazdko); "" gdy przekaźnik nie ma nazwy.
static const char* meter_relay_name(const Entry& e) {
  for (int k = 0; k < g_count; k++)
    if (g_entries[k].kind == kKindRelay && g_entries[k].node == e.node && !(g_entries[k].flags & kEntryDetached) && channel_name(k)[0])
      return channel_name(k);
  return "";
}

// Nazwa początkowa kanału i: (a) nazwa z panelu, (b) licznik: nazwa przekaźnika z panelu, (c) model urządzenia z rodzajem,
// (d) fallback (nazwa domyślna z wywołującego). Wynik zapamiętany (panel: dane diagnostyczne) i zapisany do dziennika.
static const char* final_caption(int i, const Entry& e, char* fallback) {
  char buf[kNameMax];
  const char* src = "nazwa z panelu";
  if (channel_name(i)[0]) {
    clean_name(channel_name(i), buf, sizeof(buf));
  } else if (e.kind == kKindMeter && e.node != 0 && meter_relay_name(e)[0]) {
    name_with_suffix(meter_relay_name(e), kind_caption_suffix(e.kind), buf, sizeof(buf));
    src = "nazwa przekaźnika z panelu";
  } else if (e.kind != kKindLightGroup && e.kind != kKindRgbLightGroup && !is_virtual_kind(e.kind) && model_caption(e.node, e.kind, buf, sizeof(buf))) {
    src = "model urządzenia";
  } else {
    clean_name(fallback, buf, sizeof(buf));
    src = "domyślna";
  }
  if (!buf[0]) snprintf(buf, sizeof(buf), "Kanał %d", i);
  memcpy(fallback, buf, kNameMax);
  if (g_captions) memcpy(g_captions[i], buf, kNameMax);
  ESP_LOGI(TAG, "kanał %d: nazwa początkowa w SUPLA „%s” (%s)", i, buf, src);
  return fallback;
}

static void supla_task(void*) {
  // supla-device uznaje urządzenie za nieskonfigurowane (i wyłącza sieć), jeśli nie zna SSID. Dane sieci mogły trafić do sterownika
  // Wi-Fi inną drogą (ESP-Matter, wcześniejsza konfiguracja), więc przepisujemy je do konfiguracji supla-device.
  {
    char known[40] = {};
    if (!g_config->getWiFiSSID(known) || known[0] == 0) {
      char ssid[40] = {}, pass[70] = {};
      if (M2sNetwork::ReadStationCredentials(ssid, sizeof(ssid), pass, sizeof(pass))) {
        g_config->setWiFiSSID(ssid);
        g_config->setWiFiPassword(pass);
        ESP_LOGI(TAG, "przepisano dane Wi-Fi do konfiguracji supla-device (%s)", ssid);
      }
    }
  }
  auto* network = new M2sNetwork();
  // Panel WWW z supla-device (tryb konfiguracji): informacje o urządzeniu i parametry protokołu SUPLA.
  new Supla::Html::DeviceInfo(&SuplaDevice);
  new Supla::Html::WifiParameters;
  new Supla::Html::ProtocolParameters;
  auth_init();
  auto* webServer = new Supla::EspIdfWebServer;
  web_register(webServer);
  SuplaDevice.setName("Matter2Supla");
  {
    // Wersja z wydania (tag); SUPLA przyjmuje najwyżej 20 znaków.
    char swver[21];
    snprintf(swver, sizeof(swver), "%s", esp_app_get_description()->version);
    SuplaDevice.setSwVersion(swver);
  }
  SuplaDevice.setSuplaCACert(reinterpret_cast<const char*>(suplaOrgCertPemStart));

  if (!g_captions) g_captions = static_cast<char (*)[kNameMax]>(heap_caps_calloc(kMaxEntries, kNameMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  // Numer kanału = indeks wpisu, ustawiany jawnie: supla-device daje nowemu kanałowi pierwszy wolny numer od „numeru startowego”, więc
  // przed każdym kanałem numer startowy = indeks. Bez nagrobków wynik jest ten sam co dawniej (kanały po kolei od 0); kanał usunięty
  // z SUPLA (nagrobek) i nowy kanał wstrzymany do udanej rejestracji nie powstają i zostawiają lukę w numeracji (serwer ją dopuszcza).
  for (int i = 0; i < g_count; i++) {
    if (g_entries[i].flags & kEntryRetired) continue;
    if (chdel_entry_held(i)) {
      ESP_LOGW(TAG, "kanał %d: nowy kanał wstrzymany do udanej rejestracji w SUPLA", i);
      continue;
    }
    Supla::Channel::setStartingChannelNumber(i);
    Supla::Element* created = nullptr;
    // Kanał odłączony: element SUPLA powstaje jak zwykle (kanał musi zostać), ale z węzłem 0, więc bez subskrypcji i poleceń.
    Entry e = g_entries[i];
    if (e.flags & kEntryDetached) e.node = 0;
    // Nazwa początkowa (c): dotychczasowa nazwa domyślna; (a) i (b) zastępują ją niżej, przed setInitialCaption.
    char caption[kNameMax];
    if (e.kind == kKindLight || e.kind == kKindRgbLight || e.kind == kKindLightGroup || e.kind == kKindRgbLightGroup) {
      const bool rgb = e.kind == kKindRgbLight || e.kind == kKindRgbLightGroup;
      auto* light = new MatterLight(rgb);
      if (e.kind == kKindLightGroup || e.kind == kKindRgbLightGroup) {
        if (const Group* grp = group_get(e.endpoint))
          for (int k = 0; k < grp->count; k++) light->addMember(grp->m[k].node, grp->m[k].endpoint);
        snprintf(caption, sizeof(caption), rgb ? "Grupa %u światło RGB" : "Grupa %u światło", (unsigned)e.endpoint + 1);
      } else {
        if (e.node != 0) light->addMember(e.node, e.endpoint);
        snprintf(caption, sizeof(caption), rgb ? "Matter %llu światło RGB" : "Matter %llu światło", (unsigned long long)e.node);
      }
      g_lights[i] = light;
      created = light;
      light->setInitialCaption(final_caption(i, e, caption));
    } else if (e.kind == kKindClimate || e.kind == kKindThermo || e.kind == kKindCo2 || e.kind == kKindPm25 || e.kind == kKindLeak || e.kind == kKindMotion || e.kind == kKindContact) {
      Supla::Element* el;
      if (e.kind == kKindClimate) { auto* c = new MatterClimate(e.node, e.endpoint); g_sensors[i] = c; el = c; snprintf(caption, sizeof(caption), "Matter %llu klimat", (unsigned long long)e.node); c->setInitialCaption(final_caption(i, e, caption)); }
      else if (e.kind == kKindThermo) { auto* c = new MatterThermo(e.node, e.endpoint); g_sensors[i] = c; el = c; snprintf(caption, sizeof(caption), "Matter %llu temperatura", (unsigned long long)e.node); c->setInitialCaption(final_caption(i, e, caption)); }
      else if (e.kind == kKindLeak || e.kind == kKindMotion || e.kind == kKindContact) {
        auto* c = new MatterBinary(e.node, e.endpoint, e.kind); g_sensors[i] = c; el = c;
        snprintf(caption, sizeof(caption), e.kind == kKindMotion ? "Matter %llu ruch" : (e.kind == kKindContact ? "Matter %llu otwarcie" : "Matter %llu zalanie"), (unsigned long long)e.node);
        c->setInitialCaption(final_caption(i, e, caption));
      }
      else { auto* c = new MatterGpm(e.node, e.endpoint, e.kind == kKindCo2); g_sensors[i] = c; el = c; snprintf(caption, sizeof(caption), e.kind == kKindCo2 ? "Matter %llu CO2" : "Matter %llu PM2.5", (unsigned long long)e.node); c->setInitialCaption(final_caption(i, e, caption)); }
      created = el;
    } else if (e.kind == kKindMeter) {
      g_meters[i] = new MatterMeter(e.node, e.endpoint);
      created = g_meters[i];
      snprintf(caption, sizeof(caption), "Matter %llu licznik", (unsigned long long)e.node);
      g_meters[i]->setInitialCaption(final_caption(i, e, caption));
    } else if (e.kind == kKindCover) {
      g_covers[i] = new MatterCover(e.node, e.endpoint);
      created = g_covers[i];
      snprintf(caption, sizeof(caption), "Matter %llu roleta", (unsigned long long)e.node);
      g_covers[i]->setInitialCaption(final_caption(i, e, caption));
    } else if (e.kind == kKindCoverRelays) {
      g_relay_covers[i] = new MatterRelayCover(i, e.node, e.endpoint, static_cast<uint16_t>(e.reserved2));
      g_relay_covers[i]->restoreState();
      created = g_relay_covers[i];
      snprintf(caption, sizeof(caption), "Matter %llu roleta", (unsigned long long)e.node);
      g_relay_covers[i]->setInitialCaption(final_caption(i, e, caption));
    } else if (e.kind == kKindVirtual) {
      auto* sw = new VirtualSwitch(i);
      g_virtuals[i] = sw;
      created = sw;
      snprintf(caption, sizeof(caption), "Przełącznik wirtualny %u", (unsigned)e.endpoint + 1);
      sw->setInitialCaption(final_caption(i, e, caption));
    } else if (is_virtual_kind(e.kind)) {
      auto* light = new VirtualLight(i, e.kind);
      g_virtuals[i] = light;
      created = light;
      snprintf(caption, sizeof(caption), e.kind == kKindVirtualDimmer ? "Ściemniacz wirtualny %u" : (e.kind == kKindVirtualRgb ? "Żarówka wirtualna RGB %u" : "Żarówka wirtualna %u"),
                    (unsigned)e.endpoint + 1);
      light->setInitialCaption(final_caption(i, e, caption));
    } else {
      // kKindRelay. Rodzaj nieznany tej wersji (wpis z nowszego firmware): kanał musi powstać, żeby nie przesunąć numeracji kolejnych,
      // ale bez węzła, czyli bez subskrypcji i bez poleceń do urządzenia, które nie musi być przekaźnikiem.
      if (e.kind != kKindRelay) {
        ESP_LOGE(TAG, "kanał %d: nieznany rodzaj %u (nowszy firmware?), kanał bez urządzenia", i, (unsigned)e.kind);
        e.node = 0;
      }
      g_relays[i] = new MatterRelay(e.node, e.endpoint);
      created = g_relays[i];
      snprintf(caption, sizeof(caption), "Matter %llu/%u", (unsigned long long)e.node, e.endpoint);
      g_relays[i]->setInitialCaption(final_caption(i, e, caption));
    }
    g_elements[i] = created;
    const Supla::Channel* ch = created ? created->getChannel() : nullptr;
    if (!ch || ch->getChannelNumber() != i) {
      // Nie powinno się zdarzyć (np. limit kanałów supla-device). Kanały idą do serwera z tym, co mają; bez flag usuwania kanałów.
      ESP_LOGE(TAG, "kanał %d: supla-device nadało numer %d - numeracja niezgodna z rejestrem", i, ch ? ch->getChannelNumber() : -1);
      g_numbering_ok = false;
    }
  }
  Supla::Channel::setStartingChannelNumber(0);

  sensors_restore();
  g_state_ready = true;
  esp_register_shutdown_handler(sensors_save_on_shutdown);
  // Zegar (NTP, zastępczo serwer SUPLA) ze strefą czasową: wiek zapisanego stanu czujników i okna godzinowe reguł. Przed begin():
  // zastępuje domyślny zegar supla-device.
  clock_start();
  chdel_begin();  // strażnik kanałów (raport konfliktu, przyjęte kanały): przed begin(), żeby dostał onInit

  // Wersja protokołu SUPLA jawnie: begin() bez argumentu to 23, a raport konfliktu kanałów (TSD_SuplaRegisterDeviceResult_B, w supla-device
  // RegisterResultB -> resolver kanałów w m2s_chdel.cpp) serwer wysyła dopiero od 25. Na 23 serwer odpowiada na konflikt samym kodem
  // błędu, bramka nie wie, który kanał usunięto w SUPLA Cloud, i zostaje offline. 28 jak w wersji Linux (sprawdzone na prawdziwym
  // serwerze: flagi usuwania kanałów, raport konfliktu, wycofanie kanału); od 25 rejestracja idzie jako REGISTER_DEVICE_G (kanały
  // TDS_SuplaDeviceChannel_E), a od 28 serwer czyta listę funkcji świateł jako RGBW_FuncList (bity SUPLA_RGBW_BIT_FUNC_*).
  SuplaDevice.begin(kSuplaProtoVersion);
  // Panel WWW dostępny także w trybie normalnej pracy (nie tylko w trybie konfiguracji).
  SuplaDevice.handleAction(0, Supla::START_LOCAL_WEB_SERVER);
  ESP_LOGI(TAG, "supla-device wystartowało, kanałów: %d (rejestr: %d)", [] { int n = 0; for (int i = 0; i < g_count; i++) n += g_elements[i] != nullptr; return n; }(), g_count);

  uint32_t last_subscribe_try = 0;
  bool cfg_requested = false;
  while (true) {
    SuplaDevice.iterate();
    vTaskDelay(1);  // oddaj procesor (delay(1) przy 100 Hz to aktywne czekanie i głodzi IDLE0)
    uint32_t now = millis();
    sensors_tick(now);
    remotes_tick(now);
    rules_tick(now);
    notify_tick(now);
    panel_tick();
    energy_tick(now);
    if (!cfg_requested && now > 90000 && !M2sNetwork::StationConfigured()) {
      cfg_requested = true;
      ESP_LOGW(TAG, "brak danych Wi-Fi: tryb konfiguracji (punkt dostępowy)");
      SuplaDevice.requestCfgMode();
    }
    network->tick(now);  // awaryjny punkt dostępowy, gdy zapisana sieć Wi-Fi od startu nie dała adresu IP
    // Subskrypcje: ponawiane co 30 s, dopóki węzeł nie odpowie.
    if (now - last_subscribe_try > 30000 || last_subscribe_try == 0) {
      last_subscribe_try = now ? now : 1;
      uint64_t sensor_nodes[kMaxEntries];
      int sensor_node_count = 0;
      for (int i = 0; i < g_count; i++) {
        if (g_lights[i]) {
          // Każdy członek ma własną subskrypcję; ponawiamy ją, dopóki członek nie zgłosi się jako online.
          for (int k = 0; k < g_lights[i]->memberCount(); k++)
            if (!g_lights[i]->memberOnline(k) && g_lights[i]->memberNode(k) != 0) matter_subscribe_light(g_lights[i]->memberNode(k), g_lights[i]->memberEndpoint(k), g_lights[i]->rgb());
          continue;
        }
        if (!g_elements[i] || g_subscribed[i].load() || (g_entries[i].flags & kEntryDetached)) continue;
        bool node_has_sensor = false;
        for (int k = 0; k < g_count; k++) node_has_sensor |= g_sensors[k] && g_entries[k].node == g_entries[i].node;
        if (node_has_sensor) {
          // Węzeł z czujnikami: jedna subskrypcja całego węzła obsługuje wszystkie jego kanały (pomiary, bateria, OnOff).
          bool done = false;
          for (int j = 0; j < sensor_node_count; j++) done |= sensor_nodes[j] == g_entries[i].node;
          if (!done) {
            sensor_nodes[sensor_node_count++] = g_entries[i].node;
            matter_subscribe_node(g_entries[i].node);
          }
          continue;
        }
        // Węzeł z licznikiem (gniazdko): jedna subskrypcja zakładana przy wpisie licznika obsługuje też jego przekaźnik.
        bool node_has_meter = false;
        for (int k = 0; k < g_count; k++) node_has_meter |= g_meters[k] && g_entries[k].node == g_entries[i].node;
        if (g_entries[i].kind == kKindMeter) {
          matter_subscribe_meter(g_entries[i].node, g_entries[i].endpoint);
        } else if (node_has_meter) {
          continue;
        } else if (g_entries[i].kind == kKindCover) {
          matter_subscribe_cover(g_entries[i].node, g_entries[i].endpoint);
        } else if (g_entries[i].kind == kKindCoverRelays) {
          matter_subscribe_onoff(g_entries[i].node, 0xFFFF);  // oba przekaźniki jedną subskrypcją (wszystkie endpointy)
        } else if (g_entries[i].kind != kKindRelay) {
          continue;  // rodzaj nieznany tej wersji
        } else {
          matter_subscribe_onoff(g_entries[i].node, g_entries[i].endpoint);
        }
      }
    }
  }
}

void supla_start() {
  registry_load();
  const uint64_t revived = registry_revive_legacy();
  chdel_load();
  if (revived != 0) chdel_on_revived(revived);
  groups_load();
  names_load();
  virtual_state_load();
  remotes_load();
  rules_load();
  notify_start();
  g_config = new M2sConfig();
  g_config->init();
  MatterCallbacks callbacks = {OnOnOff, OnOnline, OnMeter, OnLight, OnSensor, OnSwitch, OnCover};
  matter_set_callbacks(callbacks);
  if (!g_panel_queue) g_panel_queue = xQueueCreate(16, sizeof(PanelRequest));
  xTaskCreate(supla_task, "supla", 10240, nullptr, 5, nullptr);
}

bool supla_set_server(const char* server) {
  char old[SUPLA_SERVER_NAME_MAXSIZE] = {};
  if (!g_config) return false;
  g_config->getSuplaServer(old);
  if (!g_config->setSuplaServer(server)) return false;
  if (strcmp(old, server) != 0) chdel_forget_registration();
  return true;
}
bool supla_set_email(const char* email) {
  char old[SUPLA_EMAIL_MAXSIZE] = {};
  if (!g_config) return false;
  g_config->getEmail(old);
  if (!g_config->setEmail(email)) return false;
  if (strcmp(old, email) != 0) chdel_forget_registration();
  return true;
}

void entry_describe(int index, char* buf, size_t size) {
  if (index < 0 || index >= g_count) {
    snprintf(buf, size, "-");
    return;
  }
  if (g_entries[index].flags & kEntryRetired) {
    snprintf(buf, size, "kanał usunięty z SUPLA");
    return;
  }
  if (chdel_entry_held(index)) {
    snprintf(buf, size, "nowy kanał czeka na rejestrację w SUPLA");
    return;
  }
  if (g_entries[index].flags & kEntryDetached) {
    const uint8_t kind = g_entries[index].kind;
    snprintf(buf, size, kind == kKindVirtual ? "przełącznik usunięty, kanał wolny (offline)"
                                             : (is_virtual_kind(kind) ? "kanał wirtualny usunięty, kanał wolny (offline)" : "urządzenie odłączone, kanał wolny (offline)"));
    return;
  }
  if (g_relays[index]) {
    int v = g_relays[index]->lastReported();
    snprintf(buf, size, "%s%s", v < 0 ? "brak danych" : (v ? "włączone" : "wyłączone"), g_relays[index]->online() ? "" : " (offline)");
  } else if (g_virtuals[index]) {
    g_virtuals[index]->describe(buf, size);
  } else if (g_lights[index]) {
    g_lights[index]->describe(buf, size);
  } else if (g_sensors[index]) {
    g_sensors[index]->describe(buf, size);
  } else if (g_covers[index]) {
    g_covers[index]->describe(buf, size);
  } else if (g_relay_covers[index]) {
    g_relay_covers[index]->describe(buf, size);
  } else if (g_meters[index]) {
    if (!g_meters[index]->online()) {
      snprintf(buf, size, "offline");
      g_meters[index]->describeMissing(buf, size);
    } else {
      g_meters[index]->describe(buf, size);
    }
  } else {
    snprintf(buf, size, "-");
  }
}

int entry_member_count(int index) {
  return (index >= 0 && index < g_count && g_lights[index]) ? g_lights[index]->memberCount() : 0;
}

bool entry_member_info(int index, int member, uint64_t* node, uint16_t* endpoint, char* desc, size_t size, int32_t* color) {
  if (index < 0 || index >= g_count || !g_lights[index] || member < 0 || member >= g_lights[index]->memberCount()) return false;
  *node = g_lights[index]->memberNode(member);
  *endpoint = g_lights[index]->memberEndpoint(member);
  return g_lights[index]->memberInfo(member, desc, size, color);
}

int32_t entry_color(int index) { return (index >= 0 && index < g_count && g_lights[index]) ? g_lights[index]->color() : -1; }

bool entry_identify(int index, int member) {
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryDetached)) return false;
  if (g_lights[index]) return g_lights[index]->identifyAll(member);
  if (g_relays[index] || g_covers[index] || g_relay_covers[index]) return matter_identify(g_entries[index].node, g_entries[index].endpoint, 10) == ESP_OK;
  return false;
}

int channel_action_class(int index) {
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryDetached)) return 0;
  const uint8_t kind = g_entries[index].kind;
  if (kind == kKindVirtual) return 3;
  if (kind == kKindVirtualDimmer) return 4;
  if (kind == kKindVirtualLight || kind == kKindVirtualRgb) return 5;
  return g_lights[index] ? 2 : (g_relays[index] ? 1 : 0);
}

int channel_binary_value(int index) {
  if (index < 0 || index >= g_count) return -1;
  const uint8_t kind = g_entries[index].kind;
  if (is_virtual_kind(kind)) return g_virtuals[index] ? g_virtuals[index]->value() : -1;
  if (kind != kKindLeak && kind != kKindMotion && kind != kKindContact) return -1;
  const SensorBase* s = g_sensors[index];
  if (!s) return -1;
  const int32_t v = s->value_.load();
  return v == INT32_MIN ? -1 : (v > 0 ? 1 : 0);
}

bool channel_measure(int index, int what, int32_t* centi) {
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryDetached)) return false;
  const uint8_t kind = g_entries[index].kind;
  if (what == kMeasurePower || what == kMeasureVoltage || what == kMeasureCurrent) {
    const MatterMeter* m = g_meters[index];
    return kind == kKindMeter && m && m->online() && m->measure(what, centi);
  }
  const SensorBase* s = g_sensors[index];
  if (!s || !s->online()) return false;
  int32_t v = INT32_MIN;
  if (what == kSensorTemperature && (kind == kKindClimate || kind == kKindThermo)) v = s->temp_.load();
  else if (what == kSensorHumidity && kind == kKindClimate) v = s->humi_.load();
  else if ((what == kSensorCo2 && kind == kKindCo2) || (what == kSensorPm25 && kind == kKindPm25)) v = s->value_.load();
  if (v == INT32_MIN) return false;
  *centi = v;
  return true;
}

bool channel_action_allowed(int index, uint8_t action) {
  if (action == kActNone || action >= kActCount) return false;
  // Przed startem zadania SUPLA elementów jeszcze nie ma, ale rodzaj kanału wynika z rejestru.
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryDetached)) return false;
  const uint8_t kind = g_entries[index].kind;
  if (kind == kKindLight || kind == kKindRgbLight || kind == kKindLightGroup || kind == kKindRgbLightGroup) return true;
  if (kind == kKindVirtual) return action == kActOn || action == kActOff || action == kActToggle;
  if (kind == kKindVirtualDimmer) return action <= kActFull;                              // włącz/wyłącz/przełącz i jasność
  if (kind == kKindVirtualLight || kind == kKindVirtualRgb) return action <= kActWhiteNext;  // także biel; bez „lokalizuj”
  return kind == kKindRelay && (action == kActOn || action == kActOff || action == kActToggle || action == kActIdentify);
}

bool channel_run_action(int index, uint8_t action, int amount) {
  if (!channel_action_allowed(index, action)) return false;
  if (action == kActIdentify) return entry_identify(index, -1);
  if (is_virtual_kind(g_entries[index].kind)) return g_virtuals[index] && g_virtuals[index]->localAction(action, amount);
  if (MatterRelay* relay = g_relays[index]) {
    return action == kActToggle ? relay->localToggle() : relay->localSet(action == kActOn);
  }
  MatterLight* light = g_lights[index];
  if (!light) return false;
  switch (action) {
    case kActOn: return light->localOnOff(true);
    case kActOff: return light->localOnOff(false);
    case kActToggle: return light->localToggle();
    case kActBrighter: return light->localBrightness(amount, 0);
    case kActDimmer: return light->localBrightness(-amount, 0);
    case kActFull: return light->localBrightness(0, 100);
    case kActWarmer: return light->localWhite(-amount, false);
    case kActColder: return light->localWhite(amount, false);
    case kActWhiteNext: return light->localWhite(0, true);
    default: return false;
  }
}

bool channel_energy(int index, int64_t* mWh) {
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryDetached)) return false;
  const MatterMeter* m = g_meters[index];
  return m && m->online() && m->energy(mWh);
}

// ---- sterowanie z panelu WWW ----

int channel_control_class(int index) {
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryDetached)) return kCtlNone;
  const uint8_t kind = g_entries[index].kind;
  if (kind == kKindVirtual && g_virtuals[index]) return kCtlSwitch;
  if (kind == kKindVirtualDimmer && g_virtuals[index]) return kCtlDimmer;
  if ((kind == kKindVirtualLight || kind == kKindVirtualRgb) && g_virtuals[index]) return kCtlLight;
  if (g_lights[index]) return kCtlLight;
  if (kind == kKindRelay && g_relays[index]) return kCtlSwitch;
  if (g_covers[index] || g_relay_covers[index]) return kCtlCover;
  return kCtlNone;
}

bool channel_control_state(int index, ControlState* st) {
  st->on = st->level = st->white = st->position = -1;
  st->can_position = false;
  switch (channel_control_class(index)) {
    case kCtlSwitch:
    case kCtlDimmer:
    case kCtlLight: {
      int on = -1, level = -1, white = -1;
      if (g_virtuals[index]) g_virtuals[index]->panelState(&on, &level, &white);
      else if (g_lights[index]) g_lights[index]->panelState(&on, &level, &white);
      else if (g_relays[index]) on = g_relays[index]->online() ? g_relays[index]->lastReported() : -1;
      st->on = static_cast<int8_t>(on);
      st->level = static_cast<int8_t>(level);
      st->white = static_cast<int8_t>(white);
      return true;
    }
    case kCtlCover:
      if (g_covers[index]) {
        st->position = static_cast<int8_t>(g_covers[index]->panelPosition());
        st->can_position = g_covers[index]->panelCanPosition();
      } else {
        const MatterRelayCover* c = g_relay_covers[index];
        st->position = static_cast<int8_t>(c->online() ? c->getCurrentPosition() : -1);
        st->can_position = c->online();
      }
      if (st->position < 0 || st->position > 100) st->position = -1;
      return true;
    default: return false;
  }
}


bool channel_request(int index, uint8_t cmd, int value) {
  const int cls = channel_control_class(index);
  if (!g_panel_queue || cls == kCtlNone) return false;
  const bool onoff = cmd == kPanelOn || cmd == kPanelOff || cmd == kPanelToggle;
  const bool cover = cmd == kPanelOpen || cmd == kPanelClose || cmd == kPanelStop || cmd == kPanelPosition;
  if (onoff && cls == kCtlCover) return false;
  if (cover && cls != kCtlCover) return false;
  if (cmd == kPanelLevel && cls != kCtlDimmer && cls != kCtlLight) return false;
  if (cmd == kPanelWhite && cls != kCtlLight) return false;
  if (!onoff && !cover && cmd != kPanelLevel && cmd != kPanelWhite) return false;
  if (value < 0) value = 0;
  if (value > 100) value = 100;
  const PanelRequest r = {static_cast<int8_t>(index), cmd, static_cast<int16_t>(value)};
  return xQueueSend(g_panel_queue, &r, 0) == pdTRUE;
}

static void panel_run(const PanelRequest& r) {
  const int i = r.channel;
  if (channel_control_class(i) == kCtlNone) return;
  bool ok = false;
  switch (r.cmd) {
    case kPanelOn: ok = channel_run_action(i, kActOn, 0); break;
    case kPanelOff: ok = channel_run_action(i, kActOff, 0); break;
    case kPanelToggle: ok = channel_run_action(i, kActToggle, 0); break;
    case kPanelLevel:
      if (g_virtuals[i]) ok = g_virtuals[i]->panelLevel(r.value);
      else if (g_lights[i]) ok = g_lights[i]->localBrightness(0, r.value < 1 ? 1 : r.value);
      break;
    case kPanelWhite:
      if (g_virtuals[i]) ok = g_virtuals[i]->panelWhite(r.value);
      else if (g_lights[i]) ok = g_lights[i]->localWhite(0, false, r.value);
      break;
    default: {
      const int target = r.cmd == kPanelOpen ? 0 : (r.cmd == kPanelClose ? 100 : (r.cmd == kPanelStop ? STOP_REQUEST : r.value));
      if (MatterCover* c = g_covers[i]) {
        c->panelCommand(target);
        ok = c->online();
      } else if (MatterRelayCover* c = g_relay_covers[i]) {
        if (r.cmd == kPanelOpen) c->open();
        else if (r.cmd == kPanelClose) c->close();
        else if (r.cmd == kPanelStop) c->stop();
        else c->setTargetPosition(target);
        ok = c->online();
      }
    }
  }
  ESP_LOGI(TAG, "panel: kanał %d, polecenie %u (%d)%s", i, (unsigned)r.cmd, (int)r.value, ok ? "" : ": nie wykonano");
}

static void panel_tick() {
  PanelRequest r;
  for (int n = 0; n < 8 && g_panel_queue && xQueueReceive(g_panel_queue, &r, 0) == pdTRUE; n++) panel_run(r);
}

bool virtual_request(int index, uint8_t action) {
  if (index < 0 || index >= g_count || !g_virtuals[index] || (g_entries[index].flags & kEntryDetached)) return false;
  if (action != kActOn && action != kActOff && action != kActToggle) return false;
  g_virtuals[index]->request(static_cast<int8_t>(action));
  return true;
}

void supla_request_config_mode() { SuplaDevice.requestCfgMode(); }

void supla_private_strings(char* ssid, size_t ssid_size, char* server, size_t server_size, char* email, size_t email_size) {
  ssid[0] = server[0] = email[0] = 0;
  if (!g_config) return;
  char buf[260] = {};
  if (g_config->getWiFiSSID(buf)) snprintf(ssid, ssid_size, "%s", buf);
  memset(buf, 0, sizeof(buf));
  if (g_config->getSuplaServer(buf)) snprintf(server, server_size, "%s", buf);
  memset(buf, 0, sizeof(buf));
  if (g_config->getEmail(buf)) snprintf(email, email_size, "%s", buf);
}

int supla_status_code() { return static_cast<int>(SuplaDevice.getCurrentStatus()); }
bool supla_identity_missing() { return g_config && g_config->identityMissing(); }

// Klucze konfiguracji kanału w supla-device (przestrzeń "supla": "<nr>_<klucz>" i korekty "corr_<nr>_<n>"): numer nie wróci, ale
// po odtworzeniu kopii w innym firmware nic po starym kanale nie powinno zostać.
static void erase_supla_channel_keys(int index) {
  char prefix[16], corr[16];
  const int np = snprintf(prefix, sizeof(prefix), "%d_", index);
  const int nc = snprintf(corr, sizeof(corr), "corr_%d_", index);
  static char keys[24][NVS_KEY_NAME_MAX_SIZE];
  int n = 0;
  nvs_iterator_t it = nullptr;
  for (esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, "supla", NVS_TYPE_ANY, &it); err == ESP_OK && n < 24; err = nvs_entry_next(&it)) {
    nvs_entry_info_t info;
    if (nvs_entry_info(it, &info) != ESP_OK) break;
    if (strncmp(info.key, prefix, np) == 0 || strncmp(info.key, corr, nc) == 0) snprintf(keys[n++], NVS_KEY_NAME_MAX_SIZE, "%s", info.key);
  }
  nvs_release_iterator(it);
  if (n == 0) return;
  nvs_handle_t h;
  if (nvs_open("supla", NVS_READWRITE, &h) != ESP_OK) return;
  for (int k = 0; k < n; k++) nvs_erase_key(h, keys[k]);
  nvs_commit(h);
  nvs_close(h);
  ESP_LOGI(TAG, "kanał %d: usunięto ustawienia supla-device (kluczy: %d)", index, n);
}

static bool channel_retire_locked(int index, uint8_t reason) {
  if (index < 0 || index >= g_count || (g_entries[index].flags & kEntryRetired)) return false;
  Entry& e = g_entries[index];
  const Entry old = e;
  // Grupa: pusta i oznaczona jako usunięta (numer grupy nie wraca), żarówki do listy żarówek bez grupy.
  static LooseBulb members[kMaxMembers];
  int nmembers = 0;
  const bool group = is_group_kind(old.kind) && old.endpoint < g_group_count;
  if (group) {
    Group& g = g_groups[old.endpoint];
    for (int k = 0; k < g.count; k++) members[nmembers++] = LooseBulb{g.m[k].node, g.m[k].endpoint, g.kind, 0, 0};
    const Group before = g;
    g.count = 0;
    memset(g.m, 0, sizeof(g.m));
    g.reserved[0] |= kGroupRetired;
    if (!groups_save()) {
      g = before;
      return false;
    }
  }
  e.flags |= kEntryDetached | kEntryRetired;
  e.node = 0;
  if (!registry_save()) {
    e = old;
    return false;
  }
  chdel_on_retired(index, reason, old.kind, old.node, old.endpoint);
  forget_channel_refs(index);
  // Stan zapisany pod numerem kanału (kanał wirtualny, roleta na przekaźnikach).
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) == ESP_OK) {
    char key[8];
    snprintf(key, sizeof(key), "vl%d", index);
    nvs_erase_key(h, key);
    snprintf(key, sizeof(key), "rc%d", index);
    nvs_erase_key(h, key);
    nvs_commit(h);
    nvs_close(h);
  }
  if (is_virtual_kind(old.kind)) virtual_state_save(index, false);
  erase_supla_channel_keys(index);
  // Urządzenie zostaje sparowane: bez kanału trafia do urządzeń bez kanału (Zaawansowane, „Zamień” / „Przypisz”).
  for (int k = 0; k < nmembers; k++)
    if (!bulb_in_use(members[k].node, members[k].endpoint)) loose_add(members[k].node, members[k].endpoint, members[k].kind);
  if (old.node != 0 && !(old.flags & kEntryDetached) && !node_in_use(old.node)) spare_add(old.node);
  ESP_LOGW(TAG, "kanał %d (%s, węzeł %llu/%u) usunięty z SUPLA %s", index, kind_name(old.kind), (unsigned long long)old.node, (unsigned)old.endpoint,
           reason == kRetireCloud ? "w SUPLA Cloud" : "w panelu bramki");
  return true;
}

// Wycofanie z raportu serwera (zadanie SUPLA), z panelu (serwer WWW) i z konsoli może przyjść naraz: jedno po drugim (statyczne bufory
// members i keys, zapis rejestru, grup i listy usuniętych kanałów).
bool channel_retire(int index, uint8_t reason) {
  static StaticSemaphore_t buf;
  static SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&buf);
  xSemaphoreTake(mutex, portMAX_DELAY);
  const bool ok = channel_retire_locked(index, reason);
  xSemaphoreGive(mutex);
  return ok;
}

bool entry_has_channel(int index) { return index >= 0 && index < g_count && g_elements[index] != nullptr; }
bool channel_numbering_ok() { return g_numbering_ok; }

void supla_print_status() {
  char buf[128] = {};
  if (g_config) {
    printf("serwer: %s\n", g_config->getSuplaServer(buf) ? buf : "(brak)");
    memset(buf, 0, sizeof(buf));
    printf("e-mail: %s\n", g_config->getEmail(buf) ? buf : "(brak)");
  }
  printf("kanalow: %d, status SUPLA: %d\n", g_count, static_cast<int>(SuplaDevice.getCurrentStatus()));
}

}  // namespace m2s
