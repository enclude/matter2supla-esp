#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Obudowa kanapki XIAO: pliki STL i podglądy z ustawieniami domyślnymi. Wymaga OpenSCAD 2021.01+
# (podglądy PNG także xvfb-run). Własne wymiary: ./export.sh -D wys_kanapki=9 -D zapas_pod=5
set -euo pipefail
cd "$(dirname "$0")"
S=obudowa-xiao.scad
mkdir -p stl img
stl() { openscad -q --export-format binstl -o "stl/$1.stl" "${@:2}" "$S"; }
stl podstawa-1-gniazdo  -D 'czesc="podstawa"' -D druga_antena=false "$@"
stl podstawa-2-gniazda  -D 'czesc="podstawa"' -D druga_antena=true  "$@"
stl pokrywa-1-gniazdo   -D 'czesc="pokrywa"'  -D druga_antena=false "$@"
stl pokrywa-2-gniazda   -D 'czesc="pokrywa"'  -D druga_antena=true  "$@"
if command -v xvfb-run >/dev/null; then
  png() { xvfb-run -a openscad -q --imgsize=1100,800 --colorscheme=Tomorrow -o "img/$1.png" "${@:2}" "$S"; }
  png zlozenie  -D rozsuniecie=22 --camera=27,21,14,62,0,215,190 "$@"
  png dwa-gniazda -D pokaz_makiety=false -D druga_antena=true --camera=27,21,12,65,0,125,170 "$@"
  png druk      -D 'czesc="druk"' --camera=27,45,5,40,0,300,260 "$@"
  # Rysunek złożeniowy: widok rozstrzelony + numery i legenda (pozycje numerów pasują do ustawień domyślnych)
  T=$(mktemp --suffix=.png)
  xvfb-run -a openscad -q --imgsize=1500,1700 --colorscheme=Tomorrow --projection=o -o "$T" \
    -D rozsuniecie=42 -D uniesienie_kanapki=26 --camera=27,21,38,62,0,215,330 "$S"
  python3 rysunek.py "$T" img/rysunek-zlozeniowy.png && rm -f "$T"
fi
echo "Gotowe: $PWD/stl"
