# Wybierz sprzęt

Bramka składa się z **dwóch płytek**: ESP32-S3 prowadzi bramkę, a ESP32-C5 albo ESP32-C6 jest wyłącznie radiem Thread. Radio jest na osobnym układzie, bo C5 i C6 mają jedną antenę dla Wi-Fi i Thread. Kontroler Matter potrzebuje dużo pamięci, więc płytka bramki musi mieć PSRAM.

```mermaid
flowchart LR
  D["Urządzenia Matter<br/>(Thread)"] -- "802.15.4" --> C5["ESP32-C5 (albo C6)<br/>ot_rcp (radio)"]
  W["Urządzenia Matter<br/>(Wi-Fi)"] -- "Wi-Fi (router domowy)" --> S3
  C5 -- "UART 460800" --> S3["ESP32-S3<br/>kontroler Matter + OTBR<br/>klient SUPLA + panel WWW"]
  S3 -- "Wi-Fi" --> SUPLA["SUPLA Cloud"]
```

## Zestawy

| Zestaw | Bramka | Radio Thread | Stan sprawdzenia |
| --- | --- | --- | --- |
| Płytki deweloperskie | ESP32-S3-DevKitC-1 N16R8 (16 MB flash, 8 MB PSRAM) | ESP32-C5-DevKitC-1 | zestaw podstawowy, na nim powstaje projekt |
| Płytki deweloperskie z C6 | ESP32-S3-DevKitC-1 N16R8 | płytka z ESP32-C6 | sprawdzone na jednej płytce (10.12.2026): łącze z bramką, parowanie i raporty gniazdka IKEA GRILLPLATS |
| „Kanapka” XIAO | Seeed Studio XIAO ESP32-S3 (8 MB flash, 8 MB PSRAM, antena u.FL) | Seeed Studio XIAO ESP32-C6 | sprawdzone na jednej parze płytek; szczegóły w [XIAO](xiao.md#stan-sprawdzenia) |

Płytka bramki musi mieć **PSRAM** (moduły z oznaczeniem R8). Wersja ESP32-S3 bez PSRAM nie uruchomi kontrolera Matter.

Opcjonalnie trzecia płytka służy jako moduł do aktualizacji firmware urządzeń Matter: **ESP32-C5** z flash od 8 MB (jedyny wariant sprawdzony na sprzęcie) albo **ESP32-C6** (DevKitC-1 N8 albo XIAO ESP32-C6, na razie tylko zbudowany). Bramka działa bez niej. Funkcja jest nowa i sprawdzona tylko częściowo: [Aktualizacje urządzeń](../instrukcja/aktualizacje-urzadzen.md).

## Bramka: ESP32-S3

Na S3 działają: kontroler Matter (ESP-Matter 1.6), border router Thread, klient SUPLA (port biblioteki `supla-device`) i panel WWW.

- **ESP32-S3-DevKitC-1 N16R8** ma dwa gniazda USB; które do czego służy, opisuje [Rozwiązywanie problemów](../instrukcja/rozwiazywanie-problemow.md#w-które-gniazdo-usb-wpiąć-płytki).
- **Seeed Studio XIAO ESP32-S3** ma osobny obraz firmware, inne piny i wymaga anteny u.FL: [XIAO](xiao.md).

Plik aktualizacji jest wspólny dla obu płytek; różni się tylko obraz do pierwszego wgrania.

## Radio Thread: ESP32-C5 albo ESP32-C6

Radio dostaje przykład `ot_rcp` z ESP-IDF z dopisanym banerem na konsoli (wersja, układ, piny). Oba układy różnią się pinami UART do bramki:

| Układ | RX radia | TX radia |
| --- | --- | --- |
| ESP32-C5 | GPIO12 | GPIO11 |
| ESP32-C6 | GPIO23 | GPIO22 (nie piny opisane TX/RX) |

Strona wgrywania sama rozpoznaje układ i dobiera obraz. Na XIAO ESP32-C6 można w panelu wybrać antenę (ceramiczna albo u.FL): [XIAO](xiao.md#płytki-i-anteny).

## Co jeszcze jest potrzebne

- konto w SUPLA Cloud (albo własny serwer SUPLA),
- sieć Wi-Fi 2,4 GHz,
- trzy przewody między płytkami i zasilanie z USB: [Okablowanie i zasilanie](okablowanie.md),
- komputer z Chrome albo Edge do pierwszego wgrania,
- urządzenia Matter: [Obsługiwane urządzenia](../informacje/urzadzenia.md).

Płytka-nośnik z USB-C (KiCad, pliki do JLCPCB) jest w katalogu [hardware](https://github.com/enclude/matter2supla-esp/blob/main/hardware/README.md); nie była jeszcze sprawdzona na sprzęcie.

Dalej: [Okablowanie i zasilanie](okablowanie.md).
