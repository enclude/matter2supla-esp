// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Okno godzinowe reguły („tylko w godzinach od-do”, opcjonalnie w wybrane dni tygodnia). Sama logika, bez ESP-IDF: plik da się
// skompilować i sprawdzić na komputerze (g++). Czas lokalny bramki dostarcza m2s_clock.h.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace m2s {

constexpr uint16_t kMinutesPerDay = 24 * 60;
constexpr uint8_t kWindowAllDays = 0x7F;

// Zapisywane w NVS (bloby "rwin" i "lwin", 8 B na rekord): układu pól nie wolno zmieniać.
struct RuleWindow {
  uint16_t from;  // początek: minuta doby 0..1439 (czas lokalny), należy do okna
  uint16_t to;    // koniec: minuta doby 0..1439, już poza oknem; to < from = okno przez północ; to == from = cała doba
  uint8_t days;   // dni, w których okno się ZACZYNA: bit 0 = poniedziałek ... bit 6 = niedziela; 0x7F = codziennie
  uint8_t reserved[3];
};
static_assert(sizeof(RuleWindow) == 8, "RuleWindow jest zapisywana w NVS");

inline bool window_valid(const RuleWindow& w) {
  return w.from < kMinutesPerDay && w.to < kMinutesPerDay && w.days != 0 && (w.days & ~kWindowAllDays) == 0;
}

// Długość okna w minutach: 1..1440.
inline int window_length(const RuleWindow& w) {
  const int len = (static_cast<int>(w.to) - static_cast<int>(w.from) + kMinutesPerDay) % kMinutesPerDay;
  return len == 0 ? kMinutesPerDay : len;
}

// Czy chwila (dzień tygodnia: 0 = poniedziałek ... 6 = niedziela, minuta doby 0..1439) mieści się w oknie. Okno należy do dnia,
// w którym się zaczyna: „pt 22:00-6:00” obejmuje sobotę do 6:00, a „pn-pt 22:00-6:00” nie obejmuje poniedziałku 0:00-6:00.
// Zły rekord (window_valid = false) nie obejmuje żadnej chwili.
inline bool window_contains(const RuleWindow& w, int wday, int minute) {
  if (!window_valid(w) || wday < 0 || wday > 6 || minute < 0 || minute >= kMinutesPerDay) return false;
  const int len = window_length(w), yesterday = (wday + 6) % 7;
  if ((w.days & (1u << wday)) && minute >= w.from && minute - w.from < len) return true;                     // okno zaczęte dziś
  if ((w.days & (1u << yesterday)) && minute + kMinutesPerDay - w.from < len) return true;                   // okno zaczęte wczoraj
  return false;
}

// Godzina z tekstu „H”, „HH”, „H:MM” albo „HH:MM” (także pole <input type=time>); „24:00” = 0:00 (koniec doby). false = zły zapis.
inline bool window_parse_time(const char* s, uint16_t* out) {
  int h = 0, m = 0, digits = 0;
  while (*s == ' ') s++;
  for (; *s >= '0' && *s <= '9' && digits < 2; s++, digits++) h = h * 10 + (*s - '0');
  if (digits == 0) return false;
  if (*s == ':' || *s == '.') {
    s++;
    if (!(s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9')) return false;
    m = (s[0] - '0') * 10 + (s[1] - '0');
    s += 2;
  }
  while (*s == ' ') s++;
  if (*s || m > 59 || h > 24 || (h == 24 && m != 0)) return false;
  *out = static_cast<uint16_t>((h % 24) * 60 + m);
  return true;
}

// Opis okna, np. „22:00-6:00, pn-pt”, „7:30-8:00, pn, śr, pt”, „cała doba, sb, nd”. ascii: bez polskich znaków (konsola).
inline void window_format(const RuleWindow& w, char* buf, size_t size, bool ascii = false) {
  if (!size) return;
  if (!window_valid(w)) {
    snprintf(buf, size, "okno uszkodzone");
    return;
  }
  static const char* const kDays[7] = {"pn", "wt", "śr", "cz", "pt", "sb", "nd"};
  static const char* const kDaysAscii[7] = {"pn", "wt", "sr", "cz", "pt", "sb", "nd"};
  const char* const* names = ascii ? kDaysAscii : kDays;
  size_t len = 0;
  auto put = [&](int n) { if (n > 0) len = len + static_cast<size_t>(n) < size ? len + static_cast<size_t>(n) : size - 1; };
  if (w.from == w.to && w.from == 0) put(snprintf(buf, size, "%s", ascii ? "cala doba" : "cała doba"));
  else if (w.from == w.to) put(snprintf(buf, size, "24 godziny od %u:%02u", w.from / 60u, w.from % 60u));
  else put(snprintf(buf, size, "%u:%02u-%u:%02u", w.from / 60u, w.from % 60u, w.to / 60u, w.to % 60u));
  if (w.days == kWindowAllDays) {
    put(snprintf(buf + len, size - len, ", codziennie"));
    return;
  }
  for (int d = 0; d < 7; d++) {
    if (!(w.days & (1u << d))) continue;
    int e = d;
    while (e + 1 < 7 && (w.days & (1u << (e + 1)))) e++;
    if (e - d >= 2) put(snprintf(buf + len, size - len, ", %s-%s", names[d], names[e]));  // co najmniej trzy dni z rzędu: zakres
    else for (int k = d; k <= e; k++) put(snprintf(buf + len, size - len, ", %s", names[k]));
    d = e;
  }
}

}  // namespace m2s
