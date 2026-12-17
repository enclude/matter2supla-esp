# Rozwiązywanie problemów (pytania i odpowiedzi)

## Co dokładnie wgrywa strona wgrywania?

Dwa osobne obrazy, każdy od adresu 0:

| Płytka | Co jest wgrywane | Skąd pochodzi |
| --- | --- | --- |
| ESP32-C5 albo ESP32-C6 (radio Thread) | `ot_rcp`, przykład z ESP-IDF: wariant UART, 460800 bodów. Zmiany względem przykładu: baner na konsoli (od 0.1.20; razem z nim włączone są logi ESP-IDF), model płytki w napisie wersji radia i obsługa przełącznika antenowego XIAO ESP32-C6 ([niżej](#skąd-wiem-że-radio-w-ogóle-działa)). C5: domyślne piny UART0 (RX = GPIO12, TX = GPIO11). C6: **RX = GPIO23, TX = GPIO22**, ustawione opcjami przykładu (nie piny opisane TX/RX) | budowany w obrazie `espressif/idf:release-v5.5` skryptem `webflasher/build-rcp.sh` |
| ESP32-S3 (bramka) | firmware Matter2Supla (UART do radia: TX = GPIO18, RX = GPIO17; na XIAO ESP32-S3: TX = D5/GPIO6, RX = D4/GPIO5) | wydanie GitHub |

Strona rozpoznaje **układ** (C5 czy C6) i według niego wybiera obraz radia. Płytki z tym samym układem trzeba wybrać samemu osobnym przyciskiem: bramka na XIAO ESP32-S3 (inny układ pamięci) i radio na XIAO ESP32-C6 z anteną zewnętrzną (pole „Antena radia” w kroku 1; [Płytki XIAO](../pierwsze-kroki/xiao.md)). Samo radio nie ma żadnych ustawień: nie zna sieci Wi-Fi, SUPLA ani sparowanych urządzeń, wszystko to jest w bramce na S3.

## Czy strona rozpoznaje, jaką dokładnie mam płytkę?

Nie. Z przeglądarki da się odczytać tylko:

- rodzinę układu, jego rewizję, adres MAC i rozmiar pamięci flash (to czyta program wgrywający z samego układu),
- identyfikator USB portu, przez który wgrywasz: wbudowany USB układu Espressif (`303A:1001`) albo mostek USB-UART (np. CH343 `1A86:55D3`, CP2102 `10C4:EA60`).

Producenta i modelu płytki nie ma w żadnym z tych miejsc, tak samo jak informacji, do których pinów jest podłączony mostek. Rodzaj portu jest tylko wskazówką: mostek USB-UART oznacza płytkę, na której piny TX/RX mogą być zajęte (następne pytanie; dlatego obraz dla C6 ich nie używa), ale ta sama płytka wpięta drugim gniazdem wygląda jak płytka bez mostka.

## Mam ESP32-C6, przewody są dobrze wpięte, a bramka wchodzi w tryb ratunkowy

Sprawdź, do których pinów C6 idą przewody: mają być **23 i 22**, nie TX/RX. Jeśli płytka C6 ma gniazdo USB z mostkiem (opis „CH343”, „UART”, „COM”), jej piny TX/RX są prawdopodobnie na stałe połączone z tym mostkiem i bramka nie jest w stanie nadawać do radia, niezależnie od tego, w które gniazdo wpięty jest kabel. Dlatego obraz radia dla C6 używa GPIO23/GPIO22. Radio wgrane ze strony przed 10.12.2026 ma jeszcze stare piny (GPIO17/GPIO16) i trzeba je wgrać ponownie.

Opis i pomiary: [Okablowanie i zasilanie](../pierwsze-kroki/okablowanie.md#esp32-c6-z-mostkiem-usb-uart-na-pinach-txrx).

## Zmieniłem hasło Wi-Fi albo bramka nie łączy się z siecią. Jak dostać się do panelu?

Poczekaj 3 minuty od włączenia bramki. Jeśli od startu ani razu nie dostała adresu z zapisanej sieci, wystawia sieć `Matter2Supla-XXXX` (bez hasła). Połącz się z nią telefonem albo komputerem, otwórz `http://192.168.4.1/`, popraw nazwę sieci i hasło w „Ustawieniach Wi-Fi” i kliknij „Zapisz i uruchom ponownie” (samo „Zapisz” też wystarczy: bramka w ciągu kilku sekund spróbuje połączyć się z nowymi danymi). Po połączeniu z siecią domową punkt dostępowy znika sam. W dzienniku jest wtedy wpis `włączam awaryjny punkt dostępowy`, a po połączeniu `wyłączam awaryjny punkt dostępowy`.

Bramka i jej punkt dostępowy mają jedno radio: gdy bramka szuka zapisanej sieci, punkt dostępowy na chwilę zmienia kanał i telefon może zgubić połączenie. Wystarczy połączyć się ponownie i dokończyć zapis ustawień. Jeśli bramka była już w tym uruchomieniu połączona, a sieć zniknęła później (np. restart routera), punkt dostępowy się nie pojawia; bramka czeka na powrót sieci. Żeby wymusić punkt dostępowy, zrestartuj bramkę i odczekaj 3 minuty albo użyj polecenia `matter esp m2s cfgmode` w konsoli.

## Skąd wiem, że radio w ogóle działa?

Bramka przy starcie pyta radio o wersję. Gdy nie dostaje odpowiedzi, w dzienniku jest `Failed to reset co-processor!` i `tryb ratunkowy: radio Thread nie odpowiada`, a bramka wystawia sieć `Matter2Supla-XXXX` ze stroną pod `192.168.4.1` ([Okablowanie i zasilanie](../pierwsze-kroki/okablowanie.md#gdy-radio-nie-odpowiada-tryb-ratunkowy)). Ten sam objaw dają: brak firmware na radiu, zamienione TX/RX, brak wspólnej masy i opisany wyżej konflikt z mostkiem.

Samo radio też daje znak życia. Po podłączeniu płytki radia do komputera na konsoli (115200 bodów, np. zakładka Debug strony wgrywania) przy starcie i co 10 s pojawia się linia w rodzaju `Matter2Supla radio Thread (ot_rcp, ESP-IDF v5.5.x, esp32c6): UART do bramki RX=GPIO23 TX=GPIO22, 460800 bodow`, a przy starcie także logi ESP-IDF. Na ESP32-C6 konsola jest na gnieździe mostka USB-UART (piny z nadrukiem TX/RX) i na wbudowanym porcie USB, na ESP32-C5 tylko na wbudowanym porcie USB. Baner potwierdza, że firmware jest wgrany i działa, oraz na których pinach rozmawia z bramką; sam nie potwierdza przewodów. Na ESP32-C6 linie wypisywane co 10 s kończą się licznikami, np. `zbocza od startu: od bramki (RX) 2239, do bramki (TX) 13486`: to liczba impulsów na obu liniach do bramki od startu radia. Licznik RX rośnie, gdy sygnał z bramki dochodzi do radia, a TX, gdy radio odpowiada. Przy pracującym łączu oba rosną z każdą linią. Jeśli po starcie bramki (albo po „Spróbuj ponownie teraz” na stronie ratunkowej) RX stoi na 0, sygnał z pinu 18 S3 nie dochodzi do pinu 23 C6. Jeśli RX i TX rosną, a bramka dalej zgłasza brak radia, nie dochodzi sygnał z pinu 22 C6 do pinu 17 S3. Liczniki sprawdzone 10.12.2026 na jednej płytce C6 przy działającym łączu; przypadku przerwanego przewodu nie próbowano. Na C5 liczników nie ma. Na samych liniach do bramki tekstu nie ma (to protokół binarny). Obrazy radia wgrane przed wersją 0.1.20 nie wypisują nic. Baner sprawdzony 10.12.2026 na ESP32-C6; obraz dla ESP32-C5 jest zbudowany, ale niesprawdzony na sprzęcie.

Radio można wgrać ponownie i zresetować przy pracującej bramce: w próbie z 10.12.2026 (C6) bramka sama wznowiła łączność, bez restartu.

## Panel bramki na XIAO ESP32-S3 ładuje się bardzo wolno

Sprawdź antenę. XIAO ESP32-S3 nie ma anteny na płytce, tylko gniazdo u.FL; bez anteny (albo z niedociśniętym wtykiem) bramka łączy się z Wi-Fi, ale przy sygnale rzędu -94 dBm każda strona się wlecze. Sygnał jest w logu przy łączeniu (`rssi: ...`) i w panelu (`/logi`). Po założeniu anteny ta sama płytka w tym samym miejscu miała -50 dBm ([Płytki XIAO](../pierwsze-kroki/xiao.md#płytki-i-anteny)).

## XIAO ESP32-C6: port jest widoczny, ale nie da się wgrać radia

Fabryczny program Seeed usypia układ. Przytrzymaj BOOT przy podłączaniu kabla, wgraj obraz, a potem naciśnij RESET ([Płytki XIAO](../pierwsze-kroki/xiao.md#wgrywanie)). Jeśli system pokazuje „nieznane urządzenie USB”, przełóż kabel do innego gniazda.

## W które gniazdo USB wpiąć płytki?

- **S3:** dziennik bramki jest na gnieździe „USB” (wbudowany USB układu), nie na „UART”. Wgrywać można przez dowolne.
- **Radio:** wgrywać można przez dowolne gniazdo. Do pracy wystarczy samo zasilanie ([Okablowanie i zasilanie](../pierwsze-kroki/okablowanie.md#zasilanie-jednym-usb)).

## Padł albo wymieniam ESP32-S3. Czy muszę parować wszystko od nowa?

Nie, jeśli masz plik kopii zapasowej pobrany z panelu (strona „Kopia zapasowa”). Na nowy S3 wgrywasz firmware z opcją „Erase device”, ustawiasz hasło panelu i na stronie `/kopia` odtwarzasz konfigurację z pliku: [Kopia zapasowa](kopia-zapasowa.md). Bez kopii urządzenia trzeba zresetować i sparować ponownie. Wymiana samego radia (C5 albo C6) kopii nie wymaga, bo radio nie przechowuje ustawień. Żeby odtworzyć kopię na bramce, która już ma sieć Thread albo urządzenia, nie trzeba wymazywać flash: wystarczy przycisk „Przywróć bramkę do stanu początkowego” na stronie `/kopia` ([Kopia zapasowa](kopia-zapasowa.md#na-działającej-bramce-stan-początkowy)).

## Bramka jest w SUPLA offline, a panel pokazuje „Konflikt kanałów”

Serwer SUPLA odrzuca rejestrację, bo lista kanałów bramki nie zgadza się z kanałami w SUPLA Cloud. Baner na górze panelu prowadzi do Zaawansowanych, sekcja „Usuwanie kanałów SUPLA”, gdzie przy każdym numerze jest opis, co zrobić ([Usuwanie kanałów SUPLA](kanaly.md#usuwanie-kanałów-supla)). Najczęściej:

- **kanał usunięto w panelu bramki, a w Cloud nie**: usuń go w SUPLA Cloud (kanał oznaczony jako „Konflikt”, „Usuń”),
- **kanał usunięto w Cloud**: bramka wycofuje go sama i restartuje się; jeśli nie wie, czy serwer przyjął ten kanał (np. pierwsza rejestracja po aktualizacji), usuń go też w panelu,
- **serwer nie ma żadnego kanału bramki**: sprawdź serwer i e-mail SUPLA w panelu; „Wycofaj wszystkie” tylko, jeśli naprawdę usunięto wszystkie kanały,
- **po odtworzeniu starszej kopii** serwer może mieć kanał, którego bramka nie ma: usuń go w Cloud albo odtwórz kopię z tym kanałem.

## Reguła z oknem godzinowym nie działa (albo działa o złej porze)

Okno godzinowe liczy się według zegara bramki ([Zegar bramki](akcje-lokalne.md#zegar-bramki)). Sprawdź na stronie `/akcje`, nad listą reguł:

- **„Zegar bramki nieustawiony”** (czerwony komunikat): od włączenia zasilania bramka nie połączyła się z serwerem czasu (NTP, `pool.ntp.org`) ani z serwerem SUPLA, więc reguły z oknem nie działają. Sprawdź dostęp bramki do internetu (router nie może blokować NTP, port UDP 123) albo połączenie z serwerem SUPLA. Reguły bez okna działają normalnie.
- **„Czas bramki” jest inny niż na zegarku:** bramka ma stałą strefę czasową, polską (z czasem letnim). Gdy zegar pochodzi z „serwer SUPLA”, a NTP nie odpowiada, bramka przyjmuje czas lokalny konta SUPLA Cloud jako czas polski; konto z inną strefą da przesunięcie. Inne strefy nie są obsługiwane.
- **Zegar dobry, a reguła nie zadziałała:** przy regule widać „teraz w oknie” albo „teraz poza oknem”. Liczy się chwila zdarzenia (zmiany stanu czujnika albo zadziałania reguły progowej po czasie trwania), a zdarzenie poza oknem przepada. Dni tygodnia dotyczą dnia rozpoczęcia okna: okno „22:00-6:00, pn-pt” nie obejmuje poniedziałku od północy do 6:00. Dziennik bramki (`/logi`) zapisuje przy pominiętym zdarzeniu „reguła N: poza oknem godzinowym” albo „zegar bramki nieustawiony (okno godzinowe)”.
- **Światło nie gaśnie po końcu okna:** reguła „ruch ustał -> wyłącz” z tym samym oknem nie działa po jego końcu; zob. [Akcja tylko w wybranych godzinach](akcje-lokalne.md#akcja-tylko-w-wybranych-godzinach).

## Co wysyłam, zgłaszając problem?

Tylko to, co sam wyślesz przyciskiem: dane diagnostyczne z panelu (strona `/dev`, po anonimizacji w przeglądarce i z podglądem) albo zapis konsoli z zakładki [Debug](https://matter2supla-esp.zjawa.tech/debug.html) strony wgrywania. Bramka sama nie wysyła danych diagnostycznych. Co dokładnie zawiera każde zgłoszenie, co jest w nim ukrywane, co zostaje i jak długo leży na serwerze: [Dane diagnostyczne: co trafia na serwer projektu](../informacje/dane-diagnostyczne.md).
