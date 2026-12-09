#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje `ot_rcp` (ESP-IDF, bez zmian w kodzie) w wariancie UART (UART0 na domyślnych pinach układu, 460800 bodów; domyślna
# konfiguracja przykładu, ta sama, której używa bramka) dla ESP32-C5 (sprawdzony z bramką) i ESP32-C6 (niesprawdzony).
# Wynik: scalone obrazy wgrywane od adresu 0 i manifest; ESP Web Tools wybiera obraz według rozpoznanego układu.
# Uruchamiany w obrazie espressif/idf po export.sh.
set -euo pipefail
OUT="${1:?katalog wyjściowy}"
mkdir -p "$OUT"
IDF_VERSION="$(git -C "$IDF_PATH" describe --tags --always 2>/dev/null || echo unknown)"
TARGETS=(esp32c5 esp32c6)
declare -A FAMILY=([esp32c5]=ESP32-C5 [esp32c6]=ESP32-C6)
builds=()
for target in "${TARGETS[@]}"; do
  work="/tmp/ot_rcp-$target-uart"
  rm -rf "$work"; cp -r "$IDF_PATH/examples/openthread/ot_rcp" "$work"; cd "$work"
  idf.py set-target "$target" >/dev/null
  idf.py build >/dev/null
  grep -q '^CONFIG_OPENTHREAD_RCP_UART=y' sdkconfig || { echo "ot_rcp dla $target nie używa UART" >&2; exit 1; }
  if grep -q '^CONFIG_OPENTHREAD_UART_PIN_MANUAL=y' sdkconfig; then
    echo "ot_rcp dla $target ma ręcznie ustawione piny UART (opis okablowania zakłada domyślny UART0)" >&2; exit 1
  fi
  name="ot_rcp-$target-uart.bin"
  (cd build && python -m esptool --chip "$target" merge_bin -o "$OUT/$name" @flash_args >/dev/null)
  echo "zbudowano $name ($(stat -c %s "$OUT/$name") B)"
  # Bez "serialType": obraz pasuje do każdego portu (mostek USB-UART i wbudowany USB Serial/JTAG). Port wgrywania nie ma znaczenia,
  # bo radio i tak rozmawia z bramką przez UART0; z "serialType": "uart" ESP Web Tools odrzucał płytkę na porcie USB („not supported”).
  builds+=("    {\"chipFamily\": \"${FAMILY[$target]}\", \"parts\": [{\"path\": \"$name\", \"offset\": 0}]}")
done
{
  echo '{'
  echo '  "name": "Matter2Supla - radio Thread (ESP32-C5 / ESP32-C6)",'
  echo "  \"version\": \"ot_rcp, ESP-IDF $IDF_VERSION\","
  echo '  "new_install_prompt_erase": false,'
  echo '  "new_install_improv_wait_time": 0,'
  echo '  "builds": ['
  for i in "${!builds[@]}"; do
    sep=','; [ "$i" -eq $((${#builds[@]} - 1)) ] && sep=''
    echo "${builds[$i]}$sep"
  done
  echo '  ]'
  echo '}'
} > "$OUT/manifest-radio.json"
echo "$IDF_VERSION" > "$OUT/idf-version.txt"
(cd "$OUT" && sha256sum ./*.bin > SHA256SUMS)
