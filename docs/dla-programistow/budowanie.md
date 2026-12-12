# Budowanie

## GitHub Actions

Firmware bramki buduje workflow **firmware** (`.github/workflows/firmware.yml`):

| Zdarzenie | Co powstaje |
| --- | --- |
| push do `main`, pull request | sama budowa, pliki jako artefakt do pobrania |
| tag `vX.Y.Z` | budowa i **wydanie GitHub** z plikami BIN i `version.json` |

Z wydań korzystają bramki (aktualizacja z panelu) i strona wgrywania. Kroki wydania: [Aktualizacje](../instrukcja/aktualizacje.md#jak-wydać-nową-wersję).

## Bramka na własnym komputerze

Wymaga Dockera. Pierwsza budowa pobiera obraz `espressif/esp-matter:release-v1.6_idf_v5.5.5` (ok. 6 GB) i trwa długo; kolejne ok. 1,5 min (trwały wolumen Dockera `m2s-esp-cache` z cache kompilatora).

```bash
scripts/build-gateway.sh
```

Wynik w `out/gateway/`:

| Plik | Treść |
| --- | --- |
| `gateway-esp32s3.bin` | scalony obraz dla DevKitC N16R8, wgrywany od adresu 0 |
| `gateway-esp32s3-xiao.bin` | to samo dla XIAO ESP32-S3 |
| `controller.elf` | plik ELF do analizy awarii |
| `sdkconfig.used` | konfiguracja użyta w budowie |
| `size.txt` | raport rozmiaru (`idf.py size`) |

Wersja firmware pochodzi z `git describe` (np. `1.2.3-4-gabcdef`); `M2S_VERSION=... scripts/build-gateway.sh` wymusza własną. Pliki wydania (`dist/`) tworzy `scripts/make-release-assets.sh <wersja>`.

Zmiana w `gateway/sdkconfig.defaults*` powoduje pełną przebudowę. Łatki na ESP-Matter i `supla-device` skrypt nakłada sam: [Łatki ESP-Matter](latki-ble.md).

## Układ pamięci flash

| Płytka | Tabela partycji | `ota_0` | `ota_1` | Rozmiar slotu |
| --- | --- | --- | --- | --- |
| ESP32-S3-DevKitC-1 N16R8 (16 MB) | `gateway/partitions_m2s.csv` | `0x30000` | `0x430000` | 4 MB |
| XIAO ESP32-S3 (8 MB) | `gateway/partitions_m2s_xiao.csv` | `0x30000` | `0x410000` | 3,875 MB |

Dane OTA są od `0x29000`. Plik aplikacji (`gateway-esp32s3-app.bin`, także OTA) jest jeden dla obu płytek: firmware rozpoznaje płytkę po rozmiarze slotu aplikacji i dobiera piny do radia (`gateway/main/m2s_board.cpp`), a budowa kończy się błędem, gdy aplikacja nie mieści się w mniejszym slocie.

## Radio Thread

Obrazy `ot_rcp` dla ESP32-C5 i ESP32-C6 buduje `webflasher/build-rcp.sh` w obrazie `espressif/idf:release-v5.5`. Skrypt jest częścią budowy strony wgrywania; opis w [webflasher/README.md](https://github.com/enclude/matter2supla-esp/blob/main/webflasher/README.md).

## Strona wgrywania

Źródła strony <https://matter2supla-esp.zjawa.tech> są w `webflasher/` (statyczna strona z ESP Web Tools w kontenerze nginx). Uruchomienie własnej kopii: [webflasher/README.md](https://github.com/enclude/matter2supla-esp/blob/main/webflasher/README.md).
