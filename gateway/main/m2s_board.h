// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Wariant płytki bramki. Plik aplikacji (OTA) jest wspólny dla wszystkich płytek, a piny do radia Thread są wybierane przy starcie.
// Płytkę wskazuje układ partycji wgrany przy pierwszej instalacji (obraz scalony wybrany na stronie wgrywania):
// - sloty aplikacji po 4 MB (partitions_m2s.csv, flash 16 MB): ESP32-S3-DevKitC-1 N16R8,
// - sloty mniejsze (partitions_m2s_xiao.csv, flash 8 MB): Seeed Studio XIAO ESP32-S3.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;    // nazwa płytki do logów i stron
    int radio_tx_gpio;   // UART do radia: wyjście bramki (do RX radia)
    int radio_rx_gpio;   // UART do radia: wejście bramki (z TX radia)
    int radio_rst_gpio;  // impuls zerujący radio (open-drain), -1 = brak
    const char *tx_label;  // opis pinu na stronie ratunkowej, np. "GPIO18 (TX)"
    const char *rx_label;
} m2s_board_t;

// Rozpoznana płytka (wynik zapamiętany po pierwszym wywołaniu).
const m2s_board_t *m2s_board(void);
// Jednorazowe przygotowanie pinów płytki; wołać na początku startu.
void m2s_board_init(void);

#ifdef __cplusplus
}
#endif
