#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Przygotowuje katalog gateway-firmware/ z firmware bramki ESP32-S3 dla strony (instalacja z przeglądarki i aktualizacja OTA z panelu).
# Użycie: ./prepare-gateway-firmware.sh [plik gateway-esp32s3.bin] [wersja]
#   plik powstaje w scripts/build-gateway.sh (out/gateway/); domyślnie ../out/gateway/gateway-esp32s3.bin
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BIN="${1:-$HERE/../out/gateway/gateway-esp32s3.bin}"
VERSION="${2:-$(git -C "$HERE" describe --always 2>/dev/null || echo dev)}"
DIR="$HERE/gateway-firmware"
mkdir -p "$DIR"
cp "$BIN" "$DIR/gateway-esp32s3.bin"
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
# Obraz XIAO ESP32-S3 (flash 8 MB) leży obok obrazu DevKitC; bez niego strona ukrywa przycisk XIAO.
XIAO="$(dirname "$BIN")/gateway-esp32s3-xiao.bin"
FILES="gateway-esp32s3.bin gateway-esp32s3-app.bin"
rm -f "$DIR/gateway-esp32s3-xiao.bin" "$DIR/manifest-gateway-xiao.json"
if [ -f "$XIAO" ]; then
  cp "$XIAO" "$DIR/gateway-esp32s3-xiao.bin"
  write_manifest manifest-gateway-xiao.json "Matter2Supla - bramka (XIAO ESP32-S3)" gateway-esp32s3-xiao.bin
  FILES="gateway-esp32s3.bin gateway-esp32s3-xiao.bin gateway-esp32s3-app.bin"
fi
# Sama aplikacja (od 0x30000 w scalonym obrazie): do aktualizacji OTA z panelu bramki (panel pobiera plik spod adresu HTTPS).
python3 -I -c "import sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(d[0x30000:])" "$BIN" "$DIR/gateway-esp32s3-app.bin"
(cd "$DIR" && sha256sum $FILES > SHA256SUMS)
echo "gotowe: $DIR (zbuduj obraz: docker compose up -d --build)"
