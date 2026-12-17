// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_addr.h"
#include "m2s_notify.h"
#include "m2s_devinfo.h"
#include "m2s_mem.h"
#include "m2s_auth.h"
#include "m2s_chdel.h"
#include "m2s_console.h"

#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_console.h>
#include <esp_matter_controller_pairing_command.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <openthread/dataset.h>
#include <stdlib.h>
#include <string.h>

#include "m2s_ota.h"
#include "m2s_pair.h"
#include "m2s_remote.h"
#include "m2s_clock.h"
#include "m2s_rules.h"
#include "m2s_stats.h"
#include "m2s_supla.h"

using namespace esp_matter;

static esp_err_t cmd_pair(int argc, char** argv) {
  if (argc < 2) {
    printf("uzycie: m2s pair <MT:kod|11 cyfr> [auto|cover2|grillplats|relay|light|rgb|none|otaprovider] [group <numer>] [replace <wezel>] [name <nazwa...>]   (cover2 = dwa przekazniki jako roleta gora/dol; none = bez kanalu, na zapas; otaprovider = dostawca aktualizacji ESP32-C5/C6; group = do grupy swiatel; replace = zamiana urzadzenia; name = nazwa nowych kanalow lub pilota, zawsze na koncu, reszta wiersza)\n");
    return ESP_ERR_INVALID_ARG;
  }
  // m2s pair <kod> [profil] [group <numer grupy>] [replace <węzeł>] [name <nazwa...>]
  // „name” zawsze na końcu: nazwą jest cała reszta wiersza (także ze spacjami, bez cudzysłowów), więc słowa profilu w nazwie nie przeszkadzają.
  int group = -1;
  uint64_t replace = 0;
  const char* profile = "auto";
  char name[2 * m2s::kChannelNameMax] = {};
  for (int i = 2; i < argc; i++) {
    if (strcmp(argv[i], "group") == 0 && i + 1 < argc) { group = atoi(argv[++i]); continue; }
    if (strcmp(argv[i], "replace") == 0 && i + 1 < argc) { replace = strtoull(argv[++i], nullptr, 10); continue; }
    if (strcmp(argv[i], "name") == 0 && i + 1 < argc) {
      for (int k = i + 1; k < argc; k++) {
        const size_t n = strlen(name);
        snprintf(name + n, sizeof(name) - n, "%s%s", n ? " " : "", argv[k]);
      }
      break;
    }
    profile = argv[i];
  }
  esp_err_t err = m2s::pair_start(argv[1], profile, group, replace, name);
  m2s::PairStatus st = m2s::pair_status();
  printf("m2s: %s (wezel %llu)\n", st.message, (unsigned long long)st.node);
  return err;
}

static void restart_task(void*) {
  vTaskDelay(pdMS_TO_TICKS(1000));
  esp_restart();
}

static esp_err_t cmd_add(int argc, char** argv) {
  if (argc < 3) {
    printf("uzycie: m2s add <node-id> grillplats | m2s add <node-id> <endpoint> relay|meter|light|rgb|climate|temp|co2|pm25|leak|motion|contact|cover | m2s add <node-id> <endpoint gora> cover2 <endpoint dol>\n");
    return ESP_ERR_INVALID_ARG;
  }
  uint64_t node = strtoull(argv[1], nullptr, 0);
  bool added = false;
  if (strcmp(argv[2], "grillplats") == 0) {
    // GRILLPLATS: przekaźnik na endpoincie 1 i licznik energii na endpoincie 2 (kolejność = numery kanałów SUPLA).
    added |= m2s::registry_add(node, 1, m2s::kKindRelay);
    added |= m2s::registry_add(node, 2, m2s::kKindMeter);
  } else if (argc >= 5 && strcmp(argv[3], "cover2") == 0) {
    // Roleta na dwóch przekaźnikach: endpoint „góra” i „dół”.
    const uint16_t up = static_cast<uint16_t>(strtoul(argv[2], nullptr, 0)), down = static_cast<uint16_t>(strtoul(argv[4], nullptr, 0));
    if (up == down) {
      printf("m2s: endpointy gora i dol musza byc rozne\n");
      return ESP_ERR_INVALID_ARG;
    }
    added = m2s::registry_add(node, up, m2s::kKindCoverRelays, down);
  } else if (argc >= 4 && strcmp(argv[3], "cover") == 0) {
    added = m2s::registry_add(node, static_cast<uint16_t>(strtoul(argv[2], nullptr, 0)), m2s::kKindCover);
  } else {
    uint16_t endpoint = static_cast<uint16_t>(strtoul(argv[2], nullptr, 0));
    uint8_t kind = (argc >= 4 && strcmp(argv[3], "meter") == 0) ? m2s::kKindMeter : ((argc >= 4 && strcmp(argv[3], "light") == 0) ? m2s::kKindLight : ((argc >= 4 && strcmp(argv[3], "rgb") == 0) ? m2s::kKindRgbLight :
        (argc >= 4 && strcmp(argv[3], "climate") == 0) ? m2s::kKindClimate : (argc >= 4 && strcmp(argv[3], "temp") == 0) ? m2s::kKindThermo :
        (argc >= 4 && strcmp(argv[3], "co2") == 0) ? m2s::kKindCo2 : (argc >= 4 && strcmp(argv[3], "pm25") == 0) ? m2s::kKindPm25 : (argc >= 4 && strcmp(argv[3], "leak") == 0) ? m2s::kKindLeak : (argc >= 4 && strcmp(argv[3], "motion") == 0) ? m2s::kKindMotion : (argc >= 4 && strcmp(argv[3], "contact") == 0) ? m2s::kKindContact : m2s::kKindRelay));
    added = m2s::registry_add(node, endpoint, kind);
  }
  if (!added) {
    printf("m2s: nie dodano (juz istnieje albo brak miejsca)\n");
    return ESP_FAIL;
  }
  printf("m2s: dodano kanaly dla wezla %llu; restart za chwile, zeby zarejestrowac je w SUPLA\n", (unsigned long long)node);
  xTaskCreate(restart_task, "restart", 4096, nullptr, 5, nullptr);
  return ESP_OK;
}

static esp_err_t cmd_list(int, char**) {
  for (int i = 0; i < m2s::registry_count(); i++) {
    const m2s::Entry* e = m2s::registry_get(i);
    char desc[96];
    m2s::entry_describe(i, desc, sizeof(desc));
    printf("kanal %d: wezel %llu endpoint %u rodzaj %u (%s)%s%s%s: %s\n", i, (unsigned long long)e->node, e->endpoint, e->kind, m2s::kind_name(e->kind),
           m2s::channel_name(i)[0] ? " \"" : "", m2s::channel_name(i), m2s::channel_name(i)[0] ? "\"" : "", desc);
  }
  printf("razem: %d (usunietych z SUPLA: %d)\n", m2s::registry_count(), m2s::registry_count() - m2s::active_count());
  return ESP_OK;
}

static esp_err_t cmd_supla(int argc, char** argv) {
  if (argc >= 3 && strcmp(argv[1], "server") == 0) {
    printf(m2s::supla_set_server(argv[2]) ? "ok, restart: m2s supla restart\n" : "blad zapisu\n");
    return ESP_OK;
  }
  if (argc >= 3 && strcmp(argv[1], "email") == 0) {
    printf(m2s::supla_set_email(argv[2]) ? "ok, restart: m2s supla restart\n" : "blad zapisu\n");
    return ESP_OK;
  }
  if (argc >= 2 && strcmp(argv[1], "restart") == 0) {
    esp_restart();
  }
  if (argc >= 2 && strcmp(argv[1], "status") == 0) {
    m2s::supla_print_status();
    return ESP_OK;
  }
  printf("uzycie: m2s supla server <host> | email <adres> | status | restart\n");
  return ESP_ERR_INVALID_ARG;
}

static esp_err_t cmd_passwd(int argc, char** argv) {
  if (argc < 2) {
    printf("uzycie: m2s passwd <haslo, min. 8 znakow> | -  (minus kasuje haslo panelu)\n");
    return ESP_ERR_INVALID_ARG;
  }
  const bool ok = m2s::auth_set_password(strcmp(argv[1], "-") == 0 ? "" : argv[1]);
  printf(ok ? "ok\n" : "blad (haslo: 8-64 znakow)\n");
  return ok ? ESP_OK : ESP_FAIL;
}

static esp_err_t cmd_detect(int argc, char** argv) {
  if (argc < 2) {
    printf("uzycie: m2s detect <node-id> [dry] [cover2]   (rozpoznaje typ sparowanego urzadzenia i dodaje kanaly; dry = tylko log, bez zapisu; cover2 = dwa przekazniki jako roleta)\n");
    return ESP_ERR_INVALID_ARG;
  }
  bool dry = false, cover2 = false;
  int group = -1;
  for (int i = 2; i < argc; i++) {
    if (strcmp(argv[i], "dry") == 0) dry = true;
    else if (strcmp(argv[i], "cover2") == 0) cover2 = true;
    else if (strcmp(argv[i], "group") == 0 && i + 1 < argc) group = atoi(argv[++i]);
  }
  return m2s::detect_start(strtoull(argv[1], nullptr, 10), dry, group, 0, cover2);
}

// m2s group new cct|rgb | add <grupa> <wezel> <endpoint> cct|rgb | convert <kanal> | list
static esp_err_t cmd_group(int argc, char** argv) {
  if (argc >= 3 && strcmp(argv[1], "new") == 0) {
    const uint8_t kind = strcmp(argv[2], "rgb") == 0 ? m2s::kKindRgbLight : m2s::kKindLight;
    const int g = m2s::group_create(kind);
    if (g < 0) { printf("m2s: nie utworzono grupy (limit %d grup albo brak miejsca w rejestrze)\n", m2s::kMaxGroups); return ESP_FAIL; }
    printf("m2s: grupa %d (%s) utworzona, kanal SUPLA dopisany; restart bramki zarejestruje kanal\n", g, kind == m2s::kKindRgbLight ? "RGB" : "biel");
    return ESP_OK;
  }
  if (argc >= 6 && strcmp(argv[1], "add") == 0) {
    const uint8_t kind = strcmp(argv[5], "rgb") == 0 ? m2s::kKindRgbLight : m2s::kKindLight;
    const bool ok = m2s::group_add_member(atoi(argv[2]), strtoull(argv[3], nullptr, 10), static_cast<uint16_t>(strtoul(argv[4], nullptr, 0)), kind);
    printf(ok ? "m2s: dodano do grupy (restart bramki uwzgledni skład)\n" : "m2s: nie dodano (zly numer grupy, rodzaj nie pasuje, duplikat albo grupa pelna)\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 4 && strcmp(argv[1], "remove") == 0) {  // m2s group remove <grupa> <żarówka>: numeracja od 0 jak w "group list"
    const bool ok = m2s::group_remove_member(atoi(argv[2]), atoi(argv[3]));
    printf(ok ? "m2s: usunieto z grupy (restart bramki uwzgledni sklad: m2s supla restart)\n" : "m2s: nie usunieto (zly numer grupy albo zarowki)\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 3 && strcmp(argv[1], "convert") == 0) {  // m2s group convert <kanal>: kanał pojedynczego światła -> grupa
    const int g = m2s::group_from_channel(atoi(argv[2]));
    if (g < 0) { printf("m2s: nie zamieniono (kanal nie jest pojedynczym swiatlem albo limit %d grup)\n", m2s::kMaxGroups); return ESP_FAIL; }
    printf("m2s: kanal %s jest teraz grupa %d (numer grupy w poleceniach: %d); restart bramki: m2s supla restart\n", argv[2], g + 1, g);
    return ESP_OK;
  }
  for (int g = 0; g < m2s::group_count(); g++) {
    const m2s::Group* grp = m2s::group_get(g);
    printf("grupa %d (%s): %u zarowek:", g, grp->kind == m2s::kKindRgbLight ? "RGB" : "biel", grp->count);
    for (int k = 0; k < grp->count; k++) printf(" %llu/%u", (unsigned long long)grp->m[k].node, grp->m[k].endpoint);
    printf("\n");
  }
  printf("razem grup: %d\n(uzycie: m2s group new cct|rgb | add <grupa> <wezel> <endpoint> cct|rgb | remove <grupa> <zarowka> | convert <kanal> | list)\n", m2s::group_count());
  return ESP_OK;
}
// m2s remote | remote bind <pilot> <gest> <kanal|-> <akcja> | remote name <pilot> [nazwa] | remote remove <pilot>   (numeracja od 0)
static esp_err_t cmd_remote(int argc, char** argv) {
  if (argc >= 6 && strcmp(argv[1], "bind") == 0) {
    const int r = atoi(argv[2]), g = atoi(argv[3]);
    const m2s::Remote* rem = m2s::remote_get(r);
    if (!rem || g < 0 || g >= m2s::remote_gesture_count(rem->type)) { printf("m2s: zly numer pilota albo gestu\n"); return ESP_ERR_INVALID_ARG; }
    m2s::RemoteRule rules[m2s::kMaxRemoteRules];
    memcpy(rules, rem->rule, sizeof(rules));
    rules[g] = m2s::RemoteRule{static_cast<int8_t>(strcmp(argv[4], "-") == 0 ? -1 : atoi(argv[4])), static_cast<uint8_t>(atoi(argv[5]))};
    const bool ok = m2s::remote_set_rules(r, rules, m2s::kMaxRemoteRules);
    printf(ok ? "m2s: regula zapisana (niepasujaca do rodzaju kanalu jest kasowana)\n" : "m2s: nie zapisano\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 3 && strcmp(argv[1], "name") == 0) {
    char name[128] = {};
    size_t len = 0;
    for (int i = 3; i < argc && len < sizeof(name) - 1; i++) len += snprintf(name + len, sizeof(name) - len, "%s%s", i > 3 ? " " : "", argv[i]);
    const bool ok = m2s::remote_set_name(atoi(argv[2]), name);
    printf(ok ? "m2s: nazwa pilota zapisana\n" : "m2s: nie zapisano (zly numer pilota?)\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 3 && strcmp(argv[1], "remove") == 0) {
    const bool ok = m2s::remote_remove(atoi(argv[2]));
    printf(ok ? "m2s: pilot usuniety z bramki (wezel na liscie zapasowych)\n" : "m2s: nie usunieto (zly numer pilota?)\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  for (int r = 0; r < m2s::remote_count(); r++) {
    const m2s::Remote* rem = m2s::remote_get(r);
    printf("pilot %d: wezel %llu, %s, %s, bateria %d%%, \"%s\"\n", r, (unsigned long long)rem->node, rem->type == m2s::kRemoteDual ? "przycisk podwojny" : "pokretlo",
           m2s::remote_online(r) ? "polaczony" : "brak polaczenia", m2s::remote_battery(r), rem->name);
    for (int g = 0; g < m2s::remote_gesture_count(rem->type); g++)
      if (rem->rule[g].channel >= 0) printf("  gest %d -> kanal %d, akcja %u\n", g, rem->rule[g].channel, (unsigned)rem->rule[g].action);
  }
  printf("razem pilotow: %d\n(uzycie: m2s remote bind <pilot> <gest> <kanal|-> <akcja> | name <pilot> [nazwa] | remove <pilot>; "
         "akcje: 1 wlacz, 2 wylacz, 3 przelacz, 4 jasniej, 5 ciemniej, 6 jasnosc 100%%, 7 biel cieplej, 8 biel zimniej, 9 biel nastepna, 10 lokalizuj; "
         "gesty przycisku podwojnego: 0-2 I krotko/podwojnie/przytrzymanie, 3-5 O)\n", m2s::remote_count());
  return ESP_OK;
}

// Okno godzinowe z konsoli: <od> <do> [<dni>], godziny jako H:MM, dni jako cyfry 1-7 (1 = poniedziałek ... 7 = niedziela), np. 12345.
static bool parse_console_window(int argc, char** argv, int at, m2s::RuleWindow* out) {
  *out = m2s::RuleWindow{};
  if (argc < at + 2 || !m2s::window_parse_time(argv[at], &out->from) || !m2s::window_parse_time(argv[at + 1], &out->to)) return false;
  if (argc < at + 3) {
    out->days = m2s::kWindowAllDays;
    return true;
  }
  for (const char* d = argv[at + 2]; *d; d++) {
    if (*d < '1' || *d > '7') return false;
    out->days |= static_cast<uint8_t>(1u << (*d - '1'));
  }
  return out->days != 0;
}

// m2s rule | add <czujnik> <zdarzenie 1|2> <kanal> <akcja> [<kanal warunku> <stan 0|1>] | remove <n> | on <n> | off <n> | test <n>
// | win <n> <od> <do> [<dni>] | win <n> -
// Reguły progowe: ladd <kanal> <pomiar> <1 powyzej|2 ponizej> <prog> <minuty> <kanal docelowy> <akcja> [<kanal warunku> <stan 0|1>]
// | lremove <n> | lon <n> | loff <n> | ltest <n> | lwin <n> <od> <do> [<dni>] | lwin <n> -
static esp_err_t cmd_rule(int argc, char** argv) {
  if (argc >= 4 && (strcmp(argv[1], "win") == 0 || strcmp(argv[1], "lwin") == 0)) {
    const bool level = argv[1][0] == 'l';
    const int i = atoi(argv[2]);
    m2s::RuleWindow w;
    const bool clear = strcmp(argv[3], "-") == 0;
    if (!clear && !parse_console_window(argc, argv, 3, &w)) {
      printf("zle okno: podaj <od> <do> [<dni>], np. 22:00 6:00 12345 (dni: 1 = pn ... 7 = nd), albo - (bez okna)\n");
      return ESP_FAIL;
    }
    const bool ok = level ? m2s::level_rule_set_window(i, clear ? nullptr : &w) : m2s::rule_set_window(i, clear ? nullptr : &w);
    printf(ok ? "ok\n" : "blad (nie ma reguly, duplikat innej reguly albo blad zapisu)\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 9 && strcmp(argv[1], "ladd") == 0) {
    int32_t level = 0;
    const int i = !m2s::measure_parse(argv[5], &level) ? -1 :
        m2s::level_rule_add(atoi(argv[2]), static_cast<int>(strtol(argv[3], nullptr, 0)), static_cast<uint8_t>(atoi(argv[4])), level, atoi(argv[6]), atoi(argv[7]),
                            static_cast<uint8_t>(atoi(argv[8])), argc >= 11 ? atoi(argv[9]) : -1, argc >= 11 ? static_cast<uint8_t>(atoi(argv[10])) : 1);
    printf(i >= 0 ? "dodano regule progowa %d\n" : "nie dodano reguly progowej (kanal nie mierzy tej wielkosci, prog albo czas poza zakresem, zla akcja lub warunek, duplikat albo brak miejsca)\n", i);
    return i >= 0 ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 6 && strcmp(argv[1], "add") == 0) {
    const int i = m2s::rule_add(atoi(argv[2]), static_cast<uint8_t>(atoi(argv[3])), atoi(argv[4]), static_cast<uint8_t>(atoi(argv[5])),
                                  argc >= 8 ? atoi(argv[6]) : -1, argc >= 8 ? static_cast<uint8_t>(atoi(argv[7])) : 1);
    printf(i >= 0 ? "dodano regule %d\n" : "nie dodano reguly (zly kanal, zdarzenie lub akcja, duplikat albo brak miejsca)\n", i);
    return i >= 0 ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 3) {
    const int i = atoi(argv[2]);
    bool ok = false;
    if (strcmp(argv[1], "remove") == 0) ok = m2s::rule_remove(i);
    else if (strcmp(argv[1], "on") == 0) ok = m2s::rule_set_enabled(i, true);
    else if (strcmp(argv[1], "off") == 0) ok = m2s::rule_set_enabled(i, false);
    else if (strcmp(argv[1], "test") == 0) ok = m2s::rule_test(i);
    else if (strcmp(argv[1], "lremove") == 0) ok = m2s::level_rule_remove(i);
    else if (strcmp(argv[1], "lon") == 0) ok = m2s::level_rule_set_enabled(i, true);
    else if (strcmp(argv[1], "loff") == 0) ok = m2s::level_rule_set_enabled(i, false);
    else if (strcmp(argv[1], "ltest") == 0) ok = m2s::level_rule_test(i);
    printf(ok ? "ok\n" : "blad\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  struct tm now = {};
  if (m2s::clock_local(&now))
    printf("zegar bramki: %04d-%02d-%02d %02d:%02d (%s, zrodlo: %s)\n", now.tm_year + 1900, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min,
           now.tm_isdst > 0 ? "czas letni" : "czas zimowy", m2s::clock_source() ? m2s::clock_source() : "?");
  else
    printf("zegar bramki: nieustawiony (reguly z oknem godzinowym nie dzialaja)\n");
  char win[64];
  m2s::RuleWindow w;
  for (int i = 0; i < m2s::rule_count(); i++) {
    m2s::SensorRule r;
    if (!m2s::rule_get(i, &r)) break;
    snprintf(win, sizeof(win), "zawsze");
    if (m2s::rule_window(i, &w)) m2s::window_format(w, win, sizeof(win), true);
    printf("regula %d: czujnik (kanal) %u, zdarzenie %u -> kanal %d, akcja %u, warunek %d=%u, okno %s%s%s\n", i, r.src, r.event, r.dst, r.action, r.cond - 1, r.cond_state,
           win, (r.flags & m2s::kRuleEnabled) ? "" : ", wylaczona", m2s::rule_active(i) || !(r.flags & m2s::kRuleEnabled) ? "" : ", nieaktywna");
  }
  for (int i = 0; i < m2s::level_rule_count(); i++) {
    m2s::LevelRule r;
    if (!m2s::level_rule_get(i, &r)) break;
    snprintf(win, sizeof(win), "zawsze");
    if (m2s::level_rule_window(i, &w)) m2s::window_format(w, win, sizeof(win), true);
    printf("regula progowa %d: kanal %u, pomiar %u %s %s%ld.%02ld przez %u min -> kanal %d, akcja %u, warunek %d=%u, okno %s%s%s\n", i, r.src, r.what,
           r.dir == m2s::kLevelAbove ? "powyzej" : "ponizej", r.level < 0 ? "-" : "", labs((long)r.level) / 100, labs((long)r.level) % 100, r.minutes, r.dst, r.action, r.cond - 1, r.cond_state,
           win, (r.flags & m2s::kRuleEnabled) ? "" : ", wylaczona", m2s::level_rule_active(i) || !(r.flags & m2s::kRuleEnabled) ? "" : ", nieaktywna");
  }
  printf("razem regul: %d, regul progowych: %d\n(uzycie: m2s rule add <czujnik> <zdarzenie> <kanal> <akcja> [<kanal warunku> <stan 0|1>] | remove|on|off|test <n>; zdarzenie: 1 = wykryto wode / ruch / zamknieto, "
         "2 = woda ustapila / ruch ustal / otwarto; akcje jak w m2s remote\n"
         " okno godzinowe: m2s rule win|lwin <n> <od> <do> [<dni>] (np. 22:00 6:00 12345; dni 1 = pn ... 7 = nd, bez dni = codziennie) | win|lwin <n> -  (bez okna)\n"
         " progi: m2s rule ladd <kanal> <pomiar> <1 powyzej|2 ponizej> <prog> <minuty> <kanal docelowy> <akcja> [<kanal warunku> <stan 0|1>] | lremove|lon|loff|ltest <n>; "
         "pomiar: 1 temperatura C, 2 wilgotnosc %%, 3 CO2 ppm, 4 PM2.5, 17 moc W, 18 napiecie V, 19 natezenie A; minuty 0 = od razu)\n", m2s::rule_count(), m2s::level_rule_count());
  return ESP_OK;
}

// m2s ota list|check|start <węzeł>|status|stop|forget: aktualizacje firmware urządzeń przez dostawcę OTA (moduł ESP32-C5 albo ESP32-C6).
static esp_err_t cmd_ota(int argc, char** argv) {
  const char* sub = argc >= 2 ? argv[1] : "status";
  if (strcmp(sub, "list") == 0) {
    m2s::ota_print_list();
    return ESP_OK;
  }
  if (strcmp(sub, "check") == 0) {
    if (m2s::ota_provider_node() == 0) {
      printf("m2s: brak dostawcy OTA; najpierw sparuj modul aktualizacji (m2s pair <kod> otaprovider). Bez niego bramka nie pyta DCL\n");
      return ESP_FAIL;
    }
    const bool ok = m2s::ota_dcl_check_async();
    printf(ok ? "m2s: sprawdzam rejestr DCL; wynik: m2s ota list\n" : "m2s: sprawdzanie DCL juz trwa albo brak pamieci\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (strcmp(sub, "start") == 0 && argc >= 3) {
    char msg[200];
    const int r = m2s::ota_request_start(strtoull(argv[2], nullptr, 10), msg, sizeof(msg));
    printf("m2s: %s\n", msg);
    return r == 0 ? ESP_OK : ESP_FAIL;
  }
  if (strcmp(sub, "stop") == 0) {
    m2s::ota_request_stop();
    printf("m2s: przerywam biezaca aktualizacje i czyszcze kolejke\n");
    return ESP_OK;
  }
  if (strcmp(sub, "forget") == 0) {  // odłączenie dostawcy: węzeł znika z NVS, bramka usuwa swoją sieć Matter z modułu
    const bool ok = m2s::ota_provider_forget();
    printf(ok ? "m2s: dostawca odlaczony\n" : "m2s: trwa aktualizacja; najpierw m2s ota stop\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (strcmp(sub, "status") == 0) {
    m2s::ota_print_status();
    return ESP_OK;
  }
  printf("uzycie: m2s ota list | check | start <wezel> | status | stop | forget   (dostawca: m2s pair <kod> otaprovider)\n");
  return ESP_ERR_INVALID_ARG;
}

// m2s chdel status|on|off|retire <kanal> tak: usuwanie kanałów SUPLA (panel: Zaawansowane, Usuwanie kanałów SUPLA).
static esp_err_t cmd_chdel(int argc, char** argv) {
  const char* sub = argc >= 2 ? argv[1] : "status";
  if (strcmp(sub, "on") == 0 || strcmp(sub, "off") == 0) {
    const bool ok = m2s::chdel_set_switch(sub[1] == 'n' ? 1 : 2);
    printf(ok ? "m2s: zapisano; flagi usuwania kanalow %s po restarcie (m2s supla restart). Serwer SUPLA nigdy ich nie zdejmuje\n" : "m2s: blad zapisu\n",
           sub[1] == 'n' ? "wlaczone" : "wylaczone");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (strcmp(sub, "retire") == 0) {
    if (argc < 4 || strcmp(argv[3], "tak") != 0) {
      printf("m2s chdel retire <kanal> tak: usuwa kanal z SUPLA po stronie bramki (numer nie wroci); bramka bedzie w SUPLA offline, dopoki "
             "nie usuniesz tego kanalu w SUPLA Cloud. Kasuje historie kanalu w SUPLA\n");
      return ESP_FAIL;
    }
    const int index = atoi(argv[2]);
    if (!m2s::channel_retire(index, m2s::kRetirePanel)) {
      printf("m2s: nie usunieto kanalu %d\n", index);
      return ESP_FAIL;
    }
    printf("m2s: kanal %d usuniety w bramce; restart. Usun go teraz w SUPLA Cloud\n", index);
    m2s::chdel_restart_deferred(false);
    return ESP_OK;
  }
  m2s::ChdelStatus st;
  m2s::chdel_status(&st);
  printf("wylacznik %u, flagi w tym starcie %s, wyslane kiedykolwiek %s, numeracja %s\n", (unsigned)st.switch_value, st.flags_now ? "tak" : "nie",
         st.flags_sent ? "tak" : "nie", m2s::channel_numbering_ok() ? "zgodna" : "NIEZGODNA");
  printf("przyjete przez serwer %s 0x%llx, nowe 0x%llx, wstrzymane nowe %s, czekaja na usuniecie w Cloud 0x%llx%s\n", st.known ? "(znane)" : "(nieznane)",
         (unsigned long long)st.registered, (unsigned long long)st.fresh, st.hold_new ? "tak" : "nie", (unsigned long long)st.awaiting_cloud,
         st.restarts_blocked ? ", automatyczne restarty wstrzymane" : "");
  static m2s::ChdelRetired list[m2s::kMaxEntries];
  const int n = m2s::chdel_retired_list(list, m2s::kMaxEntries);
  for (int i = 0; i < n; i++)
    printf("usuniety kanal %u: %s, wezel %llu/%u, %s, czas %u\n", (unsigned)list[i].number, m2s::kind_name(list[i].kind), (unsigned long long)list[i].node,
           (unsigned)list[i].endpoint, list[i].reason == m2s::kRetirePanel ? "w panelu" : "w SUPLA Cloud", (unsigned)list[i].time);
  m2s::ChdelReport r;
  if (m2s::chdel_report(&r))
    printf("raport konfliktu: brak na serwerze 0x%llx, brak w bramce 0x%llx, inny typ 0x%llx, wycofane 0x%llx, nieznane 0x%llx, do potwierdzenia 0x%llx\n",
           (unsigned long long)r.missing_on_server[0], (unsigned long long)r.missing_on_device[0], (unsigned long long)r.invalid_type[0],
           (unsigned long long)r.retired, (unsigned long long)r.unknown, (unsigned long long)r.retire_all);
  return ESP_OK;
}

static esp_err_t cmd_m2s(int argc, char** argv) {
  if (argc >= 1 && strcmp(argv[0], "ota") == 0) return cmd_ota(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "remote") == 0) return cmd_remote(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "rule") == 0) return cmd_rule(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "pair") == 0) return cmd_pair(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "add") == 0) return cmd_add(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "list") == 0) return cmd_list(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "chdel") == 0) return cmd_chdel(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "supla") == 0) return cmd_supla(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "detect") == 0) return cmd_detect(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "group") == 0) return cmd_group(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "passwd") == 0) return cmd_passwd(argc, argv);
  if (argc >= 2 && strcmp(argv[0], "identify") == 0) {  // m2s identify <kanal> [numer żarówki w grupie]
    printf(m2s::entry_identify(atoi(argv[1]), argc >= 3 ? atoi(argv[2]) : -1) ? "identify wyslane\n" : "kanal nie jest sterowalny\n");
    return ESP_OK;
  }
  if (argc >= 2 && strcmp(argv[0], "detach") == 0) {  // m2s detach <węzeł>: kanały zostają jako wolne, węzeł znika z grup
    const int n = m2s::node_detach(strtoull(argv[1], nullptr, 10));
    printf("m2s: odlaczono (kanaly i miejsca w grupach: %d); restart bramki: m2s supla restart\n", n);
    return n > 0 ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 3 && strcmp(argv[0], "replace") == 0) {  // m2s replace <stary> <nowy>: sparowany wcześniej węzeł przejmuje miejsca starego
    const uint64_t old_node = strtoull(argv[1], nullptr, 10), new_node = strtoull(argv[2], nullptr, 10);
    if (new_node == 0 || m2s::node_in_use(new_node)) {  // ten sam numer: ponowne podłączenie odłączonego węzła
      printf("m2s: nowy wezel jest w uzyciu albo numer jest bledny\n");
      return ESP_ERR_INVALID_ARG;
    }
    const esp_err_t err = m2s::detect_start(new_node, false, -1, old_node);
    printf(err == ESP_OK ? "m2s: rozpoznaje typ wezla %s; wynik w logu i w panelu, potem restart\n" : "m2s: trwa inne parowanie (%s)\n", argv[2]);
    return err;
  }
  if (argc >= 2 && strcmp(argv[0], "name") == 0) {  // m2s name <kanał> [nazwa]: nazwa kanału w panelu (i nazwa początkowa w SUPLA), bez nazwy = usuń
    char name[128] = {};
    size_t len = 0;
    for (int i = 2; i < argc && len < sizeof(name) - 1; i++) len += snprintf(name + len, sizeof(name) - len, "%s%s", i > 2 ? " " : "", argv[i]);
    const bool ok = m2s::channel_set_name(atoi(argv[1]), name);
    printf(ok ? "m2s: nazwa kanalu zapisana\n" : "m2s: nie zapisano (zly numer kanalu?)\n");
    return ok ? ESP_OK : ESP_FAIL;
  }
  if (argc >= 1 && strcmp(argv[0], "addr") == 0) {  // zapamiętane adresy węzłów (zapas, gdy węzeł nie zarejestruje się w SRP)
    m2s::addr_dump();
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "mem") == 0) {  // zadania (stosy) i rozkład sterty wewnętrznej
    m2s::mem_dump();
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "info") == 0) {  // marka, model i firmware sparowanych urządzeń (BasicInformation)
    m2s::devinfo_dump();
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "push") == 0) {  // m2s push [test|on|off]: powiadomienia Pushover (klucze ustawia się w panelu)
    m2s::NotifyConfig cfg;
    m2s::notify_get_config(&cfg);
    const bool configured = m2s::notify_configured();
    memset(cfg.token, 0, sizeof(cfg.token));  // kluczy nie wypisujemy
    memset(cfg.user, 0, sizeof(cfg.user));
    if (argc >= 2 && strcmp(argv[1], "test") == 0) {
      const bool ok = m2s::notify_test(-1);
      printf(ok ? "m2s: wiadomosc probna w kolejce; wynik: m2s push\n" : "m2s: brak danych konta (ustaw w panelu /powiadomienia) albo pelna kolejka\n");
      return ok ? ESP_OK : ESP_FAIL;
    }
    if (argc >= 2 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0)) {
      const bool ok = m2s::notify_set_options(strcmp(argv[1], "on") == 0, cfg.events, cfg.offline_min, cfg.battery_pct);
      printf(ok ? "ok\n" : "blad zapisu\n");
      return ok ? ESP_OK : ESP_FAIL;
    }
    m2s::NotifyStatus st;
    m2s::notify_status(&st);
    printf("powiadomienia: dane konta %s, %s, zdarzenia bramki 0x%02x, niedostepne po %u min, bateria do %u%%, regul %d\n", configured ? "sa" : "brak",
           cfg.enabled ? "wlaczone" : "wylaczone", cfg.events, cfg.offline_min, cfg.battery_pct, m2s::notify_rule_count());
    printf("wyslane %u, nieudane %u, pominiete %u, w kolejce %d%s\n", (unsigned)st.sent, (unsigned)st.failed, (unsigned)st.dropped, st.queued,
           st.blocked ? ", WSTRZYMANE (Pushover odrzucil dane konta)" : "");
    if (st.has_last) printf("ostatnia wysylka %u s temu: HTTP %d %s\n", (unsigned)st.last_ago_s, st.last_http, st.last_error);
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "stats") == 0) {  // m2s stats [on|off]: licznik bramek (dobowe zgłoszenie na serwer projektu)
    if (argc >= 2 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0)) {
      const bool ok = m2s::stats_set_enabled(strcmp(argv[1], "on") == 0);
      printf(ok ? "ok\n" : "blad zapisu\n");
      if (!ok) return ESP_FAIL;
    }
    m2s::StatsStatus st;
    m2s::stats_status(&st);
    if (!st.enabled) {
      printf("licznik bramek: wylaczony (bramka nie ma identyfikatora i niczego nie wysyla)\n");
      return ESP_OK;
    }
    printf("licznik bramek: wlaczony, identyfikator %s, wersja %s, plytka %s\n", st.id[0] ? st.id : "(brak, blad zapisu)", m2s::stats_version(), m2s::stats_board());
    if (st.has_ok) printf("ostatnie udane zgloszenie %u s temu\n", (unsigned)st.ok_ago_s);
    else if (st.has_try) printf("bez udanego zgloszenia od startu; ostatnia proba %u s temu, HTTP %d\n", (unsigned)st.try_ago_s, st.last_http);
    else printf("bez proby zgloszenia od startu (pierwsza ok. 10 min po starcie)\n");
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "cfgmode") == 0) {
    m2s::supla_request_config_mode();
    return ESP_OK;
  }
  printf("m2s pair <MT:kod> [auto|cover2|grillplats|relay|light|rgb|none|otaprovider] [group <n>] [replace <wezel>] [name <nazwa...>] | ota list|check|start <wezel>|status|stop|forget | add <node-id> grillplats|<endpoint> relay|meter|light|rgb|climate|temp|co2|pm25|leak|motion|contact|cover|<ep gora> cover2 <ep dol> | detect <wezel> [dry] [cover2] | group new|add|convert|list | identify <kanal> [zarowka] | detach <wezel> | name <kanal> [nazwa] | remote [bind|name|remove] | replace <stary> <nowy> | addr | info | mem | push [test|on|off] | stats [on|off] | passwd | list | chdel status|on|off|retire <kanal> tak | supla server|email|status|restart\n");
  return ESP_OK;
}

void m2s_console_register() {
  static const console::command_t command = {
      .name = "m2s",
      .description = "Matter2Supla",
      .handler = cmd_m2s,
  };
  console::add_commands(&command, 1);
}
