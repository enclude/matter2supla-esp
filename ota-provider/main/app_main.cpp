// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Matter2Supla - dostawca aktualizacji OTA urządzeń Matter na osobnym ESP32-C6 albo ESP32-C5 (plan: docs/dla-programistow/ota-urzadzen.md;
// wariant ESP32-C5: sdkconfig.overlay.c5).
// Zwykłe urządzenie Matter na Wi-Fi: parowanie przez Bluetooth (kod na konsoli), potem klaster OTA Software Update Provider
// (0x0029) na endpoincie 0. Węzeł, model danych, parowanie, Wi-Fi, ogłaszanie w sieci (DNS-SD) i ACL - gotowe z ESP-Matter.

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <driver/gpio.h>
#include <esp_app_desc.h>
#include <esp_console.h>
#include <esp_err.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_console.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <sdkconfig.h>

#include <app/server/Server.h>
#include <platform/CHIPDeviceLayer.h>

#include "otap.h"

static const char* TAG = "otap_main";

using namespace esp_matter;

namespace {

constexpr uint16_t kProviderEndpoint = 0;
constexpr uint32_t kOtaProviderDeviceType = 0x0014;   // typ urządzenia "OTA Provider" (biblioteka typów urządzeń Matter)
#if CONFIG_IDF_TARGET_ESP32C5
// Wariant ESP32-C5 (płytki z flash od 8 MB): bez rozpoznawania płytki, przycisk BOOT na GPIO28 (pin rozruchowy układu).
constexpr gpio_num_t kBootButton = GPIO_NUM_28;
const char* g_board = "esp32c5";
#else
constexpr gpio_num_t kBootButton = GPIO_NUM_9;        // przycisk BOOT na XIAO ESP32-C6 i ESP32-C6-DevKitC-1
const char* g_board = "esp32c6";
#endif
const char* g_antenna = "";

// Seeed Studio XIAO ESP32-C6 ma przełącznik antenowy (wspólny dla Wi-Fi i Bluetooth) zasilany dopiero po podaniu stanu niskiego
// na GPIO3 (GPIO14: 0 = antena ceramiczna na płytce, 1 = gniazdo u.FL). Rozpoznanie płytki jak w obrazie radia
// (webflasher/build-rcp.sh): GPIO3 ma zewnętrzne podciągnięcie 10 kΩ do 3,3 V, GPIO14 ściągnięcie 5,1 kΩ do masy; oba wygrywają
// ze słabymi rezystorami wewnętrznymi włączonymi na czas próby w przeciwną stronę. Na innych płytkach C6 te piny zostają wejściami.
void board_init() {
#if CONFIG_IDF_TARGET_ESP32C6
  gpio_config_t in = {};
  in.pin_bit_mask = (1ULL << 3) | (1ULL << 14);
  in.mode = GPIO_MODE_INPUT;
  gpio_config(&in);
  gpio_set_pull_mode(GPIO_NUM_3, GPIO_PULLDOWN_ONLY);
  gpio_set_pull_mode(GPIO_NUM_14, GPIO_PULLUP_ONLY);
  vTaskDelay(pdMS_TO_TICKS(5));
  const bool xiao = gpio_get_level(GPIO_NUM_3) == 1 && gpio_get_level(GPIO_NUM_14) == 0;
  gpio_set_pull_mode(GPIO_NUM_3, GPIO_FLOATING);
  gpio_set_pull_mode(GPIO_NUM_14, GPIO_FLOATING);
  if (!xiao) return;
  gpio_set_level(GPIO_NUM_3, 0);
  gpio_set_direction(GPIO_NUM_3, GPIO_MODE_OUTPUT);
  gpio_set_level(GPIO_NUM_14, 0);
  gpio_set_direction(GPIO_NUM_14, GPIO_MODE_OUTPUT);
  g_board = "xiao-esp32c6";
  g_antenna = ", antena na plytce wlaczona (GPIO3=0, GPIO14=0)";
#endif
}

// Zdarzenia stosu Matter (wątek Matter, pod blokadą stosu CHIP).
// Okno parowania po starcie jest otwarte tylko 15 min (CONFIG_CHIP_DISCOVERY_TIMEOUT_SECS), potem moduł przestaje się ogłaszać
// przez Bluetooth, choć baner dalej pokazuje kod. Niesparowany moduł otwiera więc okno od nowa, aż ktoś go sparuje.
// Po usunięciu ostatniej sieci Matter (odłączenie w bramce) Bluetooth jest już wyłączony (zwolniony po parowaniu,
// CONFIG_USE_BLE_ONLY_FOR_COMMISSIONING), więc moduł restartuje się i startuje jak nowy: ogłasza się przez Bluetooth z tym samym kodem.
void app_event_cb(const ChipDeviceEvent* event, intptr_t) {
  const bool paired = chip::Server::GetInstance().GetFabricTable().FabricCount() > 0;
  switch (event->Type) {
    case chip::DeviceLayer::DeviceEventType::kCommissioningComplete:
      ESP_LOGI(TAG, "sparowano z kontrolerem (bramką)");
      break;
    case chip::DeviceLayer::DeviceEventType::kCommissioningWindowClosed:
      if (!paired) {
        auto& window = chip::Server::GetInstance().GetCommissioningWindowManager();
        const CHIP_ERROR err = window.IsCommissioningWindowOpen()
                                   ? CHIP_NO_ERROR
                                   : window.OpenBasicCommissioningWindow(
                                         chip::System::Clock::Seconds32(CHIP_DEVICE_CONFIG_DISCOVERY_TIMEOUT_SECS));
        ESP_LOGI(TAG, "okno parowania zamknięte bez parowania: otwieram je ponownie (%" CHIP_ERROR_FORMAT ")", err.Format());
      }
      break;
    case chip::DeviceLayer::DeviceEventType::kFabricRemoved:
      ESP_LOGI(TAG, "kontroler usunął ten moduł ze swojej sieci Matter%s", paired ? "" : ": restart za 2 s, potem czeka na parowanie");
      if (!paired) {
        chip::DeviceLayer::SystemLayer().StartTimer(
            chip::System::Clock::Seconds32(2), [](chip::System::Layer*, void*) { esp_restart(); }, nullptr);
      }
      break;
    case chip::DeviceLayer::DeviceEventType::kInterfaceIpAddressChanged:
      ESP_LOGI(TAG, "zmiana adresu IP");
      otap::net_check();
      break;
    default:
      break;
  }
}

// Baner: wersja, płytka i - dopóki moduł nie jest sparowany - kod parowania, co 30 s (po sparowaniu co 10 min). Konsola na
// wbudowanym porcie USB (XIAO) przyjmuje tylko wyjście, więc kod musi pojawiać się sam, także w terminalu otwartym po starcie.
// Przycisk BOOT przytrzymany 10 s: przywrócenie ustawień fabrycznych Matter (moduł znika z bramki i czeka na ponowne parowanie).
void banner_task(void*) {
  gpio_config_t btn = {};
  btn.pin_bit_mask = 1ULL << kBootButton;
  btn.mode = GPIO_MODE_INPUT;
  btn.pull_up_en = GPIO_PULLUP_ENABLE;
  gpio_config(&btn);
  int held = 0;
  for (int tick = 0, next = 0;; tick++) {
    if (tick >= next) {
      chip::DeviceLayer::PlatformMgr().LockChipStack();
      const bool paired = chip::Server::GetInstance().GetFabricTable().FabricCount() > 0;
      printf("Matter2Supla dostawca OTA %s (%s%s): %s\n", esp_app_get_description()->version, g_board, g_antenna,
             paired ? "sparowany, polecenie konsoli: otap status" : "czeka na parowanie przez Bluetooth");
      if (!paired) otap::code_print();
      chip::DeviceLayer::PlatformMgr().UnlockChipStack();
      next = tick + (paired ? 6000 : 300);
    }
    // Wi-Fi bez oszczędzania energii (WIFI_PS_NONE), gdy Bluetooth już nie działa (ESP-IDF nie pozwala na to przy współpracy
    // z BLE). W trybie oszczędzania moduł odbiera ramki tylko co DTIM, co wydłuża odpowiedzi w BDX. Próba 13.12.2026: mediana
    // czasu blok -> prośba o następny spadła z 0,41 do 0,36 s; przestojów żarówek KAJPLATS to nie usunęło.
    if (tick % 100 == 50) {
      wifi_ps_type_t ps = WIFI_PS_NONE;
      static esp_err_t last = ESP_OK;
      if (esp_wifi_get_ps(&ps) == ESP_OK && ps != WIFI_PS_NONE) {
        const esp_err_t err = esp_wifi_set_ps(WIFI_PS_NONE);
        if (err == ESP_OK) ESP_LOGI(TAG, "Wi-Fi: oszczędzanie energii wyłączone");
        else if (err != last) ESP_LOGI(TAG, "Wi-Fi: oszczędzania energii nie da się jeszcze wyłączyć (%s)", esp_err_to_name(err));
        last = err;
      }
    }
    held = gpio_get_level(kBootButton) == 0 ? held + 1 : 0;
    if (held == 30) ESP_LOGW(TAG, "przycisk BOOT: trzymaj dalej (razem 10 s), żeby przywrócić ustawienia fabryczne");
    if (held == 100) {
      ESP_LOGW(TAG, "przycisk BOOT: przywracanie ustawień fabrycznych Matter");
      esp_matter::factory_reset();
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// Polecenia konsoli wykonuje wątek Matter (connectedhomeip: Engine::RunMainLoop przekazuje linię przez ScheduleWork), więc
// handler działa już pod blokadą stosu CHIP i nie może jej brać drugi raz (zwykły mutex FreeRTOS: zakleszczenie całego stosu).
esp_err_t cmd_otap(int argc, char** argv) {
  if (argc >= 1 && strcmp(argv[0], "status") == 0) {
    otap::provider_print_status();
    otap::net_print_status();
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "code") == 0) {
    otap::code_print();
    return ESP_OK;
  }
  if (argc >= 1 && strcmp(argv[0], "erase") == 0) {
    const esp_err_t err = otap::store_erase();
    printf("otap: %s\n", err == ESP_OK ? "plik usuniety z listy (nastepne zapytanie pobierze go od nowa)" : "trwa pobieranie, sprobuj pozniej");
    return ESP_OK;
  }
  printf("otap status | code | erase\n");
  return ESP_OK;
}

// To samo jako polecenie najwyższego poziomu konsoli ("otap status" zamiast "matter esp otap status").
int cmd_otap_console(int argc, char** argv) {
  return cmd_otap(argc - 1, argv + 1) == ESP_OK ? 0 : 1;
}

}  // namespace

extern "C" void app_main() {
  board_init();
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }
  ESP_LOGI(TAG, "Matter2Supla dostawca OTA %s, płytka %s%s", esp_app_get_description()->version, g_board, g_antenna);
  otap::code_init();
  otap::store_init();

  node::config_t node_config;
  node_t* node = node::create(&node_config, nullptr, nullptr);
  endpoint_t* root = node ? endpoint::get(node, kProviderEndpoint) : nullptr;
  cluster::ota_software_update_provider::config_t provider_config;
  provider_config.delegate = otap::provider_delegate();
  cluster_t* provider =
      root ? cluster::ota_software_update_provider::create(root, &provider_config, CLUSTER_FLAG_SERVER) : nullptr;
  if (!provider || endpoint::add_device_type(root, kOtaProviderDeviceType, 1) != ESP_OK) {
    ESP_LOGE(TAG, "nie udało się utworzyć modelu danych");
    return;
  }
  err = esp_matter::start(app_event_cb);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "start Matter nieudany: %d", err);
    return;
  }
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  otap::provider_init(kProviderEndpoint);
  otap::net_init();
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();

#if CONFIG_ENABLE_CHIP_SHELL
  static const console::command_t command = {
      .name = "otap",
      .description = "Matter2Supla dostawca OTA: status | code | erase",
      .handler = cmd_otap,
  };
  console::add_commands(&command, 1);
  console::diagnostics_register_commands();
  console::wifi_register_commands();
  console::factoryreset_register_commands();
  console::init();
  // Konsola ESP-IDF (esp_console) jest gotowa po console::init(); obok "matter" dochodzi krótkie polecenie "otap".
  esp_console_cmd_t otap_cmd = {};
  otap_cmd.command = "otap";
  otap_cmd.help = "Matter2Supla dostawca OTA: otap status | code | erase";
  otap_cmd.func = cmd_otap_console;
  if (esp_console_cmd_register(&otap_cmd) != ESP_OK) ESP_LOGW(TAG, "nie udało się dodać polecenia konsoli otap");
#endif
  xTaskCreate(banner_task, "otap_banner", 3072, nullptr, 1, nullptr);
}
