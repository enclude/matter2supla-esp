# Pamięć RAM

Bramka pracuje na ESP32-S3 z 8 MB PSRAM (N16R8 albo XIAO ESP32-S3). Ograniczeniem jest pamięć wewnętrzna (ok. 340 KB sterty), bo część rzeczy nie może leżeć w PSRAM: stosy zadań, które dotykają flash, bufory Wi-Fi i wszystko, co wymaga DMA.

## Stan bieżący

Pomiar 2026-12-12, wersja testowa 0.1.27 z powiadomieniami Pushover, bramka na XIAO ESP32-S3: 12 kanałów SUPLA, 2 grupy świateł, piloty BILRESA, radio na XIAO ESP32-C6. Odczyt z `/dev/diag.txt` ok. 2 minuty po starcie, po dwóch próbach wysyłki powiadomienia (HTTPS do Pushover, odpowiedź HTTP 400 na celowo błędny klucz).

| | 0.1.25 (78 s po starcie) | 0.1.27-dev2 (132 s po starcie) |
| --- | --- | --- |
| Wolna pamięć wewnętrzna | 136 KB | 139 KB |
| Minimum od startu | 117 KB | 116 KB |
| Największy wolny blok | 78 KB | 78 KB |
| PSRAM wolna | 7412 KB | 7471 KB |

- Powiadomienia kosztują w pamięci wewnętrznej ok. 1 KB minimum (różnica w granicach rozrzutu między startami). Kolejka, reguły, bufory i stos zadania `m2s_push` (8 KB, najmniejszy zapas 4,4 KB po wysyłce) są w PSRAM, tak samo bufory TLS.
- Po 10,5 h pracy wersji 0.1.25 (ten sam zestaw): wolne 151 KB, minimum 118 KB, największy blok 80 KB. Minimum pochodzi z rozruchu i w czasie pracy się nie pogarsza.
- Zapasy stosów w 0.1.27-dev2: CHIP 9,2 KB z 15 KB, SUPLA 5,3 KB z 10 KB, serwer WWW 1,8 KB z 6 KB.
- **Stos serwera WWW jest najciaśniejszy.** Strona, która trzyma na stosie kilka buforów po kilkaset bajtów, przepełnia go (tak wywróciła się pierwsza wersja strony `/powiadomienia`). Większe bufory stron bierz z PSRAM (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`).

**Aktualizacje urządzeń (`m2s_ota`, 13.12.2026, wersja rozwojowa przed 0.1.29, ta sama bramka, 16 urządzeń, bez dostawcy):** 129 s po starcie (restart programowy) wolne 139 KB, minimum 116 KB, największy blok 76 KB, PSRAM wolna 7468 KB; po starcie z włączenia zasilania minimum 111 KB, największy blok 72 KB, po 11 min wolne 141 KB. To w granicach rozrzutu między startami (0.1.27 po 9,5 h pracy: wolne 150 KB, minimum 114 KB, największy blok 76 KB). Stosy w pamięci wewnętrznej bez zmian (80 KB stałych zadań). Stan modułu (dostawca, kolejka, historia, wyniki DCL dla 16 modeli, ok. 7 KB) jest w PSRAM, bufory stron, konsoli i odpowiedzi DCL też. Stos `m2s_upd` urósł z 6 do 8 KB (PSRAM): po sprawdzeniu wersji bramki, zgłoszeniu do licznika i zapytaniach do DCL o 9 modeli (6,2 s) zostało 3960 B zapasu. Zadanie `m2s_dcl` (sprawdzanie na żądanie, 8 KB w PSRAM) kończy się po pracy. Zapas stosu serwera WWW po wyświetleniu `/ota-urzadzenia` i `/dev/diag.txt`: 1,9 KB. W czasie aktualizacji żarówki przez dostawcę (sparowany dostawca, subskrypcja postępu, BDX przez router graniczny bramki; 13.12.2026): wolne 141-142 KB, minimum od startu 111 KB, największy blok 72 KB, stos `CHIP` 8,5 KB wolnego z 15 KB, stos serwera WWW najmniej 2,0 KB wolnego z 6 KB, `m2s_upd` 4,2 KB wolnego. Bez różnicy względem pracy bez aktualizacji.

Po 11 minutach pracy 0.1.27-dev3 (bez wysyłek): wolne 147 KB, minimum 116 KB, największy blok 78 KB; zapasy stosów CHIP 8,9 KB, SUPLA 5,3 KB, serwer WWW 1,9 KB. Pomiaru po wielu godzinach pracy z włączonymi powiadomieniami i udaną wysyłką jeszcze nie ma.

## Jak mierzyć

- `matter esp m2s mem` na konsoli albo sekcja „Pamięć” w `/dev/diag.txt`: stos każdego zadania (rozmiar, najmniejszy zapas, położenie) i rozkład zajętych bloków sterty wewnętrznej.
- Pierwsze wiersze `/dev/diag.txt` i stopka strony `/matter`: wolna pamięć wewnętrzna, minimum od startu, największy blok, wolna PSRAM.
- Porównuj odczyty po podobnym czasie pracy i z tym samym zestawem urządzeń.

## Co jest w PSRAM

- mDNS: dane (usługi i rekordy z SRP, wyniki zapytań) i stos zadania do PSRAM (`CONFIG_MDNS_MEMORY_ALLOC_SPIRAM`, `CONFIG_MDNS_TASK_CREATE_FROM_SPIRAM`). Domyślnie mDNS jawnie bierze pamięć wewnętrzną.
- Matter: wszystkie alokacje do PSRAM, także te do 64 B (`CONFIG_CHIP_MEM_ALLOC_MODE_EXTERNAL`).
- Kolejka zdarzeń CHIP (80 pozycji, ok. 5 KB) jako bufor statyczny w PSRAM (`CHIP_CONFIG_FREERTOS_USE_STATIC_QUEUE` w `matter_project_config.h`).
- Pamięć podręczna NVS do PSRAM (`CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM`).
- Stos zadania sprawdzania aktualizacji (8 KB, także zapytania do DCL o wersje urządzeń) i zadania `m2s_dcl` (8 KB, sprawdzanie DCL na żądanie) w PSRAM.
- Aktualizacje urządzeń (`m2s_ota`): stan dostawcy, kolejka, historia, wyniki DCL i bufor listy ACL w jednym bloku PSRAM; bufory strony `/ota-urzadzenia` i konsoli też.
- Zadanie odczytu marki i modelu (stos 8 KB) kończy się po minucie bez pracy i startuje przy kolejnym żądaniu.
- Dziennik w RAM, mapa sieci (ok. 8 KB), zrzut urządzenia (bufor 128 KB), bufory wgrywania pliku firmware i kopii zapasowej.
- Powiadomienia: reguły, tablica stanu urządzeń, kolejka wiadomości, bufory zapytania i stos zadania `m2s_push`.
- Bufory TLS (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`), czyli połączenie z SUPLA, sprawdzanie i pobieranie aktualizacji, wysyłka powiadomień.

## Co zostaje w pamięci wewnętrznej i dlaczego

- Stosy zadań, które zapisują lub czytają flash (CHIP, OpenThread, SUPLA, serwer WWW, konsola, adresy węzłów, historia startów). Operacja na flash ze stosem w PSRAM kończy się błędem (`esp_task_stack_is_sane_cache_disabled`).
- Statyczne bufory Wi-Fi (8 TX po ok. 1,7 KB i 10 RX po ok. 1,6 KB): sterownik Wi-Fi wymaga pamięci zdolnej do DMA.
- Blok 16 KB w raporcie to rezerwa pamięci wewnętrznej na DMA (`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL`), wydzielona przy starcie jako osobna sterta; jej wolne miejsce wlicza się do wolnej pamięci.

## Pule i limity

| Pula | Rozmiar | Gdzie ustawiona |
| --- | --- | --- |
| sesje Matter (CASE) | 64 (domyślnie 17) | `gateway/main/matter_project_config.h` |
| konteksty wymiany Matter | 32 (domyślnie 8) | `gateway/sdkconfig.defaults.m2s` |
| kolejka zdarzeń CHIP | 160 pozycji, bufor statyczny w PSRAM; pakiety UDP ponad pojemność są porzucane (łatka `patches/chip-udp-drop-on-full-queue.py`) | `gateway/sdkconfig.defaults.m2s`, `gateway/main/matter_project_config.h` |
| zapamiętane adresy urządzeń, marka i model | po 48 | `m2s_addr.cpp`, `m2s_devinfo.cpp` |
| kolejka powiadomień | 8 wiadomości | `m2s_notify.cpp` |

Skutki dla użytkownika opisuje strona [Obsługiwane urządzenia](../informacje/urzadzenia.md#zasady).

## Dalsze możliwości (niezrobione)

Mniejsze stosy CHIP (15 KB, zapas 8,6 KB) i SUPLA (10 KB, zapas 4,6 KB) - zapas CHIP trzeba najpierw zmierzyć przy parowaniu; kod FreeRTOS, ringbuf i sterty z IRAM do flash (`CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH` i podobne, kilkanaście KB); kod kontrolera Bluetooth we flash (`CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY`, ok. 20 KB, ale Bluetooth może źle działać w czasie kasowania flash, czyli przy parowaniu).

## Decyzje

- Jeden układ ESP32-C5 zamiast pary S3 + radio odpada: mniej SRAM i jedna antena.
- Po 13,7 h pracy wersji 0.1.17-dev4 zadanie timerów FreeRTOS (`Tmr Svc`, stos 2048 B) miało tylko 272 B zapasu zamiast ok. 1,3 KB. Przyczyną był timer `tOpHrs` z biblioteki CHIP, który co godzinę zapisuje do NVS licznik godzin pracy (atrybut `TotalOperationalHours`). Bramka jest tylko kontrolerem i nikt tego atrybutu nie czyta, więc od 0.1.17-dev5 łatka `patches/chip-no-operational-hours-timer.py` wyłącza ten timer.

## Historia pomiarów

### 2026-12-05, wersja 0.1.17: przeniesienie do PSRAM

Odczyt po 10 min pracy:

| | 0.1.17-dev3 (przed) | 0.1.17-dev4 (po) |
| --- | --- | --- |
| Wolna pamięć wewnętrzna | 112 KB | 147 KB |
| Minimum od startu | 85 KB | 116 KB |
| Największy wolny blok | 48 KB | 74 KB |
| Stosy zadań w pamięci wewnętrznej | 106 KB (22 zadania) | 87 KB |
| Bloki do 64 B | 784 (15 KB) | 307 (6 KB) |

Po 13,7 h pracy (0.1.17-dev4) pamięć wewnętrzna bez zmian: wolne 146-150 KB, minimum to samo co po 10 min.

### 2026-12-02, wersja 0.1.13

Pełny zestaw z bramki testowej: 8 kanałów SUPLA (dwie grupy świateł z 6 żarówkami, gniazdko z licznikiem, czujnik temperatury i wilgotności, czujnik zalania, dwa pojedyncze światła), 2 piloty BILRESA, 13 węzłów Matter. Odczyt po ok. 20 min pracy:

| Wolna pamięć wewnętrzna | Minimum od startu | Największy blok | PSRAM wolna |
| --- | --- | --- | --- |
| 128 KB | 96 KB | 68 KB | 7396 KB (z 8 MB) |

### 2026-11-29, pierwsze pomiary

S3 DevKitC-1 N16R8, ESP-Matter 1.6, ESP-IDF 5.5.5, jeden węzeł. Bramka prowadziła wtedy stale punkt dostępowy Wi-Fi obok połączenia z siecią (dziś punkt dostępowy działa tylko w trybie konfiguracji i awaryjnie), a alokacje Matter były jeszcze w pamięci wewnętrznej. Pomiar poleceniem `matter esp m2s memtest`, którego w obecnym firmware nie ma.

| Stan | Wolna pamięć wewnętrzna | Minimum od startu | Największy blok |
| --- | --- | --- | --- |
| Matter + Thread + BR, bez SUPLA, 1 węzeł | 129 KB | 104 KB | 64 KB |
| + klient SUPLA (2 kanały) | 115 KB | 93 KB | 53 KB |
| + serwer HTTP (esp_http_server, 8 KB stosu, 4 gniazda) | 106 KB | 90 KB | 45 KB |

Klient SUPLA kosztował ok. 14 KB, goły serwer HTTP ok. 10 KB. Szacunek minimum dla pełnego panelu (60-75 KB) okazał się zbyt ostrożny: pomiary z grudnia dały 96 KB i 116 KB.
