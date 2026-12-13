# Bez listy REQUIRES: komponent main dostaje wszystkie komponenty projektu (esp_matter, esp_matter_console, esp_http_client, cjson...).
idf_component_register(SRC_DIRS          "."
                       INCLUDE_DIRS      ".")

target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
