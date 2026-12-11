#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje stronę dokumentacji (Material for MkDocs) z docs/ do katalogu site/. Kroje pisma i ikonę bierze ze strony wgrywania
# (webflasher/site/), żeby nie trzymać ich w repozytorium dwa razy; kopia trafia do docs/wspolne/ (pominięte w gicie).
# Użycie: scripts/build-docs.sh          budowa z --strict (martwy odnośnik = błąd), tak jak w GitHub Actions
#         scripts/build-docs.sh serve    podgląd pod http://127.0.0.1:8000
# Używa mkdocs z systemu (pip install "mkdocs-material>=9.7.5,<10"), a gdy go nie ma, obrazu Dockera squidfunk/mkdocs-material.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
rm -rf docs/wspolne
mkdir -p docs/wspolne/fonts
cp webflasher/site/fonts/* docs/wspolne/fonts/
cp webflasher/site/favicon.svg docs/wspolne/
[ "${1:-}" = "prepare" ] && exit 0
export NO_MKDOCS_2_WARNING=true
if command -v mkdocs >/dev/null 2>&1; then
  if [ "${1:-}" = "serve" ]; then exec mkdocs serve; fi
  exec mkdocs build --strict
fi
IMAGE="${M2S_MKDOCS_IMAGE:-squidfunk/mkdocs-material:9}"
if [ "${1:-}" = "serve" ]; then exec docker run --rm -it -p 127.0.0.1:8000:8000 -v "$ROOT:/docs" "$IMAGE" serve -a 0.0.0.0:8000; fi
exec docker run --rm -v "$ROOT:/docs" "$IMAGE" build --strict
