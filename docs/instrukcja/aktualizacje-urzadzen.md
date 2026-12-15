# Aktualizacje urządzeń Matter

Bramka może zlecić aktualizację firmware sparowanych urządzeń Matter: żarówek, gniazdek, czujników i pilotów. Plików nie pobiera sama. Robi to osobny moduł **ESP32-C5 albo ESP32-C6 z programem dostawcy aktualizacji** (dostawca OTA). Bramka paruje moduł, pokazuje dostępne wersje, wskazuje urządzeniu dostawcę i śledzi postęp.

Aktualizacja firmware samej bramki jest opisana w [Wydania i aktualizacje firmware](aktualizacje.md).

!!! warning "Stan: funkcja nowa, sprawdzona tylko częściowo"
    13.12.2026 pierwsze aktualizacje przeszły do końca: bramka testowa sparowała moduł dostawcy na płytce ESP32-C5, a dwie żarówki IKEA KAJPLATS E27 zaktualizowały się z 1.0.28 do 1.1.0 po kliknięciu w panelu. Sprawdzone są parowanie modułu, zapis uprawnień, zlecenie, postęp, kolejka, czekanie zlecenia na urządzenie offline, uznanie zniknięcia urządzenia w trakcie za próbę do ponowienia i potwierdzenie nowej wersji. Ponowienie, które samo doprowadza aktualizację do końca, nie było jeszcze obserwowane od początku do końca. **Program modułu nie był jeszcze uruchamiany na ESP32-C6** (tylko zbudowany), a urządzenia na baterii (np. piloty BILRESA) i wgrywanie modułu ze strony wgrywania nie były jeszcze sprawdzane (odczyt kodu na stronie wgrywania i parowanie z kodem z adresu: [niżej](#gdy-kod-się-nie-pojawia)), podobnie jak wysyłka powiadomienia Pushover o wyniku. Żarówki KAJPLATS w wersji 1.0.28 często przerywają pobieranie w trakcie (niżej, „Gdy coś nie działa”). Szczegóły: [Plan: OTA urządzeń przez C6](../dla-programistow/ota-urzadzen.md#pierwsza-aktualizacja-na-sprzęcie).

## Co jest potrzebne

- Bramka z firmware w wersji 0.1.29 albo nowszego.
- Dodatkowa płytka, jedna z:
    - **ESP32-C5** z flash co najmniej 8 MB (plik aktualizacji do 3392 KB), najlepiej z PSRAM. Jedyny wariant sprawdzony na sprzęcie: płytka ESP32-C5 rev 1.0 z 16 MB flash, 8 MB PSRAM i mostkiem USB-UART CH340. Konsola z poleceniami na UART0 (TX = GPIO11, RX = GPIO12), przycisk BOOT na GPIO28. Innych płytek C5 nie sprawdzaliśmy.
    - **ESP32-C6** (tylko zbudowany, na płytce jeszcze nieuruchomiony): ESP32-C6-DevKitC-1 N8 (8 MB flash, plik do 3392 KB) albo Seeed Studio XIAO ESP32-C6 (4 MB flash, plik do 1600 KB).

    To nie jest płytka radia Thread bramki: program dostawcy wgrany na radio zastąpi radio Thread.
- Wi-Fi: moduł łączy się z tą samą siecią Wi-Fi co bramka (bramka przekazuje mu dane sieci przy parowaniu). Bramka podłączona przez Ethernet bez Wi-Fi nie sparuje dostawcy.
- Dostęp modułu do internetu: pobiera pliki z serwerów producentów.
- Urządzenie z klastrem **OTA Requestor**. Mają go m.in. żarówki KAJPLATS i piloty BILRESA (IKEA).
- Producent musi publikować pliki w rejestrze DCL (Distributed Compliance Ledger, prowadzi go CSA). IKEA publikuje, wielu producentów nie.

## Wgranie i parowanie modułu

![Strona wgrywania: sekcja modułu aktualizacji urządzeń](../img/wgrywanie-modul-aktualizacji.png)

1. Wgraj moduł ze [strony wgrywania](https://matter2supla-esp.zjawa.tech), sekcja „Moduł aktualizacji urządzeń”. Wybierz przycisk zgodny z płytką (ESP32-C5, C6 DevKitC albo XIAO C6). Po wgraniu zamknij okno wgrywania (zwalnia port) i nie odłączaj płytki.
2. Kliknij **„Odczytaj kod parowania”** pod przyciskami wgrywania. Otworzy się zakładka Debug z ramką „Kod parowania modułu”. Kliknij **„Połącz”** i wybierz port modułu (115200 bodów). Niesparowany moduł wypisuje kod co 30 s i kilka sekund po starcie; strona rozpoznaje go w konsoli sama (także wypisany przed otwarciem ramki) i pokazuje 11 cyfr dużą czcionką w grupach, np. `1085-270-7532`, z przyciskiem **„Kopiuj kod”**. Kod jest losowy, zapisany w module i nie zmienia się po restarcie, więc moduł możesz potem przenieść i zasilić z dowolnej ładowarki USB.
3. W tej samej ramce wpisz **„Adres bramki”** (adres IP z routera albo z konsoli bramki, np. `192.168.1.50`, albo nazwę `Matter2Supla-XXXX`, jeśli router ją zna) i kliknij **„Otwórz panel bramki”**. W nowej karcie otworzy się **Aktualizacja** → **Aktualizacje urządzeń** (`/ota-urzadzenia`) z kodem wpisanym w pole „Kod parowania dostawcy”. Strona zapamiętuje ostatni adres.
4. Zaloguj się, sprawdź kod i kliknij **„Sparuj dostawcę”**. Samo otwarcie odnośnika niczego nie paruje. Moduł musi być blisko bramki (Bluetooth); bramka przekazuje mu przy parowaniu swoją sieć Wi-Fi. Parowanie trwa do 2 minut. Bramka nie dostaje nowego kanału i nie restartuje się. Po sparowaniu ramka na stronie wgrywania pokazuje „Moduł już sparowany”.
5. Po sparowaniu bramka sama zapisuje na module uprawnienia dla urządzeń (ACL) i od razu sprawdza dostępne wersje w DCL. Na stronie widać stan dostawcy: online lub offline i stan uprawnień.

![Zakładka Debug: kod parowania modułu i przejście do panelu bramki (kod przykładowy)](../img/wgrywanie-kod-modulu.png)

Kod można też przepisać ręcznie: moduł wypisuje go w wierszu `otap: kod parowania QR MT:...  kod reczny <11 cyfr>` (także po poleceniu `otap code`). Polecenia `otap ...` przyjmuje tylko port UART modułu (C5 i C6 DevKitC: gniazdo „UART”, mostek USB-UART); port USB (na XIAO jedyny) pokazuje sam dziennik, w tym kod parowania. Zakładka Debug działa tylko w Chrome albo Edge na komputerze (Web Serial). Panel bramki z kodem otwiera się zwykłym odnośnikiem: strona wgrywania nie łączy się z bramką w tle. Kod jest w adresie po znaku „#”, którego przeglądarka nie wysyła do bramki; panel wpisuje go do pola i usuwa z paska adresu.

### Gdy kod się nie pojawia

Po ok. 45 s bez kodu ramka podpowiada, co sprawdzić:

- **Moduł jest już sparowany.** Sparowany moduł nie wypisuje kodu, a stan („sparowany”) przypomina tylko co 10 minut. Kliknij „Zapytaj moduł” (polecenia `otap status` i `otap code`, strona wysyła je też sama po połączeniu) albo „Reset płytki”: kilka sekund po starcie moduł wypisze stan. Ramka pokaże wtedy „Moduł już sparowany”. Żeby sparować go od nowa, kliknij w panelu bramki „Odłącz dostawcę” (moduł uruchomi się ponownie i znów pokaże ten sam kod) albo, bez dostępu do tamtej bramki, przytrzymaj BOOT 10 s.
- **Zły port albo prędkość.** Wybierz port płytki modułu i 115200 bodów; przypadkowe znaki w konsoli oznaczają złą prędkość. Na płytkach z dwoma gniazdami (DevKitC) dziennik idzie na oba, a polecenia przyjmuje tylko „UART” (wynika z konfiguracji programu; na płytce sprawdzony tylko port mostka CH340).
- **Płytka z samym USB (XIAO ESP32-C6).** Jej port nie przyjmuje poleceń, więc „Zapytaj moduł” nic nie da: poczekaj do 30 s na baner albo naciśnij RESET na płytce.
- **To nie moduł.** Strona rozpoznaje konsolę radia Thread i bramki i mówi o tym wprost; płytka bez firmware modułu nic takiego nie wypisze: wgraj moduł jeszcze raz.

**Stan sprawdzenia (13.12.2026):** na module ESP32-C5 (CH340, UART0) i bramce testowej: rozpoznawanie kodu i stanu sprawdzone na prawdziwych zapisach konsoli modułu (start niesparowany i sparowany, `otap status`, `otap code`, odłączenie i ponowne parowanie), ramka na stronie wgrywania w Chromium na tych zapisach (Web Serial zastąpiony atrapą portu), a pełna ścieżka na sprzęcie: „Odłącz dostawcę” w panelu, restart modułu po usunięciu sieci Matter i ogłaszanie z tym samym kodem, kod odczytany logiką strony z konsoli modułu, panel otwarty z `#kod=...` po zalogowaniu (pole wypełnione, fragment usunięty), parowanie przyciskiem, moduł online, ACL zapisane, sprawdzenie DCL ruszyło samo. **Niesprawdzone:** prawdziwy port Web Serial w Chrome z modułem (sama obsługa portu jest ta sama co dotąd w zakładce Debug), płytki ESP32-C6 i XIAO ESP32-C6 z samym USB.

Z konsoli: `m2s pair <kod> otaprovider`.

Moduł ma testowy certyfikat urządzenia Matter, którego nie ma w rejestrze DCL. Zwykłe parowanie na stronie Urządzenia go odrzuci. Przy przycisku „Sparuj dostawcę” bramka przyjmuje taki certyfikat wyłącznie od urządzenia, które podaje się jako dostawca Matter2Supla (VID 0xFFF1, PID 0x8000). Inne urządzenie z testowym certyfikatem nadal nie przejdzie.

**„Odłącz dostawcę”** usuwa moduł z bramki: bramka zapomina jego numer i usuwa z modułu swoją sieć Matter. Moduł uruchamia się wtedy ponownie i czeka na parowanie z tym samym kodem (sprawdzone 13.12.2026 na ESP32-C5; ponowne parowanie nadaje modułowi nowy numer węzła). Gdy moduł był offline, przywróć jego ustawienia fabryczne ręcznie: przycisk BOOT przytrzymany 10 s (na sprzęcie jeszcze niesprawdzone).

## Lista urządzeń i dostępne wersje

![Panel: aktualizacje urządzeń](../img/panel-ota-urzadzenia.png)

Sekcja **„Urządzenia”** pokazuje sparowane urządzenia (kanały, grupy świateł, piloty) z obecną wersją firmware. Pod nazwą wersji jest jej numer (`SoftwareVersion`). Kolumna **„Dostępna”**:

| Napis | Znaczenie |
| --- | --- |
| wersja na zielono i rozmiar pliku | jest nowsza wersja z plikiem do pobrania; przycisk „Aktualizuj” |
| aktualna | w DCL nie ma nowszej wersji |
| producent nie udostępnia pliku w DCL | rejestr zna nowszą wersję, ale bez pliku (puste `otaUrl`) albo nie dla obecnej wersji urządzenia |
| producent nie publikuje modelu w DCL | rejestr nie zna modelu (HTTP 404) |
| bez aktualizacji przez Matter (brak OTA Requestor) | urządzenia nie da się aktualizować tą drogą |
| urządzenie jeszcze nie odpowiedziało | bramka nie odczytała jeszcze wersji i listy klastrów (po starcie bramki albo po aktualizacji jej firmware, do pierwszego połączenia z urządzeniem) |
| nie sprawdzano | rejestru DCL jeszcze nie sprawdzano |
| błąd zapytania do DCL | brak połączenia z rejestrem; spróbuj później |

Bramka sprawdza rejestr DCL tylko wtedy, gdy ma sparowany moduł dostawcy: zaraz po jego sparowaniu, potem raz na dobę razem ze sprawdzaniem nowej wersji własnego firmware (po restarcie pierwszy raz ok. 10 min po starcie) i po kliknięciu **„Sprawdź dostępne wersje”**. Bez modułu strona `/ota-urzadzenia` pokazuje tylko opis i formularz parowania (bez listy urządzeń i przycisków), a bramka nie wysyła do DCL żadnych zapytań. Wysyła tylko publiczne numery producenta i modelu (VID i PID), np. `https://on.dcl.csa-iot.org/dcl/model/versions/4476/36874`. Wynik jest tylko w pamięci RAM.

Rozmiar pliku jest ważny dla płytki XIAO: plik większy niż 1600 KB nie zmieści się w jej pamięci. Bramka nie wie, jaką płytkę ma dostawca. Za duży plik dostawca odrzuci przed pobraniem, a powód wypisze na swojej konsoli (`otap status`).

## Aktualizacja

1. Kliknij **„Aktualizuj”** przy urządzeniu. Przycisk jest też przy urządzeniach z napisem „nie sprawdzano”, „błąd zapytania do DCL” i „producent nie udostępnia pliku w DCL”: wtedy dostawca sam zapyta rejestr i, jeśli pliku nie ma, odpowie urządzeniu, że aktualizacji nie ma.
2. Bramka sprawdza, czy dostawca jest sparowany, online i ma zapisane uprawnienia oraz czy urządzenie ma klaster OTA Requestor. Jeśli coś się nie zgadza, strona mówi wprost, czego brakuje.
3. Urządzenie zasilane z sieci dostaje od razu wskazanie dostawcy (polecenie `AnnounceOTAProvider`). Pyta go o aktualizację, pobiera plik, wgrywa go i uruchamia się ponownie.
4. Urządzenie na baterii, które śpi długo (np. pilot BILRESA): strona prosi o **naciśnięcie przycisku na urządzeniu** (pilot: dowolny przycisk albo obrót pokrętła). Bramka czeka do 15 minut. Po naciśnięciu prosi urządzenie, żeby nie zasypiało, i wskazuje mu dostawcę. W czasie pobierania co 15 s ponawia prośbę o pozostanie aktywnym.
5. Sekcja **„Bieżąca aktualizacja”** pokazuje stan urządzenia (zapytanie do dostawcy, pobieranie, wgrywanie), postęp w procentach i opis. Strona odświeża się co 5 s.
6. Aktualizacja jest udana dopiero wtedy, gdy bramka odczyta z urządzenia nową wersję. Wynik trafia do sekcji **„Ostatnie aktualizacje”** (tylko do restartu bramki) i do dziennika.

Zasady:

- Naraz trwa jedna aktualizacja. Kolejne czekają w kolejce (do 32; strona pokazuje pierwsze 8).
- **Aktualizacja zbiorcza.** Przy urządzeniach z dostępną wersją jest pole wyboru. Pod tabelą są przyciski z nazwami typów urządzeń (zaznaczają albo odznaczają wszystkie urządzenia danego typu), „Wszystkie”, „Odznacz” i **„Aktualizuj zaznaczone”**, które wstawia zaznaczone urządzenia do kolejki. Zaznaczenie przetrwa odświeżanie strony. Urządzenia na baterii też można zaznaczyć, ale każde trzeba obudzić przyciskiem, gdy przyjdzie jego kolej (bramka czeka 15 minut).
- **Kolejność.** Kolejka bierze najpierw urządzenia tego samego typu co poprzednie. Dostawca trzyma jeden plik naraz: pierwsze urządzenie danego typu czeka ok. 2 minut, aż dostawca pobierze plik z internetu, kolejne dostają go od razu.
- **Ponawianie.** Gdy próba nie uda się z przyczyny przejściowej (pobieranie przerwane albo zatrzymane, urządzenie zrestartowało się w trakcie, zniknęło z sieci na ponad 5 minut, nie zapytało dostawcy w ciągu 10 minut), bramka sama ponawia aktualizację, łącznie najwyżej 5 prób na jedno zlecenie. Ponowienie rusza najwcześniej minutę po porażce. W tym czasie idą inne zlecenia tego samego typu; do innego typu kolejka przechodzi dopiero, gdy żadne zlecenie bieżącego typu nie czeka na ponowienie. Strona pokazuje „Próba N z 5” i powód porażki poprzedniej próby, a „Ostatnie aktualizacje” jeden wpis na zlecenie z liczbą prób. Powiadomienie Pushover przychodzi tylko o wyniku końcowym.
- Bez ponawiania kończą się: brak nowszej wersji albo pliku w DCL, odpowiedź dostawcy „brak aktualizacji”, brak dostawcy lub jego uprawnień, odrzucenie polecenia przez urządzenie, brak naciśnięcia przycisku na urządzeniu na baterii, brak potwierdzenia nowej wersji po wgraniu, limit 60 minut jednej próby, „Przerwij i wyczyść kolejkę”.
- **Urządzenie offline.** Zlecenie dla urządzenia, które bramka widzi jako offline, czeka w kolejce, aż urządzenie wróci (najwyżej 30 minut), i nie zużywa przy tym próby; to samo, gdy urządzenie offline nie odebrało wskazania dostawcy. Inne zlecenia w tym czasie idą normalnie. Całe zlecenie ze wszystkimi próbami ma limit 4 godzin od początku pierwszej próby (czekanie w kolejce się nie liczy). Kolejka i zaplanowane ponowienia są tylko w pamięci: restart bramki je kasuje (zlecenie trzeba wtedy dodać od nowa).
- Limit jednej próby to 60 minut. Urządzenie na baterii pobiera plik przez Thread wolno: pilot BILRESA (ok. 840 KB) może potrzebować kilkunastu minut albo więcej. Przerwana łączność zaczyna pobieranie od zera.
- **„Przerwij i wyczyść kolejkę”** kończy śledzenie w bramce. Urządzenie, które już pobiera plik, może dokończyć aktualizację samo.
- Gdy dostawca nie odpowiada na zapytanie urządzenia od razu (sprawdza DCL albo pobiera plik z serwera producenta), urządzenie pyta ponownie po ok. 2 minutach.
- Gdy urządzenie przerwie próbę, ale samo spróbuje ponownie (np. po restarcie modułu dostawcy), bramka czeka na to 2 minuty i śledzi dalej. Strona pokazuje wtedy „bramka czeka 2 minuty, czy zacznie ponownie samo”.
- Żarówka KAJPLATS E27 (plik 1.1.0, ok. 734 KB) pobierała plik ok. 5 minut; cała aktualizacja z restartem żarówki trwała ok. 6,5 minuty.
- Przy urządzeniu na baterii strona ostrzega, gdy bateria ma 30% lub mniej. Przy pilotach BILRESA słabe baterie przerywały pobieranie. Pomagały świeże baterie alkaliczne, pilot blisko routera Thread i wyjęcie baterii na 30 s po nieudanej próbie.
- Bramka nie wpisuje dostawcy do ustawień urządzeń na stałe (`DefaultOTAProviders`). Urządzenia nie aktualizują się więc same, tylko po kliknięciu.

Powiadomienie Pushover o wyniku aktualizacji przychodzi przy zdarzeniu „dostępna nowa wersja firmware bramki, wynik aktualizacji urządzenia” ([Powiadomienia](powiadomienia.md)).

## Gdy coś nie działa

| Komunikat | Co zrobić |
| --- | --- |
| Brak dostawcy OTA | sparuj moduł (wyżej) |
| Dostawca OTA jest offline | sprawdź zasilanie modułu i zasięg Wi-Fi; bramka łączy się z nim co 30 s |
| Dostawca nie ma zapisanych uprawnień dla urządzeń (ACL) | bramka ponawia zapis co 10 min (do 5 razy); jeśli nie pomaga, odłącz dostawcę, przywróć ustawienia fabryczne modułu i sparuj go ponownie |
| Węzeł nie ma klastra OTA Requestor | urządzenia nie da się aktualizować przez Matter |
| Urządzenie nie odebrało wskazania dostawcy | urządzenie jest offline; sprawdź je na stronie Urządzenia |
| Urządzenie nie zapytało dostawcy w ciągu 10 minut | urządzenie nie łączy się z dostawcą; urządzenia Thread łączą się z nim przez router graniczny bramki |
| Dostawca nie dał urządzeniu pliku | w DCL nie ma nowszej wersji dla tego urządzenia, plik jest za duży dla płytki dostawcy albo pobieranie się nie udało; szczegóły na konsoli dostawcy (`otap status`) |
| Urządzenie przerwało aktualizację: nie połączyło się z modułem aktualizacji albo nie dostało od niego odpowiedzi | urządzenie zapytało o aktualizację, ale jego zapytanie nie dotarło do modułu (urządzenia Thread łączą się z modułem przez router graniczny bramki i sieć Wi-Fi). Bramka sama ponawia (do 5 prób). Gdy wszystkie się nie udadzą: sprawdź, czy moduł i bramka są w tej samej sieci Wi-Fi (nie w sieci dla gości, bez izolacji klientów w routerze). Konsola modułu zapisana w trakcie próby pokaże, czy zapytanie urządzenia w ogóle do niego dotarło. Od 0.1.35 dane diagnostyczne bramki (`/dev`, sekcja „Router graniczny Thread”) pokazują, czy bramka widzi moduł w mDNS, jakie ma adresy i czy urządzenia Thread mają do nich trasę, a także inne routery graniczne Thread w sieci Wi-Fi |
| Urządzenie przerwało aktualizację: nie połączyło się z modułem aktualizacji: router Wi-Fi ogłasza nieprawidłowy prefiks IPv6 | od 0.1.36. Router sieci domowej ma włączone IPv6, ale ogłasza prefiks z samych zer (`0:0:0:0::/64`), zwykle gdy nie dostaje prefiksu od operatora. Router graniczny bramki przyjmuje go wtedy jako prefiks sieci Wi-Fi i nie ogłasza własnego, więc moduł aktualizacji nie ma adresu, pod który dotrą urządzenia Thread. Napraw IPv6 w routerze (włącz IPv6 od operatora) albo wyłącz w nim IPv6 w sieci lokalnej (ogłoszenia RA, SLAAC), potem uruchom ponownie bramkę i moduł. W danych diagnostycznych (`/dev`, sekcja „Router graniczny Thread”) widać wtedy wiersz „UWAGA” przy prefiksie on-link, a na konsoli modułu ostrzeżenie `otap_net` i adres oznaczony jako nieprawidłowy w `otap status`. Od 0.1.37 bramka pomija taki prefiks i ogłasza w sieci Wi-Fi własny, więc aktualizacje działają mimo błędu routera i ten komunikat nie powinien się pojawiać. W danych diagnostycznych zostaje wiersz „pominięte prefiksy on-link” z ostrzeżeniem „UWAGA”. Router i tak warto naprawić, bo inne urządzenia w sieci domowej też dostają z niego adresy, które nigdzie nie prowadzą |
| Urządzenie przerwało aktualizację: błąd pobierania | bramka sama ponawia (do 5 prób); gdy wszystkie się nie udadzą: słaby zasięg albo bateria, spróbuj później. Żarówki KAJPLATS 1.0.28 często przestają pobierać w połowie pliku i po ok. 6 minutach zgłaszają ten błąd; kolejna próba zaczyna od zera |
| Pobieranie przerwane: urządzenie uruchomiło się ponownie albo straciło łączność | bramka sama ponawia (do 5 prób); dostawca ma już plik. Żarówka, która po przerwanej aktualizacji zniknęła z sieci (offline na stronie Urządzenia), wraca po wyłączeniu i włączeniu zasilania |

Konsola bramki: `m2s ota list`, `m2s ota check`, `m2s ota start <węzeł>`, `m2s ota status`, `m2s ota stop`, `m2s ota forget` ([Konsola szeregowa](../informacje/konsola.md)). Stan dostawcy, wynik DCL i ostatnie aktualizacje są też w [danych diagnostycznych](../informacje/dane-diagnostyczne.md).
