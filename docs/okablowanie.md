# Okablowanie i zasilanie

## Sygnały

```mermaid
flowchart LR
  subgraph S3["ESP32-S3-DevKitC-1"]
    S3TX["GPIO18 (TX)"]
    S3RX["GPIO17 (RX)"]
    S3GND["GND"]
    S35V["5V / VIN"]
  end
  subgraph C5["Radio: ESP32-C5 (dla C6 piny w tabeli)"]
    C5RX["GPIO12 (RX, UART0)"]
    C5TX["GPIO11 (TX, UART0)"]
    C5GND["GND"]
    C55V["5V / VIN"]
  end
  S3TX --> C5RX
  C5TX --> S3RX
  S3GND --- C5GND
  S35V -. "opcjonalnie, patrz niżej" .- C55V
```

| ESP32-S3 | ESP32-C5 (nadruk) | albo ESP32-C6 (nadruk) |
| --- | --- | --- |
| GPIO18 (TX) | RX (GPIO12, UART0) | 23 (GPIO23) |
| GPIO17 (RX) | TX (GPIO11, UART0) | 22 (GPIO22) |
| GND | GND | GND |

UART 460800 bodów, 8N1, bez sterowania przepływem. Piny S3 pochodzą z `gateway/main/esp_ot_config.h`; piny C5 to domyślny UART0 układu (`soc/<układ>/include/soc/uart_pins.h` w ESP-IDF), a piny C6 są ustawione opcjami przykładu `ot_rcp` w `webflasher/build-rcp.sh` (RX = GPIO23, TX = GPIO22).

Radiem może być ESP32-C5 albo ESP32-C6; różnią się tylko pinami po stronie radia ([ESP32-C6 jako radio](#esp32-c6-jako-radio)). Na S3 używaj numerów GPIO, a **nie** pinów opisanych na płytce jako TX/RX (to konsola). Do linii UART0 C5 nie podłączaj komputera.

Od wersji 0.1.20 obraz radia wypisuje na konsolę (115200 bodów) baner z wersją ESP-IDF, układem i pinami UART do bramki, przy starcie i co 10 s, oraz logi ESP-IDF. Konsola jest poza liniami do bramki: na C6 na pinach mostka USB-UART (GPIO16/GPIO17, nadruk TX/RX) i na wbudowanym USB, na C5 na wbudowanym USB ([faq.md](faq.md#skąd-wiem-że-radio-w-ogóle-działa)). Na C6 baner podaje też liczniki impulsów na obu liniach do bramki (RX i TX), po których widać, w którą stronę sygnał nie dochodzi. Baner sprawdzony na C6; obraz dla C5 zbudowany, niesprawdzony na sprzęcie.

Opcjonalnie: GPIO4 S3 do pinu RST radia. Bramka przy starcie i po awarii radia podaje na tej linii krótki impuls zerujący (wyjście typu open-drain, `M2S_C5_RST_GPIO` w `gateway/main/app_main.cpp`), żeby oba układy startowały razem; niepodłączony pin nie przeszkadza. Tak łączą je [płytki z hardware/](../hardware/README.md).

## XIAO ESP32-S3 jako bramka

Bramką może być też Seeed Studio XIAO ESP32-S3 (8 MB flash, 8 MB PSRAM oktalny). Wgrywa się ją osobnym obrazem (`gateway-esp32s3-xiao.bin`, osobny przycisk na stronie wgrywania), który różni się od obrazu DevKitC bootloaderem i tabelą partycji (sloty aplikacji po 3,875 MB). Aplikacja i aktualizacje OTA są wspólne dla obu płytek: firmware rozpoznaje XIAO po rozmiarze slotu aplikacji i wybiera inne piny do radia (`gateway/main/m2s_board.cpp`).

| XIAO ESP32-S3 | ESP32-C5 (nadruk) | albo ESP32-C6 (nadruk) | XIAO ESP32-C6 |
| --- | --- | --- | --- |
| D5 (GPIO6, TX) | RX (GPIO12) | 23 (GPIO23) | D5 (GPIO23, RX) |
| D4 (GPIO5, RX) | TX (GPIO11) | 22 (GPIO22) | D4 (GPIO22, TX) |
| GND | GND | GND | GND |
| D3 (GPIO4), opcjonalnie | RST | RST | pole EN na spodzie płytki |

- **Antena.** XIAO ESP32-S3 nie ma anteny na płytce, tylko gniazdo u.FL: bez podłączonej anteny Wi-Fi i Bluetooth (parowanie) praktycznie nie działają.
- **Obrazu DevKitC nie wgrywaj na XIAO** (nagłówek mówi o 16 MB flash, płytka ma 8 MB, firmware nie wystartuje). Obraz XIAO wgrany na DevKitC wystartuje, ale będzie szukał radia na GPIO6/GPIO5.
- **Stan sprawdzenia (11.12.2026):** obraz zbudowany i sprawdzony automatycznie przy budowie (nagłówek 8 MB, tabela partycji w 8 MB, ta sama aplikacja co w obrazie DevKitC, 21% wolnego slotu). Na jednej płytce XIAO ESP32-S3 sprawdzony start: 8 MB flash i tabela partycji XIAO, PSRAM 8 MB, rozpoznanie płytki (`plytka: XIAO ESP32-S3, UART do radia TX=GPIO6 RX=GPIO5`) i tryb ratunkowy bez radia. Praca z radiem, parowanie i aktualizacja OTA na XIAO niesprawdzone.

### Kanapka: XIAO ESP32-S3 na XIAO ESP32-C6

Obie płytki mają te same listwy (te same pozycje D0-D10, 5V, GND, 3V3; mapowanie pinów ze schematów i wiki Seeed), więc można je złożyć jedna na drugiej. Piny bramki na XIAO są dobrane właśnie pod to: D5 bramki (TX) trafia w D5 radia (GPIO23, RX), D4 bramki (RX) w D4 radia (GPIO22, TX), czyli w piny zwykłego obrazu radia dla C6. Żadnych przewodów danych nie trzeba.

- **Orientacja.** Obie płytki tak samo: gniazda USB po tej samej stronie, obie elementami do góry. Po obróceniu jednej o 180° albo złożeniu „twarzą do twarzy” 5V trafia w piny danych.
- **Pin 3V3 zostaw niepołączony** (nie lutuj go albo wytnij z listwy). Na obu płytkach to wyjście przetwornicy 3,3 V; połączenie zwiera wyjścia dwóch przetwornic.
- **Jeden kabel USB.** Piny 5V obu płytek są połączone wprost z gniazdami USB (bez diody), więc druga płytka zasila się przez pin 5V, a dwa kable naraz zwierają zasilanie dwóch portów komputera. Do wgrywania i konsoli podłączaj tylko jedną płytkę naraz.
- **Pozostałe piny mogą być połączone.** D6 łączy wyjście UART0 bramki (GPIO43) z wyjściem konsoli radia (GPIO16); obie płytki mają na tej linii rezystor 499 Ω, a bramka po starcie przełącza D6/D7 na wejścia. Konsola radia jest też na jego porcie USB. D3 bramki (impuls zerujący, open-drain) trafia w nieużywany GPIO21 radia.
- **Reset radia.** W kanapce bramka nie resetuje radia sprzętowo (EN radia jest tylko jako pole na spodzie płytki). Kto chce, łączy przewodem D3 bramki z polem EN radia; bez tego bramka resetuje radio programowo, jak przy niepodłączonym GPIO4 na DevKitC.
- **Anteny.** Obraz radia rozpoznaje XIAO ESP32-C6 i włącza jej przełącznik antenowy (GPIO3 = 0) z anteną na płytce (GPIO14 = 0); bez tego przełącznik jest wyłączony i zasięg Thread jest dużo słabszy. Baner radia potwierdza to dopiskiem „XIAO ESP32-C6: antena na plytce wlaczona”. Dla anteny w gnieździe u.FL radia jest osobny obraz (`ot_rcp-esp32c6-uart-xiao-ext.bin`, drugi przycisk na stronie wgrywania), który wybiera gniazdo (GPIO14 = 1); baner pisze wtedy „antena zewnetrzna u.FL”. Antena ceramiczna radia nie powinna być zasłonięta drugą płytką (radio na wierzchu albo antena wystająca poza obrys), a anteny u.FL obu płytek odsuń od siebie na kilka cm.
- **Pierwsze wgranie na XIAO ESP32-C6.** Fabryczny program Seeed usypia układ i port USB przestaje odpowiadać: przytrzymaj BOOT przy podłączaniu kabla, a po wgraniu naciśnij RESET (reset przez USB nie wyprowadza układu z trybu wgrywania). Kolejne wgrania nie wymagają przycisków.
- **Stan sprawdzenia (11.12.2026):** obie płytki sprawdzone osobno (bramka: akapit wyżej; radio na XIAO ESP32-C6: zwykły obraz rozpoznał płytkę i włączył antenę na płytce, obraz z anteną zewnętrzną zgłosił wybór gniazda u.FL, oba według banera). Połączenie obu płytek, zasięg i sama kanapka niesprawdzone.

## ESP32-C6 jako radio

ESP32-C6 (np. ESP32-C6-DevKitC-1) działa jako radio Thread tak samo jak C5: to ten sam `ot_rcp`, a bramka nie rozróżnia układów (nie aktualizuje firmware radia sama, `CONFIG_AUTO_UPDATE_RCP` jest wyłączone).

- **Piny.** S3 GPIO18 (TX) do pinu `23` C6 (RX), S3 GPIO17 (RX) do pinu `22` C6 (TX), GND do GND. Liczy się nadruk przy pinie (numer GPIO), nie kolejny numer nóżki w listwie.
- **Pinów opisanych TX/RX na C6 nie używaj.** Na płytkach z mostkiem USB-UART (CH343) to połączenie nie działa ([opis niżej](#esp32-c6-z-mostkiem-usb-uart-na-pinach-txrx)).
- **Wgrywanie.** Ze [strony wgrywania](https://matter2supla-esp.zjawa.tech), dowolnym gniazdem USB płytki; strona rozpoznaje układ i wybiera obraz dla C6.
- **Kontrola.** Po wgraniu radio wypisuje na konsolę baner z pinami (akapit o banerze wyżej); na C6 widać go na obu gniazdach USB.
- **Zamiana C5 na C6 albo wymiana uszkodzonego radia.** Sieć Thread, klucze Matter i lista urządzeń są w pamięci S3, a radio nie przechowuje żadnych ustawień, więc po wymianie radia urządzeń nie powinno być trzeba parować ponownie. Wynika to z budowy (radio jako RCP); samej wymiany na inny egzemplarz nie sprawdzano.
- **Stan sprawdzenia (10.12.2026, jedna płytka C6 z modułem ESP32-C6-WROOM-1):** start łącza z bramką, sparowanie przez to radio gniazdka IKEA GRILLPLATS (Thread) i odbiór raportów z niego; po przeprogramowaniu i resecie radia pod pracującą bramką łączność wróciła sama.
- **Płytki z [hardware/](../hardware/README.md)** są zaprojektowane pod C5 i nie pasują do C6 (inne piny UART).

## Gdy radio nie odpowiada (tryb ratunkowy)

Jeśli bramka przy starcie nie dostanie odpowiedzi od radia (brak radia, zamienione TX/RX, brak wspólnej masy, radio bez firmware), restartuje się raz, a przy drugim starcie bez odpowiedzi przechodzi w tryb ratunkowy: wystawia sieć `Matter2Supla-XXXX` (bez hasła) ze stroną pod `192.168.4.1`, która mówi, co sprawdzić. Zwykły panel, SUPLA i urządzenia Matter wtedy nie działają. Bramka ponawia start co 5 min bez otwierania strony albo od razu po naciśnięciu „Spróbuj ponownie teraz”. W dzienniku szeregowym widać wtedy `Failed to reset co-processor!` i `tryb ratunkowy: radio Thread nie odpowiada`. Wersje do 0.1.17 restartowały się w takiej sytuacji w pętli co ok. 7 s (sieć Wi-Fi pojawiała się na chwilę i znikała).

Uwaga: strona ratunkowa w wersjach do 0.1.20 włącznie podaje dla ESP32-C6 stare piny (GPIO17/GPIO16). Obowiązują GPIO23/GPIO22 z tabeli wyżej.

Tryb ratunkowy dotyczy tylko braku odpowiedzi przy starcie. Awarię radia zgłoszoną w czasie pracy bramka obsługuje jak dotąd: resetuje radio (jeśli GPIO4 jest połączony z RST) i restartuje się.

## ESP32-C6 z mostkiem USB-UART na pinach TX/RX

Sprawdzone 10.12.2026 na płytce ESP32-C6 z dwoma gniazdami USB-C opisanymi „CH343” i „ESP32C6” (moduł ESP32-C6-WROOM-1, klon DevKitC) i ESP32-S3-DevKitC-1 N16R8, bramka 0.1.19, `ot_rcp` z ESP-IDF `a45de8ccca1`.

**Objaw.** Radio ma `ot_rcp` z domyślnymi pinami UART0 (tak budowała go strona wgrywania do 10.12.2026), przewody są wpięte do pinów TX/RX, a bramka i tak kończy start na `Failed to reset co-processor!` i przechodzi w tryb ratunkowy. Radio jest sprawne: na zapytania wysłane z komputera przez gniazdo „CH343” (460800 bodów) odpowiada poprawnie.

**Przyczyna.** Piny opisane na płytce TX/RX (GPIO16/GPIO17, UART0) są na stałe połączone z mostkiem USB-UART CH343. Wyjście TX mostka trzyma linię RX radia w stanie wysokim i jest silniejsze niż wyjście S3, więc zera nadawane przez S3 (GPIO18) nie docierają do radia. Działa tylko kierunek radio → bramka. Pomiar: GPIO18 S3 wysterowany na 0 odczytuje na tej linii raz 0, raz 1 (napięcie w okolicach progu), a ten sam test na GPIO17 S3 (linia od TX radia) i na niepodłączonym GPIO16 daje zawsze 0.

Nie pomaga przełożenie kabla USB radia do drugiego gniazda ani zasilanie go bez komputera: mostek jest zasilany z płytki i nadal trzyma linię.

**Jak rozpoznać taką płytkę.** Ma gniazdo USB obsługiwane przez mostek (opis „UART”, „COM” albo nazwa układu: CH343, CH340, CP2102), a wgrywanie i podgląd przez to gniazdo działają na tych samych pinach TX/RX, do których podłączasz bramkę. Płytki, które mają tylko wbudowany USB układu (bez mostka), tego problemu nie mają. Płytki z rezystorem szeregowym między mostkiem a pinem RX też nie, ale tego nie widać bez schematu.

**Rozwiązanie (sprawdzone).** UART radia przeniesiony na piny niezwiązane z mostkiem: `ot_rcp` zbudowany z ręcznie ustawionymi pinami, RX = GPIO23, TX = GPIO22. Tak buduje go teraz `webflasher/build-rcp.sh` dla każdego C6.

| ESP32-S3 | ESP32-C6 (nadruk) |
| --- | --- |
| GPIO18 (TX) | 23 (GPIO23, RX) |
| GPIO17 (RX) | 22 (GPIO22, TX) |
| GND | GND |

Budowa ręczna (obraz `espressif/idf:release-v5.5`, przykład `examples/openthread/ot_rcp`): przed `idf.py set-target esp32c6` dopisz do `sdkconfig.defaults`:

```
CONFIG_OPENTHREAD_UART_PIN_MANUAL=y
CONFIG_OPENTHREAD_UART_RX_PIN=23
CONFIG_OPENTHREAD_UART_TX_PIN=22
```

Obraz ze strony wgrywania ma te same piny, a od 0.1.20 dodatkowo baner i konsolę na GPIO16/GPIO17 (opcje w `webflasher/build-rcp.sh`).

Stan: z takim obrazem i przewodami na GPIO22/23 bramka startuje poprawnie (`Software reset co-processor successfully`, `OpenThread started: OK`, bez trybu ratunkowego). 10.12.2026 sparowano przez to radio gniazdko IKEA GRILLPLATS (Thread) i raporty z niego przychodzą. Po ponownym wgraniu i resecie radia przy pracującej bramce bramka sama wznowiła łączność, bez restartu. Radio wgrane ze strony przed tą zmianą ma domyślne piny (GPIO16/17) i trzeba je wgrać ponownie.

## Zasilanie jednym USB

Do zasilania obu płytek jednym kablem można połączyć ich piny 5V (VIN). Zasada: **nie łącz szyn 5V bez diod, jeśli obie płytki mogą być jednocześnie zasilane z USB**, bo jedna zasili drugą przez szynę (tzw. back-feed), a płytki devkit zwykle nie mają diody ideal-diode na wejściu 5V.

Rozwiązania:
- zasilaj tylko jedną płytkę z USB (S3), a z jej pinu 5V zasil radio (przewód 5V + GND); drugiego USB nie podłączaj, albo
- w szynie 5V dodaj po jednej diodzie Schottky'ego (np. SS14/SS34) od wspólnej szyny do pinu 5V każdej płytki (tak robi [płytka-nośnik](../hardware/README.md)).

Pobór: radio (zmierzone na C5) to ok. 100 mA, S3 z Wi-Fi do ok. 350 mA; zasilacz 5 V / 1 A wystarcza.

Wspólna masa (GND) jest wymagana zawsze.

Bramka może pracować z ładowarki USB, bez komputera. Konsola szeregowa jest wtedy wyłączona (włącza się tylko, gdy przy starcie do portu USB S3 podłączony jest komputer), a dziennik jest w panelu (`/logi`). Wersje starsze niż 0.1.11 nie startowały bez komputera na tym porcie.

## Płytka drukowana

Płytka-nośnik na oba devkity (USB-C do zasilania, reset i boot C5 sterowane z S3, diody blokujące prąd wsteczny) jest w [hardware/](../hardware/README.md), razem z plikami do zamówienia w JLCPCB. **Projekt jest niesprawdzony na sprzęcie.**
