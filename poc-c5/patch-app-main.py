#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Próba C5: przykład kontrolera ustawia konfigurację platformy OpenThread tylko dla border routera (RCP po UART/SPI).
# Dla natywnego radia 802.15.4 (bez border routera) dopisujemy konfigurację z trybem NATIVE przed startem Matter.
import sys
path = sys.argv[1]
s = open(path).read()
anchor = "    /* Matter start */"
block = """#if !defined(CONFIG_OPENTHREAD_BORDER_ROUTER) && defined(CONFIG_OPENTHREAD_ENABLED)
    {
        static esp_openthread_platform_config_t native_config = {};
        native_config.radio_config.radio_mode = RADIO_MODE_NATIVE;
        native_config.host_config.host_connection_mode = HOST_CONNECTION_MODE_NONE;
        native_config.port_config.storage_partition_name = "nvs";
        native_config.port_config.netif_queue_size = 10;
        native_config.port_config.task_queue_size = 10;
        set_openthread_platform_config(&native_config);
    }
#endif
"""
if anchor not in s:
    sys.exit("brak kotwicy /* Matter start */ w app_main.cpp")
s = s.replace(anchor, block + anchor, 1)
# potrzebne nagłówki poza gałęzią border routera
s = s.replace("#include <esp_matter_ota.h>", "#include <esp_matter_ota.h>\n#include <esp_openthread_types.h>\n#include <platform/ESP32/OpenthreadLauncher.h>", 1)
# Serwer SRP + DNS-SD na samym C5: Thread bez border routera nie ma kto rejestrować i rozwiązywać usług Matter.
task = """
#include <openthread/dns_client.h>
#include <openthread/srp_server.h>
#include <openthread/thread.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static void m2s_thread_services_task(void *)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        otInstance *inst = esp_openthread_get_instance();
        if (inst == nullptr) {
            continue;
        }
        esp_openthread_lock_acquire(portMAX_DELAY);
        otDeviceRole role = otThreadGetDeviceRole(inst);
        if (role == OT_DEVICE_ROLE_LEADER || role == OT_DEVICE_ROLE_ROUTER) {
            otSrpServerSetEnabled(inst, true);
            otDnsQueryConfig cfg = *otDnsClientGetDefaultConfig(inst);
            cfg.mServerSockAddr.mAddress = *otThreadGetMeshLocalEid(inst);
            cfg.mServerSockAddr.mPort = 53;
            otDnsClientSetDefaultConfig(inst, &cfg);
            esp_openthread_lock_release();
            ESP_LOGI("m2s", "serwer SRP wlaczony, klient DNS wskazuje na ten wezel");
            vTaskDelete(nullptr);
        }
        esp_openthread_lock_release();
    }
}
"""
s = s.replace("static const char *TAG = \"app_main\";", "static const char *TAG = \"app_main\";\n" + task, 1)
s = s.replace("    /* Matter start */", "    xTaskCreate(m2s_thread_services_task, \"m2s_thr\", 4096, nullptr, 5, nullptr);\n    /* Matter start */", 1)

# Komenda ot_cli (konsola OpenThread) także dla natywnego Thread (przykład rejestruje ją tylko dla border routera).
anchor2 = "#endif // CONFIG_OPENTHREAD_BORDER_ROUTER\n#endif // CONFIG_ENABLE_CHIP_SHELL"
if anchor2 in s:
    s = s.replace(anchor2, "#endif // CONFIG_OPENTHREAD_BORDER_ROUTER\n#if !defined(CONFIG_OPENTHREAD_BORDER_ROUTER) && defined(CONFIG_OPENTHREAD_ENABLED)\n    esp_matter::console::otcli_register_commands();\n#endif\n#endif // CONFIG_ENABLE_CHIP_SHELL", 1)
else:
    sys.exit("brak kotwicy konca bloku konsoli w app_main.cpp")
open(path, "w").write(s)
print("app_main.cpp dla natywnego Thread: ok")
