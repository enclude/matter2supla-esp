#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Pobiera firmware bramki z wydania GitHub do katalogu gateway-firmware/ (dla obrazu strony) i sprawdza sumy kontrolne.
# Użycie: ./fetch-release.sh [tag, np. v1.2.3]   (bez argumentu: najnowsze wydanie)
set -euo pipefail
REPO="${M2S_REPO:-enclude/matter2supla-esp}"
TAG="${1:-}"
if [ -n "$TAG" ]; then BASE="https://github.com/$REPO/releases/download/$TAG"; else BASE="https://github.com/$REPO/releases/latest/download"; fi
DIR="$(cd "$(dirname "$0")" && pwd)/gateway-firmware"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
for f in gateway-esp32s3.bin gateway-esp32s3-app.bin version.json SHA256SUMS; do
  curl -fsSL -o "$TMP/$f" "$BASE/$f"
done
(cd "$TMP" && sha256sum -c SHA256SUMS)
VERSION="$(python3 -I -c "import json,sys; print(json.load(open(sys.argv[1]))['version'])" "$TMP/version.json")"
mkdir -p "$DIR"
cp "$TMP/gateway-esp32s3.bin" "$TMP/gateway-esp32s3-app.bin" "$TMP/SHA256SUMS" "$TMP/version.json" "$DIR/"
cat > "$DIR/manifest-gateway.json" <<JSON
{
  "name": "Matter2Supla - bramka (ESP32-S3)",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 0,
  "builds": [
    {"chipFamily": "ESP32-S3", "serialType": "uart", "parts": [{"path": "gateway-esp32s3.bin", "offset": 0}]}
  ]
}
JSON
echo "pobrano wersję $VERSION do $DIR (zbuduj obraz: docker compose up -d --build)"
