# Matter <=> SUPLA Gateway (ESP32)

Bramka **Matter → SUPLA** dla urządzeń Matter over Thread i Matter over Wi-Fi, działająca na dwóch układach ESP32, bez Raspberry Pi i bez Linuksa. Wersja z Linuksem: [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device).

📖 **Dokumentacja: https://enclude.github.io/matter2supla-esp/** (sprzęt, wgranie, pierwsze uruchomienie, parowanie, panel WWW, obsługiwane urządzenia)

⚡ **Wgranie z przeglądarki: https://matter2supla-esp.zjawa.tech**

> Układ tego pliku i dokumentacji wzorujemy na bramce Zigbee [Z2S Gateway](https://github.com/lsroka76/Z2S_Library) ([dokumentacja](https://lsroka76.github.io/Z2S_Library/)), żeby projekty w ekosystemie SUPLA czytało się podobnie.

## Spis treści

1. [SUPLA - w skrócie](#supla)
2. [Matter i Thread - w skrócie](#matter-i-thread)
3. [Bramka Matter <=> SUPLA - w skrócie](#bramka-matter--supla)
4. [Co działa](#co-działa)
5. [Wymagania](#wymagania)
6. [Instalacja](#instalacja)
7. [Obsługiwane urządzenia](docs/informacje/urzadzenia.md)
8. [Konsola szeregowa](docs/informacje/konsola.md)
9. [Dokumentacja](#dokumentacja)
10. [Licencja](#licencja)

## SUPLA

[SUPLA](https://github.com/SUPLA) to otwarta platforma automatyki domowej: urządzenia łączą się z SUPLA Cloud albo z własnym serwerem, a steruje się nimi z aplikacji i z przeglądarki. Bramka przedstawia się w SUPLA jako jedno urządzenie z wieloma kanałami.  
[(spis treści)](#spis-treści)

## Matter i Thread

Matter to wspólny standard urządzeń inteligentnego domu (Connectivity Standards Alliance). Urządzenia Matter łączą się przez Wi-Fi albo przez Thread, czyli energooszczędną sieć kratową na radiu 802.15.4, z której korzystają m.in. nowe urządzenia IKEA. Sieć Thread potrzebuje border routera, który łączy ją z siecią domową.  
[(spis treści)](#spis-treści)

## Bramka Matter <=> SUPLA

Bramka jest kontrolerem Matter i border routerem Thread. Urządzenia parujesz bezpośrednio z nią, a ona tworzy dla nich kanały SUPLA i przekazuje stany i polecenia w obie strony.

```mermaid
flowchart LR
  D["Urządzenia Matter<br/>(Thread)"] -- "802.15.4" --> C5["ESP32-C5 (albo C6)<br/>ot_rcp (radio)"]
  W["Urządzenia Matter<br/>(Wi-Fi)"] -- "Wi-Fi (router domowy)" --> S3
  C5 -- "UART 460800" --> S3["ESP32-S3<br/>kontroler Matter + OTBR<br/>klient SUPLA + panel WWW"]
  S3 -- "Wi-Fi" --> SUPLA["SUPLA Cloud"]
```

- **ESP32-S3** to kontroler Matter (ESP-Matter 1.6), border router Thread, klient SUPLA (port biblioteki `supla-device`) i panel WWW. Kontroler Matter potrzebuje dużo pamięci, więc płytka musi mieć PSRAM.
- **ESP32-C5 albo ESP32-C6** to wyłącznie radio Thread (przykład `ot_rcp` z ESP-IDF). Radio jest na osobnym układzie, bo C5 i C6 mają jedną antenę dla Wi-Fi i Thread.
- Urządzenia Matter na Wi-Fi łączą się z domowym routerem, a bramka rozmawia z nimi przez sieć lokalną; dane Wi-Fi przekazuje im przy parowaniu.

Poza kanałami SUPLA bramka ma panel WWW (kanały ze sterowaniem z przeglądarki: włącz/wyłącz, jasność, biel, rolety; wykresy mocy i zużycia energii gniazdek z ostatnich 24 h i 7 dni; parowanie ze zdjęcia kodu QR, aktualizacje, dziennik), akcje lokalne pilotów, czujników i progów pomiarów (np. mocy gniazdka) działające bez serwera SUPLA, także tylko w wybranych godzinach, kanały wirtualne (przełącznik, ściemniacz, żarówka, żarówka RGB: tryby, warunki reguł i zapamiętane ustawienia światła), powiadomienia na telefon przez Pushover, grupy świateł, mapę sieci Thread, kopię zapasową konfiguracji i dane diagnostyczne do zgłoszeń.

![Panel: urządzenia Matter](docs/img/panel-matter.png)

[(spis treści)](#spis-treści)

## Co działa

Sprawdzone na sprzęcie (modele z VID/PID i wersjami firmware: [Sprawdzone urządzenia](docs/informacje/urzadzenia.md#sprawdzone-urządzenia)):

| Urządzenie | Kanały SUPLA |
| --- | --- |
| IKEA GRILLPLATS (gniazdko z pomiarem energii) | przekaźnik + licznik energii (V, A, W, kWh), wykresy mocy i energii w panelu |
| IKEA KAJPLATS WS (biel regulowana): E27 G60 clear 470lm, GU10 575lm, E27 globe 1521lm | ściemniacz z regulacją bieli (DIMMER_CCT), także w grupach świateł |
| Żarówka kolorowa RGB (HS) | ściemniacz z bielą i kolorem (DIMMER_CCT_AND_RGB) |
| IKEA TIMMERFLOTTE | temperatura i wilgotność, bateria |
| IKEA ALPSTUGA | CO2 (ppm), PM2.5 (µg/m³), temperatura i wilgotność |
| IKEA KLIPPBOK | czujnik zalania, bateria |
| IKEA MYGGBETT | czujnik otwarcia drzwi/okna, bateria |
| IKEA MYGGSPRAY | czujnik ruchu, bateria |
| IKEA BILRESA (przycisk podwójny i pokrętło) | bez kanału SUPLA: akcje lokalne na kanałach bramki |
| Sonoff MINI-RBS (Matter przez Wi-Fi) | roleta (otwórz, zamknij, stop, odczyt pozycji) |
| Sonoff MINI-R4M (Matter przez Wi-Fi) | przekaźnik |

Częściowo sprawdzone albo niesprawdzone na sprzęcie:
- Sonoff MINI-RBS: ustawienie pozycji pośredniej z SUPLA jeszcze niesprawdzone; kalibracja tylko przyciskiem na sterowniku ([rolety](docs/informacje/urzadzenia.md#rolety)),
- roleta na dwóch przekaźnikach, grupy żarówek RGB, akcje lokalne z czujników ruchu i otwarcia, akcje i powiadomienia z progów pomiarów (moc, napięcie, natężenie, czas trwania), sterowanie kanałami wirtualnymi z aplikacji SUPLA (w panelu sprawdzone), okna godzinowe reguł progowych (okna reguł czujników sprawdzone z przełącznikiem wirtualnym): **niesprawdzone na sprzęcie**.

Nowe, sprawdzone tylko częściowo:
- [aktualizacje firmware urządzeń Matter](docs/instrukcja/aktualizacje-urzadzen.md) przez osobny moduł ESP32-C5 albo ESP32-C6 (od wersji 0.1.29): dwie żarówki IKEA KAJPLATS E27 zaktualizowane z modułem na ESP32-C5; program modułu na ESP32-C6, urządzenia na baterii (piloty BILRESA) i wgrywanie modułu ze strony wgrywania niesprawdzone,
- [edytor pliku kopii zapasowej](docs/instrukcja/kopia-zapasowa.md#podgląd-i-zmiana-pliku-w-przeglądarce) w przeglądarce: odczyt, zapis i odtworzenie zmienionego pliku na bramce sprawdzone (13.12.2026),
- [przywrócenie bramki do stanu początkowego](docs/instrukcja/kopia-zapasowa.md) z panelu (bez wymazywania flash, zostają Wi-Fi i hasło panelu): sprawdzone 14.12.2026,
- [ponowne sparowanie tego samego urządzenia](docs/instrukcja/kanaly.md#zamiana-i-odłączanie-urządzeń) (rozpoznanie po certyfikacie urządzenia, przejęcie dawnych kanałów, nazw i miejsc w grupach): **niesprawdzone na sprzęcie**,
- [ochrona tożsamości SUPLA](docs/instrukcja/kopia-zapasowa.md#jak-to-działa) (bramka z kontem SUPLA bez GUID nie tworzy nowego urządzenia w Cloud, nieudane odtworzenie kopii zachowuje GUID i AuthKey): w kodzie po 0.1.37, **niesprawdzone na sprzęcie**,
- [usuwanie pojedynczych kanałów SUPLA](docs/instrukcja/kanaly.md#usuwanie-kanałów-supla) (od 0.1.39, domyślnie wyłączone, włączenie w Zaawansowanych): usunięcie kanału w SUPLA Cloud i automatyczne wycofanie go przez bramkę sprawdzone 17.12.2026; usunięcie w panelu bramki, kilka usunięć po kolei, nowy kanał zaraz po usunięciu, grupy, rolety na dwóch przekaźnikach i gniazdka z licznikiem **niesprawdzone na sprzęcie**. Od 0.1.39 bramka rejestruje się w SUPLA protokołem 28 (wcześniej 23).

Nie ma jeszcze: podpisu obrazów OTA. Szczegóły, zasady i ograniczenia: [Obsługiwane urządzenia](docs/informacje/urzadzenia.md).  
[(spis treści)](#spis-treści)

## Wymagania

- płytka ESP32-S3 z PSRAM: ESP32-S3-DevKitC-1 N16R8 (16 MB flash, 8 MB PSRAM) albo Seeed Studio XIAO ESP32-S3 (8 MB flash, 8 MB PSRAM, z anteną u.FL),
- płytka ESP32-C5 albo ESP32-C6 jako radio Thread (np. ESP32-C5-DevKitC-1, Seeed Studio XIAO ESP32-C6),
- trzy przewody między płytkami i zasilanie z USB,
- konto SUPLA Cloud (albo własny serwer SUPLA),
- sieć Wi-Fi 2,4 GHz,
- urządzenia Matter,
- komputer z Chrome albo Edge do pierwszego wgrania.

Który zestaw wybrać i co na nim sprawdzono: [Wybierz sprzęt](docs/pierwsze-kroki/sprzet.md).  
[(spis treści)](#spis-treści)

## Instalacja

1. Wgraj obie płytki ze strony **<https://matter2supla-esp.zjawa.tech>** (Chrome albo Edge na komputerze, przez Web Serial): najpierw radio Thread `ot_rcp` na ESP32-C5 albo C6, potem firmware bramki na ESP32-S3. Wgranie bramki ze strony kasuje jej ustawienia, więc służy do pierwszej instalacji.

2. Albo pobierz pliki z [najnowszego wydania](https://github.com/enclude/matter2supla-esp/releases/latest) i wgraj je ulubionym programem do ESP:

   - `gateway-esp32s3.bin` (DevKitC N16R8) i `gateway-esp32s3-xiao.bin` (XIAO ESP32-S3) to pełne obrazy wgrywane od adresu `0x0`; nadpisują wszystko, w tym sparowane urządzenia i ustawienia,

   - `gateway-esp32s3-app.bin` to sama aplikacja, wspólna dla obu płytek: wgrywasz ją z panelu bramki (`adres-bramki/ota`) albo od adresu `0x30000`, bez kasowania ustawień.

3. Albo zbuduj firmware samodzielnie: `scripts/build-gateway.sh` (Docker), opis w [Budowanie](docs/dla-programistow/budowanie.md).

Potem połącz płytki, wpisz Wi-Fi i konto SUPLA w sieci `Matter2Supla-XXXX` (`192.168.4.1`), ustaw hasło panelu, utwórz sieć Thread i sparuj urządzenia. Krok po kroku: [Wgraj firmware](docs/pierwsze-kroki/instalacja.md), [Okablowanie i zasilanie](docs/pierwsze-kroki/okablowanie.md), [Pierwsze uruchomienie](docs/pierwsze-kroki/pierwsze-uruchomienie.md), [Parowanie](docs/pierwsze-kroki/parowanie.md).

Późniejsze aktualizacje robisz z panelu bramki (bramka sama sprawdza wydania na GitHubie): [Aktualizacje](docs/instrukcja/aktualizacje.md).  
Telemetria: raz na dobę bramka zgłasza się do licznika działających bramek na serwerze projektu. Wysyła losowy identyfikator instalacji, wersję firmware i rodzaj płytki, nic więcej; licznik nie zapisuje adresu IP. Opcja jest domyślnie włączona, wyłącza ją suwak na stronie `/ota` panelu: [Licznik działających bramek](docs/instrukcja/aktualizacje.md#licznik-działających-bramek). Zbiorczą liczbę działających bramek pokazuje [strona wgrywania](https://matter2supla-esp.zjawa.tech).  
[(spis treści)](#spis-treści)

## Dokumentacja

Strona: **https://enclude.github.io/matter2supla-esp/**. Te same pliki są w katalogu `docs/`:

| Dział | Strony |
| --- | --- |
| Pierwsze kroki | [Wybierz sprzęt](docs/pierwsze-kroki/sprzet.md) · [Okablowanie i zasilanie](docs/pierwsze-kroki/okablowanie.md) · [Płytki XIAO](docs/pierwsze-kroki/xiao.md) · [Wgraj firmware](docs/pierwsze-kroki/instalacja.md) · [Pierwsze uruchomienie](docs/pierwsze-kroki/pierwsze-uruchomienie.md) · [Parowanie](docs/pierwsze-kroki/parowanie.md) |
| Instrukcja | [Panel WWW](docs/instrukcja/panel.md) · [Kanały i grupy świateł](docs/instrukcja/kanaly.md) · [Akcje lokalne](docs/instrukcja/akcje-lokalne.md) · [Powiadomienia](docs/instrukcja/powiadomienia.md) · [Aktualizacje](docs/instrukcja/aktualizacje.md) · [Aktualizacje urządzeń](docs/instrukcja/aktualizacje-urzadzen.md) · [Kopia zapasowa](docs/instrukcja/kopia-zapasowa.md) · [Rozwiązywanie problemów](docs/instrukcja/rozwiazywanie-problemow.md) |
| Informacje | [Obsługiwane urządzenia](docs/informacje/urzadzenia.md) · [Konsola szeregowa](docs/informacje/konsola.md) · [Co wysyła bramka i strona](docs/informacje/dane-diagnostyczne.md) |
| Dla programistów | [Architektura](docs/dla-programistow/architektura.md) · [Budowanie](docs/dla-programistow/budowanie.md) · [Łatki ESP-Matter](docs/dla-programistow/latki-ble.md) · [Pamięć RAM](docs/dla-programistow/pamiec.md) · [Plan: OTA urządzeń przez C6](docs/dla-programistow/ota-urzadzen.md) · [Pisanie dokumentacji](docs/dla-programistow/dokumentacja.md) |

Poza `docs/`: [webflasher/README.md](webflasher/README.md) (strona wgrywania, jej własna kopia i automatyczne pobieranie nowych wydań) oraz [hardware/README.md](hardware/README.md) (płytka-nośnik z USB-C w KiCad i [wariant minimalny](hardware/minimal/README.md); oba niesprawdzone na sprzęcie) i [obudowa na kanapkę XIAO do druku 3D](hardware/obudowa-xiao/README.md) (OpenSCAD; pierwszy wydruk przymierzony, poprawiona wersja jeszcze niedrukowana).  
[(spis treści)](#spis-treści)

## Licencja

GPL-2.0-or-later, autor Zjawa.IT - Jarosław Zjawiński. Katalog `gateway/` wywodzi się z przykładu ESP-Matter (Apache-2.0, Espressif), który zachowuje swoje nagłówki. Skaner QR w panelu używa biblioteki jsQR (Apache-2.0).
