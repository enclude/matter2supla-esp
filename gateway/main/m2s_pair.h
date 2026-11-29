// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Parowanie urządzeń Matter (BLE + Thread) i tworzenie sieci Thread; wspólne dla konsoli i panelu WWW.
#pragma once

#include <esp_err.h>
#include <stdint.h>

namespace m2s {

enum class PairState { Idle, Running, Success, Failed };

struct PairStatus {
  PairState state = PairState::Idle;
  uint64_t node = 0;
  char message[120] = {};
};

PairStatus pair_status();

// Rozpoczyna parowanie (asynchronicznie). profile: "grillplats" (przekaźnik + licznik) albo "relay" (przekaźnik, endpoint 1).
// Węzłowi nadawany jest kolejny wolny numer. Po sukcesie kanały trafiają do rejestru, a bramka restartuje się, żeby je
// zarejestrować w SUPLA.
// group >= 0: nowa żarówka trafia do tej grupy świateł zamiast dostawać własny kanał.
esp_err_t pair_start(const char* payload, const char* profile, int group = -1);

// Czy istnieje aktywna sieć Thread; tworzy nową (losowy kanał) i uruchamia ją.
bool thread_active();
esp_err_t thread_create();
// Rozpoznaje typ już sparowanego urządzenia (odczyt klastrów) i dopisuje jego kanały; potem restart bramki.
// dry = true: tylko loguje, jakie kanały zostałyby dodane (nic nie zapisuje).
esp_err_t detect_start(uint64_t node, bool dry = false, int group = -1);

// Planuje restart bramki za podaną liczbę milisekund.
void schedule_restart(uint32_t delay_ms);

}  // namespace m2s
