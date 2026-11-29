# Eksperyment: kontroler Matter na ESP32-C5 (natywny Thread)

Cel: przenieść Matter i Thread na C5, a na S3 zostawić tylko supla-device (więcej RAM-u na panel WWW i tryb AP).
Kod próby: `poc-c5/` i `scripts/build-poc-c5.sh` (przykład kontrolera z ESP-Matter 1.6 + poprawki). Data: 2026-11-29.

## Co zadziałało (sprawdzone na sprzęcie, ESP32-C5 N16R8 rev 1.0)

- PSRAM 8 MB (quad, 80 MHz), kontroler Matter, BLE i natywny OpenThread w jednym firmware; **184 KB wolnej pamięci wewnętrznej** (minimum 156 KB) w spoczynku, ok. 175 KB z serwerem SRP.
- Parowanie GRILLPLATS przez BLE: skan, PASE, **atestacja urządzenia z certyfikatami PAA z partycji `paa_cert` (bez Internetu)**, certyfikat operacyjny, włączenie Thread w gniazdku. BLE łączy się szybko (ok. 11 s).
- Serwer SRP i DNS-SD na samym C5 (bez border routera): w ESP-IDF kompilują się tylko przy `CONFIG_OPENTHREAD_BORDER_ROUTER=y`; włączane ręcznie (`otSrpServerSetEnabled`), klient DNS wskazuje na własny węzeł. Kontroler rejestruje w nim swoje usługi Matter.

## Co nie zadziałało

Łączność Thread z gniazdkiem. Gniazdko dołącza do sieci, ale tworzy własną partycję i się nie scala; wyszukiwanie węzła kończy się timeoutem (`operational discovery failed: 32`).
Liczniki MAC na C5: `TxUnicast` bez ani jednego `TxAcked`, `RxUnicast: 0` przy poprawnie odbieranych rozgłoszeniach.

Sprawdzone bez skutku:
- kanał 25 miał 44% `TxErrCca` (blisko kanału reklam BLE 39); po zmianie na kanał 20 błędy CCA zniknęły, unicast dalej nie przechodzi,
- restart C5, ponowne parowanie, obniżenie mocy nadawania z 20 do 8 dBm.

Podejrzenie (niepotwierdzone): współistnienie BLE i 802.15.4 na jednym radiu C5. Ta sama płytka jako RCP (bez BLE) działa z gniazdkiem bez zarzutu.

## Po drodze (przydatne)

- Łatka BLE (`patches/ble-sendwrite-null-peer.py`) jest potrzebna także na C5.
- `CONFIG_ENABLE_ESP32_BLE_CONTROLLER=y` trzeba ustawić jawnie (S3 dostaje je z własnego pliku konfiguracji).
- Komenda `ot_cli` i dane `native` wymagają dopisków w `app_main.cpp` (`poc-c5/patch-app-main.py`).
- Przy `CONFIG_OPENTHREAD_BORDER_ROUTER=y` trzeba `CONFIG_LWIP_IPV6_NUM_ADDRESSES=12`, a linker wymaga dołączenia całej biblioteki mDNS (`poc-c5/main-extra.cmake`).

## Wniosek

Podział „Matter na C5, SUPLA na S3” pozostaje otwarty, ale wymaga rozwiązania problemu radiowego. Decyzja z 2026-11-29: zmierzyć najpierw prawdziwy koszt pełnego supla-device na S3 (patrz `docs/ram.md`).
