# Architektura

Jak zbudowana jest bramka, dla osób czytających albo zmieniających kod.

## Dwa układy

```mermaid
flowchart LR
  D["Urządzenia Matter<br/>(Thread)"] -- "802.15.4" --> C5["ESP32-C5 (albo C6)<br/>ot_rcp (radio)"]
  W["Urządzenia Matter<br/>(Wi-Fi)"] -- "Wi-Fi (router domowy)" --> S3
  C5 -- "UART 460800" --> S3["ESP32-S3<br/>kontroler Matter + OTBR<br/>klient SUPLA + panel WWW"]
  S3 -- "Wi-Fi" --> SUPLA["SUPLA Cloud"]
```

- **ESP32-S3** (`gateway/`): kontroler Matter (ESP-Matter 1.6 na ESP-IDF 5.5), border router Thread (OpenThread, radio przez Spinel na UART), klient SUPLA (port biblioteki `supla-device`) i panel WWW. Katalog wywodzi się z przykładu kontrolera ESP-Matter.
- **ESP32-C5 albo ESP32-C6** (`webflasher/build-rcp.sh`): przykład `ot_rcp` z ESP-IDF. Dopiski: baner na konsoli, a w ciągu wersji radia model płytki i znacznik przełącznika antenowego (`m2s board=...`), po którym bramka decyduje, czy pokazać wybór anteny.

Urządzenia Matter na Wi-Fi bramka znajduje przez mDNS w sieci lokalnej; urządzenia Thread przez rejestracje SRP w swoim border routerze.

## Moduły bramki (`gateway/main/`)

| Plik | Rola |
| --- | --- |
| `app_main.cpp` | start: płytka, radio, Matter, SUPLA, zadania w tle |
| `m2s_matter` | cienka warstwa nad kontrolerem ESP-Matter: subskrypcje i komendy |
| `m2s_supla` | klient SUPLA: kanały sterowane przez Matter i rejestr urządzeń w NVS |
| `m2s_pair` | parowanie (BLE + Thread albo Wi-Fi) i tworzenie sieci Thread; wspólne dla konsoli i panelu. Po parowaniu porównuje odcisk certyfikatu DAC (`m2s_devinfo`, klucz NVS `devdac`) z już znanymi węzłami: to samo urządzenie przejmuje kanały starego węzła jak przy zamianie |
| `m2s_remote`, `m2s_rules` | akcje lokalne: piloty (Generic Switch), reguły z czujników i reguły progowe (pomiar powyżej albo poniżej progu), z warunkiem i oknem godzinowym |
| `m2s_window.h` | okno godzinowe reguły: rekord `RuleWindow`, „czy chwila mieści się w oknie” (przez północ, dni tygodnia), zapis i opis godzin; bez zależności od ESP-IDF, więc daje się sprawdzić na komputerze |
| `m2s_clock` | zegar: stała strefa czasowa (Polska, `CET-1CEST,M3.5.0,M10.5.0/3`), SNTP i zegar `supla-device` (czas z serwera SUPLA tylko zastępczo, gdy NTP nie odpowiedział) |
| `m2s_level` | progi pomiarów wspólne dla `m2s_rules` i `m2s_notify`: kody pomiarów, zakresy, histereza, automat progu z czasem trwania |
| `m2s_notify` | powiadomienia Pushover: reguły, zdarzenia bramki, kolejka i zadanie wysyłające przez HTTPS ([Powiadomienia](../instrukcja/powiadomienia.md)) |
| `m2s_web`, `web/` | strony własne panelu (`/matter`, `/akcje`, `/powiadomienia`, `/zaawansowane`, `/ota`, `/ota-urzadzenia`, `/mapa`, `/logi`, `/dev`, `/kopia`, `/haslo`) i `/energia.json`. Sterowanie kanałami z panelu: `channel_request` w `m2s_supla` (kolejka poleceń wykonywanych przez zadanie SUPLA, jak akcje lokalne) |
| `m2s_energy` | historia zużycia energii liczników do wykresów panelu: średnia moc co 5 min (24 h) i energia co godzinę (7 dni), w PSRAM, od startu bramki |
| `m2s_auth` | hasło panelu (HTTP Basic) |
| `m2s_network` | Wi-Fi dla `supla-device` na sterowniku uruchomionym przez ESP-Matter, punkt dostępowy konfiguracji |
| `m2s_chdel` | usuwanie kanałów SUPLA: stan rejestracji kanałów (`chst`), raport konfliktu kanałów od serwera, flagi usuwania kanałów, odroczony restart ([Usuwanie kanałów SUPLA](usuwanie-kanalow-supla.md)) |
| `m2s_config` | konfiguracja `supla-device` w NVS |
| `m2s_board` | wariant płytki bramki (DevKitC albo XIAO) i piny do radia; model płytki radia |
| `m2s_rescue` | tryb ratunkowy, gdy radio nie odpowiada przy starcie (strona pod `192.168.4.1` z tą samą ikoną `/favicon.ico` co panel) |
| `m2s_addr` | zapamiętane adresy urządzeń Thread (zapas dla rejestracji SRP po restarcie) |
| `m2s_map` | mapa sieci Thread z diagnostyki OpenThread |
| `m2s_ota` | aktualizacje firmware urządzeń Matter przez osobny moduł dostawcy OTA: parowanie dostawcy i ACL, wersje z DCL, `AnnounceOTAProvider`, postęp, kolejka z ponawianiem ([Plan: OTA urządzeń przez C6](ota-urzadzen.md)) |
| `m2s_backup` | kopia zapasowa konfiguracji (eksport i odtworzenie wpisów NVS) oraz czyszczenie do stanu początkowego (ten sam mechanizm poczekalni z plikiem zawierającym tylko Wi-Fi, hasło panelu i ustawienia egzemplarza) |
| `m2s_stats` | licznik działających bramek: losowy identyfikator instalacji w NVS i dobowe zgłoszenie HTTPS w cyklu sprawdzania aktualizacji ([Aktualizacje](../instrukcja/aktualizacje.md#licznik-działających-bramek)) |
| `m2s_boot`, `m2s_log`, `m2s_mem`, `m2s_devinfo`, `m2s_dump`, `m2s_brdiag` | diagnostyka: historia startów, dziennik w RAM, raport pamięci, marka i model urządzeń, zrzut atrybutów węzła, stan routera granicznego Thread i dostępność modułu aktualizacji z sieci Thread |
| `m2s_console` | polecenia `matter esp m2s ...` ([Konsola szeregowa](../informacje/konsola.md)) |

## Przepływ danych

- **Urządzenie → SUPLA:** raport z subskrypcji Matter trafia do obiektu kanału w `m2s_supla`, a biblioteka `supla-device` wysyła wartość na serwer.
- **SUPLA → urządzenie:** polecenie z serwera trafia do kanału, a ten wysyła komendę Matter (On/Off, poziom, kolor, roleta).
- **Panel → urządzenie:** przełącznik, suwak albo przycisk rolety na stronie `/matter` wysyła formularz w tle (`action=ctl`); `channel_request` wkłada polecenie do kolejki, a zadanie SUPLA wykonuje je jak akcję lokalną pilota (komenda Matter prosto do urządzenia). Stan wraca raportem subskrypcji, więc kanał w SUPLA zmienia się tak samo jak przy przycisku na urządzeniu.
- **Akcje lokalne:** zdarzenie pilota albo zmiana stanu czujnika przychodzi w wątku Matter, trafia do kolejki i jest wykonywane w zadaniu SUPLA na kanale bramki, bez udziału serwera. Polecenia z kilku gestów w krótkim czasie są łączone w jedno.

## Pamięć trwała

Wszystko jest w NVS: parowania Matter (fabric, sesje), dataset Thread, konfiguracja i rejestr kanałów SUPLA, piloty i reguły, hasło panelu, historia startów, ostatnie wartości czujników.

**Okna godzinowe reguł** (przestrzeń `m2s`): bloby `rwin` (reguły czujników, do 32 rekordów) i `lwin` (reguły progowe, do 16) z rekordami `RuleWindow` po 8 B: minuta początku (u16, 0-1439, czas lokalny), minuta końca (u16; koniec mniejszy niż początek = okno przez północ, równy = cała doba), maska dni (u8; bit 0 = poniedziałek ... bit 6 = niedziela; dzień, w którym okno się zaczyna), 3 B zapasu (0). Reguła wskazuje swój rekord w dawnym bajcie zapasowym: `SensorRule::window` (bajt 7 rekordu `rules`) i `LevelRule::window` (bajt 13 rekordu `lrules`), jako numer rekordu + 1; 0 = bez okna, więc reguły zapisane przez starsze wersje (zapas = 0) działają jak dotąd. Numer przechodzi razem z regułą przy jej usuwaniu i przestawianiu (także w edytorze kopii), więc okien nie trzeba przenumerowywać. Rekord, którego nie wskazuje żadna reguła, jest wolny: zapis reguł zeruje wolne rekordy i obcina blob za ostatnim używanym (pusty blob jest kasowany). Reguły i ich okna są zapisywane jednym `nvs_commit`. Numer bez rekordu albo zły rekord (np. maska dni 0) = okno uszkodzone: reguła nie działa, panel prosi o ponowne ustawienie godzin. Kolejność kanałów SUPLA jest trwała (zasady w [Obsługiwane urządzenia](../informacje/urzadzenia.md#zasady)).

**Rejestr kanałów i usuwanie kanałów** (przestrzeń `m2s`): `devs` (rekordy `Entry` po 16 B, indeks = numer kanału SUPLA; `flags` bit 0 odłączony, bit 1 usunięty z SUPLA, czyli nagrobek), `chst` (40 B: kanały przyjęte przez serwer przy ostatniej udanej rejestracji, nowe kanały, kanały czekające na usunięcie w Cloud, skrót tożsamości serwer + GUID), `chret` (usunięte kanały, rekordy po 24 B), `chdel` (u8, wyłącznik flag usuwania kanałów). Moduł `m2s_chdel`; szczegóły: [Usuwanie kanałów SUPLA](usuwanie-kanalow-supla.md).

Flash ma dwa sloty aplikacji (OTA) z automatycznym powrotem do poprzedniej wersji, gdy nowa nie przepracuje stabilnie 90 s: [Aktualizacje](../instrukcja/aktualizacje.md#rollback).

## Pamięć RAM

Kontroler Matter, TLS do SUPLA i panel konkurują o pamięć wewnętrzną; duże bufory i część stosów zadań są w PSRAM. Pomiary i decyzje: [Pamięć RAM](pamiec.md).

## Łatki na zależnościach

Budowa nakłada łatki na ESP-Matter (BLE, timer godzin pracy), OpenThread (prefiksy z ogłoszeń RA) i `supla-device` (serwer WWW, polskie teksty): [Łatki ESP-Matter](latki-ble.md).
