# Płytka minimalna ESP32-S3 + ESP32-C5 (bez elementów)

Wariant **bez żadnych elementów dyskretnych** (bez USB-C, diod, rezystorów i kondensatorów): tylko cztery żeńskie listwy 2,54 mm na devkity **ESP32-S3-DevKitC-1** i **ESP32-C5-DevKitC-1** oraz ścieżki między nimi. Zamawiasz samą gołą płytkę (bez montażu) i lutujesz listwy. Pełniejszy wariant z USB-C i diodami: [carrier](../README.md).

> **Stan: projekt niesprawdzony na sprzęcie.** Schemat przechodzi ERC bez uwag, PCB DRC bez błędów, ale płytka nie była zamawiana ani montowana.

![Schemat (wygenerowany automatycznie)](img/schemat.png)

![PCB, strona górna](img/pcb-gora.png)

Rozmiar: ok. 61 x 68,5 mm, 2 warstwy.

## Połączenia

| S3 (pin devkita) | C5 (pin devkita) | Funkcja |
| --- | --- | --- |
| GPIO18 (J1.11) | GPIO12 / RX (J3.3) | UART0 S3 TX -> C5 RX, 460800 (`ot_rcp`) |
| GPIO17 (J1.10) | GPIO11 / TX (J3.2) | UART0 C5 TX -> S3 RX |
| GPIO4 (J1.4) | RST (J1.2) | reset C5 |
| GPIO5 (J1.5) | GPIO28 / BOOT (J3.11) | wejście C5 w tryb wgrywania |
| 5V (J1.21) | 5V (J1.14) | wspólna szyna 5 V |
| GND | GND | wspólna masa |

Wszystkie linie są połączone **bezpośrednio** (bez rezystorów szeregowych); UART pracuje na 3,3 V po obu stronach. Wycięcia w górnej krawędzi zostawiają wolną strefę pod antenami obu modułów.

## Zasilanie i ograniczenia

- Zasilasz **jednym kablem USB wpiętym do jednego z devkitów** (np. do S3). Jego pin 5V zasila drugi devkit przez płytkę.
- **Nigdy nie wpinaj dwóch kabli USB naraz** (do obu devkitów albo devkita i zasilacza). Szyny 5 V są połączone bezpośrednio, bez diod, a nie wiem, czy devkity same blokują prąd na pinie 5V (nie udało się odczytać ich schematów).
- Używaj **zasilacza USB**, nie portu laptopa: S3 z Wi-Fi i C5 razem zbliżają się do limitu 500 mA.
- **Linie reset i boot nie mają rezystorów.** Firmware S3 musi ustawić GPIO4 i GPIO5 jako wyjścia typu open-drain albo wejścia (stan spoczynku), inaczej wymusi stan na C5. Dziś bramka ich nie używa. Wgrywanie `ot_rcp` na C5 przez S3 (przyszła funkcja): GPIO5 w dół, impuls GPIO4 w dół i puszczenie, po ok. 100 ms puszczenie GPIO5.
- Ścieżka 5V ma 0,4 mm (szerzej nie mieści się w szczelinie między padami); wystarcza dla obciążenia obu devkitów.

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

Wymaga Dockera (obraz `kicad/kicad:9.0`). Źródłem prawdy jest `design.py`, a trasy są w `gen_pcb.py`. Otwórz w KiCadzie 9 plik `minimal.kicad_pro`.
