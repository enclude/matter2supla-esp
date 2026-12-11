#!/bin/bash
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
# Buduje `ot_rcp` (ESP-IDF) w wariancie UART (460800 bodów, ta sama prędkość, której używa bramka):
# - ESP32-C5: domyślna konfiguracja przykładu, UART0 na domyślnych pinach układu (RX = GPIO12, TX = GPIO11),
# - ESP32-C6: piny ustawione opcjami przykładu na RX = GPIO23, TX = GPIO22. Domyślne GPIO17/GPIO16 są na części płytek C6
#   połączone z mostkiem USB-UART (CH343), który blokuje linię RX radia (docs/pierwsze-kroki/okablowanie.md).
# Jedyna zmiana w kodzie przykładu to baner (wersja, układ, piny UART do bramki; na C6 także liczniki impulsów na obu liniach)
# wypisywany na konsolę przy starcie i co 10 s;
# razem z nim włączone są logi ESP-IDF (poziom INFO) i komunikat o awarii. Fabryczny przykład nie wypisuje nic, więc nie dało się
# odróżnić działającego radia od niewgranego. Konsola (115200 bodów) jest poza liniami do bramki:
# - ESP32-C5: wbudowany port USB układu (USB Serial/JTAG),
# - ESP32-C6: UART1 na pinach TX = GPIO16, RX = GPIO17 (gniazdo mostka USB-UART, nadruk „TX/RX”) oraz wbudowany port USB.
# Na C6 obraz rozpoznaje płytkę Seeed Studio XIAO ESP32-C6 i włącza jej przełącznik antenowy (antena na płytce); baner to potwierdza.
# Model płytki i obsługę wyboru anteny radio podaje też bramce w napisie wersji ("; m2s board=... ant").
# Wynik: scalone obrazy wgrywane od adresu 0 i manifest; ESP Web Tools wybiera obraz według rozpoznanego układu.
# Uruchamiany w obrazie espressif/idf po export.sh.
set -euo pipefail
OUT="${1:?katalog wyjściowy}"
mkdir -p "$OUT"
IDF_VERSION="$(git -C "$IDF_PATH" describe --tags --always 2>/dev/null || echo unknown)"
# Wpis "układ" albo "układ:wariant". Wariant xiao-ext: Seeed Studio XIAO ESP32-C6 z anteną zewnętrzną w gnieździe u.FL
# (osobny obraz i manifest manifest-radio-xiao-ext.json, bo strona rozpoznaje tylko układ, a wyboru anteny nie da się wykryć).
TARGETS=(esp32c5 esp32c6 esp32c6:xiao-ext)
declare -A FAMILY=([esp32c5]=ESP32-C5 [esp32c6]=ESP32-C6)
# Piny UART radia "RX TX"; brak wpisu = domyślny UART0 układu.
declare -A PINS=([esp32c6]="23 22")
# Opis pinów do banera i konsola: "uart <TX> <RX>" = UART1 na podanych pinach + wbudowany USB, "usb" = tylko wbudowany USB.
declare -A PINDESC=([esp32c5]="RX=GPIO12 TX=GPIO11" [esp32c6]="RX=GPIO23 TX=GPIO22")
declare -A CONSOLE=([esp32c5]="usb" [esp32c6]="uart 16 17")
# Łatka ESP-IDF (strona radia): polecenie z bramki przychodzi właściwością Spinel SPINEL_PROP_VENDOR_ESP_SET_CONSOLE_CMD. Fabrycznie
# obsługuje ją tylko opcja CONFIG_OPENTHREAD_RCP_SPINEL_CONSOLE, która przekierowuje całe wyjście konsoli radia do bramki (znika
# baner na porcie USB), więc zostaje wyłączona, a właściwość trafia do funkcji z obrazu radia (wybór anteny XIAO ESP32-C6).
python3 - "$IDF_PATH/components/openthread/src/ncp/esp_openthread_ncp.cpp" <<'PATCH'
import sys
path = sys.argv[1]
src = open(path, encoding="utf-8").read()
if "m2s_rcp_command_cb" not in src:
    decl = '#include "ncp_base.hpp"\n'
    anchor = '#endif // CONFIG_OPENTHREAD_RCP_SPINEL_CONSOLE\n\n    default:\n        error = OT_ERROR_NOT_FOUND;'
    if src.count(decl) != 1 or src.count(anchor) != 1:
        sys.exit("esp_openthread_ncp.cpp: nie ma miejsca na polecenie wyboru anteny (zmienił się kod ESP-IDF)")
    src = src.replace(decl, decl + '\nextern "C" {\nbool (*m2s_rcp_command_cb)(const char *cmd, uint16_t len) = nullptr;\n}\n')
    src = src.replace(anchor, """#endif // CONFIG_OPENTHREAD_RCP_SPINEL_CONSOLE
#if !CONFIG_OPENTHREAD_RCP_SPINEL_CONSOLE
    case SPINEL_PROP_VENDOR_ESP_SET_CONSOLE_CMD: {
        const uint8_t *data = nullptr;
        uint16_t len = 0;
        mDecoder.ReadDataWithLen(data, len);
        if (m2s_rcp_command_cb == nullptr || !m2s_rcp_command_cb(reinterpret_cast<const char *>(data), len)) {
            error = OT_ERROR_NOT_FOUND;
        }
        break;
    }
#endif

    default:
        error = OT_ERROR_NOT_FOUND;""")
    open(path, "w", encoding="utf-8").write(src)
PATCH
# Druga łatka (OpenThread, strona radia): wersję radia, o którą bramka pyta przy starcie (właściwość Spinel NCP_VERSION), podaje
# funkcja z obrazu radia. Dopisuje ona do fabrycznego napisu model płytki i jej możliwości, np. "; m2s board=xiao-esp32c6 ant"
# (ant = płytka ma przełącznik antenowy sterowany poleceniem m2sant). Bramka pokazuje to w panelu.
python3 - "$IDF_PATH/components/openthread/openthread/src/ncp/ncp_base.cpp" <<'PATCH'
import sys
path = sys.argv[1]
src = open(path, encoding="utf-8").read()
if "m2s_rcp_version_cb" not in src:
    anchor = 'template <> otError NcpBase::HandlePropertyGet<SPINEL_PROP_NCP_VERSION>(void)\n{\n    return mEncoder.WriteUtf8(otGetVersionString());\n}'
    if src.count(anchor) != 1:
        sys.exit("ncp_base.cpp: nie ma miejsca na wersję radia z modelem płytki (zmienił się kod OpenThread)")
    src = src.replace(anchor, 'extern "C" {\nconst char *(*m2s_rcp_version_cb)(void) = nullptr;\n}\n\n'
                      'template <> otError NcpBase::HandlePropertyGet<SPINEL_PROP_NCP_VERSION>(void)\n{\n'
                      '    return mEncoder.WriteUtf8(m2s_rcp_version_cb != nullptr ? m2s_rcp_version_cb() : otGetVersionString());\n}')
    open(path, "w", encoding="utf-8").write(src)
PATCH
builds=()
for entry in "${TARGETS[@]}"; do
  target="${entry%%:*}"; variant=""; [ "$entry" != "$target" ] && variant="${entry#*:}"
  suffix="${variant:+-$variant}"
  work="/tmp/ot_rcp-$target-uart$suffix"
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
  [ "$variant" = xiao-ext ] && printf '#define M2S_XIAO_EXT_ANTENNA 1\n' >> main/esp_ot_rcp.c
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

static const char *m2s_antenna = "";

// Wersja radia podawana bramce: fabryczny napis OpenThread z dopisanym modelem płytki i jej możliwościami (łatka ncp_base.cpp
// wyżej w tym skrypcie). Rozpoznać da się tylko XIAO ESP32-C6 (po rezystorach przełącznika antenowego); pozostałe płytki
// przedstawiają się samym układem. Bufor bramki na ten napis ma 128 bajtów, więc w razie potrzeby skracana jest część fabryczna.
#include <stdio.h>
#include <openthread/instance.h>
extern const char *(*m2s_rcp_version_cb)(void);
static char m2s_version[120];
static const char *m2s_rcp_version(void) { return m2s_version; }
static void m2s_version_set(const char *board, bool antenna_switch)
{
    char tag[48];
    int tag_len = snprintf(tag, sizeof(tag), "; m2s board=%s%s", board, antenna_switch ? " ant" : "");
    snprintf(m2s_version, sizeof(m2s_version), "%.*s%s", (int)sizeof(m2s_version) - 1 - tag_len, otGetVersionString(), tag);
    m2s_rcp_version_cb = m2s_rcp_version;
}

#if CONFIG_IDF_TARGET_ESP32C6
#include <string.h>
#include "driver/gpio.h"

// Wybór anteny z bramki (panel, zakładka Zaawansowane): bramka wysyła "m2sant 1" (antena na płytce) albo "m2sant 2" (gniazdo
// u.FL) właściwością Spinel przeznaczoną na polecenia konsoli radia; odbiera ją łatka w esp_openthread_ncp.cpp (niżej w tym
// skrypcie) i woła tę funkcję. Działa tylko na rozpoznanej płytce XIAO ESP32-C6 (albo w obrazie xiao-ext); inne płytki C6
// odrzucają polecenie i nie ruszają pinów. Wybór nie jest zapisywany w radiu: bramka wysyła go po każdym swoim starcie.
extern bool (*m2s_rcp_command_cb)(const char *cmd, uint16_t len);
static bool m2s_xiao = false;

static bool m2s_rcp_command(const char *cmd, uint16_t len)
{
    if (!m2s_xiao || len != 8 || memcmp(cmd, "m2sant ", 7) != 0 || (cmd[7] != '1' && cmd[7] != '2')) {
        return false;
    }
    bool ext = cmd[7] == '2';
    gpio_set_level(GPIO_NUM_14, ext ? 1 : 0);
    m2s_antenna = ext ? "; XIAO ESP32-C6: antena zewnetrzna u.FL (GPIO3=0, GPIO14=1), wybor z bramki"
                      : "; XIAO ESP32-C6: antena na plytce wlaczona (GPIO3=0, GPIO14=0), wybor z bramki";
    return true;
}

// Seeed Studio XIAO ESP32-C6 ma przełącznik antenowy zasilany dopiero po podaniu stanu niskiego na GPIO3 (GPIO14: 0 = antena
// ceramiczna na płytce, 1 = gniazdo u.FL). Bez tego radio pracuje przez wyłączony przełącznik, z dużo słabszym sygnałem.
// Płytkę rozpoznajemy po jej rezystorach: GPIO3 ma zewnętrzne podciągnięcie 10 kΩ do 3,3 V, GPIO14 ściągnięcie 5,1 kΩ do masy;
// oba wygrywają ze słabymi (ok. 45 kΩ) rezystorami wewnętrznymi włączonymi na czas próby w przeciwną stronę. Na innych płytkach
// C6 te piny są wolne i po próbie zostają wejściami.
// Wariant z M2S_XIAO_EXT_ANTENNA (osobny obraz dla XIAO z anteną w gnieździe u.FL) nie rozpoznaje płytki: zawsze włącza
// przełącznik i wybiera gniazdo u.FL.
static void m2s_xiao_antenna(void)
{
    m2s_rcp_command_cb = m2s_rcp_command;
#ifdef M2S_XIAO_EXT_ANTENNA
    m2s_xiao = true;
    gpio_set_level(GPIO_NUM_3, 0);
    gpio_set_direction(GPIO_NUM_3, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_14, 1);
    gpio_set_direction(GPIO_NUM_14, GPIO_MODE_OUTPUT);
    m2s_antenna = "; XIAO ESP32-C6: antena zewnetrzna u.FL (GPIO3=0, GPIO14=1)";
#else
    gpio_config_t in = { .pin_bit_mask = (1ULL << 3) | (1ULL << 14), .mode = GPIO_MODE_INPUT };
    gpio_config(&in);
    gpio_set_pull_mode(GPIO_NUM_3, GPIO_PULLDOWN_ONLY);
    gpio_set_pull_mode(GPIO_NUM_14, GPIO_PULLUP_ONLY);
    vTaskDelay(pdMS_TO_TICKS(5));
    bool xiao = gpio_get_level(GPIO_NUM_3) == 1 && gpio_get_level(GPIO_NUM_14) == 0;
    gpio_set_pull_mode(GPIO_NUM_3, GPIO_FLOATING);
    gpio_set_pull_mode(GPIO_NUM_14, GPIO_FLOATING);
    if (!xiao) {
        return;
    }
    m2s_xiao = true;
    gpio_set_level(GPIO_NUM_3, 0);
    gpio_set_direction(GPIO_NUM_3, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_14, 0);
    gpio_set_direction(GPIO_NUM_14, GPIO_MODE_OUTPUT);
    m2s_antenna = "; XIAO ESP32-C6: antena na plytce wlaczona (GPIO3=0, GPIO14=0)";
#endif
}
#endif

static void m2s_banner_task(void *arg)
{
    printf(M2S_BANNER "%s\n", m2s_antenna);
#ifdef M2S_RX_GPIO
    // Po starcie UART (esp_openthread_start), żeby jego konfiguracja pinów nie wyłączyła wejścia licznika na linii TX.
    vTaskDelay(pdMS_TO_TICKS(1000));
    pcnt_unit_handle_t rx = m2s_edge_counter(M2S_RX_GPIO);
    pcnt_unit_handle_t tx = m2s_edge_counter(M2S_TX_GPIO);
#endif
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10000));
#ifdef M2S_RX_GPIO
        printf(M2S_BANNER "%s; zbocza od startu: od bramki (RX) %d, do bramki (TX) %d\n", m2s_antenna, m2s_edges(rx), m2s_edges(tx));
#else
        printf(M2S_BANNER "%s\n", m2s_antenna);
#endif
    }
}

void m2s_banner_start(void)
{
#if CONFIG_IDF_TARGET_ESP32C6
    m2s_xiao_antenna();   // przed startem radia (esp_openthread_start)
    m2s_version_set(m2s_xiao ? "xiao-esp32c6" : CONFIG_IDF_TARGET, m2s_xiao);
#else
    m2s_version_set(CONFIG_IDF_TARGET, false);
#endif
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
  name="ot_rcp-$target-uart$suffix.bin"
  (cd build && python -m esptool --chip "$target" merge_bin -o "$OUT/$name" @flash_args >/dev/null)
  desc="domyślny UART0"; [ -n "$pins" ] && desc="RX=GPIO$rx TX=GPIO$tx"
  echo "zbudowano $name ($(stat -c %s "$OUT/$name") B, piny UART: $desc)"
  # Bez "serialType": obraz pasuje do każdego portu (mostek USB-UART i wbudowany USB Serial/JTAG). Port wgrywania nie ma znaczenia,
  # bo radio i tak rozmawia z bramką przez UART0; z "serialType": "uart" ESP Web Tools odrzucał płytkę na porcie USB („not supported”).
  if [ -z "$variant" ]; then
    builds+=("    {\"chipFamily\": \"${FAMILY[$target]}\", \"parts\": [{\"path\": \"$name\", \"offset\": 0}]}")
  else
    cat > "$OUT/manifest-radio-$variant.json" <<JSON
{
  "name": "Matter2Supla - radio Thread (XIAO ESP32-C6, antena zewnętrzna)",
  "version": "ot_rcp, ESP-IDF $IDF_VERSION",
  "new_install_prompt_erase": false,
  "new_install_improv_wait_time": 0,
  "builds": [
    {"chipFamily": "${FAMILY[$target]}", "parts": [{"path": "$name", "offset": 0}]}
  ]
}
JSON
  fi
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
