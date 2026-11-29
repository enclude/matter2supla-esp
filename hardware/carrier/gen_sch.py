# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Generuje schemat KiCad (carrier.kicad_sch) z design.py, używając symboli z biblioteki KiCada. Uruchamiane w obrazie kicad/kicad."""
import re, sys, uuid, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from design import COMPONENTS

SYM_DIR = os.environ.get("KICAD_SYMBOLS", "/usr/share/kicad/symbols")
OUT = sys.argv[1] if len(sys.argv) > 1 else "carrier.kicad_sch"
ROOT = str(uuid.uuid5(uuid.NAMESPACE_DNS, "matter2supla-carrier"))
def uid(tag): return str(uuid.uuid5(uuid.NAMESPACE_DNS, "m2s-carrier/" + tag))
_cache = {}
def lib_block(libid):
    if libid in _cache: return _cache[libid]
    lib, name = libid.split(":")
    s = open(f"{SYM_DIR}/{lib}.kicad_sym", encoding="utf-8").read()
    i = s.index(f'(symbol "{name}"')
    d = 0; j = i
    while True:
        if s[j] == "(": d += 1
        elif s[j] == ")":
            d -= 1
            if d == 0: break
        j += 1
    blk = s[i:j + 1]
    assert "(extends" not in blk, libid
    pins = []
    for m in re.finditer(r'\(pin (\w+) (\w+)\s*\(at ([-\d.]+) ([-\d.]+) ([-\d.]+)\)\s*\(length ([-\d.]+)\)[\s\S]*?\(name "([^"]*)"[\s\S]*?\(number "([^"]*)"', blk):
        pins.append(dict(number=m.group(8), name=m.group(7), x=float(m.group(3)), y=float(m.group(4)), ang=float(m.group(5))))
    out = blk.replace(f'(symbol "{name}"', f'(symbol "{libid}"', 1)
    _cache[libid] = (out, pins)
    return _cache[libid]

def fmt(v): return ("%.4f" % v).rstrip("0").rstrip(".")
def eff(size=1.27, hide=False, just=None):
    j = f" (justify {just})" if just else ""
    return f"(effects (font (size {size} {size})){j}{' (hide yes)' if hide else ''})"

body = []
used_libs = {}
n_pwr = [0]
def place_power(name, x, y):
    n_pwr[0] += 1
    libid = f"power:{name}"
    used_libs[libid] = lib_block(libid)[0]
    ref = f"#PWR{n_pwr[0]:02d}"
    body.append(f'''(symbol (lib_id "{libid}") (at {fmt(x)} {fmt(y)} 0) (unit 1) (exclude_from_sim no) (in_bom no) (on_board no) (dnp no) (uuid "{uid('pwr'+str(n_pwr[0]))}")
  (property "Reference" "{ref}" (at {fmt(x)} {fmt(y-3)} 0) {eff(hide=True)})
  (property "Value" "{name}" (at {fmt(x)} {fmt(y+3.5)} 0) {eff()})
  (property "Footprint" "" (at {fmt(x)} {fmt(y)} 0) {eff(hide=True)})
  (property "Datasheet" "" (at {fmt(x)} {fmt(y)} 0) {eff(hide=True)})
  (pin "1" (uuid "{uid('pwrpin'+str(n_pwr[0]))}"))
  (instances (project "carrier" (path "/{ROOT}" (reference "{ref}") (unit 1)))))''')

def place_flag(name, x, y):
    # PWR_FLAG dołączony do sieci zasilania (dla ERC): symbol leży na końcu krótkiego odcinka
    place_power("PWR_FLAG", x, y)
    n_pwr[0] += 0

nl = [0]
def label(net, x, y, ang):
    nl[0] += 1
    just = {0: "left bottom", 180: "right bottom", 90: "left bottom", 270: "right bottom"}[ang]
    body.append(f'(label "{net}" (at {fmt(x)} {fmt(y)} {ang}) {eff(just=just)} (uuid "{uid("lbl"+str(nl[0]))}"))')
def nc(x, y):
    nl[0] += 1
    body.append(f'(no_connect (at {fmt(x)} {fmt(y)}) (uuid "{uid("nc"+str(nl[0]))}"))')
def wire(x1, y1, x2, y2):
    nl[0] += 1
    body.append(f'(wire (pts (xy {fmt(x1)} {fmt(y1)}) (xy {fmt(x2)} {fmt(y2)})) (stroke (width 0) (type default)) (uuid "{uid("w"+str(nl[0]))}"))')

for ref, libid, value, fp, lcsc, (cx, cy), nets in COMPONENTS:
    cx = round(cx / 2.54) * 2.54; cy = round(cy / 2.54) * 2.54
    blk, pins = lib_block(libid)
    used_libs[libid] = blk
    lines = [f'(symbol (lib_id "{libid}") (at {fmt(cx)} {fmt(cy)} 0) (unit 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no) (uuid "{uid("sym"+ref)}")',
             f'  (property "Reference" "{ref}" (at {fmt(cx+5)} {fmt(cy-6)} 0) {eff(just="left")})',
             f'  (property "Value" "{value}" (at {fmt(cx+5)} {fmt(cy-3.5)} 0) {eff(just="left")})',
             f'  (property "Footprint" "{fp}" (at {fmt(cx)} {fmt(cy)} 0) {eff(hide=True)})',
             f'  (property "Datasheet" "" (at {fmt(cx)} {fmt(cy)} 0) {eff(hide=True)})',
             f'  (property "LCSC" "{lcsc}" (at {fmt(cx)} {fmt(cy)} 0) {eff(hide=True)})']
    seen = set()
    for p in pins:
        if p["number"] in seen: continue
        seen.add(p["number"])
        lines.append(f'  (pin "{p["number"]}" (uuid "{uid("pin"+ref+p["number"])}"))')
    lines.append(f'  (instances (project "carrier" (path "/{ROOT}" (reference "{ref}") (unit 1)))))')
    body.append("\n".join(lines))
    for p in pins:
        key = p["number"]
        net = nets.get(int(key)) if key.isdigit() else nets.get(key)
        if net is None and key.isdigit(): net = nets.get(key)
        if net is None:
            net = nets.get(p["name"])   # np. diody: "A" / "K"
        x = cx + p["x"]; y = cy - p["y"]
        out_ang = (p["ang"] + 180) % 360   # kierunek "na zewnątrz" symbolu
        if net is None:
            # piny niepodłączone: NC (tylko raz na pozycję, dla pinów ułożonych w stos)
            if not any(q is not p and q["x"] == p["x"] and q["y"] == p["y"] and (q["number"] in nets or q["name"] in nets) for q in pins):
                nc(x, y)
            continue
        if net in ("GND", "+5V"):
            # odcinek 2.54 mm w kierunku "na zewnątrz", na końcu symbol zasilania
            dx, dy = {0: (2.54, 0), 180: (-2.54, 0), 90: (0, -2.54), 270: (0, 2.54)}[int(out_ang)]
            wire(x, y, x + dx, y + dy)
            place_power(net, x + dx, y + dy)
        else:
            dx, dy = {0: (2.54, 0), 180: (-2.54, 0), 90: (0, -2.54), 270: (0, 2.54)}[int(out_ang)]
            wire(x, y, x + dx, y + dy)
            label(net, x + dx, y + dy, int(out_ang))

# PWR_FLAG na sieciach zasilania (jeden na sieć) przez etykiety
place_power("GND", 20.32, 200.66); place_power("PWR_FLAG", 20.32, 190.5); wire(20.32, 190.5, 20.32, 200.66)
place_power("+5V", 40.64, 190.5); place_power("PWR_FLAG", 40.64, 180.34); wire(40.64, 180.34, 40.64, 190.5)

text = f'''(kicad_sch (version 20250114) (generator "eeschema") (generator_version "9.0")
  (uuid "{ROOT}") (paper "A3")
  (title_block (title "Matter2Supla - nośnik ESP32-S3 + ESP32-C5") (company "Zjawa.IT") (comment 1 "GPL-2.0-or-later")
    (comment 2 "S3 GPIO17/18 <-> C5 GPIO11/12 (UART0, 460800), S3 GPIO4 -> C5 RST, S3 GPIO5 -> C5 GPIO28 (BOOT)"))
  (lib_symbols
{chr(10).join(used_libs.values())}
  )
{chr(10).join(body)}
  (sheet_instances (path "/" (page "1")))
)
'''
open(OUT, "w", encoding="utf-8").write(text)
print("zapisano", OUT, len(COMPONENTS), "elementów")
