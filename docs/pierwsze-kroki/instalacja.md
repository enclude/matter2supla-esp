# Wgraj firmware

Obie płytki wgrywasz z przeglądarki, bez instalowania narzędzi.

## Z przeglądarki (zalecane)

Otwórz **<https://matter2supla-esp.zjawa.tech>** w Chrome albo Edge na komputerze (strona używa Web Serial, którego nie ma w Firefoksie, Safari ani na telefonie).

1. **Radio Thread.** Podłącz ESP32-C5 albo ESP32-C6 przewodem USB i kliknij przycisk z kroku 1. Strona rozpoznaje układ i dobiera obraz `ot_rcp`.
2. **Bramka.** Podłącz ESP32-S3 i w kroku 2 wybierz przycisk dla swojej płytki (DevKitC N16R8 albo XIAO ESP32-S3; strona nie rozróżnia ich sama). Przy pierwszej instalacji zaznacz `Erase device`: czyści całą pamięć płytki, także resztki innego firmware.
3. Połącz płytki i uruchom bramkę: kroki 3 i 4 na stronie albo [Okablowanie i zasilanie](okablowanie.md) i [Pierwsze uruchomienie](pierwsze-uruchomienie.md).

!!! warning "Wgranie ze strony kasuje ustawienia"
    Strona wgrywa pełny obraz od adresu 0. Taki obraz nadpisuje też pamięć ustawień, więc **każde** wgranie bramki ze strony usuwa sparowane urządzenia i konfigurację (Wi-Fi, SUPLA, hasło panelu), także bez `Erase device`. Strona służy do pierwszej instalacji. Późniejsze wersje wgrywasz z panelu bramki, bez kasowania ustawień: [Aktualizacje](../instrukcja/aktualizacje.md).

Co dokładnie wgrywa strona i jak rozpoznaje płytki: [Rozwiązywanie problemów](../instrukcja/rozwiazywanie-problemow.md#co-dokładnie-wgrywa-strona-wgrywania). Płytki XIAO mają swoje uwagi (antena, tryb wgrywania): [Płytki XIAO](xiao.md#wgrywanie).

## Pliki z wydania

Pliki są w [wydaniach GitHub](https://github.com/enclude/matter2supla-esp/releases):

| Plik | Do czego | Adres |
| --- | --- | --- |
| `gateway-esp32s3.bin` | pierwsze wgranie na ESP32-S3-DevKitC-1 N16R8 (pełny obraz) | `0x0` |
| `gateway-esp32s3-xiao.bin` | pierwsze wgranie na XIAO ESP32-S3 (pełny obraz) | `0x0` |
| `gateway-esp32s3-app.bin` | aktualizacja, wspólna dla obu płytek: z panelu (`/ota`) albo przez `esptool` | `0x30000` |

Wgranie samej aplikacji z komputera, bez kasowania ustawień:

```bash
esptool write-flash 0x30000 gateway-esp32s3-app.bin
```

Parowania Matter, sieć Thread i konfiguracja SUPLA zostają.

## Własna budowa

Firmware bramki i radia możesz zbudować samodzielnie: [Budowanie](../dla-programistow/budowanie.md).

Dalej: [Pierwsze uruchomienie](pierwsze-uruchomienie.md).
