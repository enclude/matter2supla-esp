#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje firmware bramki (ESP32-S3) w obrazie espressif/esp-matter. Wynik: out/gateway/ (scalone obrazy + pliki):
# gateway-esp32s3.bin (ESP32-S3-DevKitC-1 N16R8, flash 16 MB) i gateway-esp32s3-xiao.bin (XIAO ESP32-S3, flash 8 MB).
# Oba obrazy zawierają tę samą aplikację; różnią się bootloaderem (rozmiar flash) i tabelą partycji.
# Użycie: scripts/build-gateway.sh   (wymaga Dockera; pierwsza budowa pobiera obraz ok. 6 GB)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${M2S_ESP_IMAGE:-espressif/esp-matter:release-v1.6_idf_v5.5.5}"
# Przypięty commit biblioteki supla-device (GPL-2.0-or-later); pobierany do woluminu Dockera (cache między budowami).
SUPLA_DEVICE_REF="${M2S_SUPLA_DEVICE_REF:-00d92b0}"
# Wersja firmware: z tagu (vX.Y.Z -> X.Y.Z) albo z gita; trafia do obrazu (PROJECT_VER), panelu i SUPLA.
M2S_VERSION="${M2S_VERSION:-$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null | sed 's/^v//' || true)}"
M2S_VERSION="${M2S_VERSION:-dev}"
echo "wersja firmware: $M2S_VERSION"
mkdir -p "$ROOT/out/gateway"
# Katalog cache: wolumin Dockera (domyślnie) albo katalog hosta z M2S_CACHE_DIR (np. dla cache w GitHub Actions).
CACHE_MOUNT="${M2S_CACHE_DIR:-m2s-esp-cache}"
[ -n "${M2S_CACHE_DIR:-}" ] && mkdir -p "$M2S_CACHE_DIR"
docker run --rm -v "$CACHE_MOUNT:/cache" -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache -e SUPLA_DEVICE_REF="$SUPLA_DEVICE_REF" -e M2S_VERSION="$M2S_VERSION" -v "$ROOT/gateway:/src:ro" -v "$ROOT/patches:/patches:ro" -v "$ROOT/out/gateway:/out" "$IMAGE" bash -c '
  set -euo pipefail
  # Cache z poprzedniej budowy (GitHub Actions) należy do innego użytkownika niż root w kontenerze; bez tego git odmawia pracy.
  git config --global --add safe.directory "*"
  if [ ! -d /cache/supla-device/.git ]; then git clone -q https://github.com/SUPLA/supla-device.git /cache/supla-device; fi
  git -C /cache/supla-device fetch -q origin 2>/dev/null || true
  git -C /cache/supla-device checkout -q -f "$SUPLA_DEVICE_REF"
  python3 /patches/supla-web-server-mbedtls3.py /cache/supla-device/extras/porting/esp-idf/esp_idf_web_server.cpp
  python3 /patches/supla-web-server-auth.py /cache/supla-device/extras/porting/esp-idf/esp_idf_web_server.cpp
  python3 /patches/supla-web-polish.py /cache/supla-device
  python3 /patches/supla-web-favicon.py /cache/supla-device /src/main/web/favicon.ico
  export SUPLA_DEVICE_PATH=/cache/supla-device
  # trwały katalog budowy w woluminie (kolejne budowy są przyrostowe)
  mkdir -p /cache/gw && cd /cache/gw
  # Kopiowane tylko pliki o innej treści, z bieżącą datą. Kopia z zachowaną datą (cp -rup) bywała starsza niż obiekty z poprzedniej
  # budowy (np. plik zmieniony w czasie trwającej budowy albo przywrócony do starszej wersji) i ninja nie kompilował zmienionego pliku.
  for d in main components; do
    (cd "/src/$d" && find . -type f) | while read -r f; do
      mkdir -p "$d/$(dirname "$f")"
      cmp -s "/src/$d/$f" "$d/$f" || cp "/src/$d/$f" "$d/$f"
    done
  done
  cp -f /src/CMakeLists.txt /src/partitions*.csv /src/sdkconfig.defaults* /src/sdkconfig.overlay.xiao .
  python3 /patches/ble-sendwrite-null-peer.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  python3 /patches/ble-cancel-connect-guard.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  python3 /patches/ble-mtu-already-exchanged.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  python3 /patches/chip-no-operational-hours-timer.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/ConfigurationManagerImpl.cpp
  python3 /patches/chip-udp-drop-on-full-queue.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/inet/UDPEndPointImplLwIP.cpp
  python3 /patches/ot-ra-reserved-prefix.py $IDF_PATH/components/openthread/openthread/src/core/border_router/rx_ra_tracker.cpp
  # Łatki CHIP i OpenThread ustawiają stały czas modyfikacji pliku (żeby kolejne uruchomienia kontenera nie przebudowywały bibliotek),
  # więc przy zmianie łatek trzeba jednorazowo skasować skompilowane obiekty, inaczej zmiana nie trafi do firmware.
  BLE_HASH=$(cat /patches/ble-*.py /patches/chip-*.py /patches/ot-*.py | md5sum | cut -d" " -f1)
  if [ "$(cat /cache/gw/.ble-patch-hash 2>/dev/null)" != "$BLE_HASH" ]; then
    rm -f /cache/gw/build/esp-idf/chip/obj/third_party/connectedhomeip/src/platform/ESP32/nimble/ESP32.BLEManagerImpl.cpp.o
    rm -f /cache/gw/build/esp-idf/chip/obj/third_party/connectedhomeip/src/platform/ESP32/ESP32.ConfigurationManagerImpl.cpp.o
    find /cache/gw/build/esp-idf/chip/obj -name "*UDPEndPointImplLwIP.cpp.o" -delete 2>/dev/null || true
    rm -f /cache/gw/build/esp-idf/openthread/CMakeFiles/__idf_openthread.dir/openthread/src/core/border_router/rx_ra_tracker.cpp.obj
    mkdir -p /cache/gw && echo "$BLE_HASH" > /cache/gw/.ble-patch-hash
  fi
  HASH="$(cat sdkconfig.defaults* | md5sum | cut -c1-12)"
  if [ ! -f .cfg-hash ] || [ "$(cat .cfg-hash)" != "$HASH" ] || [ ! -f sdkconfig ]; then
    rm -rf sdkconfig build
    idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.otbr;sdkconfig.defaults.m2s" set-target esp32s3
    echo "$HASH" > .cfg-hash
  fi
  idf.py build
  python -m esptool --chip esp32s3 merge_bin -o /out/gateway-esp32s3.bin @build/flash_args 2>/dev/null \
    || (cd build && python -m esptool --chip esp32s3 merge_bin -o /out/gateway-esp32s3.bin @flash_args)
  # --- Obraz instalacyjny XIAO ESP32-S3 (flash 8 MB) ---
  # Plik aplikacji jest wspólny dla obu płytek (jeden plik OTA), więc musi mieścić się w mniejszym slocie XIAO.
  XIAO_SLOT=$(( $(awk -F, "\$1 ~ /^ota_0/ {gsub(/ /,\"\",\$5); print \$5}" partitions_m2s_xiao.csv) ))
  APP_SIZE=$(stat -c %s build/controller.bin)
  if [ "$APP_SIZE" -gt "$XIAO_SLOT" ]; then
    echo "BŁĄD: aplikacja ($APP_SIZE B) nie mieści się w slocie XIAO ($XIAO_SLOT B)" >&2; exit 1
  fi
  echo "aplikacja: $APP_SIZE B, slot XIAO: $XIAO_SLOT B, wolne $(( (XIAO_SLOT - APP_SIZE) * 100 / XIAO_SLOT ))%"
  # Bootloader (nagłówek z rozmiarem flash 8 MB) i tabela partycji XIAO: osobny katalog budowy z nakładką sdkconfig.overlay.xiao,
  # budowane są tylko te dwa cele. Aplikacja pochodzi z głównej budowy.
  XHASH="$(cat sdkconfig.defaults* sdkconfig.overlay.xiao | md5sum | cut -c1-12)"
  if [ "$(cat .cfg-hash-xiao 2>/dev/null)" != "$XHASH" ] || [ ! -f sdkconfig.xiao ]; then
    rm -rf sdkconfig.xiao build-xiao
    echo "$XHASH" > .cfg-hash-xiao
  fi
  idf.py -B build-xiao -D SDKCONFIG=sdkconfig.xiao -D IDF_TARGET=esp32s3 \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.otbr;sdkconfig.defaults.m2s;sdkconfig.overlay.xiao" bootloader partition-table
  sed -e "s#bootloader/bootloader.bin#../build-xiao/bootloader/bootloader.bin#" \
      -e "s#partition_table/partition-table.bin#../build-xiao/partition_table/partition-table.bin#" \
      -e "s#--flash_size [0-9A-Za-z]*#--flash_size 8MB#" build/flash_args > build/flash_args_xiao
  (cd build && python -m esptool --chip esp32s3 merge_bin -o /out/gateway-esp32s3-xiao.bin @flash_args_xiao)
  # Kontrola obu obrazów: rozmiar flash w nagłówku bootloadera (bajt 3, górna połówka: 3 = 8 MB, 4 = 16 MB), ta sama aplikacja
  # od 0x30000 i tabela partycji XIAO mieszcząca się w 8 MB.
  python3 -I - /out/gateway-esp32s3.bin /out/gateway-esp32s3-xiao.bin build/controller.bin <<PY
import struct, sys
dev, xiao, app = (open(p, "rb").read() for p in sys.argv[1:4])
assert dev[0] == 0xE9 and xiao[0] == 0xE9, "brak nagłówka bootloadera"
assert dev[3] >> 4 == 4, "obraz DevKitC: nagłówek bootloadera nie wskazuje 16 MB"
assert xiao[3] >> 4 == 3, "obraz XIAO: nagłówek bootloadera nie wskazuje 8 MB"
assert dev[0x30000:] == app and xiao[0x30000:] == app, "aplikacja w obrazach scalonych różni się od controller.bin"
end = 0
for i in range(0x8000, 0x8C00, 32):
    magic, _, _, off, size = struct.unpack_from("<HBBII", xiao, i)
    if magic != 0x50AA: break
    end = max(end, off + size)
assert 0 < end <= 0x800000, "tabela partycji XIAO wychodzi poza 8 MB (koniec 0x%x)" % end
print("obrazy scalone sprawdzone: DevKitC 16 MB, XIAO 8 MB (koniec partycji 0x%x), wspólna aplikacja %d B" % (end, len(app)))
PY
  cp sdkconfig /out/sdkconfig.used
  cp build/controller.elf /out/controller.elf
  idf.py size > /out/size.txt 2>&1 || true
  chmod -R a+rwX /out
'
