// SPDX-License-Identifier: GPL-2.0-or-later
#include "../gateway/main/m2s_window.h"
#include <cassert>
#include <cstring>

int main() {
  m2s::RuleWindow all_day{};
  all_day.days = m2s::kWindowAllDays;
  char text[128];
  m2s::window_format(all_day, text, sizeof(text));
  assert(std::strcmp(text, "cała doba, codziennie") == 0);
  m2s::RuleWindow full_from_eight{};
  full_from_eight.from = 8 * 60;
  full_from_eight.to = 8 * 60;
  full_from_eight.days = 1;
  assert(!m2s::window_contains(full_from_eight, 0, 479));
  assert(m2s::window_contains(full_from_eight, 0, 480));
  assert(m2s::window_contains(full_from_eight, 1, 479));
  assert(!m2s::window_contains(full_from_eight, 1, 480));
  m2s::window_format(full_from_eight, text, sizeof(text));
  assert(std::strcmp(text, "24 godziny od 8:00, pn") == 0);
  m2s::window_format(full_from_eight, text, sizeof(text), true);
  assert(std::strcmp(text, "24 godziny od 8:00, pn") == 0);
}
