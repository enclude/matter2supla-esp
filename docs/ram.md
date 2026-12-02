# Pamięć RAM na ESP32-S3 (stan 2026-11-29)

Pomiar komendą `matter esp diagnostics mem-dump` i `matter esp m2s memtest` (S3 DevKitC-1 N16R8, ESP-Matter 1.6, ESP-IDF 5.5.5).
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

