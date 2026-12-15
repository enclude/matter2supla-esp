#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Łatka na OpenThread z ESP-IDF 5.5 (src/core/border_router/rx_ra_tracker.cpp, kompilowany ze źródeł w komponencie openthread;
# prebudowana biblioteka libopenthread_br.a zawiera tylko warstwę ESP, bez menedżera tras).
# RxRaTracker::ProcessPrefixInfoOption sprawdza tylko format opcji PIO z ogłoszeń RA w sieci Wi-Fi, a nie wartość prefiksu.
# Router domowy z IPv6 włączonym bez prefiksu od operatora potrafi ogłaszać prefiks 0:0:0:0::/64 (zakres zarezerwowany ::/8).
# Router graniczny bramki przyjmował go jako prefiks on-link sieci Wi-Fi (numerycznie najmniejszy prefiks wygrywa, więc ::/64
# wygrywa zawsze) i przestawał ogłaszać własny prefiks ULA. Moduł aktualizacji miał wtedy tylko adres link-local i adres ::xxxx,
# do którego pakiety z sieci Thread nie docierały (zgłoszenie z 14.12.2026).
# Łatka pomija prefiksy PIO spoza ULA (fc00::/7) i adresów globalnych (2000::/3), tak jakby router ich nie ogłosił; link-local
# i multicast OpenThread odrzuca już wcześniej, prawidłowe prefiksy przechodzą bez zmian. Bramka ogłasza wtedy własny prefiks ULA.
# Licznik, ostatni pominięty prefiks i czas trafiają do zmiennych C m2s_ot_bad_pio_*, które czyta m2s_brdiag.cpp (dane
# diagnostyczne). Bez łatki budowa bramki kończy się błędem linkera, więc firmware bez łatki nie powstanie.
import os
import sys

path = sys.argv[1]
s = open(path).read()
tag = "// Matter2Supla: pomijanie prefiksów PIO spoza ULA i adresów globalnych"
if tag in s:
    print("łatka OpenThread (prefiksy RA) już zastosowana"); sys.exit(0)

old_ns = 'namespace ot {\nnamespace BorderRouter {\n\nRegisterLogModule("BorderRouting");\n'
old_pio = "    aPio.GetPrefix(prefix);\n    VerifyOrExit(!prefix.IsLinkLocal() && !prefix.IsMulticast());\n"
if s.count(old_ns) != 1 or s.count(old_pio) != 1 or s.count("void RxRaTracker::ProcessPrefixInfoOption(") != 1:
    sys.exit("łatka OpenThread (prefiksy RA): nie znaleziono miejsca w rx_ra_tracker.cpp")
# Kotwica PIO musi leżeć w ProcessPrefixInfoOption (to samo sprawdzenie link-local jest też w ProcessRouteInfoOption).
start = s.index("void RxRaTracker::ProcessPrefixInfoOption(")
if not (start < s.index(old_pio) < s.index("void RxRaTracker::ProcessRouteInfoOption(")):
    sys.exit("łatka OpenThread (prefiksy RA): kotwica PIO poza ProcessPrefixInfoOption")

new_ns = (tag + " (zmienne dla danych diagnostycznych bramki).\n"
          'extern "C" {\n'
          "uint32_t    m2s_ot_bad_pio_count;   // liczba pominiętych opcji PIO od startu\n"
          "otIp6Prefix m2s_ot_bad_pio_prefix;  // ostatni pominięty prefiks\n"
          "uint32_t    m2s_ot_bad_pio_time;    // czas ostatniego pominięcia (TimerMilli, ms)\n"
          "}\n\n" + old_ns)
new_pio = (old_pio +
           "\n    " + tag + ".\n"
           "    // Np. 0:0:0:0::/64 z routera z IPv6 bez prefiksu od operatora: taki prefiks wygrywałby z prefiksem ULA bramki,\n"
           "    // a adresy z niego są nieosiągalne z sieci Thread.\n"
           "    if (!prefix.IsUniqueLocal() && !((prefix.GetLength() >= 3) && ((prefix.GetBytes()[0] & 0xe0) == 0x20)))\n"
           "    {\n"
           "        if ((m2s_ot_bad_pio_count == 0) || !(AsCoreType(&m2s_ot_bad_pio_prefix) == prefix))\n"
           "        {\n"
           "            LogWarn(\"Ignoring PIO prefix %s from %s: not ULA/GUA (Matter2Supla)\", prefix.ToString().AsCString(),\n"
           "                    aRouter.mAddress.ToString().AsCString());\n"
           "        }\n"
           "        m2s_ot_bad_pio_count++;\n"
           "        AsCoreType(&m2s_ot_bad_pio_prefix) = prefix;\n"
           "        m2s_ot_bad_pio_time = TimerMilli::GetNow().GetValue();\n"
           "        ExitNow();\n"
           "    }\n")
s = s.replace(old_ns, new_ns).replace(old_pio, new_pio)
open(path, "w").write(s)
os.utime(path, (1700000000, 1700000000))
print("łatka OpenThread (prefiksy RA) zastosowana")
