# Webflasher - wgrywanie bramki z przeglądarki

Statyczna strona (ESP Web Tools, Web Serial), publicznie pod adresem <https://matter2supla-esp.zjawa.tech>. Wgrywa:
1. radio Thread `ot_rcp` na **ESP32-C5** (niezmieniony przykład z ESP-IDF, wariant UART 460800 bodów - ten sprawdzony w bramce),
2. firmware bramki na **ESP32-S3** (scalony obraz od adresu 0).

Strona publikuje też plik samej aplikacji (`gateway/gateway-esp32s3-app.bin`) do aktualizacji OTA z panelu bramki, która pobiera firmware spod adresu HTTPS.

## Zawartość obrazu

- `ot_rcp` dla ESP32-C5 budowany w obrazie `espressif/idf:release-v5.5` (`build-rcp.sh`, bez zmian w kodzie),
- ESP Web Tools w przypiętej wersji, pobierane z rejestru npm ze sprawdzeniem sumy kontrolnej (strona nie ładuje niczego z zewnętrznych serwerów),
- nginx ze stroną z `site/`,
- firmware bramki z katalogu `gateway-firmware/` (nie jest w repozytorium).

## Uruchomienie własnej kopii

```bash
scripts/build-gateway.sh                      # w katalogu głównym repo: tworzy out/gateway/gateway-esp32s3.bin
cd webflasher
./prepare-gateway-firmware.sh                 # kopiuje firmware do gateway-firmware/ i tworzy manifest oraz plik aplikacji (OTA)
docker compose up -d --build                  # pierwsza budowa pobiera obraz ESP-IDF (kilka GB)
```

Strona nasłuchuje na porcie **3002** (zmiana: `WEBFLASHER_PORT=8080 docker compose up -d`). Web Serial działa tylko w bezpiecznym kontekście, więc przed kontenerem musi stać serwer pośredniczący z certyfikatem HTTPS (wyjątek: `http://localhost:3002` do prób lokalnych).

## Aktualizacja firmware na stronie

Zbuduj nową wersję (`scripts/build-gateway.sh`), uruchom `./prepare-gateway-firmware.sh` i przebuduj obraz (`docker compose up -d --build`; warstwa z `ot_rcp` pochodzi z cache, więc trwa to krótko).

Wersja ESP-IDF, z której powstało radio, jest widoczna na stronie obok przycisku i w `firmware/idf-version.txt` w obrazie.
