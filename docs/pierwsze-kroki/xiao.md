# Seeed Studio XIAO ESP32-S3 i XIAO ESP32-C6

Bramkę można zbudować na dwóch płytkach XIAO: **XIAO ESP32-S3** jako bramka i **XIAO ESP32-C6** jako radio Thread. Obie mają te same listwy, więc da się je złożyć jedna na drugiej bez przewodów danych. Każdą z nich można też łączyć z płytkami DevKitC (XIAO S3 z radiem na C5 albo C6-DevKitC, XIAO C6 z bramką na S3-DevKitC); piny są na stronie [Okablowanie i zasilanie](okablowanie.md).

Stan na 11.12.2026: sprawdzone na jednym egzemplarzu każdej płytki, zakres w sekcji [Stan sprawdzenia](#stan-sprawdzenia).

## Płytki i anteny

| | XIAO ESP32-S3 (bramka) | XIAO ESP32-C6 (radio) |
| --- | --- | --- |
| Układ | ESP32-S3R8 | ESP32-C6FH4 |
| Flash | 8 MB (osobny układ) | 4 MB |
| PSRAM | 8 MB oktalny (w układzie) | brak, niepotrzebny |
| Antena | **tylko gniazdo u.FL**, anteny na płytce nie ma | ceramiczna na płytce i gniazdo u.FL, wybierane przełącznikiem |
| USB | wbudowany port układu (USB Serial/JTAG) | wbudowany port układu (USB Serial/JTAG) |
| Przyciski | BOOT (B), RESET (R) | BOOT (B), RESET (R) |

Wersje XIAO ESP32-S3 Sense i Plus nie były sprawdzane. Plus ma 16 MB flash; obraz XIAO zakłada 8 MB i powinien na niej działać (używa pierwszych 8 MB), ale nikt tego nie próbował.

**XIAO S3 bez anteny praktycznie nie ma Wi-Fi.** Pomiar na tej samej płytce, w tym samym miejscu:

| | bez anteny | z anteną u.FL |
| --- | --- | --- |
| Sygnał Wi-Fi (log przy łączeniu) | -94 dBm | -50 dBm |
| Nawiązanie połączenia HTTP z panelem | 0,06-0,8 s | 0,004-0,008 s |
| Krótka odpowiedź panelu | 0,16-1,1 s | 0,06-0,18 s |

Bez anteny bramka łączy się z siecią i dostaje adres, ale panel ładuje się bardzo wolno. Parowanie urządzeń (Bluetooth) korzysta z tej samej anteny.

**XIAO C6: przełącznik antenowy trzeba włączyć z firmware.** Przełącznik jest zasilany dopiero po podaniu stanu niskiego na GPIO3, a GPIO14 wybiera antenę (0 = ceramiczna, 1 = gniazdo u.FL). ESP-IDF sam tego nie robi; bez zasilania przełącznika radio pracuje z dużo słabszym sygnałem. Dlatego obrazy radia robią to same:

| Antena radia | Obraz | Baner radia |
| --- | --- | --- |
| ceramiczna na płytce | zwykły obraz C6 (`ot_rcp-esp32c6-uart.bin`); rozpoznaje XIAO po rezystorach na GPIO3 i GPIO14 | `XIAO ESP32-C6: antena na plytce wlaczona (GPIO3=0, GPIO14=0)` |
| zewnętrzna w gnieździe u.FL | osobny obraz (`ot_rcp-esp32c6-uart-xiao-ext.bin`), bo wyboru anteny nie da się wykryć | `XIAO ESP32-C6: antena zewnetrzna u.FL (GPIO3=0, GPIO14=1)` |

**Zmiana anteny z panelu bramki.** Antenę radia da się też przełączyć bez ponownego wgrywania: panel, zakładka „Zaawansowane”, sekcja „Antena radia Thread” (widoczna, gdy radio zgłasza płytkę z przełącznikiem antenowym; obraz radia dopisuje model płytki do swojej wersji, np. `; m2s board=xiao-esp32c6 ant`, a pełny napis jest w diagnostyce `/dev`. Radio C6 ze starszym obrazem modelu nie podaje, więc sekcja jest wtedy pokazywana dla każdego ESP32-C6). Do wyboru: „Bez zmian (decyduje wgrany obraz radia)” (jak w tabeli wyżej), „Wewnętrzna (ceramiczna na płytce)” i „Zewnętrzna (gniazdo u.FL)”; wybór zatwierdza przycisk „Zapisz antenę”. Bramka zapisuje wybór u siebie i wysyła go radiu po każdym swoim starcie oraz od razu po zapisaniu; radio potwierdza go w banerze dopiskiem `wybor z bramki`. Wybór z panelu ma pierwszeństwo przed obrazem (działa w obu obrazach C6), a po powrocie do „Bez zmian” obraz decyduje ponownie od następnego włączenia zasilania radia. Wymaga obrazu radia zbudowanego po 11.12.2026; starszy obraz i płytki C6 inne niż XIAO odrzucają polecenie i pracują dalej bez zmian. Stan na 11.12.2026: sprawdzone na kanapce XIAO S3 + XIAO C6 według banera radia (domyślnie antena na płytce, po wyborze w panelu u.FL i z powrotem, bez restartu bramki i radia) oraz to, że bramka z radiem na starszym obrazie pracuje po zapisaniu wyboru bez zakłóceń. Zasięg na każdej z anten nie był mierzony.

Zwykły obraz na innych płytkach C6 (np. DevKitC) niczego nie zmienia: po próbie rozpoznania GPIO3 i GPIO14 zostają wejściami. Obrazu z anteną zewnętrzną nie wgrywaj na inne płytki C6, bo ustawia oba piny jako wyjścia bez sprawdzania płytki.

## Obrazy

| Płytka | Plik | Skąd |
| --- | --- | --- |
| XIAO ESP32-S3, pierwsze wgranie | `gateway-esp32s3-xiao.bin` (od adresu 0) | wydanie GitHub, strona wgrywania (przycisk „Wgraj bramkę na XIAO ESP32-S3 (8 MB)”) |
| XIAO ESP32-S3, aktualizacje | `gateway-esp32s3-app.bin`, ten sam plik co dla DevKitC | panel bramki (`/ota`) |
| XIAO ESP32-C6, antena na płytce | `ot_rcp-esp32c6-uart.bin` (od adresu 0) | strona wgrywania, krok 1, antena „wewnętrzna” |
| XIAO ESP32-C6, antena zewnętrzna | `ot_rcp-esp32c6-uart-xiao-ext.bin` (od adresu 0) | strona wgrywania, krok 1, antena „zewnętrzna (gniazdo u.FL)” |

Obraz XIAO S3 różni się od obrazu DevKitC tylko bootloaderem (nagłówek 8 MB flash) i tabelą partycji (`gateway/partitions_m2s_xiao.csv`: sloty aplikacji po 3,875 MiB (4 063 232 B) zamiast 4 MiB, zrzut awarii od `0x7F0000`). Aplikacja jest ta sama. Firmware rozpoznaje XIAO po rozmiarze slotu aplikacji i wybiera piny do radia (`gateway/main/m2s_board.cpp`), dlatego plik aktualizacji jest jeden dla obu płytek. Budowa (`scripts/build-gateway.sh`) wypisuje, ile slotu XIAO zostaje wolne, i kończy się błędem, gdy aplikacja się w nim nie mieści. W wersji 0.1.26 aplikacja ma 3 201 232 B, czyli zostaje 21 % slotu.

- **Obrazu DevKitC nie wgrywaj na XIAO S3:** nagłówek mówi o 16 MB flash, płytka ma 8 MB, firmware nie wystartuje.
- Obraz XIAO wgrany na DevKitC wystartuje, ale będzie szukał radia na GPIO6/GPIO5.
- Strona wgrywania nie rozróżnia płytek z tym samym układem, więc trzeba wybrać właściwy przycisk.

## Wgrywanie

Ze [strony wgrywania](https://matter2supla-esp.zjawa.tech) albo programem esptool, każdy obraz od adresu 0:

```bash
esptool --port COM17 write-flash 0x0 gateway-esp32s3-xiao.bin          # XIAO S3
esptool --port COM19 write-flash 0x0 ot_rcp-esp32c6-uart.bin           # XIAO C6, antena na płytce
esptool --port COM19 write-flash 0x0 ot_rcp-esp32c6-uart-xiao-ext.bin  # XIAO C6, antena zewnętrzna
```

Obrazy radia powstają w `webflasher/build-rcp.sh` (budowane razem z obrazem strony, w katalogu `firmware/` strony); w wydaniach GitHub ich nie ma.

**XIAO S3** wgrywa się bez przycisków.

**XIAO C6 przy pierwszym wgraniu wymaga przycisków.** Fabryczny program Seeed usypia układ: port szeregowy jest widoczny w systemie, ale nie daje się otworzyć, a po ponownym podłączeniu Windows potrafi zgłosić „nieznane urządzenie USB”.

1. Odłącz kabel, wciśnij i trzymaj BOOT, podłącz kabel, puść BOOT po ok. 2 s.
2. Wgraj obraz.
3. Naciśnij RESET. Po ręcznym wejściu w tryb wgrywania reset przez USB zostawia układ w tym trybie (`waiting for download`), więc bez przycisku radio nie wystartuje.

Kolejne wgrania na C6 (gdy jest już na niej obraz radia) nie wymagają przycisków. Jeśli Windows nadal pokazuje „nieznane urządzenie”, przełóż kabel do innego gniazda komputera.

Obie płytki zgłaszają się tym samym identyfikatorem USB (`303A:1001`), a numer portu COM zależy od płytki i gniazda. Przed wgraniem sprawdź, która płytka jest podłączona (`esptool --port COMx read-mac` podaje typ układu).

## Połączenie

| XIAO ESP32-S3 (bramka) | XIAO ESP32-C6 (radio) | |
| --- | --- | --- |
| D5 (GPIO6, TX) | D5 (GPIO23, RX) | dane do radia |
| D4 (GPIO5, RX) | D4 (GPIO22, TX) | dane z radia |
| GND | GND | wspólna masa |
| 5V | 5V | zasilanie drugiej płytki z jednego kabla USB |
| 3V3 | 3V3 | **nie łączyć** |
| D3 (GPIO4) | pole EN na spodzie | opcjonalny reset radia |

```mermaid
flowchart LR
  subgraph S3["XIAO ESP32-S3 (bramka)"]
    S3TX["D5 · GPIO6 (TX)"]
    S3RX["D4 · GPIO5 (RX)"]
    S3GND["GND"]
    S35V["5V"]
    S33V["3V3"]
  end
  subgraph C6["XIAO ESP32-C6 (radio)"]
    C6RX["D5 · GPIO23 (RX)"]
    C6TX["D4 · GPIO22 (TX)"]
    C6GND["GND"]
    C65V["5V"]
    C63V["3V3"]
  end
  S3TX --> C6RX
  C6TX --> S3RX
  S3GND --- C6GND
  S35V -- "zasilanie, jeden kabel USB" --- C65V
  S33V -. "nie łączyć" .- C63V
```

UART 460800 bodów, jak przy pozostałych płytkach. Po stronie C6 to piny zwykłego obrazu radia (GPIO23/GPIO22), więc XIAO C6 nie potrzebuje osobnego obrazu ze względu na piny.

### Kanapka

![Kanapka XIAO ESP32-S3 i XIAO ESP32-C6: piny listew widziane z góry](https://matter2supla-esp.zjawa.tech/xiao-kanapka.svg)

Rysunek pokazuje obie płytki naraz (leżą jedna na drugiej): przy każdym pinie jest GPIO bramki i GPIO radia. Ten sam rysunek jest na stronie wgrywania (krok 3).

Listwy obu płytek mają te same pozycje: D0-D6 z jednej strony, 5V, GND, 3V3, D10-D7 z drugiej (schematy i wiki Seeed). Po złożeniu D5 trafia w D5, a D4 w D4, czyli dokładnie tak, jak w tabeli wyżej.

- **Orientacja.** Obie płytki tak samo: gniazda USB po tej samej stronie, obie elementami do góry. Po obróceniu jednej o 180° albo złożeniu „twarzą do twarzy” 5V trafia w piny danych.
- **Pin 3V3 zostaw niepołączony** (nie lutuj go albo wytnij z listwy). Na obu płytkach to wyjście przetwornicy 3,3 V; połączenie zwiera wyjścia dwóch przetwornic.
- **Jeden kabel USB.** Piny 5V obu płytek są połączone wprost z gniazdami USB (bez diody), więc druga płytka zasila się przez pin 5V, a dwa kable naraz zwierają zasilanie dwóch portów komputera. Do wgrywania i konsoli podłączaj tylko jedną płytkę naraz.
- **Pozostałe piny mogą być połączone.** D6 łączy wyjście UART0 bramki (GPIO43) z wyjściem konsoli radia (GPIO16); obie płytki mają na tej linii rezystor 499 Ω, a bramka po starcie przełącza D6/D7 na wejścia. Konsola radia jest też na jego porcie USB. D3 bramki (impuls zerujący, open-drain) trafia w nieużywany GPIO21 radia.
- **Reset radia.** EN radia nie jest wyprowadzony na listwę, tylko jako pole na spodzie płytki, więc w kanapce bramka nie resetuje radia sprzętowo. Wystarcza reset programowy (w logu bramki `Software reset co-processor successfully`). Kto chce resetu sprzętowego, łączy przewodem D3 bramki z polem EN radia.
- **Obudowa.** Model do druku 3D (OpenSCAD, gniazdo RP-SMA na antenę radia, otwór na wtyk USB-C, opcjonalnie drugie gniazdo na antenę Wi-Fi) jest w [hardware/obudowa-xiao](https://github.com/enclude/matter2supla-esp/blob/main/hardware/obudowa-xiao/README.md). Pierwsza wersja była wydrukowana i przymierzona (kanapka się nie mieściła); poprawionej wersji jeszcze nie drukowano.
- **Anteny.** Anteny ceramicznej radia nie zasłaniaj drugą płytką (radio na wierzchu albo koniec z anteną poza obrysem). Anteny u.FL odsuń od siebie na kilka cm: Wi-Fi bramki i Thread radia pracują w tym samym paśmie 2,4 GHz.

## Jak sprawdzić, że działa

Log bramki (port USB XIAO S3, 115200 bodów) po starcie:

```
I (26) boot.esp32s3: SPI Flash Size : 8MB
I (28) boot:  3 ota_0            OTA app          00 10 00030000 003e0000
I (636) esp_psram: Found 8MB PSRAM device
I (1075) m2s_board: plytka: XIAO ESP32-S3, UART do radia TX=GPIO6 RX=GPIO5
I(2565) OPENTHREAD:[I] P-SpinelDrive-: Software reset co-processor successfully
I (2705) chip[DL]: OpenThread started: OK
I (3344) wifi:security: WPA2-PSK, phy: bgn, rssi: -50, ...
```

- Bez radia zamiast dwóch linii OpenThread jest `Failed to reset co-processor!` i tryb ratunkowy ([Gdy radio nie odpowiada](okablowanie.md#gdy-radio-nie-odpowiada-tryb-ratunkowy)); strona ratunkowa podaje piny D5/D4.
- `rssi` gorsze niż ok. -80 dBm przy routerze w pobliżu oznacza brak albo niedociśniętą antenę bramki.
- Baner radia (port USB XIAO C6, przy starcie i co 10 s) podaje piny i wybraną antenę; liczniki zboczy rosną, gdy bramka rozmawia z radiem ([Skąd wiem, że radio w ogóle działa?](../instrukcja/rozwiazywanie-problemow.md#skąd-wiem-że-radio-w-ogóle-działa)).

## Stan sprawdzenia

Sprawdzone 11.12.2026 (jedna XIAO ESP32-S3, jedna XIAO ESP32-C6, firmware 0.1.22 z budowy lokalnej, `ot_rcp` z ESP-IDF `a45de8ccca1`, wgrywanie przez esptool 5.4 w Windows):

- XIAO S3: wgranie obrazu, start (8 MB flash, tabela partycji XIAO, 8 MB PSRAM), rozpoznanie płytki, tryb ratunkowy bez radia, połączenie z Wi-Fi, odpowiedź panelu.
- XIAO C6: zwykły obraz rozpoznał płytkę i zgłosił antenę na płytce; obraz z anteną zewnętrzną zgłosił gniazdo u.FL (oba według banera).
- Razem (D5, D4, GND i 5V połączone, jeden kabel USB w S3, obie płytki z antenami zewnętrznymi): radio odpowiada, OpenThread startuje.
- Przeniesienie bramki z DevKitC na XIAO S3 przez [kopię zapasową](../instrukcja/kopia-zapasowa.md): po odtworzeniu XIAO S3 została liderem sieci Thread (ok. 19 s od startu), a gniazdko IKEA GRILLPLATS sparowane wcześniej z DevKitC zgłosiło się po ok. 2 min 40 s i podało stan oraz pomiary. Para XIAO S3 + XIAO C6 pracuje więc z urządzeniem Thread.
- Aktualizacja XIAO S3 z panelu (11.12.2026): „Aktualizacja z pliku” wykonana kilka razy (plik aplikacji ok. 3,1 MB wysłany w ok. 2 min, bramka wstała na nowej wersji z ustawieniami i siecią Thread) oraz „Zaktualizuj do najnowszej wersji z GitHuba” (z budowy lokalnej na wydanie 0.1.24; pobranie ok. 3,1 MB trwało kilka minut przy słabym sygnale Wi-Fi).
- Wybór anteny radia z panelu (11.12.2026, obraz radia z obsługą wyboru): opis w sekcji [Płytki i anteny](#płytki-i-anteny).
- Model płytki radia w wersji radia (11.12.2026): XIAO C6 z nowym obrazem zgłasza `m2s board=xiao-esp32c6 ant`, panel pokazuje sekcję anteny z nazwą płytki. Samo przełączanie anteny na tym obrazie i ukrywanie sekcji na płytce bez przełącznika nie były sprawdzane.
- Kanapka (obie płytki złożone jedna na drugiej, 11.12.2026, potwierdzone przez użytkownika): bramka i radio pracują, w tym układzie wykonano aktualizacje z panelu i wybór anteny radia.

Niesprawdzone:

- utworzenie nowej sieci Thread i parowanie urządzeń na XIAO (sieć i gniazdko pochodziły z kopii), sterowanie urządzeniem z SUPLA, zasięg Thread (także różnica między anteną ceramiczną a zewnętrzną radia),
- XIAO C6 jako radio bramki na DevKitC (piny wynikają z tabeli, tej pary nie uruchamiano),
- przyciski XIAO na stronie wgrywania (wgrywano tylko esptoolem),
- reset radia przewodem D3-EN,
- praca długotrwała i pobór prądu.
