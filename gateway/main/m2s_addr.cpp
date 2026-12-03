// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_addr.h"
#include "m2s_supla.h"

#include <esp_timer.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_controller_client.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lib/address_resolve/AddressResolve_DefaultImpl.h>
#include <lib/dnssd/Types.h>
#include <nvs.h>
#include <openthread/srp_server.h>
#include <openthread/thread.h>
#include <platform/CHIPDeviceLayer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace m2s {

static const char* TAG = "m2s_addr";
static const char kNs[] = "m2s";
static const char kKey[] = "naddr";

constexpr int kMaxNodes = 48;       // tyle, ile sesji CASE (CHIP_CONFIG_SECURE_SESSION_POOL_SIZE)
constexpr int kMaxAddrs = 2;
constexpr uint32_t kPeriodMs = 3000;
// Po starcie (pusta tablica SRP) nie podajemy adresów: urządzenia same rejestrują się ponownie, a podanie adresów wszystkich węzłów naraz
// zestawiało w wątku Matter kilkanaście sesji CASE jednocześnie i zapełniało jego kolejkę zdarzeń (awaria przy starcie).
constexpr int64_t kGraceUs = 60 * 1000000LL;
constexpr int kMaxPerCycle = 3;  // najwyżej tyle węzłów na cykl, po kolei  // co tyle podajemy adres: wyszukiwanie adresu w CHIP trwa do 45 s, więc każde zostanie trafione

struct Saved {
  uint64_t cfid;  // skrócony identyfikator fabric (część nazwy usługi _matter._tcp)
  uint64_t node;
  uint8_t addr[kMaxAddrs][16];
  uint8_t count;
  uint8_t reserved;
  uint16_t port;
  uint32_t sii, sai;  // interwały MRP z TXT (0 = brak), istotne dla urządzeń usypiających
};

struct State {
  bool in_srp;
  bool fallback;  // węzła brak w SRP i podajemy zapisany adres
  uint32_t injected;
};

static Saved g_saved[kMaxNodes];
static State g_state[kMaxNodes];
static int g_count = 0;
static SemaphoreHandle_t g_mutex = nullptr;
static uint64_t g_own_cfid = 0;  // skrócony identyfikator fabric bramki (0 = jeszcze nieznany)

// node_in_use (m2s_supla): węzeł ma nieodłączony kanał SUPLA albo należy do grupy. Tylko takie węzły zapamiętujemy: po ponownym
// parowaniu albo zamianie urządzenie dostaje nowy numer węzła, a stary wpis przestaje być potrzebny.

static void load() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
  size_t size = sizeof(g_saved);
  if (nvs_get_blob(h, kKey, g_saved, &size) == ESP_OK && size % sizeof(Saved) == 0) g_count = size / sizeof(Saved);
  nvs_close(h);
  ESP_LOGI(TAG, "zapamiętane adresy węzłów: %d", g_count);
}

static void save() {
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, kKey, g_saved, g_count * sizeof(Saved)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

static bool parse_hex64(const char* s, uint64_t* out) {
  uint64_t v = 0;
  for (int i = 0; i < 16; i++) {
    const char c = s[i];
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
    else return false;
    v = (v << 4) | d;
  }
  *out = v;
  return true;
}

// Wartość liczbowa klucza z danych TXT (sekwencja: długość, "klucz=wartość"); 0, gdy brak.
static uint32_t txt_value(const uint8_t* txt, uint16_t len, const char* key) {
  const size_t klen = strlen(key);
  uint16_t i = 0;
  while (i < len) {
    const uint8_t n = txt[i++];
    if (i + n > len) break;
    if (n > klen && memcmp(txt + i, key, klen) == 0 && txt[i + klen] == '=') {
      char buf[12] = {};
      const size_t vlen = n - klen - 1 < sizeof(buf) - 1 ? n - klen - 1 : sizeof(buf) - 1;
      memcpy(buf, txt + i + klen + 1, vlen);
      return strtoul(buf, nullptr, 10);
    }
    i += n;
  }
  return 0;
}

struct Seen {
  uint64_t cfid, node;
  uint8_t addr[kMaxAddrs][16];
  uint8_t count;
  uint16_t port;
  uint32_t sii, sai;
  bool ml_only;
};

static uint8_t g_ml_prefix[8];  // prefiks mesh-local sieci Thread (z ostatniego odczytu)

// Węzły zarejestrowane teraz w serwerze SRP (tylko usługi operacyjne _matter._tcp).
// Tylko usługi fabric bramki i węzły w użyciu (usługi innych fabric, np. huba producenta, nie zajmują miejsca w tablicy).
static int scan_srp(Seen* out, int max, uint64_t cfid) {
  int n = 0;
  esp_openthread_lock_acquire(portMAX_DELAY);
  otInstance* inst = esp_openthread_get_instance();
  // Przed dołączeniem do sieci Thread nie ma czego rozwiązywać: podany adres skończyłby się od razu nieudanym połączeniem.
  if (!inst || otThreadGetDeviceRole(inst) < OT_DEVICE_ROLE_CHILD) {
    esp_openthread_lock_release();
    return -1;
  }
  const otMeshLocalPrefix* ml = otThreadGetMeshLocalPrefix(inst);
  if (ml) memcpy(g_ml_prefix, ml->m8, sizeof(g_ml_prefix));
  const otSrpServerHost* host = nullptr;
  while (inst && n < max && (host = otSrpServerGetNextHost(inst, host)) != nullptr) {
    if (otSrpServerHostIsDeleted(host)) continue;
    uint8_t naddr = 0;
    const otIp6Address* addrs = otSrpServerHostGetAddresses(host, &naddr);
    if (naddr == 0) continue;
    const otSrpServerService* svc = nullptr;
    while (n < max && (svc = otSrpServerHostGetNextService(host, svc)) != nullptr) {
      if (otSrpServerServiceIsDeleted(svc)) continue;
      const char* name = otSrpServerServiceGetInstanceName(svc);  // "<CFID>-<NODE>._matter._tcp.default.service.arpa."
      if (!name || strlen(name) < 33 || name[16] != '-' || strstr(name, "._matter._tcp.") != name + 33) continue;
      Seen& s = out[n];
      if (!parse_hex64(name, &s.cfid) || !parse_hex64(name + 17, &s.node)) continue;
      if (s.cfid != cfid || !node_in_use(s.node)) continue;
      // Najpierw adresy routowalne (OMR), potem mesh-local; ml_only = urządzenie podało tylko adresy mesh-local (np. zaraz po starcie).
      s.count = 0;
      for (int pass = 0; pass < 2; pass++)
        for (uint8_t a = 0; a < naddr && s.count < kMaxAddrs; a++) {
          const bool is_ml = ml && memcmp(addrs[a].mFields.m8, ml->m8, sizeof(ml->m8)) == 0;
          if (is_ml == (pass == 1)) memcpy(s.addr[s.count++], addrs[a].mFields.m8, 16);
        }
      s.ml_only = ml && memcmp(s.addr[0], ml->m8, sizeof(ml->m8)) == 0;
      s.port = otSrpServerServiceGetPort(svc);
      uint16_t tlen = 0;
      const uint8_t* txt = otSrpServerServiceGetTxtData(svc, &tlen);
      s.sii = txt ? txt_value(txt, tlen, "SII") : 0;
      s.sai = txt ? txt_value(txt, tlen, "SAI") : 0;
      n++;
    }
  }
  esp_openthread_lock_release();
  return n;
}

static void format_addr(const uint8_t* a, char* buf, size_t size) {
  snprintf(buf, size, "%x:%x:%x:%x:%x:%x:%x:%x", a[0] << 8 | a[1], a[2] << 8 | a[3], a[4] << 8 | a[5], a[6] << 8 | a[7],
           a[8] << 8 | a[9], a[10] << 8 | a[11], a[12] << 8 | a[13], a[14] << 8 | a[15]);
}

// Wynik jak z DNS-SD; resolver CHIP przyjmuje go tylko dla trwającego wyszukiwania tego węzła, inaczej ignoruje.
static void inject(const Saved& s) {
  chip::Dnssd::ResolvedNodeData data;
  data.operationalData.peerId = chip::PeerId().SetCompressedFabricId(s.cfid).SetNodeId(s.node);
  data.operationalData.hasZeroTTL = false;
  auto& r = data.resolutionData;
  // Jak w wynikach z mDNS (ESP32DnssdImpl): interfejs stacji Wi-Fi; adresy OMR i tak trafiają przez trasę do sieci Thread.
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  r.interfaceId = sta ? chip::Inet::InterfaceId(static_cast<struct netif*>(esp_netif_get_netif_impl(sta))) : chip::Inet::InterfaceId::Null();
  r.numIPs = 0;
  for (int a = 0; a < s.count && r.numIPs < chip::Dnssd::CommonResolutionData::kMaxIPAddresses; a++) {
    chip::Inet::IPAddress ip;
    memcpy(ip.Addr, s.addr[a], 16);
    r.ipAddress[r.numIPs++] = ip;
  }
  r.port = s.port;
  snprintf(r.hostName, sizeof(r.hostName), "m2s-%016llX", (unsigned long long)s.node);
  if (s.sii) r.mrpRetryIntervalIdle = chip::System::Clock::Milliseconds32(s.sii);
  if (s.sai) r.mrpRetryIntervalActive = chip::System::Clock::Milliseconds32(s.sai);
  static_cast<chip::AddressResolve::Impl::Resolver&>(chip::AddressResolve::Resolver::Instance()).OnOperationalNodeResolved(data);
}

struct InjectBatch {
  int count;
  Saved item[kMaxNodes];
};

static void inject_work(intptr_t arg) {
  InjectBatch* batch = reinterpret_cast<InjectBatch*>(arg);
  for (int i = 0; i < batch->count; i++) inject(batch->item[i]);
  free(batch);
}

static uint64_t own_cfid() {
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  const uint64_t cfid = esp_matter::controller::matter_controller_client::get_instance().get_commissioner()->GetCompressedFabricId();
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();
  return cfid;
}

static void addr_task(void*) {
  static Seen seen[kMaxNodes];
  uint64_t cfid = chip::kUndefinedCompressedFabricId;
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(kPeriodMs));
    if (cfid == chip::kUndefinedCompressedFabricId) {
      cfid = own_cfid();
      if (cfid == chip::kUndefinedCompressedFabricId) continue;
    }
    const int n = scan_srp(seen, kMaxNodes, cfid);
    if (n < 0) continue;
    static int64_t thread_since = 0;  // pierwsze udane przejrzenie SRP (bramka w sieci Thread)
    if (thread_since == 0) thread_since = esp_timer_get_time();
    const bool grace = esp_timer_get_time() - thread_since < kGraceUs;

    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_own_cfid = cfid;
    bool changed = false;
    // Wpisy innego fabric albo węzłów bez kanału i spoza grup (ponowne parowanie, zmiana fabric) usuwamy.
    for (int i = 0; i < g_count;) {
      if (g_saved[i].cfid == cfid && node_in_use(g_saved[i].node)) {
        i++;
        continue;
      }
      ESP_LOGI(TAG, "węzeł %llu: usunięty zapamiętany adres (węzeł nie jest używany)", (unsigned long long)g_saved[i].node);
      g_count--;
      g_saved[i] = g_saved[g_count];
      g_state[i] = g_state[g_count];
      changed = true;
    }
    for (int i = 0; i < g_count; i++) g_state[i].in_srp = false;
    for (int k = 0; k < n; k++) {
      const Seen& s = seen[k];
      int i = 0;
      while (i < g_count && !(g_saved[i].cfid == s.cfid && g_saved[i].node == s.node)) i++;
      if (i == g_count) {
        if (g_count == kMaxNodes) {
          static bool warned = false;
          if (!warned) ESP_LOGW(TAG, "pełna tablica adresów (%d węzłów): kolejne węzły nie mają zapasowego adresu", kMaxNodes);
          warned = true;
          continue;
        }
        g_count++;
        g_saved[i] = Saved{};
        g_state[i] = State{};
      }
      Saved& d = g_saved[i];
      g_state[i].in_srp = true;
      // Sam adres mesh-local nie zastępuje zapamiętanego adresu OMR (oszczędza zapisy NVS przy każdym starcie).
      const bool keep = s.ml_only && d.count > 0 && d.node == s.node && memcmp(d.addr[0], g_ml_prefix, sizeof(g_ml_prefix)) != 0;
      if (!keep && (d.cfid != s.cfid || d.node != s.node || d.count != s.count || d.port != s.port || d.sii != s.sii || d.sai != s.sai ||
          memcmp(d.addr, s.addr, sizeof(d.addr[0]) * s.count) != 0)) {
        d.cfid = s.cfid;
        d.node = s.node;
        d.count = s.count;
        memset(d.addr, 0, sizeof(d.addr));
        memcpy(d.addr, s.addr, sizeof(d.addr[0]) * s.count);
        d.port = s.port;
        d.sii = s.sii;
        d.sai = s.sai;
        char a[48];
        format_addr(d.addr[0], a, sizeof(a));
        ESP_LOGI(TAG, "węzeł %llu: zapamiętany adres [%s]:%u", (unsigned long long)d.node, a, d.port);
        changed = true;
      }
      if (g_state[i].fallback) {
        g_state[i].fallback = false;
        ESP_LOGI(TAG, "węzeł %llu zarejestrował się w SRP, koniec zapasowego adresu", (unsigned long long)d.node);
      }
    }
    if (changed) save();

    // Węzły bez rejestracji SRP: zapamiętany adres do resolvera (tylko trwające wyszukiwania z niego skorzystają).
    // Resolver od razu zestawia sesję CASE w wątku, który podał wynik (głęboki stos), więc wywołanie idzie przez kolejkę wątku Matter.
    // Kopia na stercie, zwalniana w inject_work.
    InjectBatch* batch = static_cast<InjectBatch*>(calloc(1, sizeof(InjectBatch)));
    int todo_count = 0;
    static int next = 0;  // od którego wpisu zacząć w tym cyklu (po kolei, po kMaxPerCycle)
    if (next >= g_count) next = 0;
    for (int k = 0; k < g_count && batch && !grace && todo_count < kMaxPerCycle; k++) {
      const int i = (next + k) % g_count;
      if (g_state[i].in_srp || g_saved[i].cfid != cfid || g_saved[i].count == 0) continue;
      if (todo_count + 1 == kMaxPerCycle) next = i + 1;
      if (!g_state[i].fallback) {
        g_state[i].fallback = true;
        char a[48];
        format_addr(g_saved[i].addr[0], a, sizeof(a));
        ESP_LOGW(TAG, "węzeł %llu nie jest zarejestrowany w SRP: używam zapamiętanego adresu [%s]:%u", (unsigned long long)g_saved[i].node, a,
                 g_saved[i].port);
      }
      g_state[i].injected++;
      batch->item[todo_count++] = g_saved[i];
    }
    xSemaphoreGive(g_mutex);
    if (todo_count == 0) {
      free(batch);
      continue;
    }
    batch->count = todo_count;
    if (chip::DeviceLayer::PlatformMgr().ScheduleWork(inject_work, reinterpret_cast<intptr_t>(batch)) != CHIP_NO_ERROR) free(batch);
  }
}

void addr_start() {
  if (g_mutex) return;
  g_mutex = xSemaphoreCreateMutex();
  load();
  xTaskCreate(addr_task, "m2s_addr", 4096, nullptr, 4, nullptr);
}

bool addr_is_fallback(uint64_t node) {
  if (!g_mutex) return false;
  bool result = false;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int i = 0; i < g_count; i++) result |= g_saved[i].cfid == g_own_cfid && g_saved[i].node == node && g_state[i].fallback;
  xSemaphoreGive(g_mutex);
  return result;
}

uint64_t addr_own_cfid() { return g_own_cfid; }

uint64_t addr_find_node(const uint8_t* addr) {
  if (!g_mutex) return 0;
  uint64_t node = 0;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int i = 0; i < g_count && !node; i++)
    for (int a = 0; a < g_saved[i].count && a < kMaxAddrs; a++)
      if (g_saved[i].cfid == g_own_cfid && memcmp(g_saved[i].addr[a], addr, 16) == 0) node = g_saved[i].node;
  xSemaphoreGive(g_mutex);
  return node;
}

void addr_dump() {
  if (!g_mutex) return;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int i = 0; i < g_count; i++) {
    char a[48];
    format_addr(g_saved[i].addr[0], a, sizeof(a));
    printf("wezel %llu: [%s]:%u%s%s, SII %lu SAI %lu, podano %lu razy\n", (unsigned long long)g_saved[i].node, a, g_saved[i].port,
           g_saved[i].count > 1 ? " (+1 adres)" : "", g_state[i].in_srp ? " w SRP" : (g_state[i].fallback ? " BRAK W SRP: adres zapasowy" : ""),
           (unsigned long)g_saved[i].sii, (unsigned long)g_saved[i].sai, (unsigned long)g_state[i].injected);
  }
  printf("zapamietanych wezlow: %d\n", g_count);
  xSemaphoreGive(g_mutex);
}

}  // namespace m2s
