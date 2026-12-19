# Strona wgrywania (webflasher)

Statyczna strona (ESP Web Tools, Web Serial), publicznie pod adresem <https://matter2supla-esp.zjawa.tech>. Wgrywa:
1. radio Thread `ot_rcp` na **ESP32-C5** albo **ESP32-C6** (przykład z ESP-IDF z dopisanym banerem na konsoli, wariant UART 460800 bodów; C5 na domyślnych pinach UART0: RX = GPIO12, TX = GPIO11, C6 na RX = GPIO23, TX = GPIO22 ustawionych opcjami przykładu, bo domyślne bywają zajęte przez mostek USB-UART; na C6 sprawdzone 10.12.2026 parowanie gniazdka Thread i jego raporty); ESP Web Tools wybiera obraz według rozpoznanego układu; obraz C6 rozpoznaje płytkę Seeed Studio XIAO ESP32-C6 i włącza jej antenę na płytce, a dla XIAO C6 z anteną w gnieździe u.FL jest osobny obraz wybierany w kroku 1 strony (pole „Antena radia”, `manifest-radio-xiao-ext.json`),
2. firmware bramki na **ESP32-S3** (scalony obraz od adresu 0): osobny przycisk i manifest dla ESP32-S3-DevKitC-1 N16R8 (`manifest-gateway.json`) i dla XIAO ESP32-S3 (`manifest-gateway-xiao.json`), bo ESP Web Tools rozpoznaje tylko rodzinę układu, a nie płytkę. Przycisk XIAO znika, gdy wydanie nie zawiera obrazu XIAO.
3. opcjonalnie moduł aktualizacji urządzeń Matter (dostawca OTA) na osobnym **ESP32-C5** albo **ESP32-C6**: funkcja nowa, sprawdzona tylko częściowo (na sprzęcie tylko C5), patrz [Moduł aktualizacji urządzeń](#moduł-aktualizacji-urządzeń-esp32-c5-albo-esp32-c6-opcjonalny).

Strona służy tylko do **pierwszego wgrania**. Późniejsze wersje bramka pobiera z wydań GitHub po kliknięciu w panelu (`/ota`), a nie z tej strony; patrz [docs/instrukcja/aktualizacje.md](../docs/instrukcja/aktualizacje.md).

## Zawartość obrazu

- `ot_rcp` dla ESP32-C5 i ESP32-C6 budowany w obrazie `espressif/idf:release-v5.5` (`build-rcp.sh`; dla C6 UART do bramki na GPIO23/GPIO22; jedyna zmiana w kodzie przykładu to baner z wersją ESP-IDF, układem i pinami, wypisywany na konsolę przy starcie i co 10 s, na C6 z licznikami impulsów na liniach RX i TX do bramki; włączone logi ESP-IDF na poziomie INFO i komunikat o awarii; konsola 115200 bodów poza liniami do bramki: C5 na wbudowanym porcie USB układu, C6 na UART1 na pinach mostka USB-UART (TX = GPIO16, RX = GPIO17) i na wbudowanym porcie USB),
- ESP Web Tools w przypiętej wersji, pobierane z rejestru npm ze sprawdzeniem sumy kontrolnej (strona nie ładuje niczego z zewnętrznych serwerów),
- nginx ze stroną z `site/` (oraz trasami `/api/diag`, `/api/live/`, `/api/ping` i `/api/stats` do usług `diag` i `stats` z osobnych obrazów),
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

Na serwerze robi to sam `auto-update.sh` uruchamiany z crona: pobiera mały plik `version.json` spod adresu `releases/latest/download` (zwykłe przekierowanie, bez API GitHuba i jego limitów), porównuje wersję z tą w `gateway-firmware/` i z ostatnią pomyślnie wdrożoną wersją w `.auto-update.deployed`. Jeśli obie się zgadzają, skrypt kończy pracę. W przeciwnym razie pobiera pliki przez `fetch-release.sh`, sprawdza sumy i przebudowuje obraz. Numer wersji zapisuje w `.auto-update.deployed` dopiero po sukcesie `docker compose up`.

Przy pierwszym uruchomieniu bez tego pliku skrypt wykona wdrożenie także wtedy, gdy lokalne pliki są aktualne. Po błędzie lub przerwaniu aktualizacji kolejna próba nastąpi przy następnym uruchomieniu crona.

Przykład uruchamiania co 3 godziny w `/etc/cron.d/matter2supla-esp-webflasher`

```
17 */3 * * * root /opt/matter2supla-esp-webflasher/auto-update.sh >> /var/log/matter2supla-esp-webflasher.log 2>&1
```

Skrypt aktualizuje tylko firmware bramki. Zmiany samej strony (`site/`) i radia (`build-rcp.sh`) wdraża się osobno. Wybraliśmy crona zamiast webhooka z GitHub Actions, bo nie wymaga sekretu w repozytorium ani wystawionego na świat adresu, który uruchamia skrypt na serwerze; ceną jest opóźnienie do 3 godzin po wydaniu.

Wersja ESP-IDF, z której powstało radio, jest widoczna na stronie obok przycisku i w `firmware/idf-version.txt` w obrazie.

## Moduł aktualizacji urządzeń (ESP32-C5 albo ESP32-C6, opcjonalny)

Sekcja „Moduł aktualizacji urządzeń (opcjonalny)” na zakładce „Instalacja”, pod krokami. Wgrywa dostawcę OTA (`ota-provider/` w repo, plan: [docs/dla-programistow/ota-urzadzen.md](../docs/dla-programistow/ota-urzadzen.md)) na trzecią płytkę ESP32-C5 albo ESP32-C6. Bramka obsługuje tę funkcję od wersji 0.1.29. Na sprzęcie działał tylko wariant ESP32-C5 (płytka ESP32-C5 rev 1.0, 16 MB flash, 8 MB PSRAM, mostek CH340; dwie żarówki IKEA KAJPLATS E27 zaktualizowane); warianty C6 są tylko zbudowane, a wgrywanie modułu z tej strony nie było jeszcze sprawdzone. Sekcja mówi to wprost, ostrzega, że to nie jest radio Thread (radio też bywa na C5 albo C6), i ukrywa przyciski za polem do zaznaczenia.

- Obrazy: `ota-provider-esp32c5.bin` (płytki ESP32-C5 z flash od 8 MB; bootloader C5 od `0x2000` w środku obrazu, tak jak w obrazie radia C5), `ota-provider-esp32c6.bin` (ESP32-C6-DevKitC-1 N8, 8 MB) i `ota-provider-esp32c6-xiao.bin` (XIAO ESP32-C6, 4 MB), wszystkie scalone od adresu 0. Pochodzą z wydania GitHub (workflow `firmware` buduje je razem z bramką, `scripts/build-ota-provider.sh all`).
- `fetch-release.sh` pobiera każdy wariant (para C6 i osobno C5) niezależnie, gdy jest w `SHA256SUMS` wydania, sprawdza sumy i zapisuje w `gateway-firmware/` `manifest-ota-provider-c5.json` (`chipFamily` ESP32-C5), `manifest-ota-provider.json` i `manifest-ota-provider-xiao.json` (`chipFamily` ESP32-C6). Starsze wydanie bez obrazu C5 daje same przyciski C6; wydanie bez plików dostawcy usuwa stare obrazy i manifesty. `prepare-gateway-firmware.sh` robi to samo z `../out/ota-provider/` (inny katalog: `M2S_OTA_PROVIDER_DIR`).
- Sekcja jest ukryta, dopóki nie ma choć jednego z trzech manifestów (`esp.js`); przycisk wariantu bez manifestu znika.
- Po wgraniu: krok „Odczytaj kod parowania” (odnośnik `debug.html#modul` w tej samej karcie, więc port zwolniony przez okno ESP Web Tools jest wolny dla konsoli; opis niżej, „Kod parowania modułu”).
- Wdrożenie: nowe `site/index.html`, `site/esp.js`, `fetch-release.sh` i `prepare-gateway-firmware.sh`, potem przebudowa obrazu (`docker compose up -d --build`). Przycisk C5 pojawi się dopiero po wydaniu z obrazem C5 i `fetch-release.sh` (ręcznie albo przez `auto-update.sh`). Konfiguracja nginx się nie zmienia (pliki leżą obok firmware bramki).

## Strony

- `site/index.html` - zakładka „Instalacja”: cztery kroki, schemat połączenia płytek.
- `site/debug.html` - zakładka „Debug”: konsola na żywo, ramka kodu parowania modułu aktualizacji (`site/otap-code.js`), wysłanie zapisu, udostępnienie podglądu, ściąga z najczęstszymi wpisami logu. Stary odnośnik `index.html#konsola` przekierowuje tutaj (`esp.js`).
- `site/podglad.html` - podgląd udostępnionej konsoli (link z zakładki Debug).
- `site/file.html` + `site/file.js` - przeglądarka i prosty edytor pliku kopii zapasowej `.m2s` pod adresem `/file` (lokalizacja w `nginx.conf`; bez odnośnika z innych stron). Plik jest czytany, zmieniany i składany z nową sumą SHA-256 wyłącznie w przeglądarce, bez żadnych żądań z jego treścią. Edytor odłącza kanały jak panel bramki, usuwa kanały z przenumerowaniem wszystkich odwołań do numerów kanałów (lista w komentarzu sekcji „kanały” w `file.js`) i nadaje nowy GUID oraz AuthKey SUPLA (`crypto.getRandomValues`). Opis: [docs/instrukcja/kopia-zapasowa.md](../docs/instrukcja/kopia-zapasowa.md#podgląd-i-zmiana-pliku-w-przeglądarce); po zmianie zapisu w NVS w firmware (zwłaszcza nowym kluczu albo rekordzie z numerem kanału) zaktualizuj układy, przenumerowanie i stałą `KNOWN_FIRMWARE` w `file.js`.
- `site/style.css` - wspólny wygląd; kroje pisma Chakra Petch i IBM Plex (OFL 1.1, pliki i licencje w `site/fonts/`, serwowane z tej samej domeny); ikona strony w `site/favicon.svg` (+ `favicon.ico`, `apple-touch-icon.png`). Ta sama ikona jest w panelu bramki i na stronie trybu ratunkowego (kopia `gateway/main/web/favicon.ico`) oraz w dokumentacji (kopiuje ją `scripts/build-docs.sh`); po zmianie ikony podmień też plik w `gateway/main/web/`.

Polityka CSP nie pozwala na skrypty w treści strony ani zasoby z innych domen: skrypty i style muszą być w plikach.

## Konsola na żywo

Zakładka „Debug” (`site/debug.html`, `site/console.js`, Web Serial) pokazuje to, co płytka wypisuje na porcie USB: wybór portu, 115200 albo 460800 bodów, reset płytki liniami RTS/DTR, wysyłanie poleceń do konsoli bramki (radio przy 115200 bodów wypisuje baner i logi, poleceń nie przyjmuje), pobranie zapisu do pliku i „Wyślij do nas”. Wysyłka idzie na `POST /api/diag` (ta sama usługa i te same limity co zgłoszenia z panelu), z nagłówkiem `Źródło: konsola strony wgrywania`, opisem od użytkownika i najwyżej 480 KB najnowszego logu. Domyślnie przed pobraniem i wysłaniem strona ukrywa dane prywatne rozpoznane w zapisie (nazwę sieci Wi-Fi, serwer i e-mail SUPLA, nazwy kanałów i pilotów, identyfikatory, adresy IPv6, końcówki adresów MAC i IPv4, argumenty poleceń z hasłem lub kodem parowania, kod parowania modułu aktualizacji urządzeń i dyskryminator); pełna lista: `docs/informacje/dane-diagnostyczne.md`. Port szeregowy może być otwarty tylko w jednym miejscu, więc przed wgrywaniem na zakładce „Instalacja” trzeba konsolę rozłączyć.

### Kod parowania modułu

Ramka „Kod parowania modułu” na zakładce Debug (`site/otap-code.js` + `site/console.js`) pokazuje kod modułu aktualizacji urządzeń. Pojawia się przy otwarciu z kotwicą `#modul` (krok „Odczytaj kod parowania” z sekcji modułu) albo sama, gdy konsola pokaże wiersze modułu.

- Rozpoznawanie (`otap-code.js`, sama logika bez portu, w Node: `module.exports`): baner modułu co 30 s (`Matter2Supla dostawca OTA <wersja> (<płytka>): czeka na parowanie przez Bluetooth` albo `...: sparowany, ...`), wiersz `otap: kod parowania QR MT:...  kod reczny <11 cyfr>` (baner i `otap code`), odpowiedź `otap status` (`otap: sparowany: tak|nie (fabric: N)`), zdarzenia `otap_main: sparowano z kontrolerem` i `otap_main: kontroler usunął ten moduł ze swojej sieci Matter: restart...` oraz wiersz startowy z wersją i płytką. Kod ręczny musi mieć poprawną cyfrę kontrolną (Verhoeff), QR poprawny alfabet base38 i nagłówek; gdy w wierszu są oba, muszą do siebie pasować (pierwsze 10 cyfr kodu ręcznego wyliczone z QR). Rozpoznaje też konsolę radia (`Matter2Supla radio Thread`) i bramki (znaczniki `m2s_...`, `SUPLA:`) oraz wiersze ze śmieciami (zła prędkość).
- Stan jest liczony od połączenia z portem (nowe połączenie może być inną płytką), więc kod wypisany przed otwarciem ramki też się liczy, a po rozłączeniu zostaje widoczny. Pierwszeństwo ma stan „sparowany” (ostatni wiersz stanu wygrywa); wtedy zamiast kodu ramka mówi, że moduł jest już sparowany.
- Kod ręczny dużą czcionką w grupach 4-3-4, „Kopiuj kod”, kod QR tekstem (bez rysowania: formularz bramki przyjmuje tylko tekst), instrukcja. Po 45 s od połączenia bez kodu i stanu: podpowiedzi (radio albo bramka zamiast modułu, zła prędkość, brak firmware modułu, port, reset). Przy otwarciu z `#modul` strona 2,5 s po połączeniu pomocniczo wysyła `otap status` i `otap code` (przycisk „Zapytaj moduł” robi to samo); XIAO ESP32-C6 z samym USB poleceń nie przyjmuje, wtedy działa sam baner.
- „Adres bramki” i „Otwórz panel bramki”: adres IPv4 albo nazwa hosta (bez schematu, ścieżki, portu; wklejone `http://adres/` jest przycinane), zapamiętany w `localStorage` (`m2sAdresBramki`). Przycisk otwiera nową kartę `http://<adres>/ota-urzadzenia#kod=<kod>` (`window.open` z `noopener,noreferrer`): zwykła nawigacja, bez żądań w tle (strona po HTTPS, panel po HTTP). Kod we fragmencie, który nie trafia do bramki ani do dzienników; panel bramki wpisuje go do formularza ([docs/instrukcja/panel.md](../docs/instrukcja/panel.md)). CSP strony nie ogranicza otwierania kart, więc `nginx.conf` się nie zmienia. Bramka ogłasza w mDNS tylko nazwę Matter z adresu MAC; nazwa `Matter2Supla-XXXX` jest nazwą DHCP i działa, jeśli router ją rozwiązuje.
- Test logiki w Node na zapisie prawdziwej konsoli: `require("./site/otap-code.js").createTracker()`, `feed(wiersz)` dla każdego wiersza, wynik w `state` (`module`, `paired`, `manual`, `qr`, `version`, `board`, `other`, `garbled`).
- Wdrożenie: nowe `site/otap-code.js`, `site/console.js`, `site/debug.html`, `site/index.html`, `site/style.css`, potem przebudowa obrazu.

### Podgląd na żywo

„Udostępnij podgląd na żywo” tworzy link `podglad.html#<identyfikator>`, pod którym inna osoba widzi konsolę na bieżąco (strona `site/podglad.html`, tylko do odczytu; nie ma drogi od oglądającego do płytki). Strona wgrywania co ok. 1,5 s dosyła nowe wiersze (`POST /api/live/send`, tajny klucz nadawcy w nagłówku `X-Live-Key`), a podgląd pyta co 2 s (`GET /api/live/view/<identyfikator>`). Identyfikator podglądu to skrót klucza nadawcy, więc sam link nie pozwala dopisywać do sesji. Sesje są tylko w pamięci usługi `diag` (znikają przy jej restarcie): najwyżej 5 naraz i 20 nowych na godzinę, 512 KB najnowszego tekstu, do 2 godzin, usuwane po 10 minutach bez danych (zmienne `LIVE_*` w `diag_server.py`). Nginx nie zapisuje tych żądań w dzienniku dostępu. Anonimizacja jest ta sama co przy wysyłce zapisu.

## Zgłoszenia diagnostyczne

Opis dla użytkownika (co zawiera zgłoszenie, co jest ukrywane, co zostaje): [docs/informacje/dane-diagnostyczne.md](../docs/informacje/dane-diagnostyczne.md).

Usługa `diag` (`diag/diag_server.py`, sam Python bez bibliotek) przyjmuje zanonimizowane dane ze strony `/dev` panelu bramki i zapis konsoli z zakładki „Debug”: `POST /api/diag`, treść `text/plain`. Port usługi nie jest wystawiony; ruch idzie przez nginx strony, który dodaje nagłówek CORS (strona bramki ma inne pochodzenie) i ogranicza liczbę zgłoszeń. Usługa sprawdza, czy treść to dane bramki (znacznik w pierwszych 4 KB), i zapisuje ją bez zmian jako plik `<data>-<czas UTC>-<losowe>.txt` w wolumenie `diag-data`; nazwa pliku jest numerem zgłoszenia zwracanym do panelu. Adresów IP i nagłówków nie zapisuje; w swoim logu wypisuje godzinę, numer i rozmiar zgłoszenia oraz wiersz każdego żądania (metoda, ścieżka, kod) bez adresu klienta. Identyfikator podglądu na żywo działa jak hasło do podglądu, więc w ścieżkach `/api/live/view/...` log zastępuje go przez `<id>`.

Nginx nie przekazuje usłudze adresu klienta, a dla `/api/diag`, `/api/live/` i `/api/ping` ma wyłączony dziennik dostępu (wpis zawierałby `Referer` z adresem panelu bramki w sieci użytkownika, `User-Agent`, a przy podglądzie identyfikator). Dziennik błędów nginx zapisuje jednak wiersz żądania, gdy zgłoszenie albo żądanie podglądu odrzuci limit (`limit_req`) albo usługa nie odpowie; przy podglądzie jest w nim identyfikator. Kto tego nie chce, dodaje w lokalizacji `/api/live/` `limit_req_log_level info;` (jak przy `/api/ping`).

Ograniczenia (zmienne środowiskowe usługi): zgłoszenie do 512 KB (`DIAG_MAX_BODY`), 30 zgłoszeń na godzinę łącznie (`DIAG_MAX_PER_HOUR`), najwyżej 1000 plików i 200 MB (`DIAG_MAX_FILES`, `DIAG_MAX_TOTAL_MB`), pliki starsze niż 90 dni są usuwane (`DIAG_KEEP_DAYS`): przy starcie usługi, co 6 godzin (`DIAG_PRUNE_HOURS`) i przy przyjmowaniu każdego zgłoszenia. Dodatkowo nginx: 6 zgłoszeń na minutę.

Podgląd zgłoszeń: `http://<adres-serwera>:3003` (lista plików, tylko do odczytu; port zmienia `DIAG_VIEW_PORT`). Nginx wpuszcza tam tylko adresy prywatne (sieć lokalna), a portu **nie podpina się** pod serwer pośredniczący (NPM) - publiczna domena pokazuje wyłącznie stronę wgrywania i `/api/diag`. Gdy serwer ma publiczny adres, zablokuj port 3003 na zaporze.

Odczyt z konsoli serwera:

```bash
docker compose exec diag ls -l /data
docker compose exec diag cat /data/<numer>.txt
```

## Licznik działających bramek

Usługa `stats` (`stats/stats_server.py`, sam Python z biblioteki standardowej, baza `sqlite3`) liczy różne bramki, które zgłosiły się w ostatnim czasie. Bramka z włączoną opcją (domyślnie; suwak na stronie `/ota` panelu, opis dla użytkownika: [docs/instrukcja/aktualizacje.md](../docs/instrukcja/aktualizacje.md#licznik-działających-bramek)) raz na dobę wysyła:

```
POST /api/ping
Content-Type: application/json

{"id": "3f9c0a51d27e84b6", "v": "1.2.3", "b": "xiao"}
```

- `id`: losowy identyfikator instalacji, dokładnie 16 małych znaków szesnastkowych (same zera są odrzucane),
- `v`: wersja firmware, 1-32 znaki z zestawu litery, cyfry, `.`, `_`, `+`, `-`,
- `b`: rodzaj płytki, nieobowiązkowy, 1-16 znaków (małe litery, cyfry, `-`); bramka wysyła `devkitc` albo `xiao`.

Odpowiedź: `200 {"ok": true}`. Treść z innymi polami, innym typem wartości albo dłuższa niż 256 B (`STATS_MAX_BODY`) jest odrzucana (`400`, `413`).

**Co przechowuje.** Jeden wiersz na identyfikator w pliku `stats.db` w wolumenie `stats-data`: identyfikator, godzina ostatniego zgłoszenia zaokrąglona w dół do pełnej godziny, wersja i płytka. Usługa **nie zapisuje adresów IP ani nagłówków**, a w logu wypisuje tylko start i liczbę usuniętych starych wpisów (bez adresów i identyfikatorów). Nginx nie przekazuje jej adresu klienta, nie zapisuje tych żądań w dzienniku dostępu i nie odnotowuje odrzuceń z limitu. Adres klienta podany przez serwer pośredniczący (nagłówek `X-Real-IP`) jest wyłącznie kluczem limitu częstości w pamięci nginx. Dziennik serwera pośredniczącego (poza tym repozytorium) może zawierać adres i czas żądania jak przy każdej stronie, ale nie treść, więc nie da się z niego powiązać adresu z identyfikatorem; kto chce, wyłącza w nim dziennik dla `/api/ping`.

**Statystyki** są publiczne i zawierają same liczby:

```
GET /api/stats
{"active_24h": 12, "active_7d": 15, "active_30d": 17, "versions_24h": {"1.2.3": 10, "1.2.2": 2}, "boards_24h": {"devkitc": 7, "xiao": 5}, "generated": "2026-12-12T21:18:10Z"}
```

`active_*` to liczba różnych identyfikatorów ze zgłoszeniem w ostatniej dobie, 7 i 30 dniach. Okna mają 2 h zapasu (bramka zgłasza się co 24 h z niewielkim przesunięciem, a czas jest zaokrąglany do godziny), więc bramka działająca bez przerwy jest w liczniku dobowym zawsze i tylko raz. Rozkład wersji i płytek obejmuje najwyżej 30 pozycji (`STATS_MAX_VERSIONS`), reszta jest sumowana jako `inne`. Wynik jest liczony najwyżej raz na minutę (`STATS_CACHE_S`); nginx dodaje nagłówek CORS, więc licznik można pokazać także na innej stronie. Strona wgrywania pokazuje `active_24h` w nagłówku (`site/esp.js`, wiersz `#aktywne` w `index.html`); przy zerze albo błędzie wiersz jest ukryty.

**Ograniczenia** (zmienne środowiskowe usługi): najwyżej 200 000 identyfikatorów w bazie (`STATS_MAX_IDS`, potem nowe dostają `507`, a znane są nadal aktualizowane), najwyżej 2000 nowych identyfikatorów na godzinę (`STATS_MAX_NEW_PER_HOUR`, potem `429`), wpisy bez zgłoszenia od 90 dni są usuwane (`STATS_KEEP_DAYS`). Nginx: `/api/ping` łącznie 600 żądań na minutę i 6 na minutę z jednego adresu (gdy serwer pośredniczący nie ustawia `X-Real-IP`, działa tylko limit łączny), treść do 1 KB, tylko `POST`; `/api/stats` 120 żądań na minutę, tylko `GET`. Identyfikator nie jest uwierzytelnieniem: kto chce, może wysłać zmyślone zgłoszenia, więc liczby są orientacyjne, a limity ograniczają tylko skalę zaśmiecania.

**Wdrożenie.** Na serwerze strony skopiuj z repozytorium do katalogu `webflasher/`: katalog `stats/` (`stats_server.py`, `Dockerfile`) oraz zmienione `docker-compose.yml` i `nginx.conf`, potem:

```bash
docker compose up -d --build        # buduje obraz stats, przebudowuje nginx z nową konfiguracją
curl -s http://localhost:3002/api/stats
```

Nginx nie wystartuje z nową konfiguracją bez usługi `stats` (nie rozwiąże jej nazwy), dlatego oba pliki wdraża się razem. Serwer pośredniczący nie wymaga zmian, jeśli przekazuje całą domenę do portu strony. Do czasu wdrożenia bramki dostają z `/api/ping` błąd i ponawiają zgłoszenie dopiero następnej doby.

Odczyt z konsoli serwera:

```bash
docker compose exec stats python3 -c "import sqlite3; print(sqlite3.connect('/data/stats.db').execute('select count(*) from gateways').fetchone()[0])"
```

Próba lokalna bez Dockera: `STATS_DIR=/tmp/m2s-stats STATS_PORT=18765 STATS_BIND=127.0.0.1 python3 stats/stats_server.py`, potem `curl -X POST --data-binary '{"id":"0123456789abcdef","v":"1.2.3","b":"xiao"}' http://127.0.0.1:18765/api/ping` i `curl http://127.0.0.1:18765/api/stats`.
