# Łatki ESP-Matter (BLE) i budowanie

Parowanie przez BLE z urządzeniami IKEA ujawniło trzy błędy w ESP-Matter 1.6 (stos NimBLE). Łatki stosuje `scripts/build-gateway.sh` na źródłach w obrazie Dockera.

| Plik | Błąd |
| --- | --- |
| `patches/ble-sendwrite-null-peer.py` | gdy urządzenie samo zamknie BLE po włączeniu Thread, kontroler wywala się w `peer_svc_find_uuid` (NULL) |
| `patches/ble-mtu-already-exchanged.py` | KAJPLATS sam inicjuje wymianę MTU; `ble_gattc_exchange_mtu` zwraca `BLE_HS_EALREADY`, a ESP-Matter traktuje to jako błąd (0xAC) i wyłącza CHIPoBLE |
| `patches/ble-cancel-connect-guard.py` | po tym błędzie `CancelConnect` kończy się awarią (LoadProhibited) |

Poza BLE, też na źródłach ESP-Matter (connectedhomeip): `patches/chip-no-operational-hours-timer.py` wyłącza timer `tOpHrs`, który co godzinę zapisywał do NVS licznik godzin pracy i zjadał stos zadania timerów FreeRTOS (od 0.1.17-dev5, opis w [Pamięć RAM](pamiec.md)).

Dodatkowo, na źródłach biblioteki `supla-device`: `patches/supla-web-server-mbedtls3.py` (zgodność serwera `supla-device` z mbedTLS 3) i `patches/supla-web-server-auth.py` (hasło panelu: sprawdzanie przy każdym żądaniu) oraz `patches/supla-web-polish.py` (polskie teksty strony głównej panelu i statusów `supla-device`) i `patches/supla-web-favicon.py` (ikona karty przeglądarki `/favicon.ico`: ikona Matter2Supla ze strony wgrywania zamiast ikony biblioteki; plik `gateway/main/web/favicon.ico`).

## Pułapka budowania

Łatki ustawiają stały czas modyfikacji pliku (`1700000000`), żeby kolejne uruchomienia kontenera nie przebudowywały całej biblioteki CHIP. Przy zmianie łatek obiekty `ESP32.BLEManagerImpl.cpp.o` i `ESP32.ConfigurationManagerImpl.cpp.o` trzeba więc skasować, inaczej zmiana nie trafi do firmware. Skrypt robi to sam po zmianie skrótu plików `patches/ble-*.py` i `patches/chip-*.py`.
