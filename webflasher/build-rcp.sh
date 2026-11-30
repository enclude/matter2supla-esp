#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje `ot_rcp` (ESP-IDF, bez zmian w kodzie) dla ESP32-C5 w wariancie UART (UART0, 460800 bodów; domyślna konfiguracja przykładu,
# ta sama, której używa bramka). Wynik: scalony obraz wgrywany od adresu 0. Uruchamiany w obrazie espressif/idf po export.sh.
set -euo pipefail
OUT="${1:?katalog wyjściowy}"
mkdir -p "$OUT"
IDF_VERSION="$(git -C "$IDF_PATH" describe --tags --always 2>/dev/null || echo unknown)"
work=/tmp/ot_rcp-esp32c5-uart
rm -rf "$work"; cp -r "$IDF_PATH/examples/openthread/ot_rcp" "$work"; cd "$work"
idf.py set-target esp32c5 >/dev/null
idf.py build >/dev/null
grep -q '^CONFIG_OPENTHREAD_RCP_UART=y' sdkconfig || { echo "przykład ot_rcp nie używa UART" >&2; exit 1; }
(cd build && python -m esptool --chip esp32c5 merge_bin -o "$OUT/ot_rcp-esp32c5-uart.bin" @flash_args >/dev/null)
cat > "$OUT/manifest-radio.json" <<JSON
{
  "name": "Matter2Supla - radio Thread (ESP32-C5)",
  "version": "ot_rcp, ESP-IDF $IDF_VERSION",
  "new_install_prompt_erase": false,
  "new_install_improv_wait_time": 0,
  "builds": [
    {"chipFamily": "ESP32-C5", "serialType": "uart", "parts": [{"path": "ot_rcp-esp32c5-uart.bin", "offset": 0}]}
  ]
}
JSON
echo "$IDF_VERSION" > "$OUT/idf-version.txt"
(cd "$OUT" && sha256sum ./*.bin > SHA256SUMS)
echo "zbudowano ot_rcp-esp32c5-uart.bin ($(stat -c %s "$OUT/ot_rcp-esp32c5-uart.bin") B)"
