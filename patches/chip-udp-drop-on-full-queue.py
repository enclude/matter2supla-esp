#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Łatka na ESP-Matter 1.6 / connectedhomeip (LwIP): odebrany pakiet UDP jest przekazywany do wątku Matter przez kolejkę zdarzeń
# (SystemLayer::ScheduleLambda). W tej wersji CHIP ScheduleLambda zwraca CriticalFailure, czyli przy pełnej kolejce woła abort()
# w zadaniu lwIP ("tiT"), choć kod niżej ma gotową obsługę błędu (porzucenie pakietu). Na bramce z kilkunastoma urządzeniami kolejka
# zapełniała się po restarcie, gdy urządzenia naraz wysyłały zaległe raporty, a wątek Matter był zajęty zestawianiem sesji:
# bramka padała 1-2 razy w pierwszych 90 s (zrzut 0.1.27-6: abort w PlatformEventing::ScheduleLambdaBridge z LwIPReceiveUDPMessage).
# Łatka wkłada zdarzenie do kolejki bezpośrednio (PlatformMgr().PostEvent, zwraca błąd) i przy pełnej kolejce porzuca pakiet:
# Matter i tak ponawia wiadomości (MRP), więc zgubiony pakiet UDP jest zwykłą sytuacją.
import os
import sys

path = sys.argv[1]
s = open(path).read()
tag = "// Matter2Supla: pełna kolejka zdarzeń = porzucony pakiet"
if tag in s:
    print("łatka UDP już zastosowana"); sys.exit(0)
inc = "#include <inet/UDPEndPointImplLwIP.h>\n"
old_call = "    CHIP_ERROR err = ep->GetSystemLayer().ScheduleLambda(\n        [ep, p = System::LwIPPacketBufferView::UnsafeGetLwIPpbuf(buf), pktInfo = pktInfo.get()] {\n"
old_end = "            ep->HandleDataReceived(std::move(handle), pktInfo);\n        });\n"
if s.count(inc) != 1 or s.count(old_call) != 1 or s.count(old_end) != 1:
    sys.exit("łatka UDP: nie znaleziono miejsca w UDPEndPointImplLwIP.cpp")
new_call = ("    " + tag + " (zamiast abort w ScheduleLambda).\n"
            "    chip::LambdaBridge m2sBridge;\n"
            "    m2sBridge.Initialize(\n        [ep, p = System::LwIPPacketBufferView::UnsafeGetLwIPpbuf(buf), pktInfo = pktInfo.get()] {\n")
new_end = ("            ep->HandleDataReceived(std::move(handle), pktInfo);\n        });\n"
           "    chip::DeviceLayer::ChipDeviceEvent m2sEvent{ .Type = chip::DeviceLayer::DeviceEventType::kChipLambdaEvent,\n"
           "                                                 .LambdaEvent = std::move(m2sBridge) };\n"
           "    CHIP_ERROR err = chip::DeviceLayer::PlatformMgr().PostEvent(&m2sEvent);\n")
s = s.replace(inc, inc + "#include <platform/CHIPDeviceLayer.h>  // nogncheck\n#include <lib/support/LambdaBridge.h>\n")
s = s.replace(old_call, new_call).replace(old_end, new_end)
open(path, "w").write(s)
os.utime(path, (1700000000, 1700000000))
print("łatka UDP zastosowana")
