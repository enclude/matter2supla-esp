#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Łatka na ESP-Matter 1.6 / connectedhomeip (BLE, NimBLE): po nieudanym połączeniu z urządzeniem (np. błąd wymiany MTU, po którym
# stos zamyka usługę CHIPoBLE i zrywa połączenie) timer parowania woła jeszcze BLEManagerImpl::CancelConnect(), a ta woła
# ble_gap_conn_cancel() także wtedy, gdy żadna próba łączenia nie trwa. Kontroler wywala się w NimBLE (LoadProhibited, adres 0x1).
# Zaobserwowane na sprzęcie 2026-11-29 przy parowaniu żarówki KAJPLATS. Do usunięcia, gdy poprawi to upstream.
import os
import sys

path = sys.argv[1]
s = open(path).read()
needle = "void BLEManagerImpl::CancelConnect(void)\n{\n    int rc = ble_gap_conn_cancel();\n"
fix = (
    "void BLEManagerImpl::CancelConnect(void)\n{\n"
    "    if (!ble_gap_conn_active())\n"
    "    {\n"
    "        ChipLogProgress(Ble, \"No BLE connection attempt in progress, nothing to cancel\");\n"
    "        return;\n"
    "    }\n"
    "    int rc = ble_gap_conn_cancel();\n"
)
if fix in s:
    print("łatka CancelConnect już zastosowana"); sys.exit(0)
if s.count(needle) != 1:
    sys.exit("łatka CancelConnect: nie znaleziono miejsca w BLEManagerImpl.cpp")
open(path, "w").write(s.replace(needle, fix))
os.utime(path, (1700000000, 1700000000))
print("łatka CancelConnect zastosowana")
