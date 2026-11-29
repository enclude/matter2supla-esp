# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Układ PCB wariantu minimalnego (minimal.kicad_pcb) z netlisty minimal.net. Uruchamiane w obrazie kicad/kicad (python pcbnew)."""
import re
import pcbnew
from pcbnew import VECTOR2I, FromMM

NET = "minimal.net"; OUT = "minimal.kicad_pcb"
FPDIR = "/usr/share/kicad/footprints"
Y1 = 10.0                        # y pinu 1 listew (antena u góry, USB devkitów u dołu)
PITCH = 2.54
XL1, XR1 = 5.0, 5.0 + 22.86      # ESP32-S3: lewa (J1) i prawa (J3) listwa
XL2 = XR1 + 4.5                  # ESP32-C5: odstęp między devkitami ok. 2 mm
XR2 = XL2 + 22.86
W, H = XR2 + 5.0, 68.5
def pin_y(n): return Y1 + PITCH * (n - 1)
def mm(v): return FromMM(v)
def P(x, y): return VECTOR2I(mm(x), mm(y))

txt = open(NET, encoding="utf-8").read()
vals = dict(re.findall(r'\(comp \(ref "([^"]+)"\)\s*\(value "([^"]*)"\)', txt))
nets = {}
for m in re.finditer(r'\(net \(code "?\d+"?\) \(name "([^"]+)"\)[\s\S]*?(?=\(net \(code|\Z)', txt):
    nets[m.group(1)] = re.findall(r'\(node \(ref "([^"]+)"\) \(pin "([^"]+)"\)', m.group(0))

board = pcbnew.CreateEmptyBoard()
ds = board.GetDesignSettings()
ds.m_TrackMinWidth = mm(0.15); ds.m_ViasMinSize = mm(0.55); ds.m_ViasMinDrill = mm(0.3); ds.m_CopperEdgeClearance = mm(0.3)
nc = ds.m_NetSettings.GetDefaultNetclass()
nc.SetClearance(mm(0.2)); nc.SetTrackWidth(mm(0.3)); nc.SetViaDiameter(mm(0.6)); nc.SetViaDrill(mm(0.3))
netitems = {}
for name in nets:
    it = pcbnew.NETINFO_ITEM(board, name); board.Add(it); netitems[name] = it
def NI(name): return netitems[name] if name in netitems else netitems["/" + name]

fps = {}
def socket(ref, lib_name, x, y):
    fp = pcbnew.FootprintLoad(f"{FPDIR}/Connector_PinSocket_2.54mm.pretty", lib_name)
    fp.SetFPID(pcbnew.LIB_ID("Connector_PinSocket_2.54mm", lib_name))
    fp.SetReference(ref); fp.SetValue(vals.get(ref, ref)); fp.SetPosition(P(x, y)); board.Add(fp); fps[ref] = fp
    fp.Reference().SetTextSize(VECTOR2I(mm(0.8), mm(0.8))); fp.Value().SetVisible(False)
socket("SK1", "PinSocket_1x22_P2.54mm_Vertical", XL1, Y1); socket("SK2", "PinSocket_1x22_P2.54mm_Vertical", XR1, Y1)
socket("SK3", "PinSocket_1x16_P2.54mm_Vertical", XL2, Y1); socket("SK4", "PinSocket_1x16_P2.54mm_Vertical", XR2, Y1)
for i, (x, y) in enumerate([(2.4, H - 2.4), (W - 2.4, H - 2.4)]):
    f = pcbnew.FootprintLoad(f"{FPDIR}/MountingHole.pretty", "MountingHole_3.2mm_M3")
    f.SetReference(f"H{i+1}"); f.SetPosition(P(x, y)); f.Reference().SetVisible(False); board.Add(f)
for name, nodes in nets.items():
    for ref, pin in nodes:
        for pad in fps[ref].Pads():
            if pad.GetNumber() == pin: pad.SetNet(NI(name))

def pp(ref, pin):
    p = [q for q in fps[ref].Pads() if q.GetNumber() == pin][0].GetPosition(); return (pcbnew.ToMM(p.x), pcbnew.ToMM(p.y))
F, B = pcbnew.F_Cu, pcbnew.B_Cu
def track(net, layer, pts, w=0.3):
    for a, b in zip(pts, pts[1:]):
        if abs(a[0] - b[0]) < 1e-6 and abs(a[1] - b[1]) < 1e-6: continue
        t = pcbnew.PCB_TRACK(board); t.SetStart(P(*a)); t.SetEnd(P(*b)); t.SetWidth(mm(w)); t.SetLayer(layer); t.SetNet(NI(net)); board.Add(t)
def via(net, x, y):
    v = pcbnew.PCB_VIA(board); v.SetPosition(P(x, y)); v.SetWidth(mm(0.6)); v.SetDrill(mm(0.3)); v.SetNet(NI(net))
    v.SetViaType(pcbnew.VIATYPE_THROUGH); board.Add(v)

# ---- trasy ----
XS = (XR1 + XL2) / 2                         # środek pasa między devkitami
GAP = 1.27                                   # szczelina między sąsiednimi padami: ścieżki przechodzą między nimi
# 5V (F.Cu, 0.4 mm - szerzej nie mieści się w szczelinie między padami): S3 J1.21 -> przez wnętrze S3 -> szczelina w prawej listwie S3 -> pas -> C5 J1.14
y5 = pin_y(17) + GAP                         # między pinami 17 i 18
track("5V", F, [pp("SK1", "21"), (8.0, pin_y(21)), (8.0, y5), (XS, y5), (XS, pin_y(14)), pp("SK3", "14")], 0.4)
# RST: S3 IO4 (J1.4) -> C5 RST (J1.2), B.Cu
yr = pin_y(4) + GAP
track("C5_RST", B, [pp("SK1", "4"), (10.0, pin_y(4)), (10.0, yr), (XS, yr), (XS, pin_y(2)), pp("SK3", "2")], 0.25)
# BOOT: S3 IO5 (J1.5) -> C5 GPIO28 (J3.11): B.Cu do przelotki we wnętrzu C5, dalej F.Cu
yb = pin_y(5) + GAP; xb = XL2 + 5.0
track("C5_BOOT_IO28", B, [pp("SK1", "5"), (10.0, pin_y(5)), (10.0, yb), (xb, yb)], 0.25); via("C5_BOOT_IO28", xb, yb)
track("C5_BOOT_IO28", F, [(xb, yb), (xb, pin_y(11)), pp("SK4", "11")], 0.25)
# UART: C5 TX (J3.2) -> S3 RX (J1.10) oraz S3 TX (J1.11) -> C5 RX (J3.3), B.Cu, pasy pionowe we wnętrzu C5
yt = pin_y(10) + GAP; xt = XR2 - 8.86
track("UART_C5_TX_S3_RX", B, [pp("SK1", "10"), (10.0, pin_y(10)), (10.0, yt), (xt, yt), (xt, pin_y(2)), pp("SK4", "2")], 0.25)
yx = pin_y(11) + GAP; xx = XR2 - 6.86
track("UART_S3_TX_C5_RX", B, [pp("SK1", "11"), (10.0, pin_y(11)), (10.0, yx), (xx, yx), (xx, pin_y(3)), pp("SK4", "3")], 0.25)
for (x, y) in [(16, 45), (16, 28), (16, 56), (XL2 + 12, 45), (XL2 + 12, 60), (XL2 + 12, 28), (XS, 30), (XS, 8)]:
    via("GND", x, y)

# ---- obrys z wycięciami pod anteny ----
def seg(a, b):
    s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetStart(P(*a)); s.SetEnd(P(*b)); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1)); board.Add(s)
outline = [(0, 0), (7, 0), (7, 16), (26, 16), (26, 0), (XL2 + 1.5, 0), (XL2 + 1.5, 8), (XR2 - 1.5, 8), (XR2 - 1.5, 0), (W, 0), (W, H), (0, H)]
for a, b in zip(outline, outline[1:] + outline[:1]): seg(a, b)
def zone(layer):
    z = pcbnew.ZONE(board); z.SetLayer(layer); z.SetNet(NI("GND"))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetMinThickness(mm(0.2)); z.SetThermalReliefGap(mm(0.3)); z.SetThermalReliefSpokeWidth(mm(0.4)); z.SetLocalClearance(mm(0.25))
    ol = z.Outline(); ol.NewOutline()
    for (x, y) in [(0.4, 0.4), (6.6, 0.4), (6.6, 15.6), (26.4, 15.6), (26.4, 0.4), (XL2 + 1.1, 0.4), (XL2 + 1.1, 7.6), (XR2 - 1.1, 7.6), (XR2 - 1.1, 0.4), (W - 0.4, 0.4), (W - 0.4, H - 0.4), (0.4, H - 0.4)]:
        ol.Append(mm(x), mm(y))
    board.Add(z)
zone(F); zone(B)

# ---- opisy na jedwabiu ----
def text(s, x, y, size=0.8, layer=pcbnew.F_SilkS, just=None):
    t = pcbnew.PCB_TEXT(board); t.SetText(s); t.SetPosition(P(x, y)); t.SetLayer(layer)
    t.SetTextSize(VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(size * 0.15))
    if layer == pcbnew.B_SilkS: t.SetMirrored(True)
    if just == "L": t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
    elif just == "R": t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_RIGHT)
    board.Add(t)
S3_J1 = ["3V3", "3V3", "RST", "4", "5", "6", "7", "15", "16", "17", "18", "8", "3", "46", "9", "10", "11", "12", "13", "14", "5V", "G"]
S3_J3 = ["G", "TX", "RX", "1", "2", "42", "41", "40", "39", "38", "37", "36", "35", "0", "45", "48", "47", "21", "20", "19", "G", "G"]
C5_J1 = ["3V3", "RST", "2", "3", "0", "1", "6", "7", "8", "9", "10", "26", "25", "5V", "G", "NC"]
C5_J3 = ["G", "TX", "RX", "24", "23", "NC/15", "27", "4", "5", "NC", "28", "G", "14", "13", "G", "NC"]
for names, x, side, skip in ((S3_J1, XL1, "L", 3), (S3_J3, XR1, "R", 3), (C5_J1, XL2, "L", 0), (C5_J3, XR2, "R", 0)):
    for i, n in enumerate(names):
        if i < skip: continue        # piny 1-3 S3 są pod wycięciem na antenę
        if side == "L": text(n, x + 1.3, pin_y(i + 1), 0.8, just="L")
        else: text(n, x - 1.3, pin_y(i + 1), 0.8, just="R")
text("ESP32-S3-DevKitC-1", (XL1 + XR1) / 2, pin_y(22) + 1.8, 1.0)
text("ESP32-C5-DevKitC-1", (XL2 + XR2) / 2, pin_y(16) + 5.0, 1.0)
text("USB v (na dol)", (XL1 + XR1) / 2, pin_y(22) + 3.0, 0.8)
text("USB v (na dol)", (XL2 + XR2) / 2, pin_y(16) + 6.8, 0.8)
text("Matter2Supla minimal  GPL-2.0-or-later  Zjawa.IT", W / 2, H - 1.0, 0.8, layer=pcbnew.B_SilkS)
text("S3 IO17/18<->C5 IO11/12  S3 IO4->C5 RST  S3 IO5->C5 BOOT", W / 2, H - 2.0, 0.7, layer=pcbnew.B_SilkS)

# ---- warstwa pomocnicza (Dwgs.User, nie jest produkowana): obrysy devkitów i miarka do sprawdzenia skali wydruku ----
def dseg(a, b, w=0.15):
    s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetStart(P(*a)); s.SetEnd(P(*b)); s.SetLayer(pcbnew.Dwgs_User); s.SetWidth(mm(w)); board.Add(s)
def drect(x0, y0, x1, y1):
    for a, b in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))): dseg(a, b)
# ESP32-S3-DevKitC-1: 25,4 x 62,9 mm, pin 1 ok. 3,2 mm od górnej krawędzi (rysunek wymiarowy Espressif)
drect(XL1 - 1.27, Y1 - 3.2, XR1 + 1.27, Y1 - 3.2 + 62.865)
# ESP32-C5-DevKitC-1: 25,4 x 60,1 mm, pin 1 ok. 8 mm od górnej krawędzi (szacunek z rysunku rozmieszczenia pinów; USB wystaje poniżej)
drect(XL2 - 1.27, Y1 - 8.0, XR2 + 1.27, Y1 - 8.0 + 60.1)
text("obrys S3 (przyblizony)", (XL1 + XR1) / 2, Y1 - 3.2 + 62.865 - 1.2, 0.8, layer=pcbnew.Dwgs_User)
text("obrys C5 (przyblizony)", (XL2 + XR2) / 2, Y1 - 8.0 + 60.1 - 1.2, 0.8, layer=pcbnew.Dwgs_User)
# miarka 100 mm pod płytką: sprawdź linijką, czy wydruk ma skalę 100%
yb = H + 8.0
dseg((0, yb), (100, yb), 0.2)
for k in range(0, 101, 10):
    dseg((k, yb - 1.5), (k, yb + 1.5), 0.2)
    text(str(k), k, yb + 3.2, 0.9, layer=pcbnew.Dwgs_User)
text("SZABLON DO SPRAWDZENIA PINOUTU: drukuj w skali 100% (bez dopasowania do strony), miarka ma miec 100 mm", 0, yb + 7.0, 1.0, layer=pcbnew.Dwgs_User, just="L")
text("Przyloz devkity do wydruku: piny maja trafic w otwory, nazwy pinow obok otworow musza sie zgadzac z opisem na plytkach", 0, yb + 9.5, 1.0, layer=pcbnew.Dwgs_User, just="L")
board.Save(OUT)
print("zapisano", OUT)
