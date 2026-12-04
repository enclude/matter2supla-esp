#pragma once

#include <sdkconfig.h>

#ifndef CONFIG_ESP_MATTER_ENABLE_MATTER_SERVER

#ifdef CONFIG_ESP_MATTER_COMMISSIONER_ENABLE
// Enable or disable whether this device advertises as a commissioner.
#define CHIP_DEVICE_CONFIG_ENABLE_COMMISSIONER_DISCOVERY 1
#endif // CONFIG_ESP_MATTER_COMMISSIONER_ENABLE

// Number of devices a controller can be simultaneously connected to
#define CHIP_CONFIG_CONTROLLER_MAX_ACTIVE_DEVICES 64

// Bramka trzyma stałą sesję CASE z każdym urządzeniem (subskrypcja), niezależnie od tego, przez które routery Thread idą pakiety.
// Domyślna pula (CHIP_CONFIG_MAX_FABRICS * 3 + 2 = 17) przy kilkunastu urządzeniach zaczęłaby wypierać sesje. 64 = do ok. 60 urządzeń
// plus zapas na parowanie (PASE) i sesje chwilowe. Pula jest statyczna (pamięć wewnętrzna).
#define CHIP_CONFIG_SECURE_SESSION_POOL_SIZE 64

// Sesje nieuwierzytelnione: na nich idzie każde zestawianie sesji CASE (Sigma1-3, do 16 naraz) i parowanie (PASE). Domyślne 4 kończyły się,
// gdy bramka ponawiała połączenia z kilkoma nieosiągalnymi urządzeniami (np. uśpione piloty): parowanie padało tuż po połączeniu przez
// Bluetooth z CHIP_ERROR_NO_MEMORY (CreateUnauthenticatedSession), a zestawianie CASE z tym samym błędem. Pula leży w PSRAM.
#define CHIP_CONFIG_UNAUTHENTICATED_CONNECTION_POOL_SIZE 24

#endif // CONFIG_ESP_MATTER_ENABLE_MATTER_SERVER
