// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Powiadomienia Pushover: zdarzenia czujników, gesty pilotów, progi pomiarów i zdarzenia samej bramki trafiają do kolejki,
// a osobne zadanie wysyła je przez HTTPS na api.pushover.net. Wysyłka nigdy nie blokuje sterowania; bez internetu wiadomość przepada.
// Reguły powiadomień są osobną listą, niezależną od akcji lokalnych (m2s_remote.h, m2s_rules.h).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "m2s_level.h"

namespace m2s {

constexpr int kMaxNotifyRules = 24;
// Rodzaje reguł i zdarzenia: numery są zapisywane w NVS, więc nie wolno ich zmieniać.
constexpr uint8_t kNotifySensor = 1;  // czujnik dwustanowy: src = kanał, event = kSensorEvOn / kSensorEvOff (m2s_rules.h)
constexpr uint8_t kNotifyRemote = 2;  // gest pilota: node = węzeł pilota, event = numer gestu
constexpr uint8_t kNotifyLevel = 3;   // próg pomiaru: src = kanał, what = kod pomiaru (m2s_level.h), event = kLevelAbove / kLevelBelow
constexpr uint8_t kNotifyRuleEnabled = 0x01;
// Zdarzenia bramki (maska w NotifyConfig::events).
constexpr uint8_t kNotifyEvOffline = 0x01;  // urządzenie niedostępne dłużej niż offline_min i jego powrót
constexpr uint8_t kNotifyEvBattery = 0x02;  // bateria czujnika albo pilota nie wyższa niż battery_pct
constexpr uint8_t kNotifyEvCrash = 0x04;    // restart bramki po awarii (wyjątek, watchdog, spadek napięcia)
constexpr uint8_t kNotifyEvUpdate = 0x08;   // dostępna nowa wersja firmware bramki i wynik aktualizacji urządzenia (m2s_ota)

struct NotifyRule {
  uint8_t type;
  uint8_t src;
  uint8_t event;
  uint8_t what;
  int32_t level;    // próg w setnych częściach jednostki
  uint64_t node;
  int8_t priority;  // -1 cichy, 0 zwykły, 1 ważny, 2 alarmowy (powtarzany do potwierdzenia)
  uint8_t flags;    // kNotifyRuleEnabled
  uint8_t minutes;  // próg: czas trwania „przez N minut”; 0 = od razu (tak też czytają się reguły sprzed dodania tego pola)
  uint8_t reserved;
  char text[68];    // własny tekst; "" = tekst domyślny
};

struct NotifyConfig {
  char token[36];   // klucz aplikacji Pushover (30 znaków)
  char user[36];    // klucz użytkownika albo grupy (30 znaków)
  char device[28];  // nazwa urządzenia Pushover; "" = wszystkie
  uint8_t enabled;
  uint8_t events;
  uint8_t offline_min;
  uint8_t battery_pct;
};

struct NotifyStatus {
  uint32_t sent, failed, dropped;
  int queued;
  bool sending;  // trwa wysyłanie wiadomości
  bool has_last, last_ok, blocked;  // blocked: Pushover odrzucił dane konta; wysyłka wstrzymana do poprawienia danych albo udanej próby
  int last_http;
  uint32_t last_ago_s;
  char last_error[100];
};

// Wczytuje konfigurację i reguły, uruchamia zadanie wysyłające. Wołać raz, przed startem zadania SUPLA.
void notify_start();
// Kopia konfiguracji razem z kluczami: nie wypisywać ich w całości (panel pokazuje końcówkę, logi nic).
void notify_get_config(NotifyConfig* out);
bool notify_configured();
// nullptr = bez zmiany. Klucze: dokładnie 30 liter i cyfr; device: do 25 znaków (litery, cyfry, _ i -) albo "".
bool notify_set_account(const char* token, const char* user, const char* device);
bool notify_clear_account();
bool notify_set_options(bool enabled, uint8_t events, int offline_min, int battery_pct);
void notify_status(NotifyStatus* out);

int notify_rule_count();
bool notify_rule_get(int index, NotifyRule* out);
// Dopisuje regułę (włączoną). Zwraca indeks albo -1 (złe źródło lub zdarzenie, próg albo czas poza zakresem, duplikat, brak miejsca).
int notify_rule_add(const NotifyRule& rule);
bool notify_rule_remove(int index);
bool notify_rule_set_enabled(int index, bool enabled);
// Opis źródła reguły do panelu, np. „3: Łazienka - czujnik zalania: wykryto wodę” (bez znaków specjalnych HTML zamienionych na encje).
void notify_rule_describe(const NotifyRule& rule, char* buf, size_t size);
// Reguła zadziała: jest włączona, a jej kanał albo pilot nadal istnieje.
bool notify_rule_active(int index);
// Wysyła wiadomość próbną (index -1) albo tekst reguły; pomija limity. false = brak danych konta albo pełna kolejka.
bool notify_test(int index);

// Zgłoszenia (z dowolnego zadania; tylko zapis do kolejki albo tablicy stanu).
void notify_on_sensor(int channel, uint8_t event);
void notify_on_gesture(uint64_t node, int gesture);
void notify_on_online(uint64_t node, bool online);
void notify_on_battery(uint64_t node, int percent);
void notify_on_update(const char* version);
// Wynik aktualizacji firmware urządzenia (m2s_ota); wysyłany przy zdarzeniu kNotifyEvUpdate. Pamiętany jest tylko ostatni.
void notify_on_device_update(const char* text);
// Wołane z pętli zadania SUPLA: progi pomiarów, urządzenia niedostępne, baterie, odroczone zapisy.
void notify_tick(uint32_t now_ms);

}  // namespace m2s
