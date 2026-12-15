// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_brdiag.h"

#include <esp_matter.h>
#include <esp_matter_controller_client.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <inttypes.h>
#include <stdarg.h>
#include <mdns.h>
#include <openthread/border_routing.h>
#include <openthread/dnssd_server.h>
#include <openthread/ip6.h>
#include <openthread/netdata.h>
#include <openthread/platform/alarm-milli.h>
#include <openthread/srp_server.h>
#include <openthread/thread.h>
#include <stdio.h>
#include <string.h>

#include "m2s_ota.h"

// Prefiksy PIO z ogłoszeń RA pominięte przez router graniczny (spoza ULA i adresów globalnych, np. 0:0:0:0::/64). Zmienne dodaje do
// OpenThread łatka patches/ot-ra-reserved-prefix.py; zapisuje je zadanie OpenThread, czytać tylko pod blokadą esp_openthread_lock.
extern "C" {
extern uint32_t m2s_ot_bad_pio_count;
extern otIp6Prefix m2s_ot_bad_pio_prefix;
extern uint32_t m2s_ot_bad_pio_time;
}

namespace m2s {

namespace {

using Out = void (*)(void* ctx, const char* line);

// Wiersz wyjścia: serwer WWW obsługuje jedno żądanie naraz, więc bufor statyczny (nie na małym stosie serwera).
char g_line[640];

void outf(Out out, void* ctx, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void outf(Out out, void* ctx, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_line, sizeof(g_line), fmt, ap);
  va_end(ap);
  out(ctx, g_line);
}

bool prefix_has(const otIp6Prefix& p, const otIp6Address& a) {
  const uint8_t len = p.mLength > 128 ? 128 : p.mLength;
  const uint8_t full = len / 8, rest = len % 8;
  if (memcmp(p.mPrefix.mFields.m8, a.mFields.m8, full) != 0) return false;
  if (rest == 0) return true;
  const uint8_t mask = static_cast<uint8_t>(0xFF << (8 - rest));
  return (p.mPrefix.mFields.m8[full] & mask) == (a.mFields.m8[full] & mask);
}

bool is_link_local(const otIp6Address& a) { return a.mFields.m8[0] == 0xFE && (a.mFields.m8[1] & 0xC0) == 0x80; }

// Adres osiągalny przez router graniczny: ULA (fc00::/7) albo globalny (2000::/3).
bool is_routable(const otIp6Address& a) {
  const uint8_t b0 = a.mFields.m8[0];
  return (b0 & 0xFE) == 0xFC || (b0 & 0xE0) == 0x20;
}

// Rodzaj adresu albo prefiksu (zostaje po anonimizacji, która zastępuje same adresy).
const char* addr_kind(const otIp6Address& a) {
  const uint8_t b0 = a.mFields.m8[0];
  if (is_link_local(a)) return "link-local";
  if ((b0 & 0xFE) == 0xFC) return "ULA";
  if ((b0 & 0xE0) == 0x20) return "globalny";
  static const uint8_t kNat64[] = {0x00, 0x64, 0xFF, 0x9B};
  if (memcmp(a.mFields.m8, kNat64, sizeof(kNat64)) == 0) return "NAT64 64:ff9b::/96";
  return "NIEPRAWIDŁOWY: zakres zarezerwowany";
}

// Prefiks on-link z ogłoszeń RA, którego nie da się użyć (spoza ULA i adresów globalnych).
bool bad_onlink(const otIp6Prefix& p) { return p.mLength > 0 && !is_routable(p.mPrefix) && !is_link_local(p.mPrefix); }

constexpr const char* kBadOnlinkHint =
    "router sieci Wi-Fi ogłasza nieprawidłowy prefiks IPv6 (zwykle 0:0:0:0::/64: IPv6 włączone w sieci domowej bez prefiksu od "
    "operatora). Router graniczny bramki przyjmuje go jako prefiks sieci Wi-Fi i nie ogłasza własnego, więc moduł aktualizacji nie ma "
    "adresu osiągalnego z sieci Thread. Napraw IPv6 w routerze albo wyłącz w nim ogłoszenia IPv6 (RA, SLAAC), potem uruchom ponownie "
    "bramkę i moduł";

// Ten sam błąd routera, ale prefiks pominięty przez router graniczny bramki (łatka OpenThread): sieć Thread działa, router warto naprawić.
constexpr const char* kBadPioIgnoredHint =
    "router sieci Wi-Fi ogłasza nieprawidłowy prefiks IPv6 (zwykle 0:0:0:0::/64: IPv6 włączone w sieci domowej bez prefiksu od "
    "operatora). Router graniczny bramki go pomija i ogłasza w sieci Wi-Fi własny prefiks ULA, więc moduł aktualizacji ma adres "
    "osiągalny z sieci Thread. Zalecane jest i tak naprawienie IPv6 w routerze albo wyłączenie w nim ogłoszeń IPv6 (RA, SLAAC): inne "
    "urządzenia w sieci domowej też budują z tego prefiksu adresy, które nigdzie nie prowadzą";

const char* prefix_kind(const otIp6Prefix& p) {
  if (p.mLength == 0) return "trasa domyślna ::/0";
  if (p.mLength == 7 && (p.mPrefix.mFields.m8[0] & 0xFE) == 0xFC) return "wszystkie ULA fc00::/7";
  return addr_kind(p.mPrefix);
}

const char* prefix_str(const otIp6Prefix& p, char* buf, size_t size) {
  otIp6PrefixToString(&p, buf, static_cast<uint16_t>(size));
  return buf;
}

const char* addr_str(const otIp6Address& a, char* buf, size_t size) {
  otIp6AddressToString(&a, buf, static_cast<uint16_t>(size));
  return buf;
}

// ---- moduł aktualizacji w mDNS (zadanie pomocnicze: zapytanie blokuje, a stos serwera WWW jest mały) ----------------------------
constexpr int kMaxAddrs = 8;
struct MdnsResult {
  volatile bool done;
  esp_err_t err;
  bool found;
  char host[64];
  uint16_t port;
  int count;
  otIp6Address addrs[kMaxAddrs];
  int ipv4;  // liczba adresów IPv4 (bez znaczenia dla urządzeń Thread)
};
MdnsResult g_mdns;
char g_instance[40];
SemaphoreHandle_t g_mdns_done = nullptr;
volatile bool g_mdns_busy = false;

void add_addr(const esp_ip_addr_t& ip) {
  if (ip.type != ESP_IPADDR_TYPE_V6) {
    g_mdns.ipv4++;
    return;
  }
  otIp6Address a;
  memcpy(a.mFields.m8, ip.u_addr.ip6.addr, sizeof(a.mFields.m8));
  for (int i = 0; i < g_mdns.count; i++)
    if (memcmp(&g_mdns.addrs[i], &a, sizeof(a)) == 0) return;
  if (g_mdns.count < kMaxAddrs) g_mdns.addrs[g_mdns.count++] = a;
}

void mdns_task(void*) {
  mdns_result_t* res = nullptr;
  g_mdns.err = mdns_query_srv(g_instance, "_matter", "_tcp", 3000, &res);
  for (mdns_result_t* r = res; r != nullptr; r = r->next) {
    if (r->hostname == nullptr) continue;
    g_mdns.found = true;
    snprintf(g_mdns.host, sizeof(g_mdns.host), "%s", r->hostname);
    g_mdns.port = r->port;
    for (mdns_ip_addr_t* a = r->addr; a != nullptr; a = a->next) add_addr(a->addr);
  }
  if (res) mdns_query_results_free(res);
  if (g_mdns.found && g_mdns.count == 0) {  // SRV bez adresów w odpowiedzi: osobne zapytanie AAAA (zwraca jeden adres)
    esp_ip6_addr_t ip6 = {};
    if (mdns_query_aaaa(g_mdns.host, 1000, &ip6) == ESP_OK) {
      esp_ip_addr_t ip = {};
      ip.type = ESP_IPADDR_TYPE_V6;
      ip.u_addr.ip6 = ip6;
      add_addr(ip);
    }
  }
  g_mdns.done = true;
  g_mdns_busy = false;
  xSemaphoreGive(g_mdns_done);
  vTaskDelete(nullptr);
}

// Uruchamia zapytanie i czeka najwyżej wait_ms. false: nie uruchomiono albo nie zdążyło.
bool query_provider(uint64_t cfid, uint64_t node, int wait_ms) {
  if (g_mdns_done == nullptr) g_mdns_done = xSemaphoreCreateBinary();
  if (g_mdns_done == nullptr || g_mdns_busy) return false;
  g_mdns = {};
  snprintf(g_instance, sizeof(g_instance), "%016" PRIX64 "-%016" PRIX64, cfid, node);
  xSemaphoreTake(g_mdns_done, 0);
  g_mdns_busy = true;
  if (xTaskCreate(mdns_task, "m2s_brmdns", 4096, nullptr, 5, nullptr) != pdPASS) {
    g_mdns_busy = false;
    return false;
  }
  return xSemaphoreTake(g_mdns_done, pdMS_TO_TICKS(wait_ms)) == pdTRUE && g_mdns.done;
}

}  // namespace

void brdiag_write(Out out, void* ctx) {
  char a[OT_IP6_PREFIX_STRING_SIZE], b[OT_IP6_ADDRESS_STRING_SIZE];
  // Trasy zewnętrzne z danych sieci Thread (do sprawdzenia adresów modułu aktualizacji po zapytaniu mDNS, już bez blokady OpenThread).
  constexpr int kMaxRoutes = 16;
  static otExternalRouteConfig routes[kMaxRoutes];
  int route_count = 0;
  uint16_t own_rloc = 0;

  esp_openthread_lock_acquire(portMAX_DELAY);
  otInstance* inst = esp_openthread_get_instance();
  if (inst == nullptr) {
    esp_openthread_lock_release();
    out(ctx, "OpenThread nie działa\n");
    return;
  }
  own_rloc = otThreadGetRloc16(inst);
  static const char* const kStates[] = {"niezainicjowany", "wyłączony", "zatrzymany", "działa"};
  const otBorderRoutingState st = otBorderRoutingGetState(inst);
  outf(out, ctx, "router graniczny: %s\n", st <= OT_BORDER_ROUTING_STATE_RUNNING ? kStates[st] : "?");

  otIp6Prefix own = {}, fav = {};
  otRoutePreference pref = OT_ROUTE_PREFERENCE_MED;
  const bool has_own_omr = otBorderRoutingGetOmrPrefix(inst, &own) == OT_ERROR_NONE;
  if (has_own_omr) outf(out, ctx, "prefiks OMR tej bramki: %s (%s)\n", prefix_str(own, a, sizeof(a)), prefix_kind(own));
  if (otBorderRoutingGetFavoredOmrPrefix(inst, &fav, &pref) == OT_ERROR_NONE)
    outf(out, ctx, "prefiks OMR używany w sieci Thread: %s (%s, %s)\n", prefix_str(fav, a, sizeof(a)), prefix_kind(fav),
         has_own_omr && memcmp(&own, &fav, sizeof(own)) == 0 ? "tej bramki" : "z innego routera granicznego albo z sieci domowej");
  if (otBorderRoutingGetOnLinkPrefix(inst, &own) == OT_ERROR_NONE)
    outf(out, ctx, "prefiks on-link tej bramki (ogłaszany w Wi-Fi, gdy sieć domowa nie ma własnego): %s (%s)\n", prefix_str(own, a, sizeof(a)),
         prefix_kind(own));
  bool onlink_bad = false;
  if (otBorderRoutingGetFavoredOnLinkPrefix(inst, &fav) == OT_ERROR_NONE) {
    outf(out, ctx, "prefiks on-link używany w Wi-Fi: %s (%s)\n", prefix_str(fav, a, sizeof(a)), prefix_kind(fav));
    onlink_bad = bad_onlink(fav);
    if (onlink_bad) outf(out, ctx, "UWAGA: %s\n", kBadOnlinkHint);
  }
  if (m2s_ot_bad_pio_count > 0) {
    outf(out, ctx, "pominięte prefiksy on-link z ogłoszeń RA (spoza ULA i adresów globalnych): %lu, ostatni %s (%s), %lu s temu\n",
         (unsigned long)m2s_ot_bad_pio_count, prefix_str(m2s_ot_bad_pio_prefix, a, sizeof(a)), prefix_kind(m2s_ot_bad_pio_prefix),
         (unsigned long)((otPlatAlarmMilliGetNow() - m2s_ot_bad_pio_time) / 1000));
    outf(out, ctx, "UWAGA: %s\n", kBadPioIgnoredHint);
  }

  out(ctx, "routery w sieci Wi-Fi (z ogłoszeń RA):\n");
  otBorderRoutingPrefixTableIterator it;
  otBorderRoutingRouterEntry router;
  int routers = 0, peers = 0;
  otBorderRoutingPrefixTableInitIterator(inst, &it);
  while (otBorderRoutingGetNextRouterEntry(inst, &it, &router) == OT_ERROR_NONE) {
    routers++;
    peers += router.mIsPeerBr;
    outf(out, ctx, "  %s (%s)%s%s, %s, ostatnio %lu s temu, znany od %lu s%s%s\n", addr_str(router.mAddress, b, sizeof(b)), addr_kind(router.mAddress),
         router.mIsLocalDevice ? ", ta bramka" : "", router.mIsPeerBr ? ", inny router graniczny Thread" : "",
         router.mIsReachable ? "osiągalny" : "nieosiągalny", (unsigned long)(router.mMsecSinceLastUpdate / 1000), (unsigned long)router.mAge,
         router.mManagedAddressConfigFlag ? ", flaga M (DHCPv6)" : "", router.mSnacRouterFlag ? ", SNAC" : "");
  }
  if (routers == 0) out(ctx, "  (brak: żaden router nie ogłasza się w sieci Wi-Fi albo router graniczny nie działa)\n");
  outf(out, ctx, "innych routerów granicznych Thread w sieci Wi-Fi: %d\n", peers);

  out(ctx, "prefiksy z ogłoszeń RA:\n");
  otBorderRoutingPrefixTableEntry pe;
  int prefixes = 0;
  otBorderRoutingPrefixTableInitIterator(inst, &it);
  while (otBorderRoutingGetNextPrefixTableEntry(inst, &it, &pe) == OT_ERROR_NONE) {
    prefixes++;
    outf(out, ctx, "  %s (%s), %s, router %s%s%s, ważny %lu s\n", prefix_str(pe.mPrefix, a, sizeof(a)), prefix_kind(pe.mPrefix),
         pe.mIsOnLink ? "on-link (adresy w sieci Wi-Fi)" : "trasa (RIO)", addr_str(pe.mRouter.mAddress, b, sizeof(b)),
         pe.mRouter.mIsLocalDevice ? " (ta bramka)" : "", pe.mRouter.mIsPeerBr ? " (inny router graniczny Thread)" : "",
         (unsigned long)pe.mValidLifetime);
  }
  if (prefixes == 0) out(ctx, "  (brak)\n");

  out(ctx, "dane sieci Thread, trasy zewnętrzne (dokąd urządzenia Thread mogą wysyłać spoza sieci Thread):\n");
  otNetworkDataIterator nit = OT_NETWORK_DATA_ITERATOR_INIT;
  otExternalRouteConfig rc;
  while (otNetDataGetNextRoute(inst, &nit, &rc) == OT_ERROR_NONE) {
    if (route_count < kMaxRoutes) routes[route_count] = rc;
    route_count++;
    outf(out, ctx, "  %s (%s), router RLOC16 0x%04x%s%s, preferencja %d\n", prefix_str(rc.mPrefix, a, sizeof(a)), prefix_kind(rc.mPrefix), rc.mRloc16,
         rc.mRloc16 == own_rloc ? " (ta bramka)" : "", rc.mNat64 ? ", NAT64" : "", static_cast<int>(rc.mPreference));
  }
  if (route_count == 0) out(ctx, "  (brak: urządzenia Thread nie mają trasy poza sieć Thread)\n");
  if (route_count > kMaxRoutes) route_count = kMaxRoutes;

  out(ctx, "dane sieci Thread, prefiksy w sieci (OMR):\n");
  nit = OT_NETWORK_DATA_ITERATOR_INIT;
  otBorderRouterConfig bc;
  int omr = 0;
  while (otNetDataGetNextOnMeshPrefix(inst, &nit, &bc) == OT_ERROR_NONE) {
    omr++;
    outf(out, ctx, "  %s (%s), router RLOC16 0x%04x%s%s%s\n", prefix_str(bc.mPrefix, a, sizeof(a)), prefix_kind(bc.mPrefix), bc.mRloc16,
         bc.mRloc16 == own_rloc ? " (ta bramka)" : "", bc.mDefaultRoute ? ", trasa domyślna" : "", bc.mSlaac ? ", SLAAC" : "");
  }
  if (omr == 0) out(ctx, "  (brak)\n");

  static const char* const kSrp[] = {"wyłączony", "działa", "zatrzymany"};
  const otSrpServerState srp = otSrpServerGetState(inst);
  int hosts = 0, deleted = 0, services = 0;
  for (const otSrpServerHost* h = otSrpServerGetNextHost(inst, nullptr); h != nullptr; h = otSrpServerGetNextHost(inst, h)) {
    if (otSrpServerHostIsDeleted(h)) {
      deleted++;
      continue;
    }
    hosts++;
    for (const otSrpServerService* s = otSrpServerHostGetNextService(h, nullptr); s != nullptr; s = otSrpServerHostGetNextService(h, s))
      services += !otSrpServerServiceIsDeleted(s);
  }
  outf(out, ctx, "serwer SRP: %s, port %u, urządzeń zarejestrowanych %d (wygasłych %d), usług %d\n", srp <= OT_SRP_SERVER_STATE_STOPPED ? kSrp[srp] : "?",
       otSrpServerGetPort(inst), hosts, deleted, services);
  const otDnssdCounters* dc = otDnssdGetCounters(inst);
  if (dc)
    outf(out, ctx, "serwer DNS-SD (zapytania urządzeń Thread): odpowiedzi z wynikiem %lu (z rejestru SRP %lu), brak nazwy %lu, błąd serwera %lu, "
                   "błąd formatu %lu, nieobsługiwane %lu, inne %lu\n",
         (unsigned long)dc->mSuccessResponse, (unsigned long)dc->mResolvedBySrp, (unsigned long)dc->mNameErrorResponse,
         (unsigned long)dc->mServerFailureResponse, (unsigned long)dc->mFormatErrorResponse, (unsigned long)dc->mNotImplementedResponse,
         (unsigned long)dc->mOtherResponse);
  esp_openthread_lock_release();

  // Moduł aktualizacji: czy jest w mDNS sieci Wi-Fi (te same rekordy, o które pytają urządzenia Thread przez bramkę) i czy jego adresy
  // mają trasę w danych sieci Thread. Drogi powrotnej (trasa modułu do prefiksu OMR z ogłoszeń RA bramki) bramka nie widzi: pokazuje
  // ją konsola modułu (ROUTE_HOOK: Received RIO).
  const uint64_t provider = ota_provider_node();
  if (provider == 0) {
    out(ctx, "moduł aktualizacji: nie sparowany\n");
    return;
  }
  uint64_t cfid = 0;
  {
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    auto* commissioner = esp_matter::controller::matter_controller_client::get_instance().get_commissioner();
    if (commissioner) cfid = commissioner->GetCompressedFabricId();
  }
  if (cfid == 0) {
    outf(out, ctx, "moduł aktualizacji (węzeł %llu): nie znam identyfikatora sieci Matter, mDNS nie sprawdzony\n", (unsigned long long)provider);
    return;
  }
  if (!query_provider(cfid, provider, 5000)) {
    outf(out, ctx, "moduł aktualizacji (węzeł %llu): zapytanie mDNS nie skończyło się w 5 s (albo już trwa)\n", (unsigned long long)provider);
    return;
  }
  if (!g_mdns.found) {
    outf(out, ctx, "moduł aktualizacji (węzeł %llu): NIE znaleziony w mDNS sieci Wi-Fi (wynik 0x%x): urządzenia Thread też go nie znajdą\n",
         (unsigned long long)provider, static_cast<unsigned>(g_mdns.err));
    return;
  }
  outf(out, ctx, "moduł aktualizacji (węzeł %llu): znaleziony w mDNS sieci Wi-Fi, port %u, adresów IPv6 %d, IPv4 %d\n", (unsigned long long)provider,
       g_mdns.port, g_mdns.count, g_mdns.ipv4);
  int reachable = 0;
  for (int i = 0; i < g_mdns.count; i++) {
    const otIp6Address& addr = g_mdns.addrs[i];
    const char* kind = addr_kind(addr);
    int match = -1;
    for (int r = 0; r < route_count && strcmp(kind, "link-local") != 0; r++)
      if (prefix_has(routes[r].mPrefix, addr) && (match < 0 || routes[r].mPrefix.mLength > routes[match].mPrefix.mLength)) match = r;
    if (strcmp(kind, "link-local") != 0 && !is_routable(addr)) {
      outf(out, ctx, "  %s (%s): urządzenia Thread do niego nie dotrą%s\n", addr_str(addr, b, sizeof(b)), kind,
           match >= 0 ? ", choć pasuje do trasy z sieci Thread" : "");
    } else if (match >= 0) {
      reachable++;
      outf(out, ctx, "  %s (%s): trasa z sieci Thread %s (%s, router RLOC16 0x%04x%s)\n", addr_str(addr, b, sizeof(b)), kind,
           prefix_str(routes[match].mPrefix, a, sizeof(a)), prefix_kind(routes[match].mPrefix), routes[match].mRloc16,
           routes[match].mRloc16 == own_rloc ? ", ta bramka" : "");
    } else {
      outf(out, ctx, "  %s (%s): %s\n", addr_str(addr, b, sizeof(b)), kind,
           strcmp(kind, "link-local") == 0 ? "tylko w sieci Wi-Fi, poza zasięgiem urządzeń Thread" : "BRAK trasy z sieci Thread");
    }
  }
  if (g_mdns.count == 0)
    out(ctx, "  wniosek: moduł nie podał adresu IPv6, a urządzenia Thread łączą się tylko po IPv6\n");
  else if (reachable == 0 && onlink_bad)
    outf(out, ctx, "  wniosek: urządzenia Thread nie dotrą do modułu, bo %s\n", kBadOnlinkHint);
  else if (reachable == 0)
    out(ctx, "  wniosek: żaden adres modułu nie ma trasy z sieci Thread, więc urządzenia Thread do niego nie dotrą\n");
  else
    outf(out, ctx, "  wniosek: adresów modułu z trasą z sieci Thread: %d; jeśli aktualizacje i tak nie dochodzą, sprawdź konsolę modułu (czy dostaje "
                   "zapytania urządzeń i ogłoszenia RIO bramki)\n", reachable);
}

bool brdiag_bad_onlink_prefix() {
  if (!esp_openthread_lock_acquire(pdMS_TO_TICKS(100))) return false;
  otInstance* inst = esp_openthread_get_instance();
  otIp6Prefix fav = {};
  const bool bad = inst != nullptr && otBorderRoutingGetFavoredOnLinkPrefix(inst, &fav) == OT_ERROR_NONE && bad_onlink(fav);
  esp_openthread_lock_release();
  return bad;
}

}  // namespace m2s
