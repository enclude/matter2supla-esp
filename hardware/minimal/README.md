# Płytka minimalna ESP32-S3 + ESP32-C5 (bez elementów)

Wariant **bez żadnych elementów dyskretnych** (bez USB-C, diod, rezystorów i kondensatorów): tylko cztery żeńskie listwy 2,54 mm na devkity **ESP32-S3-DevKitC-1** i **ESP32-C5-DevKitC-1** oraz ścieżki między nimi. Zamawiasz samą gołą płytkę (bez montażu) i lutujesz listwy. Pełniejszy wariant z USB-C i diodami: [carrier](../README.md).

> **Stan: projekt niesprawdzony na sprzęcie.** Schemat przechodzi ERC bez uwag, PCB DRC bez błędów, ale płytka nie była zamawiana ani montowana.

![Schemat (wygenerowany automatycznie)](img/schemat.png)

![PCB, strona górna](img/pcb-gora.png)

Rozmiar: ok. 61 x 68,5 mm, 2 warstwy.

## Połączenia

| S3 (pin devkita) | C5 (pin devkita) | Funkcja |
| --- | --- | --- |
| GPIO18 (J1.11) | GPIO12 / RX (J3.3) | S3 TX (UART1) -> C5 RX (UART0), 460800 (`ot_rcp`) |
| GPIO17 (J1.10) | GPIO11 / TX (J3.2) | C5 TX (UART0) -> S3 RX (UART1) |
| GPIO4 (J1.4) | RST (J1.2) | reset C5 |
| GPIO5 (J1.5) | GPIO28 / BOOT (J3.11) | wejście C5 w tryb wgrywania |
| 5V (J1.21) | 5V (J1.14) | wspólna szyna 5 V |
| GND | GND | wspólna masa |

Wszystkie linie są połączone **bezpośrednio** (bez rezystorów szeregowych); UART pracuje na 3,3 V po obu stronach. Wycięcia w górnej krawędzi zostawiają wolną strefę pod antenami obu modułów.

## Zasilanie i ograniczenia

- Zasilasz **jednym kablem USB wpiętym do jednego z devkitów** (np. do S3). Jego pin 5V zasila drugi devkit przez płytkę.
- **Nigdy nie wpinaj dwóch kabli USB naraz** (do obu devkitów albo devkita i zasilacza). Szyny 5 V są połączone bezpośrednio, bez diod, a nie wiem, czy devkity same blokują prąd na pinie 5V (nie udało się odczytać ich schematów).
- Używaj **zasilacza USB**, nie portu laptopa: S3 z Wi-Fi i C5 razem zbliżają się do limitu 500 mA.
- **Linie reset i boot nie mają rezystorów.** Firmware S3 musi ustawić GPIO4 i GPIO5 jako wyjścia typu open-drain albo wejścia (stan spoczynku), inaczej wymusi stan na C5. Dziś bramka używa tylko GPIO4: przy starcie i po awarii radia podaje na RST krótki impuls zerujący, wyjściem typu open-drain (`m2s_c5_reset()` w `gateway/main/app_main.cpp`, pin `radio_rst_gpio` z `gateway/main/m2s_board.cpp`). GPIO5 nie jest używany. Wgrywanie `ot_rcp` na C5 przez S3 (przyszła funkcja): GPIO5 w dół, impuls GPIO4 w dół i puszczenie, po ok. 100 ms puszczenie GPIO5.
- Ścieżka 5V ma 0,4 mm (szerzej nie mieści się w szczelinie między padami); wystarcza dla obciążenia obu devkitów.

## Szablon do sprawdzenia pinoutu (wydruk 1:1)

`minimal-szablon-100.pdf` to rysunek płytki w skali **100%** na A4 (poziomo): obrys płytki z wycięciami, otwory i nazwy pinów obu listew, przybliżone obrysy devkitów (S3 25,4 x 62,9 mm, C5 25,4 x 60,1 mm) oraz miarka 100 mm. Wydrukuj bez dopasowania do strony (skala 100%), sprawdź linijką miarkę, potem przyłóż devkity do wydruku: piny mają trafiać w otwory, a nazwy pinów obok otworów zgadzać się z opisem na płytkach. Obrys C5 jest przybliżony (pozycja pinu 1 oszacowana z rysunku rozmieszczenia pinów).

## Kontrola połączeń (z netlisty)

| Sieć | Pin S3 (nadruk) | Pin C5 (nadruk) |
| --- | --- | --- |
| 5V | J1 pin 21 „5V” | J1 pin 14 „5V” |
| GND | J1 22, J3 1, 21, 22 „G” | J1 15, J3 1, 12, 15 „G” |
| UART S3 TX -> C5 RX | J1 pin 11 „18” (GPIO18) | J3 pin 3 „RX” (GPIO12) |
| UART C5 TX -> S3 RX | J1 pin 10 „17” (GPIO17) | J3 pin 2 „TX” (GPIO11) |
| reset C5 | J1 pin 4 „4” (GPIO4) | J1 pin 2 „RST” |
| boot C5 | J1 pin 5 „5” (GPIO5) | J3 pin 11 „28” (GPIO28) |

Zgodne z konfiguracją firmware (`gateway/main/m2s_board.cpp`: radio na S3 RX = GPIO17, TX = GPIO18; prędkość 460800 w `gateway/main/esp_ot_config.h`) oraz z tabelami pinów Espressifa dla S3-DevKitC-1 v1.1 i C5-DevKitC-1 v1.1/v1.2.

## Zamawianie

W JLCPCB wgraj `jlcpcb/minimal-gerber.zip`, wybierz 2 warstwy, 1,6 mm, HASL, **bez** usługi montażu. Listwy lutujesz ręcznie: 2 szt. 1x22 i 2 szt. 1x16 (żeńskie, 2,54 mm).

## Przed zamówieniem sprawdź

1. **Wydrukuj płytkę 1:1** (`minimal-pcb.pdf`, skala 100%) i przyłóż do devkitów: orientacja i rozstaw listew muszą pasować (rozstaw rzędów 22,86 mm przyjęto z rysunków wymiarowych Espressifa; odstęp między devkitami to ok. 2 mm).
2. **Orientacja.** Nazwy pinów są nadrukowane przy każdym otworze; porównaj je z opisem na devkicie, zanim włożysz płytki i podasz zasilanie. Antena u góry, USB u dołu.
3. **Wersja C5-DevKitC-1** v1.1 i v1.2 różnią się rozkładem GPIO, ale piny użyte tutaj (RST, 5V, GND, UART0, GPIO28) są w obu wersjach w tych samych miejscach.
4. Pierwsze włączenie: włóż jeden devkit, zmierz 5 V na pinie 5V drugiej listwy, potem włóż drugi.

## Odtwarzanie plików

```bash
hardware/minimal/export.sh
```

Wymaga Dockera (obraz `kicad/kicad:9.0`). Źródłem prawdy jest `design.py`, a trasy są w `gen_pcb.py`. Otwórz w KiCadzie 9 plik `minimal.kicad_pro`. Skrypt tworzy też szablon `minimal-szablon-100.pdf` (warstwa pomocnicza `Dwgs.User` w PCB, nie jest produkowana).
