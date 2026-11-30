#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Generuje schemat, PCB i komplet plików dla JLCPCB (Gerber, wiertła, BOM, CPL) w obrazie kicad/kicad. Uruchamiane z katalogu hardware/carrier.
set -euo pipefail
cd "$(dirname "$0")"
IMAGE="${KICAD_IMAGE:-kicad/kicad:9.0}"
docker run --rm -v "$PWD":/w -w /w "$IMAGE" bash -euo pipefail -c '
  python3 gen_sch.py carrier.kicad_sch
  kicad-cli sch erc --severity-all --exit-code-violations --format report -o erc.txt carrier.kicad_sch
  kicad-cli sch export netlist --format kicadsexpr -o carrier.net carrier.kicad_sch
  python3 gen_pcb.py
  python3 fill_zones.py carrier.kicad_pcb
  kicad-cli pcb drc --schematic-parity --severity-all --format report -o drc.txt carrier.kicad_pcb
  rm -rf jlcpcb && mkdir -p jlcpcb/gerber
  kicad-cli pcb export gerbers --board-plot-params -o jlcpcb/gerber/ carrier.kicad_pcb
  kicad-cli pcb export drill --format excellon --drill-origin absolute --excellon-units mm --generate-map --map-format gerberx2 -o jlcpcb/gerber/ carrier.kicad_pcb
  kicad-cli pcb export pos --format csv --units mm --side front --use-drill-file-origin -o jlcpcb/pos.csv carrier.kicad_pcb || kicad-cli pcb export pos --format csv --units mm --side front -o jlcpcb/pos.csv carrier.kicad_pcb
  kicad-cli sch export pdf -o carrier-schemat.pdf carrier.kicad_sch
  kicad-cli pcb export pdf --layers F.Cu,B.Cu,F.SilkS,B.SilkS,Edge.Cuts -o carrier-pcb.pdf carrier.kicad_pcb
  python3 jlc_files.py
  cd jlcpcb/gerber && zip -q ../carrier-gerber.zip *
'
echo "Gotowe: $PWD/jlcpcb (carrier-gerber.zip, bom.csv, cpl.csv)"
