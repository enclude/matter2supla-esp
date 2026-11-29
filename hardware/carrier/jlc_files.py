# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Z carrier.net i jlcpcb/pos.csv robi pliki BOM i CPL w formacie JLCPCB (tylko elementy SMD z numerem LCSC)."""
import csv, re, collections
txt = open("carrier.net", encoding="utf-8").read()
parts = {}
for m in re.finditer(r'\(comp \(ref "([^"]+)"\)\s*\(value "([^"]*)"\)\s*\(footprint "([^"]+)"\)[\s\S]*?(?=\(comp \(ref|\(libparts)', txt):
    lcsc = re.search(r'\(field \(name "LCSC"\) "?([^")]*)"?\)', m.group(0))
    parts[m.group(1)] = (m.group(2), m.group(3).split(":")[1], lcsc.group(1) if lcsc else "")
groups = collections.OrderedDict()
for ref, (val, fp, lcsc) in sorted(parts.items(), key=lambda kv: (re.sub(r"\d+", "", kv[0]), int(re.sub(r"\D", "", kv[0]) or 0))):
    if not lcsc: continue
    groups.setdefault((val, fp, lcsc), []).append(ref)
with open("jlcpcb/bom.csv", "w", newline="", encoding="utf-8") as f:
    w = csv.writer(f)
    w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
    for (val, fp, lcsc), refs in groups.items(): w.writerow([val, ",".join(refs), fp, lcsc])
smd = {r for (_, _, _), refs in groups.items() for r in refs}
with open("jlcpcb/pos.csv", encoding="utf-8") as f, open("jlcpcb/cpl.csv", "w", newline="", encoding="utf-8") as g:
    rd = csv.DictReader(f); w = csv.writer(g)
    w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
    for r in rd:
        if r["Ref"] in smd:
            w.writerow([r["Ref"], r["PosX"] + "mm", r["PosY"] + "mm", "Top" if r["Side"] == "top" else "Bottom", r["Rot"]])
print("BOM:", len(groups), "pozycji;", "CPL:", len(smd), "elementów")
