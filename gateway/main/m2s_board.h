// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Wariant płytki bramki. Plik aplikacji (OTA) jest wspólny dla wszystkich płytek, a piny do radia Thread są wybierane przy starcie.
// Płytkę wskazuje układ partycji wgrany przy pierwszej instalacji (obraz scalony wybrany na stronie wgrywania):
// - sloty aplikacji po 4 MB (partitions_m2s.csv, flash 16 MB): ESP32-S3-DevKitC-1 N16R8,
// - sloty mniejsze (partitions_m2s_xiao.csv, flash 8 MB): Seeed Studio XIAO ESP32-S3.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

// Antena radia Thread na Seeed Studio XIAO ESP32-C6 (przełącznik antenowy sterowany przez firmware radia):
// 0 = bez zmian (decyduje obraz radia), 1 = ceramiczna na płytce, 2 = gniazdo u.FL. Wybór jest w NVS (m2s/rant), a bramka wysyła
// go radiu poleceniem Spinel po starcie i po zmianie. Radio inne niż XIAO C6 albo ze starszym obrazem odrzuca polecenie bez skutków.
uint8_t m2s_radio_antenna(void);
bool m2s_radio_antenna_set(uint8_t mode);  // zapis i wysłanie do radia
void m2s_radio_antenna_apply(void);        // wysłanie zapisanego wyboru (po starcie radia)
// Wersja firmware radia (np. "openthread-esp32/...; esp32c6; ...") albo "", gdy radio jeszcze nie odpowiedziało.
void m2s_radio_version(char *out, size_t size);
// Model płytki radia z napisu wersji (obraz radia Matter2Supla dopisuje "; m2s board=<model>[ ant]"). Zwraca false, gdy radio nie
// odpowiada albo ma obraz bez tej informacji (board = ""). antenna_switch: płytka ma przełącznik antenowy sterowany z bramki.
bool m2s_radio_board(char *board, size_t size, bool *antenna_switch);

#ifdef __cplusplus
}
#endif
