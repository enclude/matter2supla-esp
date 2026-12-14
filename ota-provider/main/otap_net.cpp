// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Adresy IPv6 modułu: ogłaszanie w mDNS tylko adresów, do których mogą dotrzeć urządzenia Thread, i ostrzeżenie o nieprawidłowym
// prefiksie z routera sieci domowej.
//
// Router z włączonym IPv6 w sieci lokalnej, ale bez prefiksu od operatora, potrafi ogłaszać prefiks z samych zer (0:0:0:0::/64,
// zakres zarezerwowany ::/8). Moduł buduje z niego adres (SLAAC) i bez filtra ogłasza go w mDNS. Router graniczny bramki uznaje
// ten prefiks za prefiks sieci Wi-Fi i nie ogłasza własnego (ULA), więc moduł nie ma żadnego adresu osiągalnego z sieci Thread,
// a urządzenia Thread próbują łączyć się z adresem, pod który pakiety nie docierają (zgłoszenie z 14.12.2026).
// Prawidłowe adresy IPv6 urządzenia Matter: link-local (fe80::/10), ULA (fc00::/7) i globalne (2000::/3); inne pomijamy.

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_netif.h>

#include <lib/dnssd/MinimalMdnsServer.h>
#include <lib/dnssd/minimal_mdns/AddressPolicy.h>

#include "otap.h"

static const char* TAG = "otap_net";

namespace otap {

namespace {

enum class Kind : uint8_t { kLinkLocal, kUla, kGlobal, kInvalid };

Kind kind_of(const uint8_t* b) {
  if (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) return Kind::kLinkLocal;
  if ((b[0] & 0xFE) == 0xFC) return Kind::kUla;
  if ((b[0] & 0xE0) == 0x20) return Kind::kGlobal;
  return Kind::kInvalid;
}

const char* kind_name(Kind k) {
  switch (k) {
    case Kind::kLinkLocal: return "link-local (tylko w sieci Wi-Fi)";
    case Kind::kUla: return "ULA";
    case Kind::kGlobal: return "globalny";
    default: return "NIEPRAWIDLOWY (zakres zarezerwowany, pomijany w mDNS)";
  }
}

// Iterator adresów z domyślnej polityki minimal mDNS bez adresów IPv6 spoza link-local, ULA i globalnych.
class FilteredAddresses : public mdns::Minimal::IpAddressIterator {
 public:
  explicit FilteredAddresses(chip::Platform::UniquePtr<mdns::Minimal::IpAddressIterator> inner) : mInner(std::move(inner)) {}
  bool Next(chip::Inet::IPAddress& dest) override {
    while (mInner && mInner->Next(dest)) {
      if (!dest.IsIPv6()) return true;
      const uint8_t* b = reinterpret_cast<const uint8_t*>(dest.Addr);
      if (kind_of(b) != Kind::kInvalid) return true;
    }
    return false;
  }

 private:
  chip::Platform::UniquePtr<mdns::Minimal::IpAddressIterator> mInner;
};

class FilteredPolicy : public mdns::Minimal::AddressPolicy {
 public:
  explicit FilteredPolicy(mdns::Minimal::AddressPolicy* base) : mBase(base) {}
  chip::Platform::UniquePtr<mdns::Minimal::ListenIterator> GetListenEndpoints() override { return mBase->GetListenEndpoints(); }
  chip::Platform::UniquePtr<mdns::Minimal::IpAddressIterator> GetIpAddressesForEndpoint(chip::Inet::InterfaceId id,
                                                                                         chip::Inet::IPAddressType type) override {
    return chip::Platform::UniquePtr<mdns::Minimal::IpAddressIterator>(
        chip::Platform::New<FilteredAddresses>(mBase->GetIpAddressesForEndpoint(id, type)));
  }

 private:
  mdns::Minimal::AddressPolicy* mBase;
};

FilteredPolicy* g_policy = nullptr;

// Adresy IPv6 interfejsu Wi-Fi. Zwraca liczbę (najwyżej max).
int sta_ip6(esp_ip6_addr_t* out, int max) {
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (sta == nullptr) return 0;
  esp_ip6_addr_t all[LWIP_IPV6_NUM_ADDRESSES];
  const int n = esp_netif_get_all_ip6(sta, all);
  int count = 0;
  for (int i = 0; i < n && count < max; i++) out[count++] = all[i];
  return count;
}

}  // namespace

void net_init() {
  // Konstruktor globalnego serwera minimal mDNS ustawia politykę domyślną; nasza ją opakowuje (wołane po esp_matter::start, pod
  // blokadą stosu CHIP, więc serwer już istnieje i nie nadpisze filtra).
  chip::Dnssd::GlobalMinimalMdnsServer::Instance();
  if (g_policy == nullptr) {
    g_policy = new FilteredPolicy(mdns::Minimal::GetAddressPolicy());
    mdns::Minimal::SetAddressPolicy(g_policy);
  }
}

void net_check() {
  esp_ip6_addr_t a[LWIP_IPV6_NUM_ADDRESSES];
  const int n = sta_ip6(a, LWIP_IPV6_NUM_ADDRESSES);
  bool invalid = false, routable = false;
  for (int i = 0; i < n; i++) {
    const Kind k = kind_of(reinterpret_cast<const uint8_t*>(a[i].addr));
    invalid |= k == Kind::kInvalid;
    routable |= k == Kind::kUla || k == Kind::kGlobal;
  }
  static bool warned = false;
  if (invalid && !warned) {
    ESP_LOGW(TAG, "UWAGA: router sieci Wi-Fi ogłasza nieprawidłowy prefiks IPv6 (zakres zarezerwowany, zwykle 0:0:0:0::/64: IPv6 "
                  "włączone bez prefiksu od operatora). Taki adres nie jest ogłaszany w mDNS. Napraw IPv6 w routerze albo wyłącz w nim "
                  "ogłoszenia IPv6 (RA), inaczej urządzenia Thread nie połączą się z modułem.");
  }
  warned = invalid;
  if (n > 0 && !routable)
    ESP_LOGW(TAG, "brak adresu IPv6 ULA ani globalnego: urządzenia Thread nie dotrą do modułu (czeka na ogłoszenie RA routera "
                  "granicznego Thread)");
}

void net_print_status() {
  esp_ip6_addr_t a[LWIP_IPV6_NUM_ADDRESSES];
  const int n = sta_ip6(a, LWIP_IPV6_NUM_ADDRESSES);
  printf("otap: adresy IPv6 Wi-Fi: %d\n", n);
  for (int i = 0; i < n; i++) {
    printf("otap:   " IPV6STR " - %s\n", IPV62STR(a[i]), kind_name(kind_of(reinterpret_cast<const uint8_t*>(a[i].addr))));
  }
}

}  // namespace otap
