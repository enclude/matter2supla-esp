# Kopia zapasowa konfiguracji bramki

Cała konfiguracja bramki leży w pamięci ESP32-S3: sparowane urządzenia Matter i klucze, sieć Thread, tożsamość i ustawienia SUPLA, Wi-Fi, kanały, grupy, piloty, reguły (z oknami godzinowymi), ustawienia powiadomień i hasło panelu. Radio Thread (C5 albo C6) nie przechowuje nic. Kopia zapasowa pozwala po awarii albo wymianie S3 odtworzyć bramkę bez ponownego parowania urządzeń.

## Pobranie kopii

Panel, strona **Kopia zapasowa** (`/kopia`: „Kopia” w nawigacji panelu albo „Kopia zapasowa” na stronie głównej), przycisk „Pobierz kopię”. Przeglądarka zapisuje plik z datą pobrania w nazwie, na przykład `matter2supla-kopia-2026-12-13.m2s` (kilka-kilkanaście KB; od wersji 0.1.30, wcześniej zawsze `matter2supla-kopia.m2s`).

![Panel: kopia zapasowa](../img/panel-kopia.png)

Na zrzucie bramka z utworzoną siecią Thread: odtworzenie jest wtedy niedostępne, a strona to wyjaśnia. Na świeżej bramce w tym miejscu jest wybór pliku i przycisk „Wyślij plik i odtwórz”. Pod spodem jest sekcja „Stan początkowy” (od wersji 0.1.33, opis niżej) z polem na słowo potwierdzenia RESET.

- **Pobieraj kopię po każdym parowaniu i większej zmianie.** Urządzeń sparowanych później w starszej kopii nie ma i po odtworzeniu trzeba je dodać ponownie.
- **Plik nie jest zaszyfrowany.** Zawiera hasło Wi-Fi, klucze sieci Thread, Matter i SUPLA oraz klucze Pushover, jeśli używasz [powiadomień](powiadomienia.md). Przechowuj go jak hasło.
- W kopii nie ma kalibracji radia (jest właściwa dla egzemplarza układu), dzienników diagnostycznych ani losowego identyfikatora [licznika działających bramek](aktualizacje.md#licznik-działających-bramek): bramka odtworzona z kopii tworzy własny, żeby dwie płytki nie zgłaszały się jako jedna. Samo ustawienie licznika (włączony albo wyłączony) jest w kopii.

## Odtworzenie

Odtworzenie zastępuje **całą** konfigurację bramki, dlatego panel pozwala na nie tylko na świeżej bramce: bez utworzonej sieci Thread i bez sparowanych urządzeń. Na bramce z siecią Thread albo z urządzeniami strona pokazuje wyjaśnienie zamiast formularza. Taką bramkę można doprowadzić do stanu świeżej na dwa sposoby: przyciskiem w panelu (od wersji 0.1.33, bez wymazywania flash) albo wgraniem firmware z wymazaniem.

### Na działającej bramce: stan początkowy

1. Pobierz aktualną kopię („Pobierz kopię”), nawet jeśli zamierzasz odtworzyć starszą: to jedyny zapis obecnej konfiguracji.
2. W sekcji **Stan początkowy** na stronie `/kopia` wpisz `RESET` i kliknij „Przywróć bramkę do stanu początkowego”.
3. Bramka uruchamia się ponownie i usuwa konfigurację. Po ok. 45 s strona `/kopia` otwiera się sama, z komunikatem „bramka wróciła do stanu początkowego” i formularzem odtworzenia.
4. Wybierz plik `.m2s` i kliknij „Wyślij plik i odtwórz”.

Czyszczenie **zostawia** Wi-Fi (sieć, hasło i ustawienia adresu), hasło panelu, tryb anteny (XIAO), ustawienie [licznika działających bramek](aktualizacje.md#licznik-działających-bramek) z jego identyfikatorem i dzienniki startów. Bramka zostaje więc pod tym samym adresem w sieci domowej i nie trzeba łączyć się z jej punktem dostępowym. **Usuwa** wszystko inne: sieć Thread, sparowane urządzenia Matter i ich klucze, grupy, piloty, kanały i ich nazwy, reguły, powiadomienia i konto SUPLA (e-mail, serwer, GUID i AuthKey; bramka tworzy nowy GUID). Urządzenia sparowane z bramką wrócą tylko z kopii, która je zawiera; pozostałe trzeba zresetować i sparować od nowa.

Czyszczenie korzysta z tego samego mechanizmu co odtworzenie: do poczekalni trafia plik z samymi zachowywanymi wpisami, a przy starcie bramka kasuje NVS i zapisuje tylko je. Zanik zasilania w trakcie nie zostawia konfiguracji w połowie.

### Na wymazanej bramce

1. Wgraj firmware bramki ze [strony wgrywania](https://matter2supla-esp.zjawa.tech) z zaznaczonym „Erase device” (wersja taka sama albo nowsza niż ta, z której pochodzi kopia).
2. Połącz się z siecią `Matter2Supla-XXXX`, otwórz `192.168.4.1` i ustaw hasło panelu (dowolne; po odtworzeniu wraca hasło z kopii).
3. Otwórz `/kopia`, wybierz plik `.m2s` i kliknij „Wyślij plik i odtwórz”.
4. Bramka sprawdza plik, uruchamia się ponownie i odtwarza konfigurację. Potem łączy się z siecią Wi-Fi zapisaną w kopii i jest dostępna pod adresem z tej sieci, z hasłem panelu z kopii.

Zasady:

- **Stara i nowa bramka nie mogą działać jednocześnie.** Miałyby tę samą tożsamość w Matter, Thread i SUPLA.
- **Sieci Thread nie twórz przed odtworzeniem.** Po kliknięciu „Utwórz sieć Thread” import jest zablokowany; wtedy użyj przycisku „Przywróć bramkę do stanu początkowego”.
- Połączenie świeżej bramki z siecią Wi-Fi przed odtworzeniem nie blokuje importu (blokują go tylko sieć Thread i sparowane urządzenia). Można więc ustawić Wi-Fi w panelu w punkcie dostępowym albo z [konsoli](../informacje/konsola.md) przez USB (`matter esp m2s passwd <hasło>`, `matter esp wifi connect <sieć> <hasło>`) i wysłać plik na `/kopia` pod adresem z sieci domowej.
- Plik uszkodzony, ucięty albo pochodzący z nowszego firmware bramka odrzuca i nic nie zmienia.
- Odtworzenie wymaga działającego radia: w trybie ratunkowym panel nie jest dostępny.

## Podgląd i zmiana pliku w przeglądarce

Pod adresem <https://matter2supla-esp.zjawa.tech/file> (bez odnośnika na stronie wgrywania) jest przeglądarka i prosty edytor pliku `.m2s`. Wybierz plik albo przeciągnij go na stronę: pokaże wersję firmware z nagłówka, wynik sprawdzenia sumy SHA-256 i czytelne sekcje (Wi-Fi, konto SUPLA, kanały, grupy świateł, piloty i ich akcje, reguły czujników, reguły progowe, powiadomienia, licznik bramek), a pod nimi wszystkie wpisy pliku z typem, długością i wartością.

Na zrzucie kopia bramki testowej z firmware 0.1.39 (17.12.2026; nazwa sieci, serwer i e-mail podmienione na przykładowe, sekrety zakryte jak domyślnie):

![Edytor kopii zapasowej z kopią bramki testowej](../img/wgrywanie-edytor-kopii.png)

- **Plik nie opuszcza przeglądarki.** Strona czyta, sprawdza i składa go lokalnie (JavaScript, suma z WebCrypto); niczego nie wysyła na serwer.
- **Sekrety są zakryte** (hasło Wi-Fi, GUID i AuthKey SUPLA, klucze Pushover, dane Matter i Thread) i pokazują się dopiero po kliknięciu „pokaż”. Nie pokazuj ekranu z odkrytymi sekretami.
- **Co można zmienić:** nazwy kanałów i pilotów; odłączenie kanału, usunięcie kanałów i nową tożsamość SUPLA ([niżej](#odłączanie-i-usuwanie-kanałów)); włączenie, wyłączenie i usunięcie reguł czujników, reguł progowych i reguł powiadomień; próg i czas trwania reguł progowych; tekst i priorytet powiadomień; ustawienia powiadomień (włączenie, zdarzenia bramki, czas niedostępności, próg baterii); licznik bramek; nazwę i hasło sieci Wi-Fi; serwer i e-mail SUPLA. Zakresy i długości są takie jak w panelu (np. nazwa kanału do 32 znaków, czas trwania 0-240 min, próg mocy do 100 kW).
- **Okna godzinowe reguł** (od firmware 0.1.32, klucze `rwin` i `lwin`) edytor pokazuje przy regule („w godzinach 22:00-6:00, pn-pt”), ale ich nie zmienia; usunięcie reguły albo kanału zostawia okna pozostałych reguł bez zmian (reguła wskazuje swoje okno numerem rekordu, który przechodzi razem z nią). Kopia z oknami odtworzona na firmware starszym niż 0.1.32: reguły działają bez okna, o każdej porze.
- **Czego nie można:** dodawać reguł i kanałów, zmieniać okien godzinowych i kolejności kanałów, zmieniać danych Matter i Thread. Są tylko w widoku surowym.
- „Pobierz zmieniony plik” zapisuje plik z dopiskiem `-zmieniony` w nazwie i nową sumą SHA-256. Wpisy, których edytor nie zmienia, trafiają do pliku bajt w bajt, w tej samej kolejności; plik pobrany bez zmian jest identyczny z wczytanym.
- Plik uszkodzony (zła suma albo struktura) strona tylko pokazuje, bez edycji i zapisu. Plik z firmware nowszego niż znane edytorowi ma tylko widok surowy.
- Zmieniony plik odtwarza się jak każdą kopię (wyżej), czyli tylko na świeżo zainstalowanej bramce. Po odtworzeniu sprawdź w panelu, czy zmiany są widoczne.

Kod: `webflasher/site/file.html` i `file.js` (stała `KNOWN_FIRMWARE` i opis, co sprawdzić po zmianie zapisu w NVS).

### Odłączanie i usuwanie kanałów

Na zrzucie (kopia bramki testowej) zaznaczone są „usuń” przy kanałach 5 i 13; kanał 15, usunięty wcześniej w SUPLA Cloud, ma stan „usunięty z SUPLA (numer nie wraca)” i trafia na listę do usunięcia razem z nimi (opis niżej):

![Edytor kopii: kanały z przyciskami „Odłącz”, kanał usunięty z SUPLA i podgląd usuwania (kopia bramki testowej)](../img/wgrywanie-edytor-kanaly.png)

Tabela „Kanały SUPLA” ma kolumnę „Działania”. Są w niej dwie różne operacje:

**„Odłącz”** działa dokładnie jak w panelu bramki ([Zamiana i odłączanie urządzeń](kanaly.md#zamiana-i-odłączanie-urządzeń)). Numery kanałów się nie zmieniają, tożsamość SUPLA też nie:

- urządzenie odłącza się w całości: wszystkie jego kanały zostają w SUPLA jako wolne (offline), węzeł znika z grup świateł, a usunięte z grup żarówki trafiają na listę do ponownego dodania; nazwy kanałów, reguły i opisy urządzenia zostają,
- kanał wirtualny jest usuwany jak przyciskiem „Usuń” w panelu: kanał zostaje wolny, znikają jego nazwa, stan oraz reguły czujników i progowe, akcje pilotów i reguły powiadomień, które go dotyczą; nowy kanał wirtualny tego rodzaju może go później przejąć.

Przed zmianą okno pokazuje, co dokładnie zniknie.

**„Usuń”** (pole przy kanale) naprawdę usuwa kanały z pliku, a pozostałe dostają kolejne numery. Pod tabelą pojawia się podgląd: kanały do usunięcia, nowe numery pozostałych kanałów, reguły i reguły powiadomień do usunięcia (te, które wskazują usuwany kanał jako źródło, cel albo warunek), akcje pilotów zmieniane na „brak”, usuwane grupy świateł i urządzenia, które zostaną sparowane bez kanału. Edytor przenumerowuje wszystkie miejsca, w których bramka zapisuje numer kanału:

- kolejność kanałów (`m2s/devs`), numery grup świateł i kanałów wirtualnych w ich wpisach,
- nazwy kanałów (`cn<nr>`), stan żarówek wirtualnych (`vl<nr>`), pozycję i czasy przejazdu rolet na przekaźnikach (`rc<nr>`), stan przełączników wirtualnych (`vstate`, bit = numer kanału),
- akcje pilotów (`remotes`), reguły czujników (`rules`: źródło, cel i warunek), reguły progowe (`lrules`: źródło, cel i warunek), reguły powiadomień o czujnikach i progach (`pushr`). Okna godzinowe (`rwin`, `lwin`) nie zawierają numerów kanałów i zostają bez zmian.

Urządzenie, które traci wszystkie kanały, zostaje sparowane i trafia na listę „sparowane bez kanału” w Zaawansowanych (`spare`), skąd można mu później dodać kanały albo użyć go do zamiany.

Pojedynczy kanał bez zmiany tożsamości i bez przenumerowania usuwa się w SUPLA Cloud albo w panelu bramki od firmware 0.1.39 ([Usuwanie kanałów SUPLA](kanaly.md#usuwanie-kanałów-supla)). Edytor tego nie robi: jego usuwanie przenumerowuje kanały, więc wymaga nowego urządzenia w SUPLA.

**Usunięcie kanałów w edytorze zawsze nadaje bramce nową tożsamość SUPLA** (nowy losowy GUID i AuthKey z `crypto.getRandomValues`). Serwer SUPLA nie przyjmuje urządzenia o tym samym GUID z innym zestawem kanałów (sprawdzone niżej, „Konflikt kanałów”). Dlatego:

- w SUPLA Cloud powstaje **nowe urządzenie**; na koncie musi być włączona rejestracja nowych urządzeń,
- stare urządzenie zostaje na koncie jako niepołączone: **usuń je ręcznie** w SUPLA Cloud,
- przepadają nazwy, lokalizacje, ikony, sceny, harmonogramy, linki bezpośrednie, powiązania w aplikacji i historia pomiarów wszystkich kanałów oraz ustawienia kanałów z SUPLA Cloud (np. czasy przejazdu rolet); edytor usuwa też z pliku ustawienia kanałów zapisane przez supla-device (przestrzeń `supla`, klucze z numerem kanału),
- urządzenia Matter zostają sparowane z bramką i nie trzeba ich parować ponownie; nazwy kanałów z panelu zostają i firmware od 0.1.29 wysyła je do SUPLA jako [nazwy początkowe](kanaly.md#nazwy-początkowe-w-supla) nowych kanałów.

Przycisk „Usuń kanały i utwórz nowe urządzenie w SUPLA” działa dopiero po zaznaczeniu „Rozumiem skutki”. W sekcji „Konto SUPLA” jest też osobna operacja **„Nadaj nowy GUID i AuthKey”** bez zmiany kanałów (np. żeby zacząć w SUPLA od czystego urządzenia); skutki w SUPLA Cloud są te same.

Plik z nową tożsamością odtwarza się jak każdą kopię, na wymazanej bramce. Oryginalnego pliku nie odtwarzaj potem na innej bramce działającej równocześnie: dwie bramki z tymi samymi urządzeniami Matter przeszkadzałyby sobie.

Usuwania kanałów z końca listy bez nowej tożsamości edytor nie oferuje: serwer SUPLA odrzucił taką bramkę (niżej, próba B; bramka bez flag usuwania kanałów).

Kanały usunięte z SUPLA w bramce (firmware od 0.1.39) są w tabeli w stanie „usunięty z SUPLA (numer nie wraca)”. Usunięcie kanałów w edytorze usuwa je razem z wybranymi (nowe urządzenie w SUPLA nie potrzebuje ich numerów) i kasuje zapisany stan rejestracji kanałów i listę usuniętych kanałów (klucze `chst` i `chret`); to samo robi „Nadaj nowy GUID i AuthKey”. Bramka zaczyna wtedy od stanu nieznanego i zapisuje go po pierwszej udanej rejestracji.

**Kopia a usunięte kanały.** Kopia zawiera stan kanałów z chwili jej zrobienia. Jeśli po zrobieniu kopii usunięto kanał w SUPLA Cloud, odtworzona kopia ma ten kanał z powrotem: serwer zgłosi konflikt kanałów, a bramka wycofa go jeszcze raz sama (jeśli kopia zawiera zapis, że serwer go przyjął). Jeśli kanał usunięto w panelu bramki, a w Cloud nie, odtworzenie kopii sprzed usunięcia przywraca bramkę w SUPLA.

#### Stan sprawdzenia usuwania kanałów

Logika (13.12.2026): sprawdzona w Node na pliku przykładowym (18 kanałów: grupy, przekaźnik z licznikiem, czujniki, roleta na przekaźnikach, wszystkie rodzaje kanałów wirtualnych, kanał odłączony, piloty, reguły czujników i progowe, reguły powiadomień) i na prawdziwej kopii z bramki testowej. Po każdym odłączeniu i usunięciu (pojedyncze kanały, grupy, kanały z początku, środka i końca, 200 losowych zestawów) niezależny sprawdzacz potwierdził poprawną sumę i strukturę, to, że każda reguła, akcja pilota i reguła powiadomienia wskazuje ten sam kanał co przed zmianą (po nowym numerze) albo została usunięta razem z kanałem, kolejne numery grup i kanałów wirtualnych oraz to, że wpisy bez związku ze zmianą są bajt w bajt takie same. Strona sprawdzona w Chromium (odłączenie, zaznaczenie, podgląd, potwierdzenie, pobranie; po wczytaniu pliku bez żadnych żądań sieciowych).

Na bramce testowej (XIAO ESP32-S3, 16 kanałów, 15 urządzeń Matter, 4 piloty, moduł aktualizacji urządzeń), za każdym razem wymazanie flash, wgranie firmware i odtworzenie pliku z edytora:

- **Próba A, odłączenie kanału wirtualnego 15** (żarówka RGB): bramka zarejestrowała się w SUPLA z 16 kanałami jak przed próbą (ten sam GUID), kanał 15 był „kanał wirtualny usunięty, kanał wolny (offline)”, reszta kanałów, urządzeń, pilotów i moduł aktualizacji bez zmian.
- **Próba B, usunięcie ostatniego kanału (15) bez zmiany GUID:** serwer SUPLA odpowiadał przy każdej próbie rejestracji (15 kanałów) statusem **„Konflikt kanałów”** (kod 27), więc bramka nie łączyła się z SUPLA. Dlatego edytor nie ma usuwania bez nowej tożsamości.
- **Próba C, usunięcie kanału 13 ze środka (ściemniacz wirtualny) z nowym GUID i AuthKey:** w pliku były dodatkowo wyłączona reguła czujnika z kanałem 14, akcja pilota na kanał 15 i wyłączona reguła powiadomienia o kanale 15. Po odtworzeniu bramka miała 15 kanałów, dawne kanały 14 i 15 jako 13 i 14 (z nazwami i stanem), regułę z kanałem 13, akcję pilota na kanał 14 i regułę powiadomienia o kanale 14; urządzenia Matter, grupy świateł i piloty działały bez ponownego parowania, moduł aktualizacji był online z zapisanymi uprawnieniami. Serwer SUPLA odpowiadał jednak statusem **„Rejestracja urządzeń wyłączona”** (kod 31): na koncie testowym rejestracja nowych urządzeń była wyłączona, więc nowe urządzenie nie powstało. To potwierdza, że serwer traktuje bramkę z nowym GUID jako nowe urządzenie (bez konfliktu kanałów), ale **sama rejestracja nowego urządzenia, nazwy początkowe kanałów w SUPLA Cloud i usunięcie starego urządzenia nie były sprawdzone**.

Po próbach bramkę wymazano i odtworzono oryginalny plik (stary GUID).

Stan sprawdzenia (13.12.2026): logika pliku sprawdzona w Node na prawdziwej kopii z bramki testowej (suma, plik zapisany bez zmian identyczny z oryginałem, poprawna suma i struktura po zmianie nazwy kanału i progu reguły progowej, odrzucanie wartości spoza zakresu i plików uszkodzonych), a strona w Chromium (wczytanie, zmiana nazwy, pobranie; strona po wczytaniu pliku nie wysyła żadnych żądań poza plikami kroju pisma).

**Odtworzenie zmienionego pliku na bramce sprawdzone 13.12.2026** (bramka testowa XIAO ESP32-S3, firmware 0.1.28-24-g5f3f79f: 16 kanałów, 15 urządzeń Matter, 2 grupy świateł, 4 piloty, reguła czujnika, moduł aktualizacji urządzeń). W stronie `/file` w Chromium zmieniono nazwę kanału wirtualnego, nazwę kanału gniazdka, nadano nazwę kanałowi bez nazwy (nowy wpis `cn4` na końcu pliku), nadano nazwę pilotowi (zmiana rekordu w blobie `remotes`) i wyłączono regułę czujnika. Plik z edytora odtworzono na wymazanej bramce (177 wpisów). Wszystkie pięć zmian było widać w panelu i w danych diagnostycznych, a reszta się nie zmieniła: Wi-Fi, SUPLA (rejestracja po 7-9 s od startu), 16 kanałów tego samego rodzaju, ta sama sieć Thread (kanał 14, bramka znów routerem z tym samym RLOC16), urządzenia online bez ponownego parowania, piloty połączone, moduł aktualizacji online z zapisanymi uprawnieniami. Potem bramkę wymazano jeszcze raz i odtworzono plik oryginalny: wróciły pierwotne nazwy i włączona reguła. **Niesprawdzone:** reguły progowe i reguły powiadomień z prawdziwej kopii (kopia testowa ich nie ma; sprawdzone na rekordach zbudowanych według układu z firmware), zmiana Wi-Fi, serwera i e-maila SUPLA w edytorze.

## Jak to działa

Plik to lista wpisów NVS (przestrzenie `chip-config`, `chip-counters`, `CHIP_KVS`, `openthread`, `nvs.net80211`, `supla`, `m2s`) z nagłówkiem (wersja formatu i firmware) i sumą SHA-256 na końcu. Pomijane są przestrzeń `phy` i klucze `bootlog`, `bootlog2`, `bootfail`, `rstlog`, `stat_id` z przestrzeni `m2s`.

Import ma dwa etapy, żeby nie zapisywać NVS pod pracującym Matter i Thread. Panel zapisuje plik w nieużywanej partycji OTA i sprawdza go (struktura, suma, wersja). Dopiero poprawny plik dostaje znacznik i bramka restartuje się. Przy starcie bramka ponownie sprawdza plik i rezerwuje pamięć na odtworzenie wpisów i danych konta SUPLA. Jeśli zabraknie pamięci lub nie uda się przygotować NVS, bramka pomija odtwarzanie i pozostawia bieżącą konfigurację bez zmian. Panel informuje o tym na stronie „Kopia”. Aby ponowić próbę, wgraj plik ponownie.

Dopiero po przygotowaniu wszystkich buforów bramka kasuje NVS i zapisuje wpisy z kopii. Znacznik znika na końcu, więc po zaniku zasilania w trakcie odtwarzanie powtarza się przy następnym starcie. Kod: `gateway/main/m2s_backup.cpp`.

Gdy zapis wpisów się nie uda (np. zabraknie miejsca w NVS), bramka kasuje NVS, żeby nie zostać z konfiguracją odtworzoną w połowie, ale zapisuje z powrotem konto SUPLA: GUID, AuthKey, e-mail i serwer z kopii, a gdy ich w kopii nie ma, sprzed odtwarzania (przy czyszczeniu do stanu początkowego konto nie wraca). Strona „Kopia” pisze wtedy, że konto zostało zachowane. Po ustawieniu Wi-Fi bramka łączy się z SUPLA Cloud jako to samo urządzenie, z reakcjami, powiadomieniami i scenami.

Ochrona tożsamości SUPLA: nowy GUID i AuthKey dostaje tylko bramka bez konta SUPLA, czyli świeżo zainstalowana albo po czyszczeniu do stanu początkowego. Bramka, która ma zapisany e-mail albo serwer SUPLA, a nie ma GUID albo AuthKey (np. uszkodzone NVS), nie tworzy nowej tożsamości, bo w SUPLA Cloud byłaby nowym urządzeniem bez reakcji, powiadomień i scen starego. Nie łączy się wtedy z SUPLA (status 22, brak GUID), na każdej stronie panelu pokazuje ostrzeżenie z odnośnikiem do strony „Kopia”, a dane diagnostyczne mają wiersz `UWAGA`. Tożsamość wraca z kopii zapasowej. Kod: `gateway/main/m2s_config.cpp`.

Pamięć: plik jest wysyłany i odbierany porcjami, bufory są w PSRAM; wolna pamięć wewnętrzna się nie zmienia.

## Stan sprawdzenia

Sprawdzone 10.12.2026 na jednej bramce (ESP32-S3-DevKitC-1 N16R8, radio na ESP32-C6, jedno gniazdko IKEA GRILLPLATS z licznikiem): pobranie kopii, wymazanie konfiguracji, odtworzenie z pliku. Po odtworzeniu (116 wpisów, ok. 1 s) bramka wróciła do Wi-Fi i SUPLA, została liderem sieci Thread, a gniazdko zgłosiło się po ok. 1,5 min i raportowało pomiary bez ponownego parowania. Pliki uszkodzony, ucięty, z nowszą wersją firmware i przypadkowy zostały odrzucone, a import na bramce z siecią Thread został odmówiony.

Sprawdzone 11.12.2026: odtworzenie tej kopii (z firmware 0.1.21) na **innym egzemplarzu i innej płytce**, XIAO ESP32-S3 z radiem na XIAO ESP32-C6 (firmware 0.1.22), przy wyłączonej pierwotnej bramce. Plik wysłano przez sieć lokalną na bramkę bez sieci Thread i urządzeń. Po odtworzeniu (116 wpisów) bramka dostała z DHCP ten sam adres IP co przed odtworzeniem, została liderem sieci Thread po ok. 19 s, a gniazdko zgłosiło się po ok. 2 min 40 s i podało stan oraz pomiary bez ponownego parowania. Sterowania z SUPLA w tej próbie nie sprawdzano.

Sprawdzone 14.12.2026: **stan początkowy i odtworzenie bez wymazywania flash** na bramce testowej (XIAO ESP32-S3, radio XIAO ESP32-C6, 16 kanałów, sieć Thread, piloty, moduł aktualizacji urządzeń; firmware testowy przed wydaniem 0.1.33). Po „Przywróć bramkę do stanu początkowego” bramka uruchomiła się ponownie pod tym samym adresem, z tym samym hasłem panelu, bez sieci Thread, kanałów i konta SUPLA, z nowym GUID i AuthKey; ustawienia Wi-Fi i tryb anteny zostały bez zmian (plik czyszczenia ok. 11 KB, 56 wpisów). Formularz odtworzenia był od razu dostępny. Kopię pobraną tuż przed czyszczeniem odtworzono przez sieć domową (174 wpisy): sieć Thread na tym samym kanale i z tym samym RLOC16, rejestracja w SUPLA, 16 kanałów, a po ok. 5 min wszystkie urządzenia, które przed próbą były online, znów były online, razem z pilotem i modułem aktualizacji. Złe słowo potwierdzenia albo jego brak nic nie zmieniają (komunikat „Nie wyczyszczono…”), żądanie bez tokenu formularza jest odrzucane. **Niesprawdzone:** czyszczenie bramki z adresem statycznym i zanik zasilania w trakcie czyszczenia.

Sprawdzone 13.12.2026 na bramce z wieloma urządzeniami (XIAO ESP32-S3, radio XIAO ESP32-C6, 16 kanałów, 15 urządzeń, 4 piloty, moduł aktualizacji urządzeń): dwa pełne cykle wymazania flash, wgrania firmware i odtworzenia (plik zmieniony w edytorze, potem oryginał). Świeża bramka wystawiła punkt dostępowy `Matter2Supla-XXXX`, nie miała sieci Thread i przyjęła plik przez sieć domową po ustawieniu Wi-Fi z konsoli. Odtworzenie trwało ok. 1,1 s. Po restarcie bramka miała ten sam adres IP, po 7-9 s była zarejestrowana w SUPLA, moduł aktualizacji był online po ok. 30 s, a urządzenia zasilane z sieci i piloty wróciły w ciągu ok. 5 min (trzy urządzenia offline już przed próbą zostały offline). Kopia pobrana zaraz po odtworzeniu różni się od wysłanej tylko wpisami, które bramka zmienia sama: liczniki i sesje Matter, własny certyfikat operacyjny bramki (odnawiany przy każdym starcie), liczniki Thread i ostatnie wartości czujników.

Sprawdzone przez użytkownika (stan na 11.12.2026, bez zapisanych czasów i pomiarów):

- import przez punkt dostępowy bramki (`192.168.4.1`),
- odtworzenie starszej kopii po dłuższej pracy bramki,
- bramka z wieloma urządzeniami, grupami i pilotami.

Niesprawdzone:

- zanik zasilania w trakcie odtwarzania,
- nieudane odtwarzanie z zachowaniem konta SUPLA i blokada nowego GUID w bramce z kontem SUPLA (stan 16.12.2026: sprawdzone tylko analizą kodu i kompilacją).
