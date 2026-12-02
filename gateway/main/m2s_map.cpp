// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_map.h"
#include "m2s_addr.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <nvs.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <openthread/mesh_diag.h>
#include <openthread/srp_server.h>
#include <openthread/thread.h>
#include <openthread/thread_ftd.h>
#include <stdio.h>
#include <string.h>

namespace m2s {

static const char* TAG = "m2s_map";

constexpr int kMaxAddrs = 6;       // adresy IPv6 jednego urządzenia brane pod uwagę przy dopasowaniu
constexpr int kMaxSrp = 64;        // węzły Matter z serwera SRP
constexpr uint32_t kWaitMs = 15000;  // na jedno zapytanie (OpenThread sam kończy je po 5 s bez odpowiedzi)

struct Addrs {
  uint8_t count;
  uint8_t a[kMaxAddrs][16];
};

struct SrpNode {
  uint64_t node;
  Addrs addrs;
};

// Dane robocze zbierania (wypełniane w wywołaniach zwrotnych OpenThread, które działają w zadaniu OpenThread pod jego blokadą).
struct Work {
  MapResult res;
  Addrs router_addrs[kMapMaxRouters];
  Addrs child_addrs[kMapMaxChildren];
  SrpNode srp[kMaxSrp];
  int srp_count;
  bool timeout;
};

static MapResult* g_result = nullptr;  // ostatni wynik (PSRAM)
static Work* g_work = nullptr;
static SemaphoreHandle_t g_mutex = nullptr;
static SemaphoreHandle_t g_done = nullptr;
static volatile bool g_running = false;

static void add_addr(Addrs* list, const otIp6Address* ip) {
  if (list->count < kMaxAddrs) memcpy(list->a[list->count++], ip->mFields.m8, 16);
}

// Pomijamy adresy RLOC/ALOC (mesh-local prefiks + 0000:00ff:fe00:xxxx), bo zmieniają się z rolą; wystarczą ML-EID i OMR.
static bool is_locator(const otIp6Address* ip) {
  const uint8_t* b = ip->mFields.m8;
  return b[8] == 0 && b[9] == 0 && b[10] == 0 && b[11] == 0xff && b[12] == 0xfe && b[13] == 0;
}

static void on_router(otError err, otMeshDiagRouterInfo* info, void*) {
  Work* w = g_work;
  if (info && w->res.routers < kMapMaxRouters) {
    MapRouter& r = w->res.router[w->res.routers];
    memset(&r, 0, sizeof(r));
    r.rloc16 = info->mRloc16;
    r.id = info->mRouterId;
    r.self = info->mIsThisDevice;
    r.leader = info->mIsLeader;
    r.border_router = info->mIsBorderRouter;
    memcpy(r.ext, info->mExtAddress.m8, 8);
    memcpy(r.lq, info->mLinkQualities, sizeof(r.lq));
    Addrs& addrs = w->router_addrs[w->res.routers];
    addrs.count = 0;
    otIp6Address ip;
    while (info->mIp6AddrIterator && otMeshDiagGetNextIp6Address(info->mIp6AddrIterator, &ip) == OT_ERROR_NONE)
      if (!is_locator(&ip)) add_addr(&addrs, &ip);
    otMeshDiagChildInfo ci;
    while (info->mChildIterator && otMeshDiagGetNextChildInfo(info->mChildIterator, &ci) == OT_ERROR_NONE) {
      if (ci.mIsThisDevice || w->res.children >= kMapMaxChildren) continue;
      MapChild& c = w->res.child[w->res.children];
      memset(&c, 0, sizeof(c));
      c.rloc16 = ci.mRloc16;
      c.parent = info->mRloc16;
      c.lq = ci.mLinkQuality;
      c.sleepy = !ci.mMode.mRxOnWhenIdle;
      w->child_addrs[w->res.children].count = 0;
      w->res.children++;
    }
    w->res.routers++;
  }
  if (err == OT_ERROR_RESPONSE_TIMEOUT) w->timeout = true;
  if (err != OT_ERROR_PENDING) xSemaphoreGive(g_done);
}

static void on_child_addrs(otError err, uint16_t rloc16, otMeshDiagIp6AddrIterator* it, void*) {
  Work* w = g_work;
  if (it) {
    for (int i = 0; i < w->res.children; i++) {
      if (w->res.child[i].rloc16 != rloc16) continue;
      otIp6Address ip;
      while (otMeshDiagGetNextIp6Address(it, &ip) == OT_ERROR_NONE)
        if (!is_locator(&ip)) add_addr(&w->child_addrs[i], &ip);
    }
  }
  if (err == OT_ERROR_RESPONSE_TIMEOUT) w->timeout = true;
  if (err != OT_ERROR_PENDING) xSemaphoreGive(g_done);
}

// Węzły Matter fabric bramki z serwera SRP: nazwa usługi "<CFID>-<NODE>._matter._tcp...", adresy hosta.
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

static void scan_srp(otInstance* inst, Work* w, uint64_t cfid) {
  w->srp_count = 0;
  const otSrpServerHost* host = nullptr;
  while (w->srp_count < kMaxSrp && (host = otSrpServerGetNextHost(inst, host)) != nullptr) {
    if (otSrpServerHostIsDeleted(host)) continue;
    uint8_t naddr = 0;
    const otIp6Address* addrs = otSrpServerHostGetAddresses(host, &naddr);
    const otSrpServerService* svc = nullptr;
    while (w->srp_count < kMaxSrp && (svc = otSrpServerHostGetNextService(host, svc)) != nullptr) {
      if (otSrpServerServiceIsDeleted(svc)) continue;
      const char* name = otSrpServerServiceGetInstanceName(svc);
      uint64_t c = 0, node = 0;
      if (!name || strlen(name) < 33 || name[16] != '-' || !strstr(name, "._matter._tcp.")) continue;
      if (!parse_hex64(name, &c) || !parse_hex64(name + 17, &node) || (cfid && c != cfid)) continue;
      SrpNode& s = w->srp[w->srp_count++];
      s.node = node;
      s.addrs.count = 0;
      for (uint8_t a = 0; a < naddr; a++) add_addr(&s.addrs, &addrs[a]);
    }
  }
}

static uint64_t match_node(const Work* w, const Addrs& a) {
  for (int i = 0; i < w->srp_count; i++)
    for (int x = 0; x < a.count; x++)
      for (int y = 0; y < w->srp[i].addrs.count; y++)
        if (memcmp(a.a[x], w->srp[i].addrs.a[y], 16) == 0) return w->srp[i].node;
  for (int x = 0; x < a.count; x++) {
    const uint64_t node = addr_find_node(a.a[x]);  // zapamiętane adresy węzłów (gdy węzła akurat nie ma w SRP)
    if (node) return node;
  }
  return 0;
}

// Węzły routerów zapamiętane po adresie rozszerzonym (stały, dopóki urządzenie jest w sieci): pozwala nazwać router, który
// akurat nie odpowiada i nie ma adresów IPv6. Zapis w NVS tylko przy zmianie.
struct ExtNode {
  uint8_t ext[8];
  uint64_t node;
};
constexpr int kMaxExt = 48;
static ExtNode g_ext[kMaxExt];
static int g_ext_count = -1;

static void ext_load() {
  g_ext_count = 0;
  nvs_handle_t h;
  if (nvs_open("m2s", NVS_READONLY, &h) != ESP_OK) return;
  size_t len = sizeof(g_ext);
  if (nvs_get_blob(h, "mapext", g_ext, &len) == ESP_OK) g_ext_count = len / sizeof(ExtNode);
  nvs_close(h);
}

static uint64_t ext_find(const uint8_t* ext) {
  for (int i = 0; i < g_ext_count; i++)
    if (memcmp(g_ext[i].ext, ext, 8) == 0) return g_ext[i].node;
  return 0;
}

static void ext_update(const MapResult& res) {
  bool changed = false;
  for (int r = 0; r < res.routers; r++) {
    const MapRouter& m = res.router[r];
    if (m.self || m.missing || !m.node) continue;
    int i = 0;
    while (i < g_ext_count && memcmp(g_ext[i].ext, m.ext, 8) != 0) i++;
    if (i < g_ext_count && g_ext[i].node == m.node) continue;
    // Ten sam węzeł pod innym adresem rozszerzonym (np. po ponownym dołączeniu): stary wpis przestaje być potrzebny.
    for (int k = g_ext_count - 1; k >= 0; k--)
      if (g_ext[k].node == m.node && memcmp(g_ext[k].ext, m.ext, 8) != 0) {
        g_ext[k] = g_ext[--g_ext_count];
        changed = true;
      }
    i = 0;
    while (i < g_ext_count && memcmp(g_ext[i].ext, m.ext, 8) != 0) i++;
    if (i >= g_ext_count) {
      if (g_ext_count == kMaxExt) memmove(g_ext, g_ext + 1, sizeof(ExtNode) * --g_ext_count);
      i = g_ext_count++;
      memcpy(g_ext[i].ext, m.ext, 8);
    }
    g_ext[i].node = m.node;
    changed = true;
  }
  if (!changed) return;
  nvs_handle_t h;
  if (nvs_open("m2s", NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, "mapext", g_ext, g_ext_count * sizeof(ExtNode)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

static bool wait_done() { return xSemaphoreTake(g_done, pdMS_TO_TICKS(kWaitMs)) == pdTRUE; }

static void fail(Work* w, const char* msg) {
  snprintf(w->res.error, sizeof(w->res.error), "%s", msg);
  w->res.state = MapState::Error;
}

static void map_task(void*) {
  Work* w = g_work;
  const uint32_t start = esp_log_timestamp();
  memset(&w->res, 0, sizeof(w->res));
  w->res.state = MapState::Running;
  w->timeout = false;
  xSemaphoreTake(g_done, 0);

  // 1. Routery z jakością łączy między nimi, ich adresami i listą urządzeń podrzędnych.
  esp_openthread_lock_acquire(portMAX_DELAY);
  otInstance* inst = esp_openthread_get_instance();
  otError err = OT_ERROR_INVALID_STATE;
  if (inst && otThreadGetDeviceRole(inst) >= OT_DEVICE_ROLE_CHILD) {
    otMeshDiagDiscoverConfig cfg = {};
    cfg.mDiscoverIp6Addresses = true;
    cfg.mDiscoverChildTable = true;
    err = otMeshDiagDiscoverTopology(inst, &cfg, on_router, nullptr);
  }
  esp_openthread_lock_release();
  if (err != OT_ERROR_NONE) {
    fail(w, err == OT_ERROR_INVALID_STATE ? "bramka nie jest w sieci Thread" : "nie można rozpocząć diagnostyki sieci Thread");
  } else if (!wait_done()) {
    esp_openthread_lock_acquire(portMAX_DELAY);
    otMeshDiagCancel(inst);
    esp_openthread_lock_release();
    fail(w, "brak odpowiedzi z sieci Thread");
  }

  if (w->res.state == MapState::Running) {
    // 2. Adresy urządzeń podrzędnych: własnych z tabeli bramki, pozostałych zapytaniem do ich routera.
    uint16_t self_rloc = 0;
    esp_openthread_lock_acquire(portMAX_DELAY);
    self_rloc = otThreadGetRloc16(inst);
    const uint16_t maxc = otThreadGetMaxAllowedChildren(inst);
    for (uint16_t ci = 0; ci < maxc; ci++) {
      otChildInfo info;
      if (otThreadGetChildInfoByIndex(inst, ci, &info) != OT_ERROR_NONE) continue;
      for (int i = 0; i < w->res.children; i++) {
        MapChild& c = w->res.child[i];
        if (c.rloc16 != info.mRloc16) continue;
        c.rssi = info.mAverageRssi;
        otChildIp6AddressIterator it = OT_CHILD_IP6_ADDRESS_ITERATOR_INIT;
        otIp6Address ip;
        while (otThreadGetChildNextIp6Address(inst, ci, &it, &ip) == OT_ERROR_NONE)
          if (!is_locator(&ip)) add_addr(&w->child_addrs[i], &ip);
      }
    }
    // Routery znane z tablicy tras bramki, które nie odpowiedziały (np. wyłączone urządzenie, które było routerem).
    for (uint8_t id = 0; id <= otThreadGetMaxRouterId(inst) && w->res.routers < kMapMaxRouters; id++) {
      otRouterInfo ri;
      if (otThreadGetRouterInfo(inst, id, &ri) != OT_ERROR_NONE || !ri.mAllocated) continue;
      bool found = false;
      for (int r = 0; r < w->res.routers && !found; r++) found = w->res.router[r].id == id;
      if (found) continue;
      MapRouter& m = w->res.router[w->res.routers];
      memset(&m, 0, sizeof(m));
      m.rloc16 = ri.mRloc16;
      m.id = id;
      m.missing = true;
      memcpy(m.ext, ri.mExtAddress.m8, 8);
      w->router_addrs[w->res.routers].count = 0;
      w->res.routers++;
      w->res.missing++;
    }
    // Sygnał od bramki do sąsiednich routerów.
    otNeighborInfoIterator nit = OT_NEIGHBOR_INFO_ITERATOR_INIT;
    otNeighborInfo nb;
    while (otThreadGetNextNeighborInfo(inst, &nit, &nb) == OT_ERROR_NONE) {
      if (nb.mIsChild) continue;
      for (int r = 0; r < w->res.routers; r++)
        if (w->res.router[r].rloc16 == nb.mRloc16) w->res.router[r].rssi = nb.mAverageRssi;
    }
    esp_openthread_lock_release();

    for (int r = 0; r < w->res.routers; r++) {
      const uint16_t parent = w->res.router[r].rloc16;
      if (parent == self_rloc) continue;
      bool has = false;
      for (int i = 0; i < w->res.children && !has; i++) has = w->res.child[i].parent == parent;
      if (!has) continue;
      esp_openthread_lock_acquire(portMAX_DELAY);
      err = otMeshDiagQueryChildrenIp6Addrs(inst, parent, on_child_addrs, nullptr);
      esp_openthread_lock_release();
      if (err != OT_ERROR_NONE || !wait_done()) {
        if (err == OT_ERROR_NONE) {
          esp_openthread_lock_acquire(portMAX_DELAY);
          otMeshDiagCancel(inst);
          esp_openthread_lock_release();
        }
        w->timeout = true;
      }
    }

    // 3. Dopasowanie do węzłów Matter po adresach.
    esp_openthread_lock_acquire(portMAX_DELAY);
    scan_srp(inst, w, addr_own_cfid());
    esp_openthread_lock_release();
    if (g_ext_count < 0) ext_load();
    for (int r = 0; r < w->res.routers; r++) {
      MapRouter& m = w->res.router[r];
      if (m.self) continue;
      m.node = m.missing ? ext_find(m.ext) : match_node(w, w->router_addrs[r]);
    }
    for (int i = 0; i < w->res.children; i++) w->res.child[i].node = match_node(w, w->child_addrs[i]);
    // Brak odpowiedzi ma znaczenie dla opisu tylko wtedy, gdy przez niego jakieś urządzenie podrzędne zostało bez numeru węzła.
    bool unnamed = false;
    for (int i = 0; i < w->res.children; i++) unnamed |= w->res.child[i].node == 0;
    w->res.children_partial = w->timeout && unnamed;
    ext_update(w->res);
    w->res.state = MapState::Done;
  }

  w->res.taken_ms = esp_log_timestamp();
  w->res.duration_ms = w->res.taken_ms - start;
  ESP_LOGI(TAG, "mapa sieci: %d routerów (bez odpowiedzi: %d), %d urządzeń podrzędnych, %u ms%s%s", w->res.routers, w->res.missing, w->res.children,
           (unsigned)w->res.duration_ms, w->res.error[0] ? ", błąd: " : "", w->res.error);
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  memcpy(g_result, &w->res, sizeof(MapResult));
  xSemaphoreGive(g_mutex);
  g_running = false;
  vTaskDelete(nullptr);
}

static bool init() {
  if (g_result) return true;
  g_mutex = xSemaphoreCreateMutex();
  g_done = xSemaphoreCreateBinary();
  g_result = static_cast<MapResult*>(heap_caps_calloc(1, sizeof(MapResult), MALLOC_CAP_SPIRAM));
  g_work = static_cast<Work*>(heap_caps_calloc(1, sizeof(Work), MALLOC_CAP_SPIRAM));
  return g_mutex && g_done && g_result && g_work;
}

bool map_start() {
  if (!init() || g_running) return false;
  g_running = true;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  g_result->state = MapState::Running;
  xSemaphoreGive(g_mutex);
  if (xTaskCreate(map_task, "m2s_map", 4096, nullptr, 3, nullptr) != pdPASS) {
    g_running = false;
    return false;
  }
  return true;
}

void map_get(MapResult* out) {
  if (!init()) {
    memset(out, 0, sizeof(*out));
    return;
  }
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  memcpy(out, g_result, sizeof(MapResult));
  xSemaphoreGive(g_mutex);
}

}  // namespace m2s
