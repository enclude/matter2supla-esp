#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Port ESP-IDF z supla-device (esp_idf_web_server.cpp) jest pisany pod mbedTLS 4 (bez argumentów generatora liczb
# losowych w mbedtls_pk_parse_key i mbedtls_x509write_crt_pem). ESP-IDF 5.5 ma mbedTLS 3.6, które ich wymaga.
# Łatka dodaje argumenty tylko dla mbedTLS < 4. Do usunięcia po przejściu na ESP-IDF 6.
import sys

path = sys.argv[1]
s = open(path).read()
if "M2S_RNG_ARGS" in s:
    print("łatka mbedTLS 3 już zastosowana")
    sys.exit(0)

helper = """
#include <esp_random.h>
#include <mbedtls/version.h>
#if MBEDTLS_VERSION_NUMBER < 0x04000000
static int m2s_rng(void *, unsigned char *out, size_t len) {
  esp_fill_random(out, len);
  return 0;
}
#define M2S_RNG_ARGS , m2s_rng, nullptr
#else
#define M2S_RNG_ARGS
#endif
"""
anchor = '#include "esp_https_server.h"'
if anchor not in s:
    sys.exit("łatka mbedTLS 3: brak kotwicy include")
s = s.replace(anchor, anchor + "\n" + helper, 1)

old1 = """                           prvtKeyLen,
                           nullptr,
                           0);"""
new1 = """                           prvtKeyLen,
                           nullptr,
                           0 M2S_RNG_ARGS);"""
old2 = """      &crt, reinterpret_cast<unsigned char *>(serverCert), serverCertLen);"""
new2 = """      &crt, reinterpret_cast<unsigned char *>(serverCert), serverCertLen M2S_RNG_ARGS);"""
for o, n in ((old1, new1), (old2, new2)):
    if s.count(o) != 1:
        sys.exit("łatka mbedTLS 3: nie znaleziono miejsca do poprawki:\n" + o)
    s = s.replace(o, n)
open(path, "w").write(s)
print("łatka mbedTLS 3 zastosowana")
