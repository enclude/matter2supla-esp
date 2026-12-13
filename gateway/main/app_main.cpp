/*
   This example code is in the Public Domain (or CC0 licensed, at your option.)

   Unless required by applicable law or agreed to in writing, this
   software is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
   CONDITIONS OF ANY KIND, either express or implied.
*/

#include <esp_err.h>
#include <driver/usb_serial_jtag.h>
#include <esp_log.h>
#include <nvs_flash.h>

#include "m2s_addr.h"
#include "m2s_backup.h"
#include "m2s_devinfo.h"
#include "m2s_ota.h"
#include "m2s_console.h"
#include "m2s_boot.h"
#include "m2s_log.h"
#include "m2s_network.h"
#include "m2s_rescue.h"
#include "m2s_stats.h"
#include "m2s_supla.h"

#include <esp_matter.h>
#include <esp_matter_console.h>
#include <esp_matter_controller_client.h>
#include <esp_matter_controller_console.h>
#include <esp_matter_controller_utils.h>
#include <esp_matter_ota.h>
#if CONFIG_OPENTHREAD_BORDER_ROUTER
#include <esp_openthread_border_router.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <esp_openthread_spinel.h>
#include <openthread/platform/radio.h>
#include <driver/gpio.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_ot_config.h>
#include <esp_spiffs.h>
#if defined(CONFIG_AUTO_UPDATE_RCP)
#include <esp_ot_rcp_update.h>
#include <esp_rcp_update.h>
#include <platform/ThreadStackManager.h>
#endif
#include <platform/ESP32/OpenthreadLauncher.h>
#endif // CONFIG_OPENTHREAD_BORDER_ROUTER
#include <common_macros.h>

#include <app/server/Server.h>
#include <credentials/FabricTable.h>

static const char *TAG = "app_main";

// Rollback po nieudanej aktualizacji: nowy obraz jest "do weryfikacji", dopóki nie potwierdzimy go po stabilnym starcie. Jeśli firmware
// zrestartuje się wcześniej (awaria, pętla restartów), bootloader wraca do poprzedniej wersji.
static void m2s_validate_task(void *)
{
    vTaskDelay(pdMS_TO_TICKS(90 * 1000));
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "nowe firmware potwierdzone po stabilnym starcie");
    }
    vTaskDelete(nullptr);
}
uint16_t switch_endpoint_id = 0;

#if CONFIG_OPENTHREAD_BORDER_ROUTER
// ---- radio Thread (C5, RCP): reset i obsługa awarii --------------------------------------------------------------------
// GPIO S3 połączony z pinem RST układu radia (płytka-nośnik: GPIO4 -> RST przez 1 kΩ; pin zależy od płytki, m2s_board.cpp).
// Niepodłączony pin jest nieszkodliwy. Linia jest typu open-drain (stan wysoki = puszczona), żeby nie wymuszać poziomu na radiu.
static void m2s_c5_reset(void)
{
    const int rst = m2s_board()->radio_rst_gpio;
    if (rst < 0) return;
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << rst;
    io.mode = GPIO_MODE_OUTPUT_OD;
    gpio_set_level((gpio_num_t)rst, 1);
    gpio_config(&io);
    gpio_set_level((gpio_num_t)rst, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level((gpio_num_t)rst, 1);
}

// Kolejne starty, w których radio nie odpowiedziało przy inicjalizacji OpenThread. Pamięć RTC przetrwa restart programowy
// (po włączeniu zasilania jest przypadkowa, stąd znacznik).
static const uint32_t kRcpFailMagic = 0x4d325346;
static RTC_NOINIT_ATTR uint32_t s_rcp_fail_magic;
static RTC_NOINIT_ATTR uint32_t s_rcp_fail_count;
static bool s_matter_started = false;

// Awaria RCP: bez zarejestrowanej obsługi ESP-IDF kończy się assertem. Resetujemy radio i restartujemy bramkę, żeby oba układy
// wystartowały razem (C5 nie resetuje się sam razem z S3, więc zostawałby w stanie po awarii).
// Jeśli radio nie odpowiada już przy starcie (wołane z esp_matter::start, przed utworzeniem instancji OpenThread), jeden restart
// wystarcza na chwilowy problem; przy drugim starcie z rzędu bez odpowiedzi bramka przechodzi w tryb ratunkowy zamiast pętli
// restartów co kilka sekund (brak radia, błędne połączenie TX/RX, radio bez firmware).
static void m2s_rcp_failure(void)
{
    if (!s_matter_started) {
        const uint32_t fails = s_rcp_fail_magic == kRcpFailMagic ? s_rcp_fail_count : 0;
        s_rcp_fail_magic = kRcpFailMagic;
        s_rcp_fail_count = fails + 1;
        if (fails >= 1) m2s::rescue_run(m2s_c5_reset);  // nie wraca
    }
    ESP_LOGE(TAG, "awaria radia Thread (RCP): reset C5 i restart bramki");
    m2s_c5_reset();
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

// Border router wolno uruchomić dopiero, gdy radio odpowiada (zna swoją wersję). Bez radia OpenThread nie jest zainicjowany i
// inicjalizacja routera kończy się awarią procesora (pętla restartów).
static bool m2s_rcp_ready(void)
{
    otInstance *inst = esp_openthread_get_instance();
    if (inst == nullptr) return false;
    const char *v = otPlatRadioGetVersionString(inst);
    return v != nullptr && v[0] != 0;
}

static void m2s_rcp_missing_task(void *)
{
    ESP_LOGE(TAG, "radio Thread (C5) nie odpowiada po UART: sprawdz TX/RX, GND i zasilanie C5; restart za 15 s");
    vTaskDelay(pdMS_TO_TICKS(15000));
    m2s_c5_reset();
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}
#endif // CONFIG_OPENTHREAD_BORDER_ROUTER

static void app_event_cb(const ChipDeviceEvent *event, intptr_t arg)
{
    switch (event->Type) {
    case chip::DeviceLayer::DeviceEventType::PublicEventTypes::kInterfaceIpAddressChanged:
        ESP_LOGI(TAG, "Interface IP Address changed");
        break;
    case chip::DeviceLayer::DeviceEventType::kESPSystemEvent:
        if (event->Platform.ESPSystemEvent.Base == IP_EVENT &&
                event->Platform.ESPSystemEvent.Id == IP_EVENT_STA_GOT_IP) {
#if CONFIG_OPENTHREAD_BORDER_ROUTER
            static bool sThreadBRInitialized = false;
            if (!sThreadBRInitialized) {
                esp_openthread_lock_acquire(portMAX_DELAY);
                const bool ready = m2s_rcp_ready();
                esp_openthread_lock_release();
                if (!ready) {
                    static bool sMissingTask = false;
                    if (!sMissingTask) {
                        sMissingTask = true;
                        xTaskCreate(m2s_rcp_missing_task, "rcp_missing", 3072, nullptr, 5, nullptr);
                    }
                    break;
                }
                esp_openthread_set_backbone_netif(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"));
                esp_openthread_lock_acquire(portMAX_DELAY);
                esp_openthread_border_router_init();
                esp_openthread_lock_release();
                sThreadBRInitialized = true;
                m2s_radio_antenna_apply();  // zapisany wybór anteny radia (XIAO ESP32-C6)
            }
#endif
        }
        break;
    default:
        break;
    }
}

extern "C" void app_main()
{
    esp_err_t err = ESP_OK;

    m2s::log_capture_start();
    m2s_board_init();
    esp_log_level_set("NimBLE", ESP_LOG_DEBUG);
    /* Initialize the ESP NVS layer */
    nvs_flash_init();
    // Kopia zapasowa przyjęta przez panel przed restartem: odtwarzana tutaj, zanim cokolwiek otworzy NVS.
    m2s::backup_apply_pending();
    m2s::boot_log_start();
    m2s::boot_stage("konsola");
#if CONFIG_ENABLE_CHIP_SHELL
    esp_matter::console::diagnostics_register_commands();
    esp_matter::console::wifi_register_commands();
    esp_matter::console::factoryreset_register_commands();
    // Konsola jest na porcie USB układu. Przy zasilaniu z ładowarki (brak komputera po drugiej stronie) jej uruchomienie zatrzymywało
    // start bramki przed Wi-Fi, więc konsolę uruchamiamy tylko wtedy, gdy komputer jest podłączony (czekamy na niego do 1,5 s).
    bool usb_host = false;
    for (int i = 0; i < 30 && !(usb_host = usb_serial_jtag_is_connected()); i++) vTaskDelay(pdMS_TO_TICKS(50));
    if (usb_host) {
        esp_matter::console::init();
    } else {
        ESP_LOGW(TAG, "brak komputera na porcie USB: konsola szeregowa wyłączona do następnego startu");
    }
#if CONFIG_ESP_MATTER_CONTROLLER_ENABLE
    esp_matter::console::controller_register_commands();
#endif // CONFIG_ESP_MATTER_CONTROLLER_ENABLE
#ifdef CONFIG_OPENTHREAD_BORDER_ROUTER
    esp_matter::console::otcli_register_commands();
#endif // CONFIG_OPENTHREAD_BORDER_ROUTER
#endif // CONFIG_ENABLE_CHIP_SHELL
    m2s::boot_stage("rcp_fw");
#ifdef CONFIG_OPENTHREAD_BORDER_ROUTER
#ifdef CONFIG_AUTO_UPDATE_RCP
    esp_vfs_spiffs_conf_t rcp_fw_conf = {
        .base_path = "/rcp_fw", .partition_label = "rcp_fw", .max_files = 10, .format_if_mount_failed = false
    };
    if (ESP_OK != esp_vfs_spiffs_register(&rcp_fw_conf)) {
        ESP_LOGE(TAG, "Failed to mount rcp firmware storage");
        return;
    }
    esp_rcp_update_config_t rcp_update_config = ESP_OPENTHREAD_RCP_UPDATE_CONFIG();
    esp_rcp_update_init(&rcp_update_config);
    esp_ot_register_rcp_handler();
#endif
    m2s::boot_stage("openthread config");
    /* Set OpenThread platform config */
    esp_openthread_platform_config_t config = {
        .radio_config = ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG(),
        .host_config = ESP_OPENTHREAD_DEFAULT_HOST_CONFIG(),
        .port_config = ESP_OPENTHREAD_DEFAULT_PORT_CONFIG(),
    };
    set_openthread_platform_config(&config);
    esp_openthread_set_coprocessor_reset_failure_callback(m2s_rcp_failure);
    m2s::boot_stage("reset C5");
    m2s_c5_reset();   // czysty start radia: C5 nie resetuje się razem z S3
    vTaskDelay(pdMS_TO_TICKS(300));
#endif // CONFIG_OPENTHREAD_BORDER_ROUTER
    xTaskCreate(m2s_validate_task, "m2s_valid", 3072, nullptr, 3, nullptr);
    m2s::hostname_init();   // nazwa hosta dla DHCP: przed startem Wi-Fi przez ESP-Matter
    m2s::boot_stage("esp_matter::start");
    /* Matter start */
    err = esp_matter::start(app_event_cb);
    ABORT_APP_ON_FAILURE(err == ESP_OK, ESP_LOGE(TAG, "Failed to start Matter, err:%d", err));
#if CONFIG_OPENTHREAD_BORDER_ROUTER
    s_matter_started = true;   // radio odpowiedziało: dalsze awarie RCP to awarie w czasie pracy
    s_rcp_fail_magic = kRcpFailMagic;
    s_rcp_fail_count = 0;
#endif

    m2s::boot_stage("aktualizacja RCP");
#if defined(CONFIG_OPENTHREAD_BORDER_ROUTER) && defined(CONFIG_AUTO_UPDATE_RCP)
    {
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        using namespace chip::DeviceLayer;
        bool thread_was_enabled = ThreadStackMgr().IsThreadEnabled();
        if (thread_was_enabled) {
            ABORT_APP_ON_FAILURE(ThreadStackMgr().SetThreadEnabled(false) == CHIP_NO_ERROR,
                                 ESP_LOGE(TAG, "Failed to disable Thread before updating RCP"));
        }
        esp_ot_update_rcp_if_different();
        if (thread_was_enabled) {
            ABORT_APP_ON_FAILURE(ThreadStackMgr().SetThreadEnabled(true) == CHIP_NO_ERROR,
                                 ESP_LOGE(TAG, "Failed to enable Thread after updating RCP"));
        }
    }
#endif

    m2s::boot_stage("kontroler Matter");
#if CONFIG_ESP_MATTER_COMMISSIONER_ENABLE
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    esp_matter::controller::matter_controller_client::get_instance().init(112233, 1, 5580);
    esp_matter::controller::matter_controller_client::get_instance().setup_commissioner();
#endif // CONFIG_ESP_MATTER_COMMISSIONER_ENABLE

    // Matter2Supla: komendy konsoli i klient SUPLA (kanały z rejestru urządzeń w NVS).
    m2s::boot_stage("supla_start");
    m2s_console_register();
    // Marka i model urządzeń (odczyt po połączeniu węzła; przed supla_start, bo stamtąd przychodzą zgłoszenia połączenia).
    m2s::devinfo_start();
    // Aktualizacje urządzeń przez dostawcę OTA (moduł ESP32-C6): węzeł dostawcy z NVS, zegar w wątku Matter (pod blokadą stosu).
    m2s::ota_start();
    // Licznik bramek: ustawienie i losowy identyfikator z NVS (zgłoszenie wysyła cykl sprawdzania aktualizacji).
    m2s::stats_start();
    m2s::supla_start();
    // Zapasowe adresy węzłów, które po restarcie bramki nie zarejestrowały się ponownie w SRP.
    m2s::addr_start();
    m2s::boot_stage("app_main zakończone");
}
