#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Wariant minimalny: schemat, PCB i Gerbery (bez montażu - tylko gniazda lutowane ręcznie). Uruchamiane z hardware/minimal.
set -euo pipefail
cd "$(dirname "$0")"
IMAGE="${KICAD_IMAGE:-kicad/kicad:9.0}"
docker run --rm -v "$PWD":/w -w /w "$IMAGE" bash -euo pipefail -c '
  python3 gen_sch.py minimal.kicad_sch
  kicad-cli sch erc --severity-all --exit-code-violations --format report -o erc.txt minimal.kicad_sch
  kicad-cli sch export netlist --format kicadsexpr -o minimal.net minimal.kicad_sch
  python3 gen_pcb.py
  python3 fill_zones.py minimal.kicad_pcb
  kicad-cli pcb drc --schematic-parity --severity-all --format report -o drc.txt minimal.kicad_pcb
  rm -rf jlcpcb && mkdir -p jlcpcb/gerber
  kicad-cli pcb export gerbers --board-plot-params -o jlcpcb/gerber/ minimal.kicad_pcb
  kicad-cli pcb export drill --format excellon --drill-origin absolute --excellon-units mm --generate-map --map-format gerberx2 -o jlcpcb/gerber/ minimal.kicad_pcb
  kicad-cli sch export pdf -o minimal-schemat.pdf minimal.kicad_sch
  kicad-cli pcb export pdf --layers F.Cu,B.Cu,F.SilkS,B.SilkS,Edge.Cuts -o minimal-pcb.pdf minimal.kicad_pcb
  kicad-cli pcb export pdf --layers Edge.Cuts,F.SilkS,F.Mask,Dwgs.User --black-and-white --drill-shape-opt 2 -o minimal-szablon-100.pdf minimal.kicad_pcb
  cd jlcpcb/gerber && zip -q ../minimal-gerber.zip *
'
echo "Gotowe: $PWD/jlcpcb (minimal-gerber.zip)"
