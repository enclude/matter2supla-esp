# Webflasher - wgrywanie bramki z przeglądarki

Statyczna strona (ESP Web Tools, Web Serial), publicznie pod adresem <https://matter2supla-esp.zjawa.tech>. Wgrywa:
1. radio Thread `ot_rcp` na **ESP32-C5** (niezmieniony przykład z ESP-IDF, wariant UART 460800 bodów - ten sprawdzony w bramce),
2. firmware bramki na **ESP32-S3** (scalony obraz od adresu 0).

Strona służy tylko do **pierwszego wgrania**. Bramka aktualizuje się sama z wydań GitHub (panel `/ota`), a nie z tej strony; patrz [docs/aktualizacje.md](../docs/aktualizacje.md).

## Zawartość obrazu

- `ot_rcp` dla ESP32-C5 budowany w obrazie `espressif/idf:release-v5.5` (`build-rcp.sh`, bez zmian w kodzie),
- ESP Web Tools w przypiętej wersji, pobierane z rejestru npm ze sprawdzeniem sumy kontrolnej (strona nie ładuje niczego z zewnętrznych serwerów),
- nginx ze stroną z `site/`,
- firmware bramki z katalogu `gateway-firmware/` (nie jest w repozytorium).

## Uruchomienie własnej kopii

Firmware pochodzi z wydania GitHub (budowane przez workflow `firmware`):

```bash
cd webflasher
./fetch-release.sh                            # pobiera najnowsze wydanie do gateway-firmware/ i sprawdza sumy (albo: ./fetch-release.sh v1.2.3)
docker compose up -d --build                  # pierwsza budowa pobiera obraz ESP-IDF (kilka GB)
```

Z własnej budowy lokalnej (bez wydania): `scripts/build-gateway.sh` w katalogu głównym repo, potem `./prepare-gateway-firmware.sh`.

Strona nasłuchuje na porcie **3002** (zmiana: `WEBFLASHER_PORT=8080 docker compose up -d`). Web Serial działa tylko w bezpiecznym kontekście, więc przed kontenerem musi stać serwer pośredniczący z certyfikatem HTTPS (wyjątek: `http://localhost:3002` do prób lokalnych).

## Aktualizacja firmware na stronie

Po nowym wydaniu uruchom `./fetch-release.sh` i `docker compose up -d --build` (warstwa z `ot_rcp` pochodzi z cache, więc trwa to krótko).

Wersja ESP-IDF, z której powstało radio, jest widoczna na stronie obok przycisku i w `firmware/idf-version.txt` w obrazie.
