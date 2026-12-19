#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Sprawdza, czy jest nowsze wydanie firmware bramki, i jeśli tak, pobiera je (fetch-release.sh) i przebudowuje stronę.
# Przeznaczony do crona na serwerze strony, np. co 3 godziny (plik /etc/cron.d/matter2supla-esp-webflasher):
#   17 */3 * * * root /opt/matter2supla-esp-webflasher/auto-update.sh >> /var/log/matter2supla-esp-webflasher.log 2>&1
# Sprawdzenie to jedno pobranie małego pliku version.json spod adresu releases/latest/download (przekierowanie, bez API GitHuba
# i jego limitów). Skrypt milczy, gdy pliki lokalne i ostatnie udane wdrożenie odpowiadają najnowszej wersji.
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
DEPLOYED="$HERE/.auto-update.deployed"
if [ "$NEW" = "$OLD" ] && [ -f "$DEPLOYED" ] && [ "$NEW" = "$(cat "$DEPLOYED")" ]; then exit 0; fi
echo "$(date -Is) wdrażam $NEW (pliki lokalne: $OLD)"
cd "$HERE"
# Przerwanie pobierania lub przebudowy ma wymusić ponowienie, nawet gdy version.json jest już nowy.
: > "$DEPLOYED"
./fetch-release.sh "v$NEW"
docker compose up -d --build --quiet-pull 2>&1 | tail -n 5
printf '%s\n' "$NEW" > "$DEPLOYED"
echo "$(date -Is) strona podaje wersję $NEW"
