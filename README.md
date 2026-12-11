# matter2supla-esp

Bramka **Matter → SUPLA** dla urządzeń Matter over Thread i Matter over Wi-Fi, działająca na dwóch układach ESP32, bez Raspberry Pi i bez Linuksa. Wersja z Linuksem: [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device).

```mermaid
flowchart LR
  D["Urządzenia Matter<br/>(Thread)"] -- "802.15.4" --> C5["ESP32-C5 (albo C6)<br/>ot_rcp (radio)"]
  W["Urządzenia Matter<br/>(Wi-Fi)"] -- "Wi-Fi (router domowy)" --> S3
  C5 -- "UART 460800" --> S3["ESP32-S3<br/>kontroler Matter + OTBR<br/>klient SUPLA + panel WWW"]
  S3 -- "Wi-Fi" --> SUPLA["SUPLA Cloud"]
```

- **ESP32-C5 albo ESP32-C6** to wyłącznie radio Thread (przykład `ot_rcp` z ESP-IDF; jedyny dopisek to baner z wersją, układem i pinami UART wypisywany na konsolę radia przy starcie i co 10 s, do tego włączone logi ESP-IDF). Oba układy dostają ten sam `ot_rcp`, różnią się pinami UART do bramki: C5 ma RX = GPIO12 i TX = GPIO11, C6 ma RX = GPIO23 i TX = GPIO22 (nie piny opisane TX/RX). Strona wgrywania sama rozpoznaje układ i dobiera obraz. Na C6 sprawdzone na jednej płytce (10.12.2026): start łącza z bramką oraz parowanie gniazdka IKEA GRILLPLATS i raporty z niego. Szczegóły: [docs/okablowanie.md](docs/okablowanie.md#esp32-c6-jako-radio) i [docs/faq.md](docs/faq.md).
- Urządzenia Matter na Wi-Fi łączą się z domowym routerem, a bramka rozmawia z nimi przez sieć lokalną; dane Wi-Fi przekazuje im przy parowaniu.
- **ESP32-S3** (ESP32-S3-DevKitC-1 N16R8: 16 MB flash, 8 MB PSRAM; albo Seeed Studio XIAO ESP32-S3: 8 MB flash, 8 MB PSRAM, osobny obraz i inne piny, wymaga anteny u.FL: [docs/xiao.md](docs/xiao.md); sprawdzony start, łącze z radiem i aktualizacja z panelu; parowanie nowych urządzeń jeszcze nie) to kontroler Matter (ESP-Matter 1.6), border router Thread, klient SUPLA (port biblioteki `supla-device`) i panel WWW. Kontroler Matter potrzebuje dużo pamięci, więc wymaga PSRAM. Radio jest na osobnym układzie, bo C5 i C6 mają jedną antenę dla Wi-Fi i Thread.

## Wgranie z przeglądarki (bez instalowania narzędzi)

Obie płytki wgrasz ze strony **<https://matter2supla-esp.zjawa.tech>** (Chrome lub Edge na komputerze, przez Web Serial): najpierw radio Thread `ot_rcp` na ESP32-C5 (albo C6), potem firmware bramki na ESP32-S3, a na stronie jest też opis połączenia płytek i pierwszego uruchomienia. Przy pierwszej instalacji zaznacz „Erase device”. Późniejsze aktualizacje robisz z panelu bramki (zakładka „Aktualizacja firmware”: bramka sama sprawdza wydania na GitHubie), bez kasowania ustawień ([docs/aktualizacje.md](docs/aktualizacje.md)). Szczegóły i uruchomienie własnej kopii strony: [webflasher/README.md](webflasher/README.md).

## Co działa (sprawdzone na sprzęcie)

| Urządzenie | Kanały SUPLA |
| --- | --- |
| IKEA GRILLPLATS (gniazdko z pomiarem energii) | przekaźnik + licznik energii (V, A, W, kWh) |
| IKEA KAJPLATS WS (biel regulowana) | ściemniacz z regulacją bieli (DIMMER_CCT) |
| Żarówka kolorowa RGB (HS) | ściemniacz z bielą i kolorem (DIMMER_CCT_AND_RGB) |
| IKEA TIMMERFLOTTE | temperatura i wilgotność, bateria |
| IKEA ALPSTUGA | CO2 (ppm), PM2.5 (µg/m³), temperatura i wilgotność |
| IKEA KLIPPBOK | czujnik zalania, bateria |
| IKEA MYGGBETT | czujnik otwarcia drzwi/okna, bateria |
| IKEA MYGGSPRAY | czujnik ruchu, bateria |
| IKEA BILRESA (przycisk podwójny i pokrętło) | bez kanału SUPLA: akcje lokalne na kanałach bramki |
| Sonoff MINI-RBS (Matter przez Wi-Fi) | roleta (otwórz, zamknij, stop, odczyt pozycji) |
| Sonoff MINI-R4M (Matter przez Wi-Fi) | przekaźnik |

Częściowo sprawdzone albo niesprawdzone na sprzęcie (szczegóły w [docs/urzadzenia.md](docs/urzadzenia.md)):
- Sonoff MINI-RBS: ustawienie pozycji pośredniej z SUPLA jeszcze niesprawdzone; kalibracja tylko przyciskiem na sterowniku ([rolety](docs/urzadzenia.md#rolety)),
- roleta na dwóch przekaźnikach, grupy żarówek RGB, akcje lokalne z czujników ruchu i otwarcia: **niesprawdzone na sprzęcie**.

Szczegóły, ograniczenia i to, czego jeszcze nie ma: [docs/urzadzenia.md](docs/urzadzenia.md).

Poza kanałami bramka ma:
- **panel WWW** (HTTP, hasło): Wi-Fi, konto SUPLA, lista kanałów, parowanie ze zdjęcia kodu QR lub kodem ręcznym, aktualizacja firmware (z wydań GitHub jednym przyciskiem, z własnego adresu HTTPS albo z pliku), dziennik i historia startów; patrz [docs/panel.md](docs/panel.md),

  ![Panel: urządzenia Matter](docs/img/panel-matter.png)

  Na telefonie (widok Pixel 9a) wiersze kanałów zamieniają się w karty: [zrzut](docs/img/panel-matter-telefon.png).

- **akcje lokalne** pilotów (IKEA BILRESA) i czujników (zalanie, ruch, otwarcie): gest pilota albo zmiana stanu czujnika steruje wybranym kanałem bramki (włącz, wyłącz, przełącz, jaśniej, ciemniej, zmiana bieli, lokalizuj) bez serwera SUPLA; patrz [docs/urzadzenia.md](docs/urzadzenia.md#piloty-i-akcje-lokalne),
- **dane diagnostyczne** na ukrytej stronie `/dev`: plik do pobrania albo zanonimizowane zgłoszenie wysyłane na stronę projektu, zrzut wszystkich atrybutów urządzenia do pobrania albo wysłania (do dopisania obsługi nowego typu) i ślad ostatniej awarii,
- **mapę sieci Thread** w panelu (`/mapa`): graf i tabela łączy między bramką, routerami i urządzeniami na baterii z jakością łącza, jak w Zigbee2MQTT,
- **automatyczne rozpoznawanie typu urządzenia** przy parowaniu (klastry Matter -> rodzaje kanałów),
- **konsolę szeregową** z komendami `matter esp m2s ...` (gdy przy starcie do portu USB S3 podłączony jest komputer),
- **grupy świateł**: jeden kanał SUPLA dla kilku żarówek; patrz [docs/urzadzenia.md](docs/urzadzenia.md#grupy-świateł-wiele-żarówek-w-jednym-kanale).

Kopia zapasowa konfiguracji (pobranie pliku i odtworzenie na świeżej bramce): [docs/kopia-zapasowa.md](docs/kopia-zapasowa.md).

Nie ma jeszcze: podpisu obrazów OTA.

## Połączenie płytek

Schemat okablowania i zasilania: [docs/okablowanie.md](docs/okablowanie.md).

## Budowa i wgranie

```bash
scripts/build-gateway.sh        # Docker, obraz espressif/esp-matter:release-v1.6_idf_v5.5.5 (ok. 6 GB)
```

Wynik: `out/gateway/gateway-esp32s3.bin` (scalony obraz dla DevKitC N16R8, wgrywany od adresu 0), `gateway-esp32s3-xiao.bin` (to samo dla XIAO ESP32-S3), `controller.elf`, `sdkconfig.used`. Pierwsza budowa trwa długo, kolejne ok. 1,5 min (trwały wolumen Dockera `m2s-esp-cache` z cache kompilatora).

Wgranie:
- **z przeglądarki:** <https://matter2supla-esp.zjawa.tech> (źródła strony: `webflasher/`),
- **aktualizacja bez kasowania ustawień:** sama aplikacja od adresu `0x30000` (`esptool write-flash 0x30000 <app.bin>`) albo przez panel (`/ota`: najnowsze wydanie z GitHuba, własny adres HTTPS albo plik `gateway-esp32s3-app.bin` wskazany w przeglądarce). Parowania Matter, dataset Thread i konfiguracja SUPLA zostają.

Układ pamięci flash: aplikacja `ota_0` od `0x30000` (4 MB) i `ota_1` od `0x430000`, dane OTA od `0x29000`. Na XIAO ESP32-S3 (flash 8 MB, `gateway/partitions_m2s_xiao.csv`) sloty mają po 3,875 MB, a `ota_1` zaczyna się od `0x410000`. Plik aplikacji (`gateway-esp32s3-app.bin`, także OTA) jest jeden dla obu płytek: firmware rozpoznaje płytkę po rozmiarze slotu aplikacji i dobiera piny do radia (`gateway/main/m2s_board.cpp`), a budowa kończy się błędem, gdy aplikacja nie mieści się w mniejszym slocie.

## Pierwsze uruchomienie

1. Wgraj firmware na S3 i wgraj `ot_rcp` na C5 albo C6 (webflasher).
2. Połącz płytki ([okablowanie](docs/okablowanie.md)). Gdy radio nie odpowiada przy starcie (brak radia, zamienione TX/RX, radio bez firmware), bramka po jednym restarcie przechodzi w tryb ratunkowy: wystawia sieć `Matter2Supla-XXXX` ze stroną pod `192.168.4.1`, która mówi, co sprawdzić ([opis](docs/okablowanie.md#gdy-radio-nie-odpowiada-tryb-ratunkowy)).
3. Bez zapisanej sieci Wi-Fi bramka otwiera (po 90 s od startu) punkt dostępowy `Matter2Supla-XXXX` z panelem pod adresem `192.168.4.1`. Wpisz Wi-Fi, serwer i e-mail konta SUPLA. Ten sam punkt dostępowy pojawia się, gdy bramka przez 3 minuty od startu nie połączy się z zapisaną siecią (np. po zmianie hasła Wi-Fi), i znika po połączeniu. W routerze (lista klientów DHCP) bramka jest widoczna pod tą samą nazwą `Matter2Supla-XXXX`.
4. Ustaw hasło panelu (`/haslo`) - bez hasła panel przekierowuje na tę stronę.
5. Utwórz sieć Thread (raz) i sparuj urządzenia: [docs/parowanie.md](docs/parowanie.md).

## Dokumentacja

| Plik | Treść |
| --- | --- |
| [docs/urzadzenia.md](docs/urzadzenia.md) | obsługiwane urządzenia, mapowanie na kanały SUPLA, ograniczenia |
| [docs/panel.md](docs/panel.md) | panel WWW, hasło, OTA, komendy konsoli |
| [docs/aktualizacje.md](docs/aktualizacje.md) | wydania GitHub, aktualizacje OTA, rollback, jak wydać wersję |
| [docs/kopia-zapasowa.md](docs/kopia-zapasowa.md) | kopia zapasowa konfiguracji i odtworzenie po wymianie S3 |
| [docs/parowanie.md](docs/parowanie.md) | parowanie z panelu i z konsoli, reset urządzeń |
| [docs/okablowanie.md](docs/okablowanie.md) | połączenie S3 i C5 (albo C6), zasilanie, schemat, tryb ratunkowy, gdy radio nie odpowiada |
| [docs/xiao.md](docs/xiao.md) | Seeed Studio XIAO ESP32-S3 jako bramka i XIAO ESP32-C6 jako radio: anteny, obrazy, wgrywanie, kanapka, stan sprawdzenia |
| [docs/faq.md](docs/faq.md) | co wgrywa strona wgrywania, rozpoznawanie płytek, ESP32-C6 z mostkiem USB-UART, awaryjny punkt dostępowy, konsola radia |
| [hardware/README.md](hardware/README.md) | płytka-nośnik z USB-C (KiCad, pliki do JLCPCB); [wariant minimalny](hardware/minimal/README.md) bez elementów; oba niesprawdzone na sprzęcie |
| [docs/ble-lacki.md](docs/ble-lacki.md) | łatki ESP-Matter (BLE) i mechanizm budowania |
| [docs/ram.md](docs/ram.md) | pomiary pamięci |

## Licencja

GPL-2.0-or-later, autor Zjawa.IT - Jarosław Zjawiński. Katalog `gateway/` wywodzi się z przykładu ESP-Matter (Apache-2.0, Espressif), który zachowuje swoje nagłówki. Skaner QR w panelu używa biblioteki jsQR (Apache-2.0).
