#include "../gateway/main/m2s_window.h"
#include <cassert>
#include <cstring>

int main() {
  m2s::RuleWindow all_day{};
  all_day.days = m2s::kWindowAllDays;
  char text[128];
  m2s::window_format(all_day, text, sizeof(text));
  assert(std::strncmp(text, "cała doba", 9) == 0);
  m2s::RuleWindow full_from_eight{};
  full_from_eight.from = 8 * 60;
  full_from_eight.to = 8 * 60;
  full_from_eight.days = m2s::kWindowAllDays;
  m2s::window_format(full_from_eight, text, sizeof(text));
  assert(std::strncmp(text, "8:00-8:00", 9) == 0);
  m2s::window_format(full_from_eight, text, sizeof(text), true);
  assert(std::strncmp(text, "8:00-8:00", 9) == 0);
}
