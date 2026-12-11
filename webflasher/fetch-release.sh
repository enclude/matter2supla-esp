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
# Obraz XIAO ESP32-S3 jest w wydaniach od wersji, która go wprowadziła (wtedy jest też w SHA256SUMS); starsze wydania go nie mają.
HAS_XIAO=0
if grep -q "gateway-esp32s3-xiao.bin" "$TMP/SHA256SUMS"; then
  curl -fsSL -o "$TMP/gateway-esp32s3-xiao.bin" "$BASE/gateway-esp32s3-xiao.bin"
  HAS_XIAO=1
fi
(cd "$TMP" && sha256sum -c SHA256SUMS)
VERSION="$(python3 -I -c "import json,sys; print(json.load(open(sys.argv[1]))['version'])" "$TMP/version.json")"
mkdir -p "$DIR"
cp "$TMP/gateway-esp32s3.bin" "$TMP/gateway-esp32s3-app.bin" "$TMP/SHA256SUMS" "$TMP/version.json" "$DIR/"
# Manifest ESP Web Tools: $1 = plik manifestu, $2 = nazwa, $3 = plik obrazu scalonego, $4 = dodatkowe pola wpisu (np. serialType).
# XIAO ESP32-S3 ma tylko wbudowany port USB układu (USB Serial/JTAG), więc jego manifest nie ma "serialType": "uart"
# (z tym polem ESP Web Tools odrzucał płytki podłączone wbudowanym portem USB, por. build-rcp.sh).
write_manifest() {
  cat > "$DIR/$1" <<JSON
{
  "name": "$2",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 0,
  "builds": [
    {"chipFamily": "ESP32-S3", ${4:-}"parts": [{"path": "$3", "offset": 0}]}
  ]
}
JSON
}
write_manifest manifest-gateway.json "Matter2Supla - bramka (ESP32-S3-DevKitC-1 N16R8)" gateway-esp32s3.bin '"serialType": "uart", '
rm -f "$DIR/gateway-esp32s3-xiao.bin" "$DIR/manifest-gateway-xiao.json"
if [ "$HAS_XIAO" = 1 ]; then
  cp "$TMP/gateway-esp32s3-xiao.bin" "$DIR/"
  write_manifest manifest-gateway-xiao.json "Matter2Supla - bramka (XIAO ESP32-S3)" gateway-esp32s3-xiao.bin
fi
echo "pobrano wersję $VERSION do $DIR (zbuduj obraz: docker compose up -d --build)"
