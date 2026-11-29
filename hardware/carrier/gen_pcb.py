# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Układ PCB nośnika (carrier.kicad_pcb) z netlisty carrier.net. Uruchamiane w obrazie kicad/kicad (python pcbnew)."""
import re, sys, os
import pcbnew
from pcbnew import VECTOR2I, FromMM

NET = "carrier.net"; OUT = "carrier.kicad_pcb"
FPDIR = "/usr/share/kicad/footprints"

# ---- geometria (mm, y rośnie w dół; antena devkitów u góry, USB u dołu) ----
W, H = 69.5, 80.0
Y1 = 10.0                       # y pinu 1 listew
XL1, XR1 = 5.0, 5.0 + 22.86     # ESP32-S3: lewa (J1) i prawa (J3) listwa
XL2, XR2 = 41.5, 41.5 + 22.86   # ESP32-C5
PITCH = 2.54
def pin_y(n): return Y1 + PITCH * (n - 1)
USB_X = 33.9
TRUNK_X = 37.0

def mm(v): return FromMM(v)
def P(x, y): return VECTOR2I(mm(x), mm(y))

# ---- netlista ----
txt = open(NET, encoding="utf-8").read()
comps = {}
for m in re.finditer(r'\(comp \(ref "([^"]+)"\)\s*\(value "([^"]*)"\)\s*\(footprint "([^"]+)"\)[\s\S]*?(?=\(comp \(ref|\(libparts)', txt):
    blk = m.group(0)
    lcsc = re.search(r'\(field \(name "LCSC"\) "?([^")]*)"?\)', blk)
    comps[m.group(1)] = dict(value=m.group(2), fp=m.group(3), lcsc=lcsc.group(1) if lcsc else "")
nets = {}
for m in re.finditer(r'\(net \(code "?\d+"?\) \(name "([^"]+)"\)[\s\S]*?(?=\(net \(code|\Z)', txt):
    name = m.group(1)
    nets[name] = re.findall(r'\(node \(ref "([^"]+)"\) \(pin "([^"]+)"\)', m.group(0))

board = pcbnew.CreateEmptyBoard()
ds = board.GetDesignSettings()
ds.m_TrackMinWidth = mm(0.15); ds.m_MinClearance = mm(0.15) if hasattr(ds, "m_MinClearance") else 0
ds.m_ViasMinSize = mm(0.55); ds.m_ViasMinDrill = mm(0.3)
ds.m_CopperEdgeClearance = mm(0.3)
nc = ds.m_NetSettings.GetDefaultNetclass()
nc.SetClearance(mm(0.2)); nc.SetTrackWidth(mm(0.3)); nc.SetViaDiameter(mm(0.6)); nc.SetViaDrill(mm(0.3))

netitems = {}
for name in nets:
    it = pcbnew.NETINFO_ITEM(board, name); board.Add(it); netitems[name] = it
def NI(name): return netitems[name] if name in netitems else netitems["/" + name]

# ---- footprinty ----
fps = {}
def load(ref):
    lib, name = comps[ref]["fp"].split(":")
    fp = pcbnew.FootprintLoad(f"{FPDIR}/{lib}.pretty", name)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    fp.SetReference(ref); fp.SetValue(comps[ref]["value"])
    board.Add(fp); fps[ref] = fp
    return fp
def place(ref, x, y, rot=0):
    fp = fps.get(ref) or load(ref)
    fp.SetPosition(P(x, y)); fp.SetOrientationDegrees(rot)
    return fp

place("SK1", XL1, Y1); place("SK2", XR1, Y1); place("SK3", XL2, Y1); place("SK4", XR2, Y1)
USB_EDGE = H
place("J1", USB_X, USB_EDGE - 3.65)
# blok zasilania w pasie między devkitami (kolumna szyny +5V x = TRUNK_X)
place("R1", 32.65, 68.9, 90)      # CC1
place("R2", 35.2, 68.9, 90)       # CC2
place("C1", 34.9, 66.3, 180)
place("C2", 35.0, 62.4, 180)
place("D3", 33.3, 58.8, 180)      # VIN -> +5V  (K po prawej)
place("J2", 31.5, 62.4, 0)
place("D1", 33.3, 51.91, 0)       # +5V -> 5V_S3 (K po lewej)
place("R7", 34.5, 55.6, 180); place("D4", 31.3, 55.6, 0)
place("D2", TRUNK_X, 45.0, 270)
# rezystory szeregowe: wiersze na wysokości szczelin między pinami (y = środek między pinami)
ROWS = {"R5": pin_y(4) + 1.27, "R6": pin_y(5) + 1.27, "R4": pin_y(10) + 1.27, "R3": pin_y(11) + 1.27}
for r, y in ROWS.items(): place(r, 33.9, y, 180 if r == "R4" else 0)

# otwory montażowe M3
def hole(x, y):
    h = pcbnew.PCB_SHAPE(board)  # tylko otwór: footprint MountingHole
    return None
mh = pcbnew.FootprintLoad(f"{FPDIR}/MountingHole.pretty", "MountingHole_3.2mm_M3")
for i, (x, y) in enumerate([(33.9, 3.5), (2.4, H - 2.4), (W - 2.4, H - 2.4)]):
    f = pcbnew.FootprintLoad(f"{FPDIR}/MountingHole.pretty", "MountingHole_3.2mm_M3")
    f.SetReference(f"H{i+1}"); f.SetPosition(P(x, y)); f.Reference().SetVisible(False); board.Add(f)

# ---- przypisanie sieci do padów ----
for name, nodes in nets.items():
    for ref, pin in nodes:
        for pad in fps[ref].Pads():
            if pad.GetNumber() == pin: pad.SetNet(NI(name))

for p in fps["J1"].Pads():   # piny GND i obudowa USB-C: pełne połączenie ze strefą (bez ograniczania szprychami)
    if p.GetNetname() == "GND": p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
def pad(ref, pin, idx=0):
    ps = [p for p in fps[ref].Pads() if p.GetNumber() == pin]
    return ps[idx]
def pp(ref, pin, idx=0):
    p = pad(ref, pin, idx).GetPosition(); return (pcbnew.ToMM(p.x), pcbnew.ToMM(p.y))

# ---- ścieżki i przelotki ----
def track(net, layer, pts, w=0.3):
    for a, b in zip(pts, pts[1:]):
        if abs(a[0] - b[0]) < 1e-6 and abs(a[1] - b[1]) < 1e-6: continue
        t = pcbnew.PCB_TRACK(board); t.SetStart(P(*a)); t.SetEnd(P(*b)); t.SetWidth(mm(w))
        t.SetLayer(layer); t.SetNet(NI(net)); board.Add(t)
def via(net, x, y, d=0.6, dr=0.3):
    v = pcbnew.PCB_VIA(board); v.SetPosition(P(x, y)); v.SetWidth(mm(d)); v.SetDrill(mm(dr))
    v.SetNet(NI(net)); v.SetViaType(pcbnew.VIATYPE_THROUGH); board.Add(v)
F, B = pcbnew.F_Cu, pcbnew.B_Cu

# diagnostyka pozycji padów (do ręcznej weryfikacji)
if os.environ.get("M2S_DEBUG"):
    for r in ("J1", "R1", "R2", "C1", "C2", "D1", "D2", "D3", "D4", "R7", "R3", "J2"):
        print(r, [(p.GetNumber(), round(pcbnew.ToMM(p.GetPosition().x), 2), round(pcbnew.ToMM(p.GetPosition().y), 2)) for p in fps[r].Pads()])
    sys.exit(0)

exec(open("route.py", encoding="utf-8").read())

# ---- obrys płytki z wycięciami pod anteny (S3 i C5) ----
def line(a, b, layer=pcbnew.Edge_Cuts, w=0.1):
    s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetStart(P(*a)); s.SetEnd(P(*b))
    s.SetLayer(layer); s.SetWidth(mm(w)); board.Add(s)
outline = [(0, 0), (7, 0), (7, 16), (26, 16), (26, 0), (XL2 + 1.5, 0), (XL2 + 1.5, 8), (XR2 - 1.5, 8), (XR2 - 1.5, 0), (W, 0), (W, H), (0, H)]
for a, b in zip(outline, outline[1:] + outline[:1]): line(a, b)

# ---- strefy GND (obie warstwy) ----
def zone(layer):
    z = pcbnew.ZONE(board); z.SetLayer(layer); z.SetNet(NI("GND"))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetMinThickness(mm(0.2))
    z.SetThermalReliefGap(mm(0.3)); z.SetThermalReliefSpokeWidth(mm(0.4))
    z.SetLocalClearance(mm(0.25))
    ol = z.Outline(); ol.NewOutline()
    for (x, y) in [(0.4, 0.4), (6.6, 0.4), (6.6, 15.6), (26.4, 15.6), (26.4, 0.4), (XL2 + 1.1, 0.4), (XL2 + 1.1, 7.6), (XR2 - 1.1, 7.6), (XR2 - 1.1, 0.4), (W - 0.4, 0.4), (W - 0.4, H - 0.4), (0.4, H - 0.4)]:
        ol.Append(mm(x), mm(y))
    board.Add(z)
zone(F); zone(B)

# ---- opisy na jedwabiu ----
for ref, fp in fps.items():
    fp.Reference().SetTextSize(VECTOR2I(mm(0.8), mm(0.8))); fp.Reference().SetTextThickness(mm(0.12))
    fp.Value().SetVisible(False)
def text(s, x, y, size=0.9, layer=pcbnew.F_SilkS, rot=0, just=None):
    t = pcbnew.PCB_TEXT(board); t.SetText(s); t.SetPosition(P(x, y)); t.SetLayer(layer)
    t.SetTextSize(VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(size * 0.15)); t.SetTextAngleDegrees(rot)
    if layer == pcbnew.B_SilkS: t.SetMirrored(True)
    if just == "L": t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
    elif just == "R": t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_RIGHT)
    board.Add(t)
S3_J1 = ["3V3", "3V3", "RST", "4", "5", "6", "7", "15", "16", "17", "18", "8", "3", "46", "9", "10", "11", "12", "13", "14", "5V", "G"]
S3_J3 = ["G", "TX", "RX", "1", "2", "42", "41", "40", "39", "38", "37", "36", "35", "0", "45", "48", "47", "21", "20", "19", "G", "G"]
C5_J1 = ["3V3", "RST", "2", "3", "0", "1", "6", "7", "8", "9", "10", "26", "25", "5V", "G", "NC"]
C5_J3 = ["G", "TX", "RX", "24", "23", "NC/15", "27", "4", "5", "NC", "28", "G", "14", "13", "G", "NC"]
for names, x, side in ((S3_J1, XL1, "L"), (S3_J3, XR1, "R"), (C5_J1, XL2, "L"), (C5_J3, XR2, "R")):
    for i, n in enumerate(names):
        if names is S3_J1 or names is S3_J3:
            if i < 3: continue   # pod anteną S3 jest wycięcie w płytce
        if side == "L": text(n, x + 1.3, pin_y(i + 1), 0.8, just="L")
        else: text(n, x - 1.3, pin_y(i + 1), 0.8, just="R")
text("ESP32-S3-DevKitC-1", (XL1 + XR1) / 2, pin_y(22) + 6.0, 1.1)
text("ESP32-C5-DevKitC-1", (XL2 + XR2) / 2, pin_y(16) + 8.0, 1.1)
text("^ ANTENA (u gory)", (XL1 + XR1) / 2, pin_y(22) + 8.6, 0.8)
text("USB v (na dol)", (XL1 + XR1) / 2, pin_y(22) + 3.5, 0.9)
text("USB v (na dol)", (XL2 + XR2) / 2, pin_y(16) + 5.0, 0.9)
text("Matter2Supla carrier v1  GPL-2.0-or-later  Zjawa.IT", 34.0, H - 0.8, 0.8, layer=pcbnew.B_SilkS)
text("S3 GPIO17/18 <-> C5 GPIO11/12 UART0", 34.0, H - 1.7, 0.8, layer=pcbnew.B_SilkS)
text("S3 IO4->C5 RST  IO5->C5 BOOT(IO28)", 34.0, H - 2.7, 0.8, layer=pcbnew.B_SilkS)
text("5V IN", 32.4, 62.0, 0.8, just="L"); text("GND", 32.4, 64.5, 0.8, just="L")
text("USB-C 5V", USB_X, H - 1.0 - 11.0, 0.8)

# wypełnienie stref robi kicad-cli pcb drc --refill-zones --save-board
board.Save(OUT)
print("zapisano", OUT)
