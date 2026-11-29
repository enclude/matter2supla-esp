# matter2supla-esp

Bramka **Matter over Thread → SUPLA** działająca na dwóch układach ESP32, bez Raspberry Pi i bez Linuksa. Wersja z Linuksem: [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device).

```text
urządzenia Matter (Thread) ── 802.15.4 ── ESP32-C5 (ot_rcp) ──UART── ESP32-S3 (bramka) ── Wi-Fi ── SUPLA Cloud
                                                                       kontroler Matter + OpenThread Border Router
```

- **ESP32-C5** to wyłącznie radio Thread (niezmieniony przykład `ot_rcp` z ESP-IDF).
- **ESP32-S3** (ESP32-S3-DevKitC-1 N16R8: 16 MB flash, 8 MB PSRAM oktalny - płytka użytkownika, taka sama jak w projekcie esp32-timer-camera-control) to kontroler Matter z ESP-Matter, border router Thread i (docelowo) klient SUPLA. Kontroler Matter potrzebuje dużo pamięci, więc wymaga PSRAM; C6 nie ma PSRAM, a C5 w roli kontrolera nie jest przez Espressif testowany. Radio na osobnym układzie, bo C5 ma jedną antenę dla Wi-Fi i Thread.

## Stan (2026-11-28)

| Element | Stan |
| --- | --- |
| Firmware S3: kontroler Matter + OTBR (konsola szeregowa) | **sprawdzony na sprzęcie** (ESP32-S3-DevKitC-1 N16R8 + ESP32-C5): sieć Thread `leader`, Wi-Fi, parowanie GRILLPLATS przez BLE, `Toggle` i odczyt `OnOff` działają (ok. 100 ms) |
| Pamięć (Wi-Fi + OTBR + 1 węzeł) | wolne 129 KB pamięci wewnętrznej (minimum 104 KB) i 8 MB PSRAM; SUPLA jeszcze nie dodana |
| Radio Thread na C5 | niezmieniony `ot_rcp`; działa w parze z S3 |
| Webflasher obu płytek | podstrona `/esp` w [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device) (`webflasher/`) |
| Klient SUPLA (kanały, sterowanie) | **nie zrobiony** |
| Mapowanie Matter → kanały, grupy, liczniki | **nie zrobione** (istnieje w wersji z Linuksem, w Pythonie) |
| Panel WWW, kopie zapasowe, OTA | **nie zrobione** |

### Ustalenia ze sprzętu

- **Okablowanie:** UART S3 ↔ C5 działa na S3 GPIO17 (RX) i GPIO18 (TX) (pod numerami GPIO, **nie** pod pinami opisanymi TX/RX, to konsola). Do linii UART0 C5 nie wolno przy tym podłączać komputera.
- **Konsola** jest na natywnym porcie USB (USB JTAG); komendy kontrolera w ESP-Matter 1.6 to `invoke-cmd` i `read-attr` (z myślnikiem), nie `invoke` i `read attr` z nowszej dokumentacji.
- **Długie linie konsoli się gubią:** komenda `pairing code-thread` z datasetem (ok. 270 znaków) wklejona w monitor szeregowy dochodzi ucięta. Trzeba ją wysyłać znak po znaku (8 ms przerwy); gotowy sposób w `docs/parowanie.md`.
- **Błąd w ESP-Matter 1.6 (BLE):** gdy gniazdko samo zamknie BLE po włączeniu Thread, kontroler wywala się w `peer_svc_find_uuid` (NULL). Łatka w `patches/ble-sendwrite-null-peer.py`, stosowana przez `scripts/build-gateway.sh`; po niej parowanie przechodzi do końca.

Teraz firmware to przykład kontrolera Espressifa (`examples/controller` z ESP-Matter 1.6) z włączonym OTBR, dopasowany do S3 N16R8 (`gateway/sdkconfig.defaults.m2s`): flash 16 MB, PSRAM oktalny, certyfikaty PAA z rejestru DCL (urządzenia IKEA nie mają certyfikatów testowych; wymaga to Internetu przy parowaniu).

## Połączenie płytek

| ESP32-S3 | ESP32-C5 |
| --- | --- |
| GPIO18 (TX) | GPIO12 (RX, UART0) |
| GPIO17 (RX) | GPIO11 (TX, UART0) |
| GND | GND |

460800 bodów. Piny S3 pochodzą z `gateway/main/esp_ot_config.h`, piny C5 to domyślny UART0 układu (`uart_channel.h` w ESP-IDF). Nie sprawdzone na sprzęcie.

## Budowa

```bash
scripts/build-gateway.sh        # Docker, obraz espressif/esp-matter:release-v1.6_idf_v5.5.5 (ok. 6 GB)
```

Wynik: `out/gateway/gateway-esp32s3.bin` (scalony obraz, wgrywany od adresu 0), `sdkconfig.used`, `size.txt`. Wgranie z przeglądarki: podstrona `/esp` webflashera.

## Plan

1. ~~Firmware S3 się buduje.~~
2. ~~Sprawdzenie na sprzęcie: S3 + C5, Thread, parowanie GRILLPLATS, On/Off z konsoli.~~ Zrobione; do sprawdzenia zostały restart (czy fabric i dataset przeżywają), dłuższa praca i zachowanie przy odłączeniu gniazdka.
3. Klient SUPLA: komponent `supla-device` dla ESP-IDF (GPL), kanały jak w wersji z Linuksem, w tym własne typy `MatterLight`/`MatterMeter` (do przeniesienia).
4. Własna warstwa mapowania zamiast konsoli: subskrypcje atrybutów, komendy, dostępność, trwała lista kanałów (kolejność kanałów SUPLA jest nieodwracalna).
5. Panel (Wi-Fi provisioning, parowanie, lista kanałów) i aktualizacje OTA.

## Licencja

GPL-2.0-or-later, autor Zjawa.IT - Jarosław Zjawiński. Katalog `gateway/` wywodzi się z przykładu ESP-Matter (Apache-2.0, Espressif), który zachowuje swoje nagłówki.
