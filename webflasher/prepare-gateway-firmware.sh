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
# Sama aplikacja (od 0x30000 w scalonym obrazie): do aktualizacji OTA z panelu bramki (panel pobiera plik spod adresu HTTPS).
python3 -I -c "import sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(d[0x30000:])" "$BIN" "$DIR/gateway-esp32s3-app.bin"
(cd "$DIR" && sha256sum gateway-esp32s3.bin gateway-esp32s3-app.bin > SHA256SUMS)
echo "gotowe: $DIR (zbuduj obraz: docker compose up -d --build)"
