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
  subgraph C5["ESP32-C5"]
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

ESP32-C6 (np. ESP32-C6-DevKitC-1) zamiast C5: to ten sam `ot_rcp` bez zmian w kodzie, zbudowany dla C6 z UART na GPIO23/GPIO22 i wgrywany z tej samej strony (strona rozpoznaje układ). Bramka nie aktualizuje firmware radia sama (`CONFIG_AUTO_UPDATE_RCP` wyłączone), więc nie zależy od rodzaju układu. **Pinów opisanych TX/RX na C6 nie używaj**: na płytkach z mostkiem CH343 to połączenie nie działa ([ESP32-C6 z mostkiem USB-UART](#esp32-c6-z-mostkiem-usb-uart-na-pinach-txrx)). Sprawdzony jest start łącza z bramką na jednej płytce C6; parowanie przez C6 jeszcze nie. Na S3 używaj numerów GPIO, a **nie** pinów opisanych na płytce jako TX/RX (to konsola). Do linii UART0 C5 nie podłączaj komputera.

## Gdy radio nie odpowiada (tryb ratunkowy)

Jeśli bramka przy starcie nie dostanie odpowiedzi od radia (brak radia, zamienione TX/RX, brak wspólnej masy, radio bez firmware), restartuje się raz, a przy drugim starcie bez odpowiedzi przechodzi w tryb ratunkowy: wystawia sieć `Matter2Supla-XXXX` (bez hasła) ze stroną pod `192.168.4.1`, która mówi, co sprawdzić. Zwykły panel, SUPLA i urządzenia Matter wtedy nie działają. Bramka ponawia start co 5 min bez otwierania strony albo od razu po naciśnięciu „Spróbuj ponownie teraz”. W dzienniku szeregowym widać wtedy `Failed to reset co-processor!` i `tryb ratunkowy: radio Thread nie odpowiada`. Wersje do 0.1.17 restartowały się w takiej sytuacji w pętli co ok. 7 s (sieć Wi-Fi pojawiała się na chwilę i znikała).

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

Stan: z takim obrazem i przewodami na GPIO22/23 bramka startuje poprawnie (`Software reset co-processor successfully`, `OpenThread started: OK`, bez trybu ratunkowego). Sprawdzony jest sam start łącza; parowanie urządzeń Thread przez C6 nie było jeszcze próbowane. Radio wgrane ze strony przed tą zmianą ma domyślne piny (GPIO16/17) i trzeba je wgrać ponownie.

## Zasilanie jednym USB

Do zasilania obu płytek jednym kablem można połączyć ich piny 5V (VIN). Zasada: **nie łącz szyn 5V bez diod, jeśli obie płytki mogą być jednocześnie zasilane z USB**, bo jedna zasili drugą przez szynę (tzw. back-feed), a płytki devkit zwykle nie mają diody ideal-diode na wejściu 5V.

Rozwiązania:
- zasilaj tylko jedną płytkę z USB (S3), a z jej pinu 5V zasil C5 (przewód 5V + GND); drugiego USB nie podłączaj, albo
- w szynie 5V dodaj po jednej diodzie Schottky'ego (np. SS14/SS34) od wspólnej szyny do pinu 5V każdej płytki (tak robi [płytka-nośnik](../hardware/README.md)).

Pobór: C5 jako radio to ok. 100 mA, S3 z Wi-Fi do ok. 350 mA; zasilacz 5 V / 1 A wystarcza.

Wspólna masa (GND) jest wymagana zawsze.

Bramka może pracować z ładowarki USB, bez komputera. Konsola szeregowa jest wtedy wyłączona (włącza się tylko, gdy przy starcie do portu USB S3 podłączony jest komputer), a dziennik jest w panelu (`/logi`). Wersje starsze niż 0.1.11 nie startowały bez komputera na tym porcie.

## Płytka drukowana

Płytka-nośnik na oba devkity (USB-C do zasilania, reset i boot C5 sterowane z S3, diody blokujące prąd wsteczny) jest w [hardware/](../hardware/README.md), razem z plikami do zamówienia w JLCPCB. **Projekt jest niesprawdzony na sprzęcie.**
