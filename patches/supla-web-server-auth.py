#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Serwer WWW supla-device w trybie HTTP (bez HTTPS) w ogóle nie sprawdza logowania, a jego ciasteczka sesji mają flagę
# Secure. Łatka dodaje na początku validateHost (wołanego przez każdy handler) wywołanie m2s_http_authorized(), które
# w tej bramce realizuje logowanie HTTP Basic z hasłem zapisanym w NVS (patrz gateway/main/m2s_auth.cpp).
import sys

path = sys.argv[1]
s = open(path).read()
if "m2s_http_authorized" in s:
    print("łatka logowania już zastosowana")
    sys.exit(0)
old = "static bool validateHost(httpd_req_t *req) {\n"
new = "bool m2s_http_authorized(httpd_req_t *req);\n\nstatic bool validateHost(httpd_req_t *req) {\n  if (!m2s_http_authorized(req)) {\n    return false;\n  }\n"
if s.count(old) != 1:
    sys.exit("łatka logowania: brak validateHost")
open(path, "w").write(s.replace(old, new, 1))
print("łatka logowania zastosowana")
