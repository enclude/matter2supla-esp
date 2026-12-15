# Łatki na ESP-Matter i supla-device

Parowanie przez BLE z urządzeniami IKEA ujawniło trzy błędy w ESP-Matter 1.6 (stos NimBLE). Łatki stosuje `scripts/build-gateway.sh` na źródłach w obrazie Dockera.

| Plik | Błąd |
| --- | --- |
| `patches/ble-sendwrite-null-peer.py` | gdy urządzenie samo zamknie BLE po włączeniu Thread, kontroler wywala się w `peer_svc_find_uuid` (NULL) |
| `patches/ble-mtu-already-exchanged.py` | KAJPLATS sam inicjuje wymianę MTU; `ble_gattc_exchange_mtu` zwraca `BLE_HS_EALREADY`, a ESP-Matter traktuje to jako błąd (0xAC) i wyłącza CHIPoBLE |
| `patches/ble-cancel-connect-guard.py` | po tym błędzie `CancelConnect` kończy się awarią (LoadProhibited) |

Poza BLE, też na źródłach ESP-Matter (connectedhomeip): `patches/chip-no-operational-hours-timer.py` wyłącza timer `tOpHrs`, który co godzinę zapisywał do NVS licznik godzin pracy i zjadał stos zadania timerów FreeRTOS (od 0.1.17-dev5, opis w [Pamięć RAM](pamiec.md)).

Na źródłach OpenThread z ESP-IDF (`$IDF_PATH/components/openthread/openthread`, od 0.1.37): `patches/ot-ra-reserved-prefix.py` zmienia `RxRaTracker::ProcessPrefixInfoOption` w `src/core/border_router/rx_ra_tracker.cpp`. Router graniczny pomija prefiksy PIO z ogłoszeń RA w sieci Wi-Fi spoza ULA (`fc00::/7`) i adresów globalnych (`2000::/3`), tak jakby router ich nie ogłosił. Powód: router domowy z IPv6 włączonym bez prefiksu od operatora potrafi ogłaszać `0:0:0:0::/64` (zakres zarezerwowany `::/8`). OpenThread sprawdza tylko format opcji, więc przyjmował ten prefiks jako prefiks on-link sieci Wi-Fi: numerycznie najmniejszy prefiks wygrywa, więc `::/64` wygrywał zawsze. Wtedy bramka przestawała ogłaszać własny prefiks ULA, a moduł aktualizacji nie miał adresu osiągalnego z sieci Thread ([OTA urządzeń](ota-urzadzen.md)). Z łatką bramka ogłasza własny prefiks ULA i moduł dostaje z niego adres. Link-local i multicast OpenThread odrzuca sam, prawidłowe prefiksy przechodzą bez zmian. Opcji RIO (trasy) łatka nie zmienia: taki prefiks w RIO nie wpływa na wybór prefiksu on-link ani, gdy prefiks OMR to własny ULA bramki (bez DHCPv6-PD), na trasę ogłaszaną w sieci Thread, a w tym samym zakresie `::/8` leżą prawidłowe trasy NAT64 (`64:ff9b::/96`). Łatka dodaje też zmienne C `m2s_ot_bad_pio_count`, `m2s_ot_bad_pio_prefix` i `m2s_ot_bad_pio_time` (liczba pominięć, ostatni prefiks, czas). Czyta je `m2s_brdiag.cpp`: dane diagnostyczne pokazują pominięty prefiks i radzą naprawić router. Bez łatki budowa kończy się błędem linkera. Biblioteka prebudowana `libopenthread_br.a` zawiera tylko warstwę ESP (interfejs Wi-Fi, NAT64, mDNS), a menedżer tras OpenThread jest kompilowany ze źródeł, więc łatka na źródłach działa.

Dodatkowo, na źródłach biblioteki `supla-device`: `patches/supla-web-server-mbedtls3.py` (zgodność serwera `supla-device` z mbedTLS 3) i `patches/supla-web-server-auth.py` (hasło panelu: sprawdzanie przy każdym żądaniu) oraz `patches/supla-web-polish.py` (polskie teksty strony głównej panelu i statusów `supla-device`) i `patches/supla-web-favicon.py` (ikona karty przeglądarki `/favicon.ico`: ikona Matter2Supla ze strony wgrywania zamiast ikony biblioteki; plik `gateway/main/web/favicon.ico`).

## Pułapka budowania

Łatki ustawiają stały czas modyfikacji pliku (`1700000000`), żeby kolejne uruchomienia kontenera nie przebudowywały całej biblioteki CHIP. Przy zmianie łatek obiekty `ESP32.BLEManagerImpl.cpp.o`, `ESP32.ConfigurationManagerImpl.cpp.o`, `UDPEndPointImplLwIP.cpp.o` i `rx_ra_tracker.cpp.obj` (OpenThread) trzeba więc skasować, inaczej zmiana nie trafi do firmware. Skrypt robi to sam po zmianie skrótu plików `patches/ble-*.py`, `patches/chip-*.py` i `patches/ot-*.py`.
