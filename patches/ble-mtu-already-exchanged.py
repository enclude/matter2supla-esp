#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Łatka na ESP-Matter 1.6 / connectedhomeip (BLE, NimBLE): BLEManagerImpl::HandleGAPConnect (rola kontrolera) po połączeniu
# wymusza własną wymianę MTU i traktuje każdy niezerowy wynik ble_gattc_exchange_mtu() jako błąd. Żarówki IKEA KAJPLATS same
# rozpoczynają wymianę MTU zaraz po połączeniu, więc nasze wywołanie kończy się BLE_HS_EALREADY (MTU wymieniane tylko raz na
# połączenie, specyfikacja ATT). Stos zamykał wtedy usługę CHIPoBLE i zrywał połączenie, a parowanie nie dochodziło do skutku.
# Zaobserwowane na sprzęcie 2026-11-29 (kod błędu 0xAC = CHIP_ERROR_INTERNAL). Do usunięcia, gdy poprawi to upstream.
import os
import sys

path = sys.argv[1]
s = open(path).read()
needle = "    rc = ble_gattc_exchange_mtu(gapEvent->connect.conn_handle, NULL, NULL);\n    if (rc != 0)\n    {\n        return CHIP_ERROR_INTERNAL;"
fix = "    rc = ble_gattc_exchange_mtu(gapEvent->connect.conn_handle, NULL, NULL);\n    if (rc != 0 && rc != BLE_HS_EALREADY)\n    {\n        return CHIP_ERROR_INTERNAL;"
if fix in s:
    print("łatka MTU już zastosowana"); sys.exit(0)
if s.count(needle) != 1:
    sys.exit("łatka MTU: nie znaleziono miejsca w BLEManagerImpl.cpp")
open(path, "w").write(s.replace(needle, fix))
os.utime(path, (1700000000, 1700000000))
print("łatka MTU zastosowana")
