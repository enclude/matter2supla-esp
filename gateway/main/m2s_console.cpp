// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_auth.h"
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

#include "m2s_pair.h"
#include "m2s_supla.h"

using namespace esp_matter;

static esp_err_t cmd_pair(int argc, char** argv) {
  if (argc < 2) {
    printf("uzycie: m2s pair <MT:kod|11 cyfr> [auto|grillplats|relay|light|rgb]   (numer wezla nadawany automatycznie)\n");
    return ESP_ERR_INVALID_ARG;
  }
  esp_err_t err = m2s::pair_start(argv[1], argc >= 3 ? argv[2] : "relay");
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
    printf("uzycie: m2s add <node-id> grillplats | m2s add <node-id> <endpoint> relay|meter\n");
    return ESP_ERR_INVALID_ARG;
  }
  uint64_t node = strtoull(argv[1], nullptr, 0);
  bool added = false;
  if (strcmp(argv[2], "grillplats") == 0) {
    // GRILLPLATS: przekaźnik na endpoincie 1 i licznik energii na endpoincie 2 (kolejność = numery kanałów SUPLA).
    added |= m2s::registry_add(node, 1, m2s::kKindRelay);
    added |= m2s::registry_add(node, 2, m2s::kKindMeter);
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
  xTaskCreate(restart_task, "restart", 2048, nullptr, 5, nullptr);
  return ESP_OK;
}

static esp_err_t cmd_list(int, char**) {
  for (int i = 0; i < m2s::registry_count(); i++) {
    const m2s::Entry* e = m2s::registry_get(i);
    char desc[96];
    m2s::entry_describe(i, desc, sizeof(desc));
    printf("kanal %d: wezel %llu endpoint %u rodzaj %u: %s\n", i, (unsigned long long)e->node, e->endpoint, e->kind, desc);
  }
  printf("razem: %d\n", m2s::registry_count());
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
    printf("uzycie: m2s detect <node-id> [dry]   (rozpoznaje typ sparowanego urzadzenia i dodaje kanaly; dry = tylko log, bez zapisu)\n");
    return ESP_ERR_INVALID_ARG;
  }
  return m2s::detect_start(strtoull(argv[1], nullptr, 10), argc >= 3 && strcmp(argv[2], "dry") == 0);
}

static esp_err_t cmd_m2s(int argc, char** argv) {
  if (argc >= 1 && strcmp(argv[0], "pair") == 0) return cmd_pair(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "add") == 0) return cmd_add(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "list") == 0) return cmd_list(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "supla") == 0) return cmd_supla(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "detect") == 0) return cmd_detect(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "passwd") == 0) return cmd_passwd(argc, argv);
  if (argc >= 1 && strcmp(argv[0], "cfgmode") == 0) {
    m2s::supla_request_config_mode();
    return ESP_OK;
  }
  printf("m2s pair <MT:kod> [auto|grillplats|relay|light] | add <node-id> grillplats|<endpoint> relay|meter|light|rgb|climate|temp|co2|pm25|leak|motion|contact | passwd | list | supla server|email|status|restart\n");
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
