// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_board.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_partition.h>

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
