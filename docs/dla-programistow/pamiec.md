# Pamięć RAM na ESP32-S3 (stan 2026-11-29)

Pomiar komendą `matter esp diagnostics mem-dump` i `matter esp m2s memtest` (S3 DevKitC-1 N16R8, ESP-Matter 1.6, ESP-IDF 5.5.5). Uwaga z 2026-12-10: polecenia `m2s memtest` nie ma w obecnym firmware; raport pamięci daje `m2s mem` (niżej, pomiar 2026-12-05).
Konfiguracja: Matter (kontroler) + OpenThread i border router (radio na C5 jako RCP) + BLE + Wi-Fi sta+softAP + klient SUPLA z dwoma kanałami (przekaźnik i licznik).

| Stan | Wolna pamięć wewnętrzna | Minimum od startu | Największy blok |
| --- | --- | --- | --- |
| Matter + Thread + BR, bez SUPLA, 1 węzeł | 129 KB | 104 KB | 64 KB |
| + klient SUPLA (2 kanały) | 115 KB | 93 KB | 53 KB |
| + serwer HTTP (esp_http_server, 8 KB stosu, 4 gniazda) | 106 KB | 90 KB | 45 KB |

Wnioski:
- Klient SUPLA kosztuje ok. 14 KB, goły serwer HTTP ok. 10 KB (zwalniane po zatrzymaniu). Tryb AP jest w pomiarze już uwzględniony (Matter prowadzi sta+softAP).
- PSRAM (8 MB) praktycznie nie jest ruszany; bufory TLS, Matter i NimBLE są ustawione na PSRAM.
- Pełny panel WWW doda jeszcze bufory generowania stron (kilka-kilkanaście KB chwilowo): spodziewane minimum rzędu 60-75 KB. To szacunek, nie pomiar.

## Aktualizacja (stan 2026-11-29)

Firmware z panelem, hasłem, światłami i czujnikami przy siedmiu węzłach (gniazdka, żarówki, czujniki) pracuje stabilnie; wolna pamięć wewnętrzna zmierzona wcześniej przy dwóch gniazdkach wynosiła ok. 100 KB (minimum 83-85 KB, największy blok 43-45 KB). Pomiaru przy pełnym zestawie jeszcze nie wykonano; przed dalszą rozbudową (piloty, grupy) trzeba go powtórzyć. Przełączenie na jeden układ C5 odpada (mniej SRAM, jedna antena).

## Pomiar 2026-12-02 (wersja 0.1.13)

Pełny zestaw z bramki testowej: 8 kanałów SUPLA (dwie grupy świateł z 6 żarówkami, gniazdko z licznikiem, czujnik temperatury i wilgotności, czujnik zalania, dwa pojedyncze światła), 2 piloty BILRESA, 13 węzłów Matter. Odczyt z danych diagnostycznych (`/dev`) po ok. 20 min pracy:

| Wolna pamięć wewnętrzna | Minimum od startu | Największy blok | PSRAM wolna |
| --- | --- | --- | --- |
| 128 KB | 96 KB | 68 KB | 7396 KB (z 8 MB) |

Mapa sieci (ok. 8 KB) i zrzut urządzenia (bufor 128 KB) są w PSRAM i nie zmieniają wolnej pamięci wewnętrznej.

## Pomiar 2026-12-05 (wersja 0.1.17) i przeniesienie do PSRAM

Zestaw: 12 kanałów SUPLA, 18 węzłów Matter (w tym dwa Sonoff przez Wi-Fi i piloty BILRESA), dwie grupy świateł. Od tej wersji raport pamięci daje polecenie `m2s mem` i sekcja „Pamięć” w `/dev/diag.txt`: stos każdego zadania (rozmiar, najmniejszy zapas, położenie) i rozkład zajętych bloków sterty wewnętrznej.

Odczyt po 10 min pracy:

| | 0.1.17-dev3 (przed) | 0.1.17-dev4 (po) |
| --- | --- | --- |
| Wolna pamięć wewnętrzna | 112 KB | 147 KB |
| Minimum od startu | 85 KB | 116 KB |
| Największy wolny blok | 48 KB | 74 KB |
| Stosy zadań w pamięci wewnętrznej | 106 KB (22 zadania) | 87 KB |
| Bloki do 64 B | 784 (15 KB) | 307 (6 KB) |

Co przeniesiono:
- mDNS: dane (usługi i rekordy z SRP, wyniki zapytań) i stos zadania do PSRAM (`CONFIG_MDNS_MEMORY_ALLOC_SPIRAM`, `CONFIG_MDNS_TASK_CREATE_FROM_SPIRAM`). Domyślnie mDNS jawnie bierze pamięć wewnętrzną.
- Matter: wszystkie alokacje do PSRAM, także te do 64 B (`CONFIG_CHIP_MEM_ALLOC_MODE_EXTERNAL`).
- Kolejka zdarzeń CHIP (80 pozycji, ok. 5 KB) jako bufor statyczny w PSRAM (`CHIP_CONFIG_FREERTOS_USE_STATIC_QUEUE` w `matter_project_config.h`).
- Pamięć podręczna NVS do PSRAM (`CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM`).
- Stos zadania sprawdzania aktualizacji (6 KB) w PSRAM.
- Zadanie odczytu marki i modelu (stos 8 KB) kończy się po minucie bez pracy i startuje przy kolejnym żądaniu.

Czego nie przeniesiono i dlaczego:
- Stosy zadań, które zapisują lub czytają flash (CHIP, OpenThread, SUPLA, serwer WWW, konsola, adresy węzłów, historia startów). Operacja na flash ze stosem w PSRAM kończy się błędem (`esp_task_stack_is_sane_cache_disabled`).
- Statyczne bufory Wi-Fi (8 TX po ok. 1,7 KB i 10 RX po ok. 1,6 KB): sterownik Wi-Fi wymaga pamięci zdolnej do DMA.
- Blok 16 KB w raporcie to rezerwa pamięci wewnętrznej na DMA (`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL`), wydzielona przy starcie jako osobna sterta; jej wolne miejsce wlicza się do wolnej pamięci.

Dalsze możliwości (niezrobione): mniejsze stosy CHIP (15 KB, zapas 8,6 KB) i SUPLA (10 KB, zapas 4,6 KB) - zapas CHIP trzeba najpierw zmierzyć przy parowaniu; kod FreeRTOS, ringbuf i sterty z IRAM do flash (`CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH` i podobne, kilkanaście KB); kod kontrolera Bluetooth we flash (`CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY`, ok. 20 KB, ale Bluetooth może źle działać w czasie kasowania flash, czyli przy parowaniu).

Po 13,7 h pracy (0.1.17-dev4) pamięć wewnętrzna bez zmian (wolne 146-150 KB, minimum to samo co po 10 min, czyli z rozruchu), ale zadanie timerów FreeRTOS (`Tmr Svc`, stos 2048 B) miało już tylko 272 B zapasu zamiast ok. 1,3 KB. Przyczyną był timer `tOpHrs` z biblioteki CHIP, który co godzinę zapisuje do NVS licznik godzin pracy (atrybut `TotalOperationalHours`). Bramka jest tylko kontrolerem i nikt tego atrybutu nie czyta, więc od 0.1.17-dev5 łatka `patches/chip-no-operational-hours-timer.py` wyłącza ten timer.
