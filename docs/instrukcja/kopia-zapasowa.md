# Kopia zapasowa konfiguracji bramki

Cała konfiguracja bramki leży w pamięci ESP32-S3: sparowane urządzenia Matter i klucze, sieć Thread, tożsamość i ustawienia SUPLA, Wi-Fi, kanały, grupy, piloty, reguły, ustawienia powiadomień i hasło panelu. Radio Thread (C5 albo C6) nie przechowuje nic. Kopia zapasowa pozwala po awarii albo wymianie S3 odtworzyć bramkę bez ponownego parowania urządzeń.

## Pobranie kopii

Panel, strona **Kopia zapasowa** (`/kopia`: „Kopia” w nawigacji panelu albo „Kopia zapasowa” na stronie głównej), przycisk „Pobierz kopię”. Przeglądarka zapisuje plik `matter2supla-kopia.m2s` (kilka-kilkanaście KB).

![Panel: kopia zapasowa](../img/panel-kopia.png)

Na zrzucie bramka z utworzoną siecią Thread: odtworzenie jest wtedy niedostępne, a strona to wyjaśnia. Na świeżej bramce w tym miejscu jest wybór pliku i przycisk „Wyślij plik i odtwórz”.

- **Pobieraj kopię po każdym parowaniu i większej zmianie.** Urządzeń sparowanych później w starszej kopii nie ma i po odtworzeniu trzeba je dodać ponownie.
- **Plik nie jest zaszyfrowany.** Zawiera hasło Wi-Fi, klucze sieci Thread, Matter i SUPLA oraz klucze Pushover, jeśli używasz [powiadomień](powiadomienia.md). Przechowuj go jak hasło.
- W kopii nie ma kalibracji radia (jest właściwa dla egzemplarza układu), dzienników diagnostycznych ani losowego identyfikatora [licznika działających bramek](aktualizacje.md#licznik-działających-bramek): bramka odtworzona z kopii tworzy własny, żeby dwie płytki nie zgłaszały się jako jedna. Samo ustawienie licznika (włączony albo wyłączony) jest w kopii.

## Odtworzenie

Odtworzenie zastępuje **całą** konfigurację bramki, dlatego panel pozwala na nie tylko na świeżej bramce: bez utworzonej sieci Thread i bez sparowanych urządzeń. Na bramce z urządzeniami strona pokazuje wyjaśnienie zamiast formularza.

1. Wgraj firmware bramki ze [strony wgrywania](https://matter2supla-esp.zjawa.tech) z zaznaczonym „Erase device” (wersja taka sama albo nowsza niż ta, z której pochodzi kopia).
2. Połącz się z siecią `Matter2Supla-XXXX`, otwórz `192.168.4.1` i ustaw hasło panelu (dowolne; po odtworzeniu wraca hasło z kopii).
3. Otwórz `/kopia`, wybierz plik `.m2s` i kliknij „Wyślij plik i odtwórz”.
4. Bramka sprawdza plik, uruchamia się ponownie i odtwarza konfigurację. Potem łączy się z siecią Wi-Fi zapisaną w kopii i jest dostępna pod adresem z tej sieci, z hasłem panelu z kopii.

Zasady:

- **Stara i nowa bramka nie mogą działać jednocześnie.** Miałyby tę samą tożsamość w Matter, Thread i SUPLA.
- **Sieci Thread nie twórz przed odtworzeniem.** Po kliknięciu „Utwórz sieć Thread” import jest już zablokowany.
- Połączenie świeżej bramki z siecią Wi-Fi przed odtworzeniem nie blokuje importu (blokują go tylko sieć Thread i sparowane urządzenia). Można więc ustawić Wi-Fi w panelu w punkcie dostępowym albo z [konsoli](../informacje/konsola.md) przez USB (`matter esp m2s passwd <hasło>`, `matter esp wifi connect <sieć> <hasło>`) i wysłać plik na `/kopia` pod adresem z sieci domowej.
- Plik uszkodzony, ucięty albo pochodzący z nowszego firmware bramka odrzuca i nic nie zmienia.
- Odtworzenie wymaga działającego radia: w trybie ratunkowym panel nie jest dostępny.

## Podgląd i zmiana pliku w przeglądarce

Pod adresem <https://matter2supla-esp.zjawa.tech/file> (bez odnośnika na stronie wgrywania) jest przeglądarka i prosty edytor pliku `.m2s`. Wybierz plik albo przeciągnij go na stronę: pokaże wersję firmware z nagłówka, wynik sprawdzenia sumy SHA-256 i czytelne sekcje (Wi-Fi, konto SUPLA, kanały, grupy świateł, piloty i ich akcje, reguły czujników, reguły progowe, powiadomienia, licznik bramek), a pod nimi wszystkie wpisy pliku z typem, długością i wartością.

![Edytor kopii zapasowej z przykładowym plikiem](../img/wgrywanie-edytor-kopii.png)

- **Plik nie opuszcza przeglądarki.** Strona czyta, sprawdza i składa go lokalnie (JavaScript, suma z WebCrypto); niczego nie wysyła na serwer.
- **Sekrety są zakryte** (hasło Wi-Fi, GUID i AuthKey SUPLA, klucze Pushover, dane Matter i Thread) i pokazują się dopiero po kliknięciu „pokaż”. Nie pokazuj ekranu z odkrytymi sekretami.
- **Co można zmienić:** nazwy kanałów i pilotów; włączenie, wyłączenie i usunięcie reguł czujników, reguł progowych i reguł powiadomień; próg i czas trwania reguł progowych; tekst i priorytet powiadomień; ustawienia powiadomień (włączenie, zdarzenia bramki, czas niedostępności, próg baterii); licznik bramek; nazwę i hasło sieci Wi-Fi; serwer i e-mail SUPLA. Zakresy i długości są takie jak w panelu (np. nazwa kanału do 32 znaków, czas trwania 0-240 min, próg mocy do 100 kW).
- **Czego nie można:** dodawać reguł i kanałów, usuwać kanałów ani zmieniać ich kolejności, zmieniać danych Matter i Thread. Są tylko w widoku surowym.
- „Pobierz zmieniony plik” zapisuje plik z dopiskiem `-zmieniony` w nazwie i nową sumą SHA-256. Wpisy, których edytor nie zmienia, trafiają do pliku bajt w bajt, w tej samej kolejności; plik pobrany bez zmian jest identyczny z wczytanym.
- Plik uszkodzony (zła suma albo struktura) strona tylko pokazuje, bez edycji i zapisu. Plik z firmware nowszego niż znane edytorowi ma tylko widok surowy.
- Zmieniony plik odtwarza się jak każdą kopię (wyżej), czyli tylko na świeżo zainstalowanej bramce. Po odtworzeniu sprawdź w panelu, czy zmiany są widoczne.

Kod: `webflasher/site/file.html` i `file.js` (stała `KNOWN_FIRMWARE` i opis, co sprawdzić po zmianie zapisu w NVS).

Stan sprawdzenia (13.12.2026): logika pliku sprawdzona w Node na prawdziwej kopii z bramki testowej (suma, plik zapisany bez zmian identyczny z oryginałem, poprawna suma i struktura po zmianie nazwy kanału i progu reguły progowej, odrzucanie wartości spoza zakresu i plików uszkodzonych), a strona w Chromium (wczytanie, zmiana nazwy, pobranie; strona po wczytaniu pliku nie wysyła żadnych żądań poza plikami kroju pisma).

**Odtworzenie zmienionego pliku na bramce sprawdzone 13.12.2026** (bramka testowa XIAO ESP32-S3, firmware 0.1.28-24-g5f3f79f: 16 kanałów, 15 urządzeń Matter, 2 grupy świateł, 4 piloty, reguła czujnika, moduł aktualizacji urządzeń). W stronie `/file` w Chromium zmieniono nazwę kanału wirtualnego, nazwę kanału gniazdka, nadano nazwę kanałowi bez nazwy (nowy wpis `cn4` na końcu pliku), nadano nazwę pilotowi (zmiana rekordu w blobie `remotes`) i wyłączono regułę czujnika. Plik z edytora odtworzono na wymazanej bramce (177 wpisów). Wszystkie pięć zmian było widać w panelu i w danych diagnostycznych, a reszta się nie zmieniła: Wi-Fi, SUPLA (rejestracja po 7-9 s od startu), 16 kanałów tego samego rodzaju, ta sama sieć Thread (kanał 14, bramka znów routerem z tym samym RLOC16), urządzenia online bez ponownego parowania, piloty połączone, moduł aktualizacji online z zapisanymi uprawnieniami. Potem bramkę wymazano jeszcze raz i odtworzono plik oryginalny: wróciły pierwotne nazwy i włączona reguła. **Niesprawdzone:** reguły progowe i reguły powiadomień z prawdziwej kopii (kopia testowa ich nie ma; sprawdzone na rekordach zbudowanych według układu z firmware), zmiana Wi-Fi, serwera i e-maila SUPLA w edytorze.

## Jak to działa

Plik to lista wpisów NVS (przestrzenie `chip-config`, `chip-counters`, `CHIP_KVS`, `openthread`, `nvs.net80211`, `supla`, `m2s`) z nagłówkiem (wersja formatu i firmware) i sumą SHA-256 na końcu. Pomijane są przestrzeń `phy` i klucze `bootlog`, `bootlog2`, `bootfail`, `rstlog`, `stat_id` z przestrzeni `m2s`.

Import ma dwa etapy, żeby nie zapisywać NVS pod pracującym Matter i Thread. Panel zapisuje plik w nieużywanej partycji OTA i sprawdza go (struktura, suma, wersja). Dopiero poprawny plik dostaje znacznik i bramka restartuje się. Przy starcie, zanim cokolwiek otworzy NVS, bramka jeszcze raz sprawdza plik, kasuje NVS i zapisuje wpisy z kopii. Znacznik znika na końcu, więc po zaniku zasilania w trakcie odtwarzanie powtarza się przy następnym starcie. Kod: `gateway/main/m2s_backup.cpp`.

Pamięć: plik jest wysyłany i odbierany porcjami, bufory są w PSRAM; wolna pamięć wewnętrzna się nie zmienia.

## Stan sprawdzenia

Sprawdzone 10.12.2026 na jednej bramce (ESP32-S3-DevKitC-1 N16R8, radio na ESP32-C6, jedno gniazdko IKEA GRILLPLATS z licznikiem): pobranie kopii, wymazanie konfiguracji, odtworzenie z pliku. Po odtworzeniu (116 wpisów, ok. 1 s) bramka wróciła do Wi-Fi i SUPLA, została liderem sieci Thread, a gniazdko zgłosiło się po ok. 1,5 min i raportowało pomiary bez ponownego parowania. Pliki uszkodzony, ucięty, z nowszą wersją firmware i przypadkowy zostały odrzucone, a import na bramce z siecią Thread został odmówiony.

Sprawdzone 11.12.2026: odtworzenie tej kopii (z firmware 0.1.21) na **innym egzemplarzu i innej płytce**, XIAO ESP32-S3 z radiem na XIAO ESP32-C6 (firmware 0.1.22), przy wyłączonej pierwotnej bramce. Plik wysłano przez sieć lokalną na bramkę bez sieci Thread i urządzeń. Po odtworzeniu (116 wpisów) bramka dostała z DHCP ten sam adres IP co przed odtworzeniem, została liderem sieci Thread po ok. 19 s, a gniazdko zgłosiło się po ok. 2 min 40 s i podało stan oraz pomiary bez ponownego parowania. Sterowania z SUPLA w tej próbie nie sprawdzano.

Sprawdzone 13.12.2026 na bramce z wieloma urządzeniami (XIAO ESP32-S3, radio XIAO ESP32-C6, 16 kanałów, 15 urządzeń, 4 piloty, moduł aktualizacji urządzeń): dwa pełne cykle wymazania flash, wgrania firmware i odtworzenia (plik zmieniony w edytorze, potem oryginał). Świeża bramka wystawiła punkt dostępowy `Matter2Supla-XXXX`, nie miała sieci Thread i przyjęła plik przez sieć domową po ustawieniu Wi-Fi z konsoli. Odtworzenie trwało ok. 1,1 s. Po restarcie bramka miała ten sam adres IP, po 7-9 s była zarejestrowana w SUPLA, moduł aktualizacji był online po ok. 30 s, a urządzenia zasilane z sieci i piloty wróciły w ciągu ok. 5 min (trzy urządzenia offline już przed próbą zostały offline). Kopia pobrana zaraz po odtworzeniu różni się od wysłanej tylko wpisami, które bramka zmienia sama: liczniki i sesje Matter, własny certyfikat operacyjny bramki (odnawiany przy każdym starcie), liczniki Thread i ostatnie wartości czujników.

Sprawdzone przez użytkownika (stan na 11.12.2026, bez zapisanych czasów i pomiarów):

- import przez punkt dostępowy bramki (`192.168.4.1`),
- odtworzenie starszej kopii po dłuższej pracy bramki,
- bramka z wieloma urządzeniami, grupami i pilotami.

Niesprawdzone:

- zanik zasilania w trakcie odtwarzania.
