# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Rdzeń biblioteki supla-device (GPL-2.0-or-later, AC SOFTWARE) z minimalnym portem ESP-IDF: zegar/reset/losowość
# (esp_platform.cpp) i klient TLS (esp_idf_client.cpp). Wi-Fi, serwer konfiguracji, OTA i konfigurację w NVS
# zastępujemy własnymi klasami w main/ (Wi-Fi prowadzi ESP-Matter). Źródła biblioteki: katalog z $SUPLA_DEVICE_PATH
# (przypięty commit pobiera scripts/build-gateway.sh).
if(NOT DEFINED ENV{SUPLA_DEVICE_PATH})
    message(FATAL_ERROR "Ustaw SUPLA_DEVICE_PATH na katalog z repozytorium SUPLA/supla-device")
endif()
set(SUPLA_PATH $ENV{SUPLA_DEVICE_PATH})
include(${SUPLA_PATH}/cmake/SuplaDeviceSources.cmake)
include(${SUPLA_PATH}/cmake/SuplaCommonSources.cmake)
set(SUPLA_PORT ${SUPLA_PATH}/extras/porting/esp-idf)

idf_component_register(
    SRCS
        ${SUPLA_PORT}/esp_platform.cpp
        ${SUPLA_PORT}/esp_idf_client.cpp
        ${SUPLA_PORT}/esp_idf_network_common.cpp
        ${SUPLA_PORT}/esp_idf_gpio.cpp
        ${SUPLA_PORT}/esp_idf_web_server.cpp
    REQUIRES lwip esp-tls mbedtls nvs_flash esp_timer esp_partition esp_netif esp_system esp_event esp_driver_gpio esp_http_server esp_https_server
    EMBED_TXTFILES
        ${SUPLA_PATH}/extras/esp-idf/supla-device/supla_org_cert.pem
        ${SUPLA_PATH}/extras/esp-idf/supla-device/supla_3rd_cert.pem
)

supla_device(${COMPONENT_LIB})
supla_common(${COMPONENT_LIB})

target_include_directories(${COMPONENT_LIB} PUBLIC ${SUPLA_DEVICE_SRC_DIR} ${SUPLA_PORT})
target_compile_definitions(${COMPONENT_LIB} PUBLIC SUPLA_DEVICE_ESP32 SUPLA_DEBUG)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-unused-parameter -Wno-missing-field-initializers)
