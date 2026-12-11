#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Sprawdza, czy jest nowsze wydanie firmware bramki, i jeśli tak, pobiera je (fetch-release.sh) i przebudowuje stronę.
# Przeznaczony do crona na serwerze strony, np. co 3 godziny (plik /etc/cron.d/matter2supla-esp-webflasher):
#   17 */3 * * * root /opt/matter2supla-esp-webflasher/auto-update.sh >> /var/log/matter2supla-esp-webflasher.log 2>&1
# Sprawdzenie to jedno pobranie małego pliku version.json spod adresu releases/latest/download (przekierowanie, bez API GitHuba
# i jego limitów). Gdy wersja jest ta sama co w gateway-firmware/, skrypt kończy pracę bez wypisywania czegokolwiek.
# Aktualizuje tylko firmware bramki; pliki strony i build-rcp.sh (radio) wdraża się osobno.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="${M2S_REPO:-enclude/matter2supla-esp}"
exec 9>"$HERE/.auto-update.lock"
flock -n 9 || exit 0   # poprzednie uruchomienie jeszcze trwa
version_of() { python3 -I -c "import json,sys; print(json.load(open(sys.argv[1]))['version'])" "$1"; }
TMP="$(mktemp)"; trap 'rm -f "$TMP"' EXIT
curl -fsSL --max-time 60 -o "$TMP" "https://github.com/$REPO/releases/latest/download/version.json"
NEW="$(version_of "$TMP")"
# Numer wersji trafia do dziennika i porównania, więc musi wyglądać jak wersja (plik pochodzi z sieci).
[[ "$NEW" =~ ^[0-9]+\.[0-9]+\.[0-9]+([-.+][0-9A-Za-z.-]+)?$ ]] || { echo "$(date -Is) nieprawidłowa wersja w version.json"; exit 1; }
OLD="$(version_of "$HERE/gateway-firmware/version.json" 2>/dev/null || echo brak)"
[ "$NEW" = "$OLD" ] && exit 0
echo "$(date -Is) nowe wydanie: $OLD -> $NEW"
cd "$HERE"
./fetch-release.sh "v$NEW"
docker compose up -d --build --quiet-pull 2>&1 | tail -n 5
echo "$(date -Is) strona podaje wersję $NEW"
