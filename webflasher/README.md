# Strona wgrywania (webflasher)

Statyczna strona (ESP Web Tools, Web Serial), publicznie pod adresem <https://matter2supla-esp.zjawa.tech>. Wgrywa:
1. radio Thread `ot_rcp` na **ESP32-C5** albo **ESP32-C6** (przykład z ESP-IDF z dopisanym banerem na konsoli, wariant UART 460800 bodów; C5 na domyślnych pinach UART0: RX = GPIO12, TX = GPIO11, C6 na RX = GPIO23, TX = GPIO22 ustawionych opcjami przykładu, bo domyślne bywają zajęte przez mostek USB-UART; na C6 sprawdzone 10.12.2026 parowanie gniazdka Thread i jego raporty); ESP Web Tools wybiera obraz według rozpoznanego układu; obraz C6 rozpoznaje płytkę Seeed Studio XIAO ESP32-C6 i włącza jej antenę na płytce, a dla XIAO C6 z anteną w gnieździe u.FL jest osobny obraz wybierany w kroku 1 strony (pole „Antena radia”, `manifest-radio-xiao-ext.json`),
2. firmware bramki na **ESP32-S3** (scalony obraz od adresu 0): osobny przycisk i manifest dla ESP32-S3-DevKitC-1 N16R8 (`manifest-gateway.json`) i dla XIAO ESP32-S3 (`manifest-gateway-xiao.json`), bo ESP Web Tools rozpoznaje tylko rodzinę układu, a nie płytkę. Przycisk XIAO znika, gdy wydanie nie zawiera obrazu XIAO.

Strona służy tylko do **pierwszego wgrania**. Późniejsze wersje bramka pobiera z wydań GitHub po kliknięciu w panelu (`/ota`), a nie z tej strony; patrz [docs/instrukcja/aktualizacje.md](../docs/instrukcja/aktualizacje.md).

## Zawartość obrazu

- `ot_rcp` dla ESP32-C5 i ESP32-C6 budowany w obrazie `espressif/idf:release-v5.5` (`build-rcp.sh`; dla C6 UART do bramki na GPIO23/GPIO22; jedyna zmiana w kodzie przykładu to baner z wersją ESP-IDF, układem i pinami, wypisywany na konsolę przy starcie i co 10 s, na C6 z licznikami impulsów na liniach RX i TX do bramki; włączone logi ESP-IDF na poziomie INFO i komunikat o awarii; konsola 115200 bodów poza liniami do bramki: C5 na wbudowanym porcie USB układu, C6 na UART1 na pinach mostka USB-UART (TX = GPIO16, RX = GPIO17) i na wbudowanym porcie USB),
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

Ręcznie: po nowym wydaniu uruchom `./fetch-release.sh` i `docker compose up -d --build` (warstwa z `ot_rcp` pochodzi z cache, więc trwa to krótko).

Na serwerze robi to sam `auto-update.sh` uruchamiany z crona: pobiera mały plik `version.json` spod adresu `releases/latest/download` (zwykłe przekierowanie, bez API GitHuba i jego limitów), porównuje wersję z tą w `gateway-firmware/` i tylko przy różnicy uruchamia `fetch-release.sh` (ze sprawdzeniem sum) i przebudowuje obraz. Przykład, co 3 godziny (`/etc/cron.d/matter2supla-esp-webflasher`):

```
17 */3 * * * root /opt/matter2supla-esp-webflasher/auto-update.sh >> /var/log/matter2supla-esp-webflasher.log 2>&1
```

Skrypt aktualizuje tylko firmware bramki. Zmiany samej strony (`site/`) i radia (`build-rcp.sh`) wdraża się osobno. Wybraliśmy crona zamiast webhooka z GitHub Actions, bo nie wymaga sekretu w repozytorium ani wystawionego na świat adresu, który uruchamia skrypt na serwerze; ceną jest opóźnienie do 3 godzin po wydaniu.

Wersja ESP-IDF, z której powstało radio, jest widoczna na stronie obok przycisku i w `firmware/idf-version.txt` w obrazie.

## Strony

- `site/index.html` - zakładka „Instalacja”: cztery kroki, schemat połączenia płytek.
- `site/debug.html` - zakładka „Debug”: konsola na żywo, wysłanie zapisu, udostępnienie podglądu, ściąga z najczęstszymi wpisami logu. Stary odnośnik `index.html#konsola` przekierowuje tutaj (`esp.js`).
- `site/podglad.html` - podgląd udostępnionej konsoli (link z zakładki Debug).
- `site/style.css` - wspólny wygląd; kroje pisma Chakra Petch i IBM Plex (OFL 1.1, pliki i licencje w `site/fonts/`, serwowane z tej samej domeny); ikona strony w `site/favicon.svg` (+ `favicon.ico`, `apple-touch-icon.png`). Ta sama ikona jest w panelu bramki i na stronie trybu ratunkowego (kopia `gateway/main/web/favicon.ico`) oraz w dokumentacji (kopiuje ją `scripts/build-docs.sh`); po zmianie ikony podmień też plik w `gateway/main/web/`.

Polityka CSP nie pozwala na skrypty w treści strony ani zasoby z innych domen: skrypty i style muszą być w plikach.

## Konsola na żywo

Zakładka „Debug” (`site/debug.html`, `site/console.js`, Web Serial) pokazuje to, co płytka wypisuje na porcie USB: wybór portu, 115200 albo 460800 bodów, reset płytki liniami RTS/DTR, wysyłanie poleceń do konsoli bramki (radio przy 115200 bodów wypisuje baner i logi, poleceń nie przyjmuje), pobranie zapisu do pliku i „Wyślij do nas”. Wysyłka idzie na `POST /api/diag` (ta sama usługa i te same limity co zgłoszenia z panelu), z nagłówkiem `Źródło: konsola strony wgrywania`, opisem od użytkownika i najwyżej 480 KB najnowszego logu. Domyślnie przed pobraniem i wysłaniem strona zamienia adresy e-mail oraz końcówki adresów MAC i IPv4; nazwy sieci Wi-Fi i urządzeń zostają. Port szeregowy może być otwarty tylko w jednym miejscu, więc przed wgrywaniem na zakładce „Instalacja” trzeba konsolę rozłączyć.

### Podgląd na żywo

„Udostępnij podgląd na żywo” tworzy link `podglad.html#<identyfikator>`, pod którym inna osoba widzi konsolę na bieżąco (strona `site/podglad.html`, tylko do odczytu; nie ma drogi od oglądającego do płytki). Strona wgrywania co ok. 1,5 s dosyła nowe wiersze (`POST /api/live/send`, tajny klucz nadawcy w nagłówku `X-Live-Key`), a podgląd pyta co 2 s (`GET /api/live/view/<identyfikator>`). Identyfikator podglądu to skrót klucza nadawcy, więc sam link nie pozwala dopisywać do sesji. Sesje są tylko w pamięci usługi `diag` (znikają przy jej restarcie): najwyżej 5 naraz i 20 nowych na godzinę, 512 KB najnowszego tekstu, do 2 godzin, usuwane po 10 minutach bez danych (zmienne `LIVE_*` w `diag_server.py`). Nginx nie zapisuje tych żądań w dzienniku dostępu. Anonimizacja jest ta sama co przy wysyłce zapisu.

## Zgłoszenia diagnostyczne

Usługa `diag` (`diag/diag_server.py`, sam Python bez bibliotek) przyjmuje zanonimizowane dane ze strony `/dev` panelu bramki: `POST /api/diag`, treść `text/plain`. Port usługi nie jest wystawiony; ruch idzie przez nginx strony, który dodaje nagłówek CORS (strona bramki ma inne pochodzenie) i ogranicza liczbę zgłoszeń. Usługa sprawdza, czy treść to dane bramki, i zapisuje ją jako plik `<data>-<czas>-<losowe>.txt` w wolumenie `diag-data`; nazwa pliku jest numerem zgłoszenia zwracanym do panelu. Adresów IP i nagłówków nie zapisuje.

Ograniczenia (zmienne środowiskowe usługi): zgłoszenie do 512 KB (`DIAG_MAX_BODY`), 30 zgłoszeń na godzinę łącznie (`DIAG_MAX_PER_HOUR`), najwyżej 1000 plików i 200 MB (`DIAG_MAX_FILES`, `DIAG_MAX_TOTAL_MB`), pliki starsze niż 90 dni są usuwane (`DIAG_KEEP_DAYS`). Dodatkowo nginx: 6 zgłoszeń na minutę.

Podgląd zgłoszeń: `http://<adres-serwera>:3003` (lista plików, tylko do odczytu; port zmienia `DIAG_VIEW_PORT`). Nginx wpuszcza tam tylko adresy prywatne (sieć lokalna), a portu **nie podpina się** pod serwer pośredniczący (NPM) - publiczna domena pokazuje wyłącznie stronę wgrywania i `/api/diag`. Gdy serwer ma publiczny adres, zablokuj port 3003 na zaporze.

Odczyt z konsoli serwera:

```bash
docker compose exec diag ls -l /data
docker compose exec diag cat /data/<numer>.txt
```
