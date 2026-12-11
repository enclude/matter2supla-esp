# Dokumentacja Matter2Supla (ESP32-S3)

Opis projektu i szybki start są w [głównym README](../README.md). Tu jest spis dokumentów i przykładowe zrzuty panelu bramki.

| Dokument | Zawartość |
| --- | --- |
| [urzadzenia.md](urzadzenia.md) | obsługiwane urządzenia, mapowanie na kanały SUPLA, grupy świateł, akcje lokalne pilotów i czujników, ograniczenia |
| [panel.md](panel.md) | panel WWW (wszystkie strony i zrzuty), hasło, dziennik, dane diagnostyczne (`/dev`), komendy konsoli |
| [parowanie.md](parowanie.md) | parowanie z panelu i z konsoli, reset urządzeń |
| [aktualizacje.md](aktualizacje.md) | wydania GitHub, aktualizacje OTA (z GitHuba, z adresu, z pliku), rollback, jak wydać wersję |
| [kopia-zapasowa.md](kopia-zapasowa.md) | kopia zapasowa konfiguracji, odtworzenie po wymianie S3, stan sprawdzenia |
| [okablowanie.md](okablowanie.md) | połączenie S3 i C5 (albo C6), zasilanie, schemat, tryb ratunkowy, gdy radio nie odpowiada |
| [xiao.md](xiao.md) | Seeed Studio XIAO ESP32-S3 jako bramka i XIAO ESP32-C6 jako radio: anteny, obrazy, wgrywanie, kanapka, stan sprawdzenia |
| [faq.md](faq.md) | co wgrywa strona wgrywania, rozpoznawanie płytek, wolny panel i wgrywanie na XIAO, ESP32-C6 z mostkiem USB-UART, awaryjny punkt dostępowy, konsola radia |
| [ble-lacki.md](ble-lacki.md) | łatki ESP-Matter (BLE) i mechanizm budowania |
| [ram.md](ram.md) | pomiary pamięci |

## Zrzuty ekranu panelu

Strona główna (`/`): stan bramki oraz ustawienia Wi-Fi, SUPLA i MQTT (dane na zrzucie są przykładowe).

![Panel: strona główna (SUPLA i Wi-Fi)](img/panel-glowna.png)

Urządzenia (`/matter`): lista kanałów SUPLA ze stanem, lokalizacja urządzeń i parowanie.

![Panel: urządzenia Matter](img/panel-matter.png)

Akcje lokalne (`/akcje`): gesty pilotów (przycisk podwójny i pokrętło BILRESA) i zmiany stanu czujników sterują kanałami bramki bez serwera SUPLA. Na zrzucie sekcje są rozwinięte; domyślnie są zwinięte.

![Panel: akcje lokalne](img/panel-akcje.png)

Zaawansowane (`/zaawansowane`): zamiana i odłączanie urządzeń, grupy świateł, nazwy kanałów.

![Panel: zaawansowane](img/panel-zaawansowane.png)

Mapa sieci Thread (`/mapa`): kto z kim jest połączony i jak dobre jest łącze, jak w Zigbee2MQTT.

![Panel: mapa sieci Thread](img/panel-mapa.png)

Dziennik (`/logi`): ostatnie wpisy z pamięci bramki i historia 16 startów (przyczyna, Wi-Fi, czas pracy, sygnał).

![Panel: dziennik](img/panel-logi.png)

Diagnostyka (`/dev`, strona ukryta): zrzut wszystkich atrybutów urządzenia i dane diagnostyczne do pobrania albo wysłania.

![Panel: diagnostyka](img/panel-dev.png)

Aktualizacja firmware (`/ota`): z wydania GitHub, z własnego adresu albo z pliku.

![Panel: aktualizacja firmware](img/panel-ota.png)

Na telefonie (widok Pixel 9a) wiersze zamieniają się w karty:

<img src="img/panel-matter-telefon.png" alt="Panel: urządzenia Matter na telefonie" width="300"> <img src="img/panel-akcje-telefon.png" alt="Panel: akcje lokalne na telefonie" width="300"> <img src="img/panel-zaawansowane-telefon.png" alt="Panel: zaawansowane na telefonie" width="300">

Opis każdej strony: [panel.md](panel.md).
