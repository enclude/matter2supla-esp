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

| ESP32-S3 | ESP32-C5 | albo ESP32-C6 |
| --- | --- | --- |
| GPIO18 (TX) | GPIO12 (RX, UART0) | GPIO17 (RX, UART0) |
| GPIO17 (RX) | GPIO11 (TX, UART0) | GPIO16 (TX, UART0) |
| GND | GND | GND |

UART 460800 bodów, 8N1, bez sterowania przepływem. Piny S3 pochodzą z `gateway/main/esp_ot_config.h`; piny radia to domyślny UART0 układu (`soc/<układ>/include/soc/uart_pins.h` w ESP-IDF), bo `ot_rcp` nie zmienia pinów.

ESP32-C6 (np. ESP32-C6-DevKitC-1) zamiast C5: to ten sam niezmieniony `ot_rcp`, zbudowany dla C6 i wgrywany z tej samej strony (strona rozpoznaje układ). Bramka nie aktualizuje firmware radia sama (`CONFIG_AUTO_UPDATE_RCP` wyłączone), więc nie zależy od rodzaju układu. **Z bramką niesprawdzone na sprzęcie.** Na S3 używaj numerów GPIO, a **nie** pinów opisanych na płytce jako TX/RX (to konsola). Do linii UART0 C5 nie podłączaj komputera.

## Gdy radio nie odpowiada (tryb ratunkowy)

Jeśli bramka przy starcie nie dostanie odpowiedzi od radia (brak radia, zamienione TX/RX, brak wspólnej masy, radio bez firmware), restartuje się raz, a przy drugim starcie bez odpowiedzi przechodzi w tryb ratunkowy: wystawia sieć `Matter2Supla-XXXX` (bez hasła) ze stroną pod `192.168.4.1`, która mówi, co sprawdzić. Zwykły panel, SUPLA i urządzenia Matter wtedy nie działają. Bramka ponawia start co 5 min bez otwierania strony albo od razu po naciśnięciu „Spróbuj ponownie teraz”. W dzienniku szeregowym widać wtedy `Failed to reset co-processor!` i `tryb ratunkowy: radio Thread nie odpowiada`. Wersje do 0.1.17 restartowały się w takiej sytuacji w pętli co ok. 7 s (sieć Wi-Fi pojawiała się na chwilę i znikała).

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
