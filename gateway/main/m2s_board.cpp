// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_board.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <sdkconfig.h>
#include <string.h>
#if CONFIG_OPENTHREAD_BORDER_ROUTER
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <esp_openthread_spinel.h>
#include <openthread/platform/radio.h>
#endif

static const char* TAG = "m2s_board";

// Rozmiar slotu aplikacji w układzie partycji DevKitC (partitions_m2s.csv); mniejszy slot = układ XIAO (partitions_m2s_xiao.csv).
constexpr uint32_t kDevkitSlotSize = 0x400000;

static const m2s_board_t kDevkit = {"ESP32-S3-DevKitC-1", 18, 17, 4, "GPIO18 (TX)", "GPIO17 (RX)"};
// XIAO ESP32-S3: piny dobrane do "kanapki" z XIAO ESP32-C6 (te same pozycje listew): D5 trafia w GPIO23 (RX) radia,
// D4 w GPIO22 (TX) radia, czyli w piny fabrycznego obrazu radia dla C6. D3 (GPIO4) nie ma po drugiej stronie pinu RST
// (w kanapce trafia w nieużywany GPIO21 radia); impuls open-drain jest tam nieszkodliwy, a D3 można połączyć przewodem z RST radia.
static const m2s_board_t kXiao = {"XIAO ESP32-S3", 6, 5, 4, "D5 (GPIO6, TX)", "D4 (GPIO5, RX)"};

const m2s_board_t* m2s_board(void) {
  static const m2s_board_t* board = nullptr;
  if (board) return board;
  const esp_partition_t* slot = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  board = (slot && slot->size < kDevkitSlotSize) ? &kXiao : &kDevkit;
  return board;
}

void m2s_board_init(void) {
  const m2s_board_t* board = m2s_board();
  ESP_LOGI(TAG, "plytka: %s, UART do radia TX=GPIO%d RX=GPIO%d", board->name, board->radio_tx_gpio, board->radio_rx_gpio);
  if (board == &kXiao) {
    // D6/D7 (GPIO43/GPIO44) to po resecie UART0 układu: GPIO43 jest wyjściem. W kanapce z XIAO ESP32-C6 trafia w wyjście konsoli
    // radia (GPIO16), więc oba piny przełączamy na wejścia (konsola bramki jest na wbudowanym porcie USB).
    gpio_reset_pin(GPIO_NUM_43);
    gpio_reset_pin(GPIO_NUM_44);
  }
}

// ---- antena radia (XIAO ESP32-C6) ---------------------------------------------------------------------------------------

uint8_t m2s_radio_antenna(void) {
  nvs_handle_t h;
  uint8_t mode = 0;
  if (nvs_open("m2s", NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_u8(h, "rant", &mode) != ESP_OK || mode > 2) mode = 0;
  nvs_close(h);
  return mode;
}

void m2s_radio_version(char* out, size_t size) {
  if (size == 0) return;
  out[0] = 0;
#if CONFIG_OPENTHREAD_BORDER_ROUTER
  esp_openthread_lock_acquire(portMAX_DELAY);
  otInstance* inst = esp_openthread_get_instance();
  const char* v = inst ? otPlatRadioGetVersionString(inst) : nullptr;
  if (v) strlcpy(out, v, size);
  esp_openthread_lock_release();
#endif
}

bool m2s_radio_board(char* board, size_t size, bool* antenna_switch) {
  static char version[128];
  if (size) board[0] = 0;
  if (antenna_switch) *antenna_switch = false;
  m2s_radio_version(version, sizeof(version));
  static const char kTag[] = "; m2s board=";
  const char* p = strstr(version, kTag);
  if (!p || size == 0) return false;
  p += sizeof(kTag) - 1;
  size_t n = strcspn(p, " ;");
  if (n == 0) return false;
  if (n >= size) n = size - 1;
  memcpy(board, p, n);
  board[n] = 0;
  if (antenna_switch) *antenna_switch = strstr(p, " ant") != nullptr;
  return true;
}

void m2s_radio_antenna_apply(void) {
#if CONFIG_OPENTHREAD_BORDER_ROUTER
  const uint8_t mode = m2s_radio_antenna();
  if (mode == 0) return;
  char version[8];
  m2s_radio_version(version, sizeof(version));
  if (!version[0]) return;  // radio nie odpowiada: nie ma do kogo wysyłać
  // Polecenie idzie właściwością Spinel przeznaczoną na polecenia konsoli radia; obraz radia Matter2Supla obsługuje w niej
  // tylko "m2sant 1" i "m2sant 2". Radio, które polecenia nie zna, odpowiada błędem (bez przerwy w pracy).
  esp_openthread_lock_acquire(portMAX_DELAY);
  esp_openthread_rcp_send_command(mode == 2 ? "m2sant 2" : "m2sant 1");
  esp_openthread_lock_release();
  ESP_LOGI(TAG, "antena radia: wyslano wybor %s", mode == 2 ? "zewnetrzna (u.FL)" : "na plytce");
#endif
}

bool m2s_radio_antenna_set(uint8_t mode) {
  if (mode > 2) return false;
  nvs_handle_t h;
  if (nvs_open("m2s", NVS_READWRITE, &h) != ESP_OK) return false;
  const bool ok = nvs_set_u8(h, "rant", mode) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  // Wysyłka w osobnym zadaniu: wymiana ze Spinel (czekanie na odpowiedź radia) potrzebuje więcej stosu, niż ma zadanie serwera
  // WWW, z którego przychodzi zapis z panelu (wysyłka wprost z niego przepełniała stos).
  if (ok) xTaskCreate([](void*) { m2s_radio_antenna_apply(); vTaskDelete(nullptr); }, "m2s_ant", 8192, nullptr, 3, nullptr);
  return ok;
}
