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
  char message[256] = {};
};

PairStatus pair_status();
// Profil bieżącej albo ostatniej próby parowania ("auto", "otaprovider"...); pusty przed pierwszą próbą.
const char* pair_profile();

// Rozpoczyna parowanie (asynchronicznie). profile: "auto" (rozpoznanie typu), "cover2" (jak auto, ale dwa przekaźniki = jedna roleta
// góra/dół), "grillplats" (przekaźnik + licznik), "relay" (przekaźnik, endpoint 1), "light"/"rgb" albo "none" (bez kanału: urządzenie
// na zapas do późniejszej zamiany, bez restartu) albo "otaprovider" (dostawca aktualizacji OTA: moduł ESP32-C6 z ota-provider/, przez
// Wi-Fi, bez kanałów i bez restartu; tylko przy tym profilu bramka przyjmuje testowy certyfikat urządzenia o VID/PID 0xFFF1/0x8000).
// Węzłowi nadawany jest kolejny wolny numer. Po sukcesie kanały trafiają do rejestru, a bramka restartuje się, żeby je
// zarejestrować w SUPLA.
// group >= 0: nowa żarówka trafia do tej grupy świateł zamiast dostawać własny kanał.
// replace_node != 0: nowe urządzenie zastępuje ten węzeł (przejmuje jego kanały i miejsca w grupach; typ zawsze rozpoznawany).
// name (opcjonalna, do 71 bajtów UTF-8 jak nazwa kanału w panelu): nazwa nowych kanałów, a więc też ich nazwa początkowa w SUPLA
// (pierwszy kanał: sama nazwa, kolejne: nazwa z rodzajem, np. „Lampa salon - licznik”), albo nazwa nowego pilota. Pomijana przy
// dostawcy OTA, profilu „none”, zamianie i żarówce do grupy.
esp_err_t pair_start(const char* payload, const char* profile, int group = -1, uint64_t replace_node = 0, const char* name = nullptr);
// Przerywa bieżącą próbę parowania (stan „w toku”); stos Matter zwalnia ją przy następnej próbie.
void pair_cancel();
// Ponawia ostatnią próbę parowania z tym samym kodem i ustawieniami (kod tylko w RAM, ginie po restarcie).
bool pair_can_retry();
esp_err_t pair_retry();

// Czy istnieje aktywna sieć Thread; tworzy nową (losowy kanał) i uruchamia ją.
bool thread_active();
esp_err_t thread_create();
// Rozpoznaje typ już sparowanego urządzenia (odczyt klastrów) i dopisuje jego kanały; potem restart bramki.
// dry = true: tylko loguje, jakie kanały zostałyby dodane (nic nie zapisuje).
// replace_node != 0: zamiast dopisywać kanały, podpina węzeł pod kanały węzła replace_node (np. urządzenie sparowane wcześniej bez kanału).
// cover_relays: dwa pierwsze przekaźniki urządzenia tworzą jeden kanał rolety (góra/dół) zamiast dwóch kanałów przekaźnika.
esp_err_t detect_start(uint64_t node, bool dry = false, int group = -1, uint64_t replace_node = 0, bool cover_relays = false);

// Planuje restart bramki za podaną liczbę milisekund.
void schedule_restart(uint32_t delay_ms);

}  // namespace m2s
