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
# Manifest ESP Web Tools: $1 = plik manifestu, $2 = nazwa, $3 = plik obrazu scalonego, $4 = dodatkowe pola wpisu (np. serialType),
# $5 = rodzina układu (domyślnie ESP32-S3).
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
    {"chipFamily": "${5:-ESP32-S3}", ${4:-}"parts": [{"path": "$3", "offset": 0}]}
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
# Dostawca OTA (moduł aktualizacji urządzeń, ESP32-C6 i ESP32-C5), jeśli był zbudowany przez scripts/build-ota-provider.sh
# (domyślnie ../out/ota-provider/); każdy wariant niezależnie, bez żadnego strona ukrywa sekcję modułu.
OTAP="${M2S_OTA_PROVIDER_DIR:-$HERE/../out/ota-provider}"
rm -f "$DIR"/ota-provider-esp32c*.bin "$DIR"/manifest-ota-provider*.json
if [ -f "$OTAP/ota-provider-esp32c6.bin" ] && [ -f "$OTAP/ota-provider-esp32c6-xiao.bin" ]; then
  cp "$OTAP/ota-provider-esp32c6.bin" "$OTAP/ota-provider-esp32c6-xiao.bin" "$DIR/"
  write_manifest manifest-ota-provider.json "Matter2Supla - moduł aktualizacji urządzeń (ESP32-C6-DevKitC-1 N8)" ota-provider-esp32c6.bin "" ESP32-C6
  write_manifest manifest-ota-provider-xiao.json "Matter2Supla - moduł aktualizacji urządzeń (XIAO ESP32-C6)" ota-provider-esp32c6-xiao.bin "" ESP32-C6
  FILES="$FILES ota-provider-esp32c6.bin ota-provider-esp32c6-xiao.bin"
fi
if [ -f "$OTAP/ota-provider-esp32c5.bin" ]; then
  cp "$OTAP/ota-provider-esp32c5.bin" "$DIR/"
  write_manifest manifest-ota-provider-c5.json "Matter2Supla - moduł aktualizacji urządzeń (ESP32-C5, flash od 8 MB)" ota-provider-esp32c5.bin "" ESP32-C5
  FILES="$FILES ota-provider-esp32c5.bin"
fi
# Sama aplikacja (od 0x30000 w scalonym obrazie): do aktualizacji OTA z panelu bramki (panel pobiera plik spod adresu HTTPS).
python3 -I -c "import sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(d[0x30000:])" "$BIN" "$DIR/gateway-esp32s3-app.bin"
(cd "$DIR" && sha256sum $FILES > SHA256SUMS)
echo "gotowe: $DIR (zbuduj obraz: docker compose up -d --build)"
