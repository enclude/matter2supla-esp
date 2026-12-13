#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Tworzy z wyniku budowy (out/gateway/) pliki wydania w katalogu dist/:
#   gateway-esp32s3.bin       scalony obraz (instalator z przeglądarki, pierwsze wgranie)
#   gateway-esp32s3-app.bin   sama aplikacja (OTA z panelu bramki; adres 0x30000 w scalonym obrazie)
#   version.json              wersja i suma kontrolna; bramka sprawdza ten plik
#   ota-provider-esp32c6.bin, ota-provider-esp32c6-xiao.bin, ota-provider-esp32c5.bin
#                             dostawca OTA na ESP32-C6 (DevKitC-1 N8 i XIAO) i ESP32-C5 (flash od 8 MB), scalone obrazy dla strony
#                             wgrywania; każdy wariant (C6 w parze, C5 osobno) tylko gdy jest w out/ota-provider/
#                             (scripts/build-ota-provider.sh), M2S_REQUIRE_OTA_PROVIDER=1 wymaga wszystkich
#   SHA256SUMS
# Użycie: scripts/make-release-assets.sh <wersja, np. 1.2.3>
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:?wersja, np. 1.2.3}"
VERSION="${VERSION#v}"
SRC="$ROOT/out/gateway/gateway-esp32s3.bin"
DIST="$ROOT/dist"
[ -f "$SRC" ] || { echo "brak $SRC: najpierw scripts/build-gateway.sh" >&2; exit 1; }
rm -rf "$DIST" && mkdir -p "$DIST"
SRC_XIAO="$ROOT/out/gateway/gateway-esp32s3-xiao.bin"
[ -f "$SRC_XIAO" ] || { echo "brak $SRC_XIAO: najpierw scripts/build-gateway.sh" >&2; exit 1; }
cp "$SRC" "$DIST/gateway-esp32s3.bin"
# Obraz instalacyjny XIAO ESP32-S3 (flash 8 MB): ta sama aplikacja, inny bootloader i tabela partycji. Plik OTA jest wspólny.
cp "$SRC_XIAO" "$DIST/gateway-esp32s3-xiao.bin"
cmp <(tail -c +$((0x30000 + 1)) "$SRC") <(tail -c +$((0x30000 + 1)) "$SRC_XIAO") || { echo "obrazy DevKitC i XIAO zawierają różne aplikacje" >&2; exit 1; }
python3 -I -c "import sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(d[0x30000:])" "$SRC" "$DIST/gateway-esp32s3-app.bin"
SHA="$(sha256sum "$DIST/gateway-esp32s3-app.bin" | cut -d' ' -f1)"
SIZE="$(stat -c %s "$DIST/gateway-esp32s3-app.bin")"
cat > "$DIST/version.json" <<JSON
{
  "version": "$VERSION",
  "file": "gateway-esp32s3-app.bin",
  "sha256": "$SHA",
  "size": $SIZE
}
JSON
FILES="gateway-esp32s3.bin gateway-esp32s3-xiao.bin gateway-esp32s3-app.bin"
OTAP="$ROOT/out/ota-provider"
if [ -f "$OTAP/ota-provider-esp32c6.bin" ] && [ -f "$OTAP/ota-provider-esp32c6-xiao.bin" ]; then
  cp "$OTAP/ota-provider-esp32c6.bin" "$OTAP/ota-provider-esp32c6-xiao.bin" "$DIST/"
  FILES="$FILES ota-provider-esp32c6.bin ota-provider-esp32c6-xiao.bin"
elif [ "${M2S_REQUIRE_OTA_PROVIDER:-0}" = 1 ]; then
  echo "brak obrazów dostawcy OTA (ESP32-C6) w $OTAP: najpierw scripts/build-ota-provider.sh" >&2; exit 1
fi
if [ -f "$OTAP/ota-provider-esp32c5.bin" ]; then
  cp "$OTAP/ota-provider-esp32c5.bin" "$DIST/"
  FILES="$FILES ota-provider-esp32c5.bin"
elif [ "${M2S_REQUIRE_OTA_PROVIDER:-0}" = 1 ]; then
  echo "brak obrazu dostawcy OTA (ESP32-C5) w $OTAP: najpierw scripts/build-ota-provider.sh" >&2; exit 1
fi
(cd "$DIST" && sha256sum $FILES > SHA256SUMS)
echo "gotowe: $DIST ($VERSION)"
