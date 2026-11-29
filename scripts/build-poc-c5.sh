#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Próba wykonalności: buduje przykład kontrolera Matter z ESP-Matter dla ESP32-C5 (natywny Thread). Wynik: out/poc-c5/.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${M2S_ESP_IMAGE:-espressif/esp-matter:release-v1.6_idf_v5.5.5}"
mkdir -p "$ROOT/out/poc-c5"
docker run --rm -v m2s-esp-cache:/cache -e IDF_CCACHE_ENABLE=1 -e CCACHE_DIR=/cache/ccache -v "$ROOT/poc-c5:/poc:ro" -v "$ROOT/patches:/patches:ro" -v "$ROOT/out/poc-c5:/out" "$IMAGE" bash -c '
  set -euo pipefail
  # trwały katalog budowy w woluminie: kolejne budowy są przyrostowe, ccache przyspiesza przebudowy po zmianie konfiguracji
  python3 /patches/ble-sendwrite-null-peer.py /opt/espressif/esp-matter/connectedhomeip/connectedhomeip/src/platform/ESP32/nimble/BLEManagerImpl.cpp
  mkdir -p /cache/c5 && cd /cache/c5
  rm -rf main paa_cert CMakeLists.txt
  cp -r /opt/espressif/esp-matter/examples/controller/main /opt/espressif/esp-matter/examples/controller/paa_cert /opt/espressif/esp-matter/examples/controller/CMakeLists.txt .
  cp -f /opt/espressif/esp-matter/examples/controller/partitions*.csv /opt/espressif/esp-matter/examples/controller/sdkconfig.defaults .
  python3 /poc/patch-app-main.py main/app_main.cpp
  cp /poc/paa_cert/*.der paa_cert/
  cat /poc/main-extra.cmake >> main/CMakeLists.txt
  sed -i "/^CONFIG_IDF_TARGET=/d; /^CONFIG_ESPTOOLPY_FLASHSIZE_8MB/d; /^CONFIG_SPIRAM_MODE_OCT/d" sdkconfig.defaults
  HASH="$(cat sdkconfig.defaults /poc/sdkconfig.defaults.c5 | md5sum | cut -c1-12)"
  if [ ! -f .cfg-hash ] || [ "$(cat .cfg-hash)" != "$HASH" ] || [ ! -f sdkconfig ]; then
    rm -rf sdkconfig build
    idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;/poc/sdkconfig.defaults.c5" set-target esp32c5
    echo "$HASH" > .cfg-hash
  fi
  idf.py build
  (cd build && python -m esptool --chip esp32c5 merge_bin -o /out/controller-esp32c5.bin @flash_args)
  cp sdkconfig /out/sdkconfig.used; cp build/controller.elf /out/controller.elf
  idf.py size > /out/size.txt 2>&1 || true
  chmod -R a+rwX /out
'
