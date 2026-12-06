#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Łatka na ESP-Matter 1.6 / connectedhomeip (ESP32): ConfigurationManagerImpl::Init uruchamia timer FreeRTOS "tOpHrs", który co godzinę
# zapisuje do NVS licznik TotalOperationalHours (atrybut klastra General Diagnostics). Bramka jest wyłącznie kontrolerem (bez części
# serwerowej Matter), więc nikt tego atrybutu nie odczytuje. Zapis odbywa się w zadaniu timerów FreeRTOS ("Tmr Svc", stos 2048 B):
# raport "m2s mem" po 13 h pracy pokazał tam tylko 272 B zapasu (bez zapisu ok. 1,3 KB), a zapis z kasowaniem strony NVS sięga głębiej.
# Łatka wyłącza sam timer; licznik restartów (zapis raz przy starcie, w zadaniu głównym) zostaje.
import os
import sys

path = sys.argv[1]
s = open(path).read()
tag = "#if 0  // Matter2Supla: bez timera tOpHrs"
if tag in s:
    print("łatka tOpHrs już zastosowana"); sys.exit(0)
marker = "        // The total-operational-hours is critical information."
end_marker = 'ExitNow(ChipLogError(DeviceLayer, "total operational hours Timer start failed"));'
if s.count(marker) != 1 or s.count(end_marker) != 1:
    sys.exit("łatka tOpHrs: nie znaleziono miejsca w ConfigurationManagerImpl.cpp")
start = s.rfind("    {\n", 0, s.index(marker))
close = "\n    }\n"
end = s.index(close, s.index(end_marker) + len(end_marker) + len("\n        }")) + len(close)
if start < 0 or s[start:s.index(marker)] != "    {\n":
    sys.exit("łatka tOpHrs: nieoczekiwany układ kodu przed blokiem timera")
s = s[:start] + tag + "\n" + s[start:end] + "#endif\n" + s[end:]
open(path, "w").write(s)
os.utime(path, (1700000000, 1700000000))
print("łatka tOpHrs zastosowana")
