#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje firmware bramki (ESP32-S3) w obrazie espressif/esp-matter. Wynik: out/gateway/ (scalony obraz + pliki).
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
  export SUPLA_DEVICE_PATH=/cache/supla-device
  # trwały katalog budowy w woluminie (kolejne budowy są przyrostowe)
  mkdir -p /cache/gw && cd /cache/gw
  for d in main components; do mkdir -p "$d"; cp -rup "/src/$d/." "$d/"; done
  cp -f /src/CMakeLists.txt /src/partitions*.csv /src/sdkconfig.defaults* .
  python3 /patches/ble-sendwrite-null-peer.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  python3 /patches/ble-cancel-connect-guard.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  python3 /patches/ble-mtu-already-exchanged.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  python3 /patches/chip-no-operational-hours-timer.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/ConfigurationManagerImpl.cpp
  # Łatki CHIP ustawiają stały czas modyfikacji pliku (żeby kolejne uruchomienia kontenera nie przebudowywały biblioteki CHIP), więc przy
  # zmianie łatek trzeba jednorazowo skasować skompilowane obiekty, inaczej zmiana nie trafi do firmware.
  BLE_HASH=$(cat /patches/ble-*.py /patches/chip-*.py | md5sum | cut -d" " -f1)
  if [ "$(cat /cache/gw/.ble-patch-hash 2>/dev/null)" != "$BLE_HASH" ]; then
    rm -f /cache/gw/build/esp-idf/chip/obj/third_party/connectedhomeip/src/platform/ESP32/nimble/ESP32.BLEManagerImpl.cpp.o
    rm -f /cache/gw/build/esp-idf/chip/obj/third_party/connectedhomeip/src/platform/ESP32/ESP32.ConfigurationManagerImpl.cpp.o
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
  cp sdkconfig /out/sdkconfig.used
  cp build/controller.elf /out/controller.elf
  idf.py size > /out/size.txt 2>&1 || true
  chmod -R a+rwX /out
'
