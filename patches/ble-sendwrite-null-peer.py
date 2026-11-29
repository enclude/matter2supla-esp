#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Łatka na ESP-Matter 1.6 / connectedhomeip (BLE, NimBLE): BLEManagerImpl::SendWriteRequest nie sprawdza,
# czy peer_find() zwrócił NULL. Gdy urządzenie samo zamknie połączenie BLE w trakcie parowania (po włączeniu
# sieci Thread), timer potwierdzenia (BLEEndPoint::HandleSendAckTimeout) próbuje jeszcze pisać przez nieistniejące
# połączenie i kontroler wywala się w peer_svc_find_uuid (LoadProhibited, adres 0x8).
# Zaobserwowane na sprzęcie 2026-11-28 przy parowaniu GRILLPLATS. Do usunięcia, gdy poprawi to upstream.
import os
import sys

path = sys.argv[1]
s = open(path).read()
needle = "    const struct peer * peer = peer_find(conId);\n\n    chr = peer_chr_find_uuid("
fix = (
    "    const struct peer * peer = peer_find(conId);\n"
    "    if (peer == nullptr)\n"
    "    {\n"
    "        ChipLogError(Ble, \"No BLE peer for connection (already closed)\");\n"
    "        return BLE_ERROR_GATT_WRITE_FAILED;\n"
    "    }\n\n"
    "    chr = peer_chr_find_uuid("
)
if fix in s:
    print("łatka już zastosowana"); sys.exit(0)
if s.count(needle) != 1:
    sys.exit("łatka BLE: nie znaleziono miejsca w BLEManagerImpl.cpp (zmieniona wersja ESP-Matter?)")
open(path, "w").write(s.replace(needle, fix))
# Stały, stary czas modyfikacji: ninja nie widzi zmiany pliku między uruchomieniami kontenera i nie przebudowuje biblioteki CHIP.
os.utime(path, (1700000000, 1700000000))
print("łatka BLE zastosowana")
