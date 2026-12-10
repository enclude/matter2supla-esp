#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje `ot_rcp` (ESP-IDF) w wariancie UART (460800 bodów, ta sama prędkość, której używa bramka):
# - ESP32-C5: domyślna konfiguracja przykładu, UART0 na domyślnych pinach układu (RX = GPIO12, TX = GPIO11),
# - ESP32-C6: piny ustawione opcjami przykładu na RX = GPIO23, TX = GPIO22. Domyślne GPIO17/GPIO16 są na części płytek C6
#   połączone z mostkiem USB-UART (CH343), który blokuje linię RX radia (docs/okablowanie.md).
# Jedyna zmiana w kodzie przykładu to baner (wersja, układ, piny UART do bramki; na C6 także liczniki impulsów na obu liniach)
# wypisywany na konsolę przy starcie i co 10 s;
# razem z nim włączone są logi ESP-IDF (poziom INFO) i komunikat o awarii. Fabryczny przykład nie wypisuje nic, więc nie dało się
# odróżnić działającego radia od niewgranego. Konsola (115200 bodów) jest poza liniami do bramki:
# - ESP32-C5: wbudowany port USB układu (USB Serial/JTAG),
# - ESP32-C6: UART1 na pinach TX = GPIO16, RX = GPIO17 (gniazdo mostka USB-UART, nadruk „TX/RX”) oraz wbudowany port USB.
# Wynik: scalone obrazy wgrywane od adresu 0 i manifest; ESP Web Tools wybiera obraz według rozpoznanego układu.
# Uruchamiany w obrazie espressif/idf po export.sh.
set -euo pipefail
OUT="${1:?katalog wyjściowy}"
mkdir -p "$OUT"
IDF_VERSION="$(git -C "$IDF_PATH" describe --tags --always 2>/dev/null || echo unknown)"
TARGETS=(esp32c5 esp32c6)
declare -A FAMILY=([esp32c5]=ESP32-C5 [esp32c6]=ESP32-C6)
# Piny UART radia "RX TX"; brak wpisu = domyślny UART0 układu.
declare -A PINS=([esp32c6]="23 22")
# Opis pinów do banera i konsola: "uart <TX> <RX>" = UART1 na podanych pinach + wbudowany USB, "usb" = tylko wbudowany USB.
declare -A PINDESC=([esp32c5]="RX=GPIO12 TX=GPIO11" [esp32c6]="RX=GPIO23 TX=GPIO22")
declare -A CONSOLE=([esp32c5]="usb" [esp32c6]="uart 16 17")
builds=()
for target in "${TARGETS[@]}"; do
  work="/tmp/ot_rcp-$target-uart"
  rm -rf "$work"; cp -r "$IDF_PATH/examples/openthread/ot_rcp" "$work"; cd "$work"
  pins="${PINS[$target]:-}"
  if [ -n "$pins" ]; then
    read -r rx tx <<< "$pins"
    printf '\nCONFIG_OPENTHREAD_UART_PIN_MANUAL=y\nCONFIG_OPENTHREAD_UART_RX_PIN=%s\nCONFIG_OPENTHREAD_UART_TX_PIN=%s\n' "$rx" "$tx" >> sdkconfig.defaults
  fi
  # Logi na konsolę zamiast ciszy; późniejsze wpisy w sdkconfig.defaults zastępują wcześniejsze.
  printf '\nCONFIG_LOG_DEFAULT_LEVEL_NONE=n\nCONFIG_LOG_DEFAULT_LEVEL_INFO=y\nCONFIG_BOOTLOADER_LOG_LEVEL_ERROR=n\nCONFIG_BOOTLOADER_LOG_LEVEL_INFO=y\nCONFIG_ESP_SYSTEM_PANIC_SILENT_REBOOT=n\nCONFIG_ESP_SYSTEM_PANIC_PRINT_REBOOT=y\n' >> sdkconfig.defaults
  read -r con con_tx con_rx <<< "${CONSOLE[$target]}"
  if [ "$con" = uart ]; then
    printf 'CONFIG_ESP_CONSOLE_UART_CUSTOM=y\nCONFIG_ESP_CONSOLE_UART_CUSTOM_NUM_1=y\nCONFIG_ESP_CONSOLE_UART_TX_GPIO=%s\nCONFIG_ESP_CONSOLE_UART_RX_GPIO=%s\nCONFIG_ESP_CONSOLE_UART_BAUDRATE=115200\nCONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y\n' "$con_tx" "$con_rx" >> sdkconfig.defaults
  else
    printf 'CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y\n' >> sdkconfig.defaults
  fi
  # Baner: zadanie wypisujące jedną linię przy starcie i co 10 s (terminal otwarty po starcie też coś zobaczy).
  # Dla układów z wpisem w PINS baner podaje też liczniki zboczy na obu liniach UART do bramki (sprzętowy licznik impulsów PCNT,
  # bez udziału procesora): rosnący licznik RX = sygnał z bramki dochodzi do radia, rosnący TX = radio odpowiada. Na C5 liczników
  # nie ma: UART0 idzie tam przez IOMUX, a podpięcie licznika przełączyłoby pin na GPIO i odcięło radio od bramki.
  banner="Matter2Supla radio Thread (ot_rcp, ESP-IDF $IDF_VERSION, $target): UART do bramki ${PINDESC[$target]}, 460800 bodow"
  printf '\n#define M2S_BANNER "%s"\n' "$banner" >> main/esp_ot_rcp.c
  [ -n "$pins" ] && printf '#define M2S_RX_GPIO %s\n#define M2S_TX_GPIO %s\n' "$rx" "$tx" >> main/esp_ot_rcp.c
  cat >> main/esp_ot_rcp.c <<'BANNER'
#ifdef M2S_RX_GPIO
#include "driver/pulse_cnt.h"

// Licznik zboczy opadających na pinie (każdy bajt UART zaczyna się takim zboczem). Pin zostaje podłączony do UART.
static pcnt_unit_handle_t m2s_edge_counter(int gpio)
{
    pcnt_unit_config_t unit_config = { .low_limit = -1, .high_limit = 30000, .flags.accum_count = 1 };
    pcnt_chan_config_t chan_config = { .edge_gpio_num = gpio, .level_gpio_num = -1 };
    pcnt_unit_handle_t unit = NULL;
    pcnt_channel_handle_t chan = NULL;
    if (pcnt_new_unit(&unit_config, &unit) != ESP_OK || pcnt_new_channel(unit, &chan_config, &chan) != ESP_OK
        || pcnt_channel_set_edge_action(chan, PCNT_CHANNEL_EDGE_ACTION_HOLD, PCNT_CHANNEL_EDGE_ACTION_INCREASE) != ESP_OK
        || pcnt_unit_add_watch_point(unit, 30000) != ESP_OK || pcnt_unit_enable(unit) != ESP_OK
        || pcnt_unit_clear_count(unit) != ESP_OK || pcnt_unit_start(unit) != ESP_OK) {
        return NULL;
    }
    return unit;
}

static int m2s_edges(pcnt_unit_handle_t unit)
{
    int count = -1;
    if (unit != NULL) {
        pcnt_unit_get_count(unit, &count);
    }
    return count;
}
#endif

static void m2s_banner_task(void *arg)
{
    printf(M2S_BANNER "\n");
#ifdef M2S_RX_GPIO
    // Po starcie UART (esp_openthread_start), żeby jego konfiguracja pinów nie wyłączyła wejścia licznika na linii TX.
    vTaskDelay(pdMS_TO_TICKS(1000));
    pcnt_unit_handle_t rx = m2s_edge_counter(M2S_RX_GPIO);
    pcnt_unit_handle_t tx = m2s_edge_counter(M2S_TX_GPIO);
#endif
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10000));
#ifdef M2S_RX_GPIO
        printf(M2S_BANNER "; zbocza od startu: od bramki (RX) %d, do bramki (TX) %d\n", m2s_edges(rx), m2s_edges(tx));
#else
        printf(M2S_BANNER "\n");
#endif
    }
}

void m2s_banner_start(void)
{
    xTaskCreate(m2s_banner_task, "m2s_banner", 3072, NULL, 1, NULL);
}
BANNER
  grep -q 'ESP_ERROR_CHECK(esp_openthread_start(&config));' main/esp_ot_rcp.c || { echo "ot_rcp: nie ma miejsca na baner (zmienił się kod przykładu)" >&2; exit 1; }
  sed -i 's|^void app_main(void)|void m2s_banner_start(void);\n\nvoid app_main(void)|; s|    ESP_ERROR_CHECK(esp_openthread_start(&config));|    m2s_banner_start();\n    ESP_ERROR_CHECK(esp_openthread_start(\&config));|' main/esp_ot_rcp.c
  grep -q '^    m2s_banner_start();' main/esp_ot_rcp.c || { echo "ot_rcp: nie udało się wstawić banera" >&2; exit 1; }
  idf.py set-target "$target" >/dev/null
  idf.py build >/dev/null
  grep -q '^CONFIG_OPENTHREAD_RCP_UART=y' sdkconfig || { echo "ot_rcp dla $target nie używa UART" >&2; exit 1; }
  if [ -n "$pins" ]; then
    grep -q "^CONFIG_OPENTHREAD_UART_RX_PIN=$rx\$" sdkconfig && grep -q "^CONFIG_OPENTHREAD_UART_TX_PIN=$tx\$" sdkconfig \
      || { echo "ot_rcp dla $target nie ma pinów UART RX=$rx TX=$tx (opis okablowania zakłada te piny)" >&2; exit 1; }
  elif grep -q '^CONFIG_OPENTHREAD_UART_PIN_MANUAL=y' sdkconfig; then
    echo "ot_rcp dla $target ma ręcznie ustawione piny UART (opis okablowania zakłada domyślny UART0)" >&2; exit 1
  fi
  grep -q '^CONFIG_LOG_DEFAULT_LEVEL_INFO=y' sdkconfig || { echo "ot_rcp dla $target nie ma włączonych logów" >&2; exit 1; }
  if [ "$con" = uart ]; then
    grep -q '^CONFIG_ESP_CONSOLE_UART_NUM=1$' sdkconfig && grep -q "^CONFIG_ESP_CONSOLE_UART_TX_GPIO=$con_tx\$" sdkconfig \
      || { echo "ot_rcp dla $target: konsola nie jest na UART1 TX=GPIO$con_tx" >&2; exit 1; }
  else
    grep -q '^CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y' sdkconfig || { echo "ot_rcp dla $target: konsola nie jest na wbudowanym USB" >&2; exit 1; }
  fi
  name="ot_rcp-$target-uart.bin"
  (cd build && python -m esptool --chip "$target" merge_bin -o "$OUT/$name" @flash_args >/dev/null)
  desc="domyślny UART0"; [ -n "$pins" ] && desc="RX=GPIO$rx TX=GPIO$tx"
  echo "zbudowano $name ($(stat -c %s "$OUT/$name") B, piny UART: $desc)"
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
