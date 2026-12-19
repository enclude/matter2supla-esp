# Budowanie

## GitHub Actions

Firmware bramki buduje workflow **firmware** (`.github/workflows/firmware.yml`):

| Zdarzenie | Co powstaje |
| --- | --- |
| push do `main`, pull request | sama budowa, pliki jako artefakt do pobrania |
| tag `vX.Y.Z` | budowa i **wydanie GitHub** z plikami BIN i `version.json` |

Z wydań korzystają bramki (aktualizacja z panelu) i strona wgrywania. Kroki wydania: [Aktualizacje](../instrukcja/aktualizacje.md#jak-wydać-nową-wersję).

## Testy bez sprzętu

Przed budową firmware GitHub Actions sprawdza opisy okien godzinowych w bramce i edytorze kopii oraz ponawianie aktualizacji webflashera. Te same testy uruchomisz z katalogu głównego repozytorium na Linuksie z g++, Node.js i Pythonem 3. Test aktualizacji zastępuje pobieranie plików i wywołania Dockera lokalnymi skryptami.

```bash
g++ -std=c++11 -Wall -Wextra -Werror tests/window_format.cpp -o /tmp/test-window
/tmp/test-window
node tests/window_format.js
python3 tests/test_auto_update.py
```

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

## Dostawca OTA (ESP32-C6 i ESP32-C5)

Firmware osobnego modułu do aktualizacji urządzeń Matter (`ota-provider/`, funkcja nowa, sprawdzona tylko częściowo, opis w [Plan: OTA urządzeń przez C6](ota-urzadzen.md)). Buduje go ten sam obraz Dockera co bramkę, w osobnym katalogu wolumenu cache:

```bash
scripts/build-ota-provider.sh        # wszystkie warianty (all); tylko jeden: c6 albo c5
```

Wynik w `out/ota-provider/`:

| Plik | Treść |
| --- | --- |
| `ota-provider-esp32c6.bin` | scalony obraz dla ESP32-C6-DevKitC-1 N8 (8 MB), wgrywany od adresu 0 |
| `ota-provider-esp32c6-xiao.bin` | to samo dla XIAO ESP32-C6 (4 MB) |
| `ota-provider-esp32c5.bin` | scalony obraz dla płytek ESP32-C5 z flash od 8 MB (bootloader od `0x2000`), wgrywany od adresu 0 |
| `ota-provider.elf`, `sdkconfig.used`, `size.txt` | jak przy bramce |

Program C6 jest jeden dla obu płytek C6 (slot `ota_0` od `0x20000`, 2,25 MB). Różnią się tabele partycji (`partitions_otap.csv`, `partitions_otap_xiao.csv`) i rozmiar flash w nagłówku bootloadera. Skrypt kończy się błędem, gdy program nie mieści się w slocie albo obrazy scalone się nie zgadzają. Workflow **firmware** buduje dostawcę po bramce (`build-ota-provider.sh all`) i dokłada trzy obrazy do wydania; błąd budowy dostawcy albo brak któregoś obrazu zatrzymuje wydanie.

Wariant ESP32-C5 ([opis](ota-urzadzen.md#wariant-esp32-c5)) powstaje w osobnym katalogu wolumenu (`/cache/otap-c5`); poza obrazem zostawia `ota-provider-esp32c5.elf`, `sdkconfig-esp32c5.used` i `size-esp32c5.txt`. Pierwsza budowa C5 w CI (nowy klucz cache) trwa dłużej, kolejne są przyrostowe.

## Strona wgrywania

Źródła strony <https://matter2supla-esp.zjawa.tech> są w `webflasher/` (statyczna strona z ESP Web Tools w kontenerze nginx). Uruchomienie własnej kopii: [webflasher/README.md](https://github.com/enclude/matter2supla-esp/blob/main/webflasher/README.md).
