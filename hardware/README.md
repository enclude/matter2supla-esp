# Płytka-nośnik ESP32-S3 + ESP32-C5

Płytka 2-warstwowa (69,5 x 80 mm), na której stoją dwie gotowe płytki deweloperskie: **ESP32-S3-DevKitC-1** i **ESP32-C5-DevKitC-1** (na żeńskich listwach 2,54 mm). Łączy je zgodnie z [okablowaniem bramki](../docs/pierwsze-kroki/okablowanie.md), ma wspólną masę, **gniazdo USB-C do zasilania obu płytek** oraz wyprowadzenia **reset i boot układu C5 sterowane z S3**. Płytka jest zaprojektowana pod C5; radio na ESP32-C6 ma UART na innych pinach (GPIO23/GPIO22) i ten projekt go nie obejmuje.

> **Stan: projekt niesprawdzony na sprzęcie.** Schemat przechodzi ERC bez uwag, a PCB DRC bez błędów, ale nikt jeszcze nie zamówił ani nie zmontował tej płytki. Przed zamówieniem przejdź [listę kontrolną](#przed-zamówieniem-sprawdź) poniżej.

![Schemat (wygenerowany automatycznie)](carrier/img/schemat.png)

![PCB, strona górna](carrier/img/pcb-gora.png)

## Co jest na płytce

| Element | Funkcja |
| --- | --- |
| SK1, SK2 | gniazda dla S3-DevKitC-1 (J1 po lewej, J3 po prawej; antena u góry, USB u dołu) |
| SK3, SK4 | gniazda dla C5-DevKitC-1 (jw.) |
| J1 USB-C | wejście zasilania 5 V (tylko zasilanie, bez danych); rezystory CC 5,1 kΩ (R1, R2) |
| J2 | dodatkowe wejście 5 V (VIN) przez diodę D3 |
| D1, D2 (SS34) | rozdzielają szynę +5V do pinów 5V obu devkitów i **blokują prąd wsteczny**, więc devkity mogą mieć równocześnie podłączony własny USB (do wgrywania firmware) |
| R3, R4 (100 Ω) | szeregowo w liniach UART |
| R5, R6 (1 kΩ) | szeregowo w liniach reset i boot |
| D4 + R7 | dioda LED zasilania |
| C1, C2 | kondensatory szyny +5V (10 µF, 100 nF) |

Wycięcia w górnej krawędzi płytki zostawiają wolną strefę pod antenami obu modułów (bez miedzi).

### Połączenia sygnałowe

| S3 (GPIO) | C5 | Cel |
| --- | --- | --- |
| GPIO18 (TX) | GPIO12 (RX, UART0), przez 100 Ω | UART 460800 (`ot_rcp`) |
| GPIO17 (RX) | GPIO11 (TX, UART0), przez 100 Ω | j.w. |
| GPIO4 | RST, przez 1 kΩ | reset C5 |
| GPIO5 | GPIO28 (BOOT), przez 1 kΩ | wejście C5 w tryb wgrywania |
| 5V (J1.21) | 5V (J1.14) | zasilanie z szyny przez SS34 |
| GND | GND | wspólna masa |

Wgrywanie `ot_rcp` na C5 przez S3 (przyszła funkcja): GPIO5 w dół, impuls GPIO4 w dół i puszczenie, po ok. 100 ms puszczenie GPIO5. **GPIO4 i GPIO5 trzeba w firmware S3 ustawić jako wyjścia typu open-drain (lub wejścia w stanie spoczynku)**, inaczej wymuszą stan na C5. Dziś firmware bramki używa tylko GPIO4: przy starcie i po awarii radia podaje na RST krótki impuls zerujący, wyjściem typu open-drain (`m2s_c5_reset()` w `gateway/main/app_main.cpp`, pin `radio_rst_gpio` z `gateway/main/m2s_board.cpp`). GPIO5 nie jest używany.

## Zamawianie w JLCPCB (z montażem)

Pliki są w `carrier/jlcpcb/`:
- `carrier-gerber.zip` - Gerbery i wiercenia (JLCPCB rozpoznaje je bez dodatkowych ustawień),
- `bom.csv` - elementy z numerami LCSC,
- `cpl.csv` - pozycje elementów.

Kroki: wgraj Gerbery -> w opcjach wybierz 2 warstwy, 1,6 mm, HASL -> włącz **PCB Assembly**, strona **Top** -> wgraj `bom.csv` i `cpl.csv` -> sprawdź w podglądzie położenie i biegunowość.

Montowane są elementy SMD (łącznie 14 sztuk): gniazdo USB-C (C165948), diody SS34 (C8678), rezystory 0603 (C23186, C22775, C21190), dioda LED (C2286), kondensatory (C15850, C14663). Numery LCSC sprawdzono w publicznym API LCSC (model, obudowa, stan magazynu z dnia projektowania), ale dostępność może się zmienić.
**Nie są montowane** (lutujesz ręcznie): żeńskie listwy 1x22 (2 szt.) i 1x16 (2 szt.) 2,54 mm oraz złącze J2 (kołki 1x02).

## Przed zamówieniem sprawdź

1. **Wydrukuj płytkę 1:1** (`carrier/carrier-pcb.pdf`, drukuj w skali 100%) i przyłóż do devkitów: odległość i orientacja listew muszą pasować, a USB devkitów ma być po tej samej stronie, co oznaczenia „USB v” na płytce. Wymiary listew przyjęto z rysunków wymiarowych Espressifa (rozstaw rzędów 22,86 mm).
2. **Orientacja.** Nazwy pinów obu devkitów są nadrukowane na płytce przy każdym otworze. Porównaj je z opisem na devkicie, zanim włożysz płytki i podasz zasilanie. Pomyłka o 180 stopni doprowadzi 5 V do złych pinów.
3. **Wersja C5-DevKitC-1.** Rozkład GPIO na listwach różni się między v1.1 i v1.2, ale piny użyte w projekcie (RST, 5V, GND, UART0, GPIO28) leżą w obu wersjach w tych samych miejscach. Sprawdź jednak na swojej płytce, że nadruk zgadza się z tabelą w [okablowaniu](../docs/pierwsze-kroki/okablowanie.md).
4. **Podgląd montażu w JLCPCB.** Obroty (rotation) i biegunowość gniazda USB-C, diod SS34 i LED w pliku CPL są w układzie KiCada, a JLCPCB bywa tu inne. W kroku „Component Placement” sprawdź, czy kreska katody diod i położenie gniazda USB zgadzają się z podglądem, i popraw obrót w edytorze.
5. **Brak bezpiecznika.** Zasilanie USB-C jest chronione tylko przez źródło (zasilacz/komputer). Jeśli wolisz bezpiecznik PTC 1,1 A, dodaj go w szyni +5V przed C1.
6. **Spadek napięcia.** Diody SS34 obniżają 5 V o ok. 0,4-0,5 V na pinach 5V devkitów. Regulatory devkitów zwykle to znoszą, ale sprawdź po pierwszym uruchomieniu (3V3 na obu płytkach).
7. Pierwsze włączenie: bez devkitów zmierz 5 V na szynie, potem włóż jedną płytkę, potem drugą.

## Odtwarzanie plików

Wszystkie pliki powstają ze skryptów (źródło prawdy: `design.py`):

```bash
hardware/carrier/export.sh
```

Wymaga Dockera (obraz `kicad/kicad:9.0`). Skrypt generuje schemat, uruchamia ERC, tworzy netlistę i PCB (`gen_pcb.py`, trasowanie w `route.py`), wypełnia strefy masy, uruchamia DRC oraz eksportuje Gerbery, wiercenia, BOM, CPL i PDF-y. Schemat jest generowany automatycznie (symbole ułożone siatką, połączenia przez etykiety sieci); dla czytelnego diagramu zob. [okablowanie](../docs/pierwsze-kroki/okablowanie.md).

## Wariant minimalny (bez elementów)

[minimal/](minimal/README.md): sama płytka z czterema listwami i ścieżkami (UART, reset i boot C5, wspólne 5V i GND), bez USB-C, diod i rezystorów, więc bez montażu w JLCPCB. Zasilanie z USB jednego z devkitów. Projekt niesprawdzony na sprzęcie.
