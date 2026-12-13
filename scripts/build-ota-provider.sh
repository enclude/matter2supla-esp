#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje firmware dostawcy OTA (ESP32-C6, katalog ota-provider/) w obrazie espressif/esp-matter. Wynik: out/ota-provider/:
# ota-provider-esp32c6.bin (ESP32-C6-DevKitC-1 N8, flash 8 MB) i ota-provider-esp32c6-xiao.bin (XIAO ESP32-C6, flash 4 MB).
# Oba obrazy zawierają tę samą aplikację; różnią się bootloaderem (rozmiar flash) i tabelą partycji (miejsce na plik aktualizacji).
# Wariant testowy ESP32-C5 (nie trafia do wydań ani na stronę wgrywania): ota-provider-esp32c5.bin (flash 8 MB i więcej, tabela
# partycji jak na DevKitC C6), budowany tylko na żądanie, w osobnym katalogu /cache/otap-c5.
# Użycie: scripts/build-ota-provider.sh [c6|c5|all]   (domyślnie c6; wymaga Dockera; ten sam obraz i wolumin cache co
# scripts/build-gateway.sh, własne katalogi budowy /cache/otap i /cache/otap-c5, więc budowy mogą działać równolegle)
set -euo pipefail
VARIANT="${1:-c6}"
case "$VARIANT" in c6|c5|all) ;; *) echo "użycie: $0 [c6|c5|all]" >&2; exit 2 ;; esac
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${M2S_ESP_IMAGE:-espressif/esp-matter:release-v1.6_idf_v5.5.5}"
M2S_VERSION="${M2S_VERSION:-$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null | sed 's/^v//' || true)}"
M2S_VERSION="${M2S_VERSION:-dev}"
echo "wersja firmware: $M2S_VERSION"
mkdir -p "$ROOT/out/ota-provider"
CACHE_MOUNT="${M2S_CACHE_DIR:-m2s-esp-cache}"
[ -n "${M2S_CACHE_DIR:-}" ] && mkdir -p "$M2S_CACHE_DIR"
docker run --rm -v "$CACHE_MOUNT:/cache" -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache -e M2S_VERSION="$M2S_VERSION" \
  -e VARIANT="$VARIANT" -v "$ROOT/ota-provider:/src:ro" -v "$ROOT/out/ota-provider:/out" "$IMAGE" bash -c '
  set -euo pipefail
  git config --global --add safe.directory "*"
  # trwały katalog budowy w woluminie (kolejne budowy są przyrostowe)
  sources() {
    mkdir -p "$1" && cd "$1"
    # Kopiowane tylko pliki o innej treści, z bieżącą datą: kopia z zachowaną datą (cp -p) bywała starsza niż obiekty
    # z poprzedniej budowy i ninja nie kompilował zmienionego pliku.
    mkdir -p main
    for f in /src/main/*; do cmp -s "$f" "main/${f##*/}" || cp "$f" main/; done
    cp -f /src/CMakeLists.txt /src/partitions*.csv /src/sdkconfig.defaults /src/sdkconfig.overlay.* .
  }
  # --- Wariant testowy ESP32-C5 (osobny katalog, ta sama aplikacja z innym układem docelowym) ---
  if [ "$VARIANT" = c5 ] || [ "$VARIANT" = all ]; then
    sources /cache/otap-c5
    HASH="$(cat sdkconfig.defaults sdkconfig.overlay.c5 | md5sum | cut -c1-12)"
    if [ ! -f .cfg-hash ] || [ "$(cat .cfg-hash)" != "$HASH" ] || [ ! -f sdkconfig ]; then
      rm -rf sdkconfig build
      idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.overlay.c5" set-target esp32c5
      echo "$HASH" > .cfg-hash
    fi
    idf.py build
    (cd build && python -m esptool --chip esp32c5 merge_bin -o /out/ota-provider-esp32c5.bin @flash_args)
    # Kontrola: bootloader C5 od 0x2000 z rozmiarem flash 8 MB, aplikacja od 0x20000 mieści się w slocie ota_0.
    python3 -I - /out/ota-provider-esp32c5.bin build/ota-provider.bin <<PY
import struct, sys
img, app = (open(p, "rb").read() for p in sys.argv[1:3])
assert img[0x2000] == 0xE9 and img[0x2003] >> 4 == 3, "obraz C5: brak bootloadera od 0x2000 albo flash inny niż 8 MB"
assert img[0x20000:0x20000 + len(app)] == app, "obraz C5: aplikacja nie leży od 0x20000"
slot = {img[i + 12:i + 28].rstrip(b"\0").decode(): struct.unpack_from("<II", img, i + 4)
        for i in range(0x8000, 0x8C00, 32) if struct.unpack_from("<H", img, i)[0] == 0x50AA}
assert slot["ota_0"][0] == 0x20000 and len(app) <= slot["ota_0"][1] and "otafile" in slot, "obraz C5: zła tabela partycji"
print("obraz C5 sprawdzony: aplikacja %d B, slot %d B, plik do %d KB" % (len(app), slot["ota_0"][1], slot["otafile"][1] // 1024))
PY
    cp sdkconfig /out/sdkconfig-esp32c5.used
    cp build/ota-provider.elf /out/ota-provider-esp32c5.elf
    idf.py size > /out/size-esp32c5.txt 2>&1 || true
    chmod -R a+rwX /out
    [ "$VARIANT" = c5 ] && exit 0
  fi
  sources /cache/otap
  HASH="$(cat sdkconfig.defaults | md5sum | cut -c1-12)"
  if [ ! -f .cfg-hash ] || [ "$(cat .cfg-hash)" != "$HASH" ] || [ ! -f sdkconfig ]; then
    rm -rf sdkconfig build
    idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults" set-target esp32c6
    echo "$HASH" > .cfg-hash
  fi
  idf.py build
  APP=build/ota-provider.bin
  (cd build && python -m esptool --chip esp32c6 merge_bin -o /out/ota-provider-esp32c6.bin @flash_args)
  # --- Obraz XIAO ESP32-C6 (flash 4 MB) ---
  # Aplikacja jest wspólna dla obu płytek, więc musi mieścić się w slocie XIAO (ten sam rozmiar co na DevKitC).
  slot() { python3 -I -c "import csv,sys
for r in csv.reader(open(sys.argv[1])):
    r=[x.strip() for x in r]
    if r and r[0]==sys.argv[2]: print(int(r[4],0))" "$1" "$2"; }
  APP_SIZE=$(stat -c %s "$APP")
  for t in partitions_otap.csv partitions_otap_xiao.csv; do
    S=$(slot "$t" ota_0)
    if [ "$APP_SIZE" -gt "$S" ]; then echo "BŁĄD: aplikacja ($APP_SIZE B) nie mieści się w slocie ota_0 z $t ($S B)" >&2; exit 1; fi
    echo "aplikacja: $APP_SIZE B, slot ota_0 ($t): $S B, wolne $(( (S - APP_SIZE) * 100 / S ))% ($(( (S - APP_SIZE) / 1024 )) KB); miejsce na plik: $(( $(slot "$t" otafile) / 1024 )) KB"
  done
  XHASH="$(cat sdkconfig.defaults sdkconfig.overlay.xiao | md5sum | cut -c1-12)"
  if [ "$(cat .cfg-hash-xiao 2>/dev/null)" != "$XHASH" ] || [ ! -f sdkconfig.xiao ]; then
    rm -rf sdkconfig.xiao build-xiao
    echo "$XHASH" > .cfg-hash-xiao
  fi
  idf.py -B build-xiao -D SDKCONFIG=sdkconfig.xiao -D IDF_TARGET=esp32c6 \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.overlay.xiao" bootloader partition-table
  sed -e "s#bootloader/bootloader.bin#../build-xiao/bootloader/bootloader.bin#" \
      -e "s#partition_table/partition-table.bin#../build-xiao/partition_table/partition-table.bin#" \
      -e "s#--flash_size [0-9A-Za-z]*#--flash_size 4MB#" build/flash_args > build/flash_args_xiao
  (cd build && python -m esptool --chip esp32c6 merge_bin -o /out/ota-provider-esp32c6-xiao.bin @flash_args_xiao)
  # Kontrola obu obrazów: rozmiar flash w nagłówku bootloadera (bajt 3, górna połówka: 2 = 4 MB, 3 = 8 MB), ta sama aplikacja
  # od 0x20000, partycja otafile w każdej tabeli i tabela XIAO mieszcząca się w 4 MB.
  python3 -I - /out/ota-provider-esp32c6.bin /out/ota-provider-esp32c6-xiao.bin "$APP" <<PY
import struct, sys
dev, xiao, app = (open(p, "rb").read() for p in sys.argv[1:4])
assert dev[0] == 0xE9 and xiao[0] == 0xE9, "brak nagłówka bootloadera"
assert dev[3] >> 4 == 3, "obraz DevKitC: nagłówek bootloadera nie wskazuje 8 MB"
assert xiao[3] >> 4 == 2, "obraz XIAO: nagłówek bootloadera nie wskazuje 4 MB"
assert dev[0x20000:0x20000 + len(app)] == app and xiao[0x20000:0x20000 + len(app)] == app, "aplikacja w obrazach scalonych różni się"
def table(img, flash):
    end, names = 0, {}
    for i in range(0x8000, 0x8C00, 32):
        magic, _, _, off, size = struct.unpack_from("<HBBII", img, i)
        if magic != 0x50AA: break
        names[img[i + 12:i + 28].rstrip(b"\0").decode()] = (off, size)
        end = max(end, off + size)
    assert 0 < end <= flash, "tabela partycji wychodzi poza flash (koniec 0x%x)" % end
    assert names.get("ota_0", (0,))[0] == 0x20000 and "otafile" in names, "tabela partycji bez ota_0 od 0x20000 albo bez otafile"
    return names["otafile"][1]
print("obrazy scalone sprawdzone: DevKitC 8 MB (plik do %d KB), XIAO 4 MB (plik do %d KB), wspólna aplikacja %d B"
      % (table(dev, 0x800000) // 1024, table(xiao, 0x400000) // 1024, len(app)))
PY
  cp sdkconfig /out/sdkconfig.used
  cp build/ota-provider.elf /out/ota-provider.elf
  idf.py size > /out/size.txt 2>&1 || true
  chmod -R a+rwX /out
'
