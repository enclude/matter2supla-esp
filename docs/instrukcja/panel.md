# Panel WWW

Panel działa po HTTP (bez HTTPS, żeby oszczędzić pamięć RAM) i **nie powinien być wystawiany do Internetu**. Adres: IP bramki w sieci lokalnej (z routera) albo `192.168.4.1` w trybie punktu dostępowego `Matter2Supla-XXXX`. Punkt dostępowy włącza się w trzech sytuacjach: bez zapisanej sieci Wi-Fi (po 90 s od startu), w trybie konfiguracji (`m2s cfgmode`) oraz awaryjnie, gdy bramka od startu przez 3 minuty ani razu nie dostała adresu z zapisanej sieci (zmienione hasło, inna nazwa sieci, wyłączony router). W tym ostatnim przypadku bramka pracuje normalnie i dalej próbuje się połączyć, a po połączeniu sama wyłącza punkt dostępowy. Dopóki bramka od startu nie dostała adresu, dane Wi-Fi poprawione na stronie `/` stosuje od razu po „Zapisz” (w ciągu kilku sekund), bez restartu. Gdy sieć zniknie w czasie pracy (np. restart routera), punktu dostępowego nie ma: bramka czeka na powrót sieci. Na liście urządzeń routera (serwer DHCP) bramka zgłasza się pod tą samą nazwą `Matter2Supla-XXXX` (XXXX to końcówka adresu MAC punktu dostępowego bramki, czyli ta sama co w nazwie jej sieci).

Tę samą sieć `Matter2Supla-XXXX` bramka wystawia też w trybie ratunkowym, gdy radio Thread nie odpowiada przy starcie. Pod `192.168.4.1` nie ma wtedy panelu, tylko strona z opisem, co sprawdzić, i przyciskiem „Spróbuj ponownie teraz”; bramka sama ponawia start co 5 min. Szczegóły: [Okablowanie i zasilanie](../pierwsze-kroki/okablowanie.md#gdy-radio-nie-odpowiada-tryb-ratunkowy).

## Strony

| Adres | Funkcja |
| --- | --- |
| `/` | ustawienia SUPLA i Wi-Fi (z portu `supla-device`, po polsku): stan urządzenia („Ostatni stan”, wersja, GUID, MAC, czas pracy), „Ustawienia Wi-Fi” (nazwa sieci, hasło, konfiguracja IP: DHCP albo adres statyczny), „Ustawienia SUPLA” (serwer, e-mail, weryfikacja certyfikatu), „Ustawienia MQTT”, przyciski „Zapisz” i „Zapisz i uruchom ponownie” oraz odnośniki do stron Matter, Akcje, Powiadomienia, Mapa, Aktualizacja, Hasło i Kopia zapasowa (Logi i Zaawansowane są w nawigacji tych stron) |
| `/matter` | lista kanałów (wiersz kanału: numer kanału SUPLA, nazwa, rodzaj, węzeł, marka i model, stan, przyciski i przełącznik) z filtrami u góry (wszystkie, światła, gniazdka i przekaźniki, rolety, czujniki, wirtualne, offline; przeglądarka pamięta wybrany filtr), odświeżane w tle co 10 s bez przeładowania strony. **Sterowanie z przeglądarki**: przełącznik włącz/wyłącz (przekaźniki, światła, grupy świateł, kanały wirtualne), suwaki jasności i bieli w wierszu pod kanałem (światła, grupy, ściemniacz i żarówki wirtualne; przy zgaszonym kanale suwak jasności jest szary, ale działa: ustawienie jasności zapala kanał), przyciski „Otwórz”, „Stop”, „Zamknij” i suwak zamknięcia rolety; polecenie idzie prosto do urządzenia (jak akcja lokalna pilota), także bez połączenia z serwerem SUPLA, a stan w karcie i w SUPLA wraca raportem z urządzenia. Licznik energii gniazdka jest wciętym wierszem pod przekaźnikiem (ze swoim numerem kanału) i ma odnośnik „Wykres”; licznik pokazuje „brak pomiarów”, dopóki urządzenie nie przysłało żadnej wartości. Żarówki grupy są pod „Żarówki w grupie”. Przyciski „Lokalizuj” (urządzenie miga) i „Zamień w grupę” (pojedyncze światło -> grupa świateł). Sekcja **Zużycie energii** (gdy jest licznik): wykres średniej mocy co 5 minut z ostatnich 24 godzin, energii w kolejnych godzinach (24 h) albo dniach (7 dni), z bieżącą mocą, zużyciem od północy i stanem licznika urządzenia; najechanie albo dotknięcie wykresu pokazuje wartość. Historię liczy bramka od startu (tylko w pamięci RAM, znika po restarcie; dane w JSON: `/energia.json`). Parowanie (zwinięte, gdy bramka ma już kanały): zdjęcie kodu QR aparatem lub z galerii telefonu, kod `MT:...` albo 11-cyfrowy kod ręczny, wybór typu (domyślnie rozpoznawanie automatyczne; m.in. „Roleta na dwóch przekaźnikach”) i kanału dla żarówki, nowa grupa świateł; gdy bramka nie ma jeszcze sieci Thread, zamiast formularza parowania jest przycisk „Utwórz sieć Thread” |
| `/ota` | aktualizacja firmware: sprawdzenie najnowszej wersji w wydaniach GitHub i aktualizacja jednym przyciskiem; można też podać własny adres HTTPS pliku aplikacji albo wskazać plik aplikacji z dysku. Bramka zapisuje obraz do drugiej partycji OTA i restartuje się; przy błędzie albo awarii zostaje poprzednie firmware. Na dole strony suwak [licznika działających bramek](aktualizacje.md#licznik-działających-bramek): raz na dobę bramka wysyła na serwer projektu losowy identyfikator instalacji, wersję firmware i rodzaj płytki (domyślnie włączone; sekcja pokazuje wysyłane wartości). Szczegóły: [Aktualizacje](aktualizacje.md) |
| `/ota-urzadzenia` | aktualizacje firmware urządzeń Matter przez osobny moduł ESP32-C5 albo ESP32-C6 (dostawca aktualizacji; odnośnik „Aktualizacje urządzeń” na stronie `/ota`): parowanie i odłączanie dostawcy, jego stan (online, uprawnienia ACL), lista urządzeń z obecną wersją i wersją dostępną w rejestrze DCL, przycisk „Aktualizuj”, aktualizacja zbiorcza zaznaczonych urządzeń albo całego typu, postęp bieżącej aktualizacji z numerem próby (bramka sama ponawia przerwane pobieranie, do 5 prób), kolejka i przycisk przerwania, ostatnie wyniki z liczbą prób. Szczegóły: [Aktualizacje urządzeń](aktualizacje-urzadzen.md) (sprawdzone z modułem na płytce ESP32-C5, na C6 jeszcze nie) |
| `/zaawansowane` | wybór anteny radia na XIAO ESP32-C6 (sekcja „Antena radia Thread” jest widoczna, gdy radio zgłasza płytkę z przełącznikiem antenowym, oraz dla każdego ESP32-C6 z obrazem radia sprzed 11.12.2026, który modelu płytki nie podaje; pokazuje model płytki i wersję radia; [Płytki XIAO](../pierwsze-kroki/xiao.md#płytki-i-anteny)), zamiana i odłączanie urządzeń (np. po awarii), przypisanie sparowanego urządzenia do kanałów innego węzła, dodanie kanałów urządzeniu sparowanemu bez kanału (rozpoznanie typu albo roleta na dwóch przekaźnikach), przypisanie żarówek do grup świateł, [kanały wirtualne](akcje-lokalne.md#kanały-wirtualne) (przełącznik, ściemniacz, żarówka z bielą, żarówka RGB: dodawanie z wyborem rodzaju, stan, „Przełącz”, usuwanie), lokalne nazwy kanałów; pod numerem węzła marka, model i wersja firmware urządzenia (odczytane z urządzenia po połączeniu, zapamiętane w bramce); szczegóły: [Zamiana i odłączanie urządzeń](kanaly.md#zamiana-i-odłączanie-urządzeń) |
| `/akcje` | akcje lokalne. Czujniki i kanały wirtualne: reguły „zmiana stanu czujnika zalania, ruchu albo otwarcia albo włączenie lub wyłączenie kanału wirtualnego -> kanał i akcja”, opcjonalnie z warunkiem i z oknem godzinowym („tylko w godzinach od-do”, opcjonalnie w wybrane dni tygodnia; okno istniejącej reguły zmienia „zmień okno godzinowe” pod regułą) (dodawanie, wyłączanie, próba, usuwanie). Progi pomiarów: reguły „moc, napięcie, natężenie, temperatura, wilgotność, CO2 albo pył powyżej lub poniżej progu, opcjonalnie przez podaną liczbę minut -> kanał i akcja”, też z warunkiem i oknem godzinowym (samoczynne zadziałanie niesprawdzone na sprzęcie; okna godzinowe sprawdzone tylko dla reguł czujników, zob. [stan sprawdzenia](akcje-lokalne.md#akcja-tylko-w-wybranych-godzinach)). Obie sekcje pokazują bieżący czas bramki („Czas bramki: ...”) albo ostrzeżenie, że zegar jest nieustawiony ([Zegar bramki](akcje-lokalne.md#zegar-bramki)). Piloty: dla każdego gestu wybór kanału i akcji, nazwa pilota, „Układ domyślny”, „Skopiuj akcje” z innego pilota tego samego rodzaju, stan (połączenie, bateria, ostatni gest), „Lokalizuj”, usunięcie pilota. Sekcje są domyślnie zwinięte; rozwija je kliknięcie w nagłówek albo „Rozwiń”, a przeglądarka pamięta rozwinięte. Odnośnik „Akcje” pojawia się w nawigacji po sparowaniu pierwszego pilota albo czujnika zalania, ruchu lub otwarcia, kanału z pomiarem (gniazdko z licznikiem, czujnik temperatury, CO2, pyłu) albo po dodaniu kanału wirtualnego; szczegóły: [Piloty i akcje lokalne](akcje-lokalne.md) |
| `/powiadomienia` | powiadomienia Pushover: klucze konta, wiadomość próbna i wynik ostatniej wysyłki, zdarzenia bramki (urządzenie niedostępne, słaba bateria, restart po awarii, nowa wersja) oraz reguły dla czujników, gestów pilota i progów pomiarów (także mocy, napięcia i natężenia gniazdka z licznikiem, z opcjonalnym czasem trwania). Szczegóły: [Powiadomienia (Pushover)](powiadomienia.md) |
| `/logi` | dziennik bramki: ostatnie wpisy z pamięci (giną po restarcie), odświeżane co 2 s, z przyciskami „Wstrzymaj” i „Pobierz” (`/logi.txt`). Pomija wpisy o każdym pakiecie Matter i skanowaniu Bluetooth; ostrzeżenia i błędy są zawsze. Przydatny przy nieudanym parowaniu. Przy każdym restarcie programowym (aktualizacja, zmiana ustawień, awaria radia) bramka zapisuje koniec dziennika w pamięci trwałej: odnośnik „dziennik sprzed ostatniego restartu” (`/logi.txt?restart`). Pod dziennikiem jest historia ostatnich 16 startów bramki zapisana w pamięci trwałej (przyczyna resetu, czy było Wi-Fi, czas pracy, siła sygnału, liczba i powód rozłączeń Wi-Fi): pokazuje, co działo się, gdy bramka była niedostępna, np. restarty w pętli albo spadki napięcia. Gdy bramka przez 30 s od startu nie dostanie adresu z sieci, zapisuje w pamięci trwałej początek i koniec dziennika oraz etap startu; po następnym starcie jest on pod odnośnikiem „dziennik ostatniego startu bez Wi-Fi” (`/logi.txt?start`). Może zawierać adresy urządzeń w sieci |
| `/mapa` | mapa sieci Thread: graf połączeń (bramka, routery, urządzenia na baterii przy swoim routerze, linie w kolorze jakości łącza) i tabela łączy. Dane zbiera bramka diagnostyką sieci Thread po otwarciu strony albo przyciskiem „Odśwież mapę” (ok. 0,5-5 s); urządzenia są podpisane nazwami z panelu (dopasowanie po adresach z rejestru SRP). Jakość łącza w skali 0-3 dla obu kierunków, sygnał w dBm dla urządzeń w zasięgu bramki. Router, który nie odpowiada (np. wyłączone gniazdko), jest pokazany osobno. Każde urządzenie ma na grafie własny wiersz, więc podpisy na siebie nie nachodzą; na wąskim ekranie (telefon) urządzenia są w jednej kolumnie. Najechanie albo kliknięcie w urządzenie zostawia tylko jego łącza; łącza między routerami można ukryć |
| `/haslo` | hasło panelu |
| `/kopia` | kopia zapasowa: pobranie pliku z całą konfiguracją bramki (`/kopia.m2s`) i odtworzenie z pliku, dostępne tylko na bramce bez sieci Thread i bez urządzeń, oraz „Przywróć bramkę do stanu początkowego” (usuwa konfigurację poza Wi-Fi i hasłem panelu, żeby można było odtworzyć kopię bez wymazywania flash; potwierdzenie słowem `RESET`). Szczegóły: [Kopia zapasowa](kopia-zapasowa.md) |
| `/dev` | strona ukryta (bez odnośnika w nawigacji, otwiera się po wpisaniu adresu): dane diagnostyczne bramki w jednym pliku tekstowym - wersja, przyczyna startu, pamięć, Wi-Fi, Thread, stan SUPLA, historia startów, kanały, urządzenia (marka i model), grupy, piloty, reguły, ostatnia mapa sieci, zrzut urządzenia, ślad ostatniej awarii i dzienniki (bieżący, sprzed restartu, ze startu bez Wi-Fi). Szczegóły niżej w sekcji [Dane diagnostyczne](#dane-diagnostyczne-dev) |

### Zrzuty ekranu

Dane sieci i konta oraz adresy na zrzutach są przykładowe albo zamaskowane; nazwy kanałów pochodzą z bramki testowej. Zrzuty są z firmware 0.1.39 (17.12.2026); wykresy zużycia energii, strona hasła i aktualizacje urządzeń pochodzą z wcześniejszych wersji.

Strona główna (`/`): stan bramki, ustawienia Wi-Fi, SUPLA i MQTT oraz odnośniki do pozostałych stron:

![Panel: strona główna (SUPLA i Wi-Fi)](../img/panel-glowna.png)

Kanały, wykres zużycia energii i parowanie (`/matter`) na komputerze. Każdy kanał to wiersz listy z przełącznikiem po prawej i suwakami pod spodem; „Zamień w grupę” ma obrys, bo zmiana jest nieodwracalna (przed wykonaniem panel pyta o potwierdzenie). Pod listą jest zwinięta pozycja „Usunięte z SUPLA (1)”: kanał 15 bramki testowej usunięty w SUPLA Cloud, którego numer nie wraca ([Usuwanie kanałów SUPLA](kanaly.md#usuwanie-kanałów-supla)). Wykresy zużycia energii obejmują tu tylko ok. 20 minut od restartu bramki po aktualizacji:

![Panel: urządzenia Matter](../img/panel-matter.png)

Ta sama strona na telefonie (Pixel 9a, ekran 412 px CSS). Na ekranach węższych niż 600 px wiersz kanału się zawija: numer, nazwa i przełącznik w pierwszej linii, stan i przyciski w drugiej, suwaki pod nimi. „Zrób zdjęcie” otwiera aparat bez HTTPS (zwykłe pole wyboru pliku z `capture`), a kod QR odczytuje przeglądarka.

![Panel: urządzenia Matter na telefonie](../img/panel-matter-telefon.png)

Sekcja „Zużycie energii” pod listą kanałów: wykres dla każdego licznika energii (przycisk „Wykres” przy liczniku przewija do niego). Nad wykresami są trzy rodzaje: **Moc (24 h)** to średnia moc co 5 minut, **Energia na godzinę (24 h)** to słupki z energią z kolejnych godzin, **Energia na dzień (7 dni)** to słupki z kolejnych dni. Nad każdym wykresem: moc teraz, energia od północy i stan licznika urządzenia. Historię bramka liczy od swojego ostatniego startu (w pamięci RAM, znika po restarcie); pełną historię zapisuje SUPLA Cloud. Zrzuty z bramki testowej po ok. 9 godzinach pracy (trzy gniazdka IKEA GRILLPLATS: lampa wyłączona po kilkunastu minutach, choinka ok. 8 W, drukarka 3D w trakcie i po wydruku):

![Panel: wykres mocy z 24 h](../img/panel-energia-moc.png)

![Panel: energia na godzinę](../img/panel-energia-godziny.png)

![Panel: energia na dzień](../img/panel-energia-dni.png)

Wykres mocy na telefonie:

![Panel: wykres mocy na telefonie](../img/panel-energia-telefon.png)

W stanie kanału kolor pomarańczowy oznacza grupę, w której część żarówek nie odpowiada, a czerwony kanał offline. Dopisek przy węźle „adres zapamiętany (brak rejestracji SRP)” oznacza urządzenie osiągane z zapisanego adresu ([Obsługiwane urządzenia](../informacje/urzadzenia.md)).

Powiadomienia (`/powiadomienia`), tu bez ustawionych kluczy konta Pushover:

![Panel: powiadomienia](../img/panel-powiadomienia.png)

Zaawansowane (`/zaawansowane`: zamiana i odłączanie urządzeń, przypisanie sparowanego urządzenia, grupy świateł, kanały wirtualne, nazwy kanałów, usuwanie kanałów SUPLA, antena radia), na komputerze i na telefonie:

![Panel: zaawansowane](../img/panel-zaawansowane.png)

![Panel: zaawansowane na telefonie](../img/panel-zaawansowane-telefon.png)

Akcje lokalne (`/akcje`: gesty przycisku podwójnego i pokrętła BILRESA z przypisanymi kanałami i akcjami, reguły czujników i kanałów wirtualnych, progi pomiarów, tu bez reguł), na komputerze i na telefonie. Na zrzutach wszystkie sekcje są rozwinięte; domyślnie strona otwiera się ze zwiniętymi:

![Panel: akcje lokalne](../img/panel-akcje.png)

![Panel: akcje lokalne na telefonie](../img/panel-akcje-telefon.png)

Mapa sieci Thread (`/mapa`): bramka w środku, routery (żarówki, gniazdka) na niebiesko po bokach, urządzenia na baterii na szaro tuż pod swoim routerem:

![Panel: mapa sieci Thread](../img/panel-mapa.png)

Strona ukryta `/dev`: zrzut urządzenia (tu żarówka KAJPLATS) i dane diagnostyczne do pobrania albo wysłania:

![Panel: diagnostyka /dev](../img/panel-dev.png)

Dziennik (`/logi`), tu wstrzymany; na zrzucie adresy w dzienniku są zamaskowane. Pod dziennikiem historia startów:

![Panel: dziennik](../img/panel-logi.png)

Aktualizacja firmware (`/ota`) i hasło panelu (`/haslo`). Pod wersją panel podaje przyczynę ostatniego startu bramki (włączenie zasilania, restart programowy, błąd oprogramowania, watchdog) i czas pracy. Bramka, która wysłała do SUPLA flagi usuwania kanałów, pokazuje nad wersją ostrzeżenie, żeby nie wgrywać firmware starszego niż 0.1.39 ([Usuwanie kanałów SUPLA](kanaly.md#usuwanie-kanałów-supla)). Na zrzucie rozwinięta sekcja „Aktualizacja z pliku”:

![Panel: OTA](../img/panel-ota.png)

![Panel: hasło](../img/panel-haslo.png)

Aktualizacje urządzeń (`/ota-urzadzenia`, przycisk „Aktualizacje urządzeń” na `/ota`): stan dostawcy, urządzenia z wersją obecną i dostępną w DCL, ostatnie aktualizacje (bez sparowanego dostawcy tylko opis modułu i formularz parowania):

![Panel: aktualizacje urządzeń](../img/panel-ota-urzadzenia.png)

**Kod modułu z adresu strony.** Strona wgrywania po odczytaniu kodu z konsoli modułu otwiera `http://<adres bramki>/ota-urzadzenia#kod=<kod>` (przycisk „Otwórz panel bramki”, [Aktualizacje urządzeń](aktualizacje-urzadzen.md#wgranie-i-parowanie-modułu)). Kod jest we fragmencie adresu (po „#”), który przeglądarka zostawia u siebie: nie trafia do bramki ani do jej dzienników. Skrypt strony wpisuje go do pola „Kod parowania dostawcy” tylko wtedy, gdy modułu jeszcze nie ma i kod ma format kodu ręcznego (11 albo 21 cyfr, mogą być myślniki i spacje) albo kodu QR (`MT:...`), najwyżej 40 znaków; potem usuwa fragment z paska adresu. Przy złym formacie pole zostaje puste z prośbą o przepisanie kodu, przy sparowanym module strona informuje, że kod pominięto. Samo otwarcie adresu niczego nie paruje: trzeba być zalogowanym i kliknąć „Sparuj dostawcę” (formularz z tokenem). Logowanie hasłem panelu (okno przeglądarki) nie zmienia adresu, więc kod zostaje w nim do zalogowania. Bramka bez ustawionego hasła przekierowuje na stronę `/haslo` i kodu nie używa: po ustawieniu hasła wklej kod skopiowany na stronie wgrywania. Sprawdzone 13.12.2026 w Chromium na bramce testowej (wypełnienie, usunięcie fragmentu, zły format, sparowany moduł, parowanie modułu ESP32-C5); przekierowanie na `/haslo` tylko analizą kodu.

Strona `/` (ustawienia SUPLA i Wi-Fi) pochodzi z portu `supla-device`. Biblioteka ma ją po angielsku; polskie teksty (także wpisy „Ostatni stan”: statusy połączenia z siecią i serwerem SUPLA) nakłada przy budowie łatka `patches/supla-web-polish.py`.

## Dane diagnostyczne (`/dev`)

Strona przydaje się przy zgłaszaniu problemu i przy prośbie o obsługę nowego urządzenia. Wpisz w pasku adresu `http://<adres-bramki>/dev`.

**Zrzut urządzenia** - materiał do dopisania obsługi nowego typu. Wybierz węzeł (na początku listy są urządzenia sparowane bez kanału, czyli zwykle nieobsługiwane) i kliknij „Odczytaj”. Bramka odczytuje z urządzenia wszystkie endpointy, klastry i atrybuty: typy urządzenia, obsługiwane funkcje (FeatureMap), listy atrybutów i komend oraz bieżące wartości (zakresy, jednostki, tryby). Urządzenie na baterii odpowiada dopiero po wybudzeniu, więc naciśnij na nim przycisk tuż przed odczytem (bramka czeka do 1,5 min). Wynik ma format JSON zgodny ze zrzutami projektu [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device) (klucze `endpoint/klaster/atrybut`, wczytywane komendą `import_test_node` serwera matter-server), więc obsługę można rozwijać bez fizycznego urządzenia. Już w bramce pomijane są: numer seryjny, unikalny identyfikator, nazwa, miejsce i etykiety (UserLabel) nadane w innych aplikacjach oraz klastry z danymi sieci i poświadczeniami (AccessControl, NetworkCommissioning, diagnostyka sieci, OperationalCredentials, GroupKeyManagement); ich ścieżki są wypisane w `redacted_paths`. Zrzut trafia do danych diagnostycznych (pełnych i zanonimizowanych). Osobno można go pobrać („Pobierz sam zrzut (JSON)”, `/dev/zrzut.json`) albo wysłać na matter2supla-esp.zjawa.tech („Wyślij sam zrzut”): wtedy zgłoszenie zawiera tylko zrzut, bez dzienników i reszty danych bramki, z opisem problemu, jeśli jest wpisany w polu niżej. Przed wysłaniem przeglądarka przepuszcza zrzut przez tę samą anonimizację co dane diagnostyczne; pokazuje numer zgłoszenia. Bramka pamięta jeden, ostatni zrzut, do restartu. Sprawdzone na sprzęcie: żarówki KAJPLATS (128 atrybutów, ok. 2 s, te same ścieżki co w zrzutach projektu linuksowego) i pilot BILRESA (135 atrybutów, ok. 10 s po wybudzeniu).

**Ostatnia awaria:** gdy bramka zrestartuje się przez błąd oprogramowania, zapisuje zrzut pamięci (partycja `coredump`). Dane diagnostyczne zawierają z niego nazwę zadania, adres błędu i ślad stosu; adresy rozwija się na pliku `controller.elf` tej samej wersji (np. `xtensa-esp32s3-elf-addr2line -pfiaC -e controller.elf <adresy>`). Zrzut zostaje do następnej awarii. Cały zrzut (stosy wszystkich zadań) można pobrać z `/dev/coredump.bin` i odczytać narzędziem z ESP-IDF: `esp-coredump info_corefile -t raw -c coredump.bin controller.elf`.

**Dane diagnostyczne:**

- **Pobierz pełne dane** (`/dev/diag.txt`) - plik ze wszystkimi danymi. Zawiera nazwy kanałów i pilotów, adresy w sieci, nazwę sieci Wi-Fi, serwer SUPLA i GUID urządzenia, więc zostaw go u siebie.
- **Przygotuj zanonimizowane** - przeglądarka pobiera dane i zastępuje w nich: nazwę sieci Wi-Fi, serwer i e-mail SUPLA, lokalne nazwy kanałów i pilotów, nazwę urządzenia Pushover, identyfikator licznika bramek i własne teksty powiadomień (lista z `/dev/prywatne.json`), adresy e-mail, adresy IPv4 i IPv6, 16- i 32-znakowe identyfikatory szesnastkowe (poza skrótem pliku ELF w sekcji ostatniej awarii) oraz domyślną nazwę sieci Thread. Wynik jest widoczny w podglądzie przed wysłaniem. Numery węzłów, producent i model urządzeń, reguły i stany zostają, bo bez nich diagnoza nie jest możliwa.
- **Pobierz zanonimizowane** - zapis wersji z podglądu do pliku (np. do załączenia w zgłoszeniu na GitHubie).
- **Wyślij na matter2supla-esp.zjawa.tech** - wysyła wersję z podglądu (z opcjonalnym opisem problemu na początku; opis idzie bez zmian) i pokazuje numer zgłoszenia, który warto podać, opisując problem. Wysyła przeglądarka, nie bramka, więc komputer albo telefon musi mieć dostęp do internetu. Zgłoszenie trafia do autora projektu, służy tylko do diagnozy i jest usuwane po 90 dniach; usługa zgłoszeń nie zapisuje adresu IP nadawcy (zwykłe dzienniki serwera WWW przechowują go jak przy każdej stronie).

Anonimizacja działa na wzorcach, więc przed wysłaniem przejrzyj podgląd, zwłaszcza dzienniki. Pełna lista tego, co zawiera każda sekcja danych, co jest zastępowane, co zostaje i co zapisuje serwer: [Dane diagnostyczne: co trafia na serwer projektu](../informacje/dane-diagnostyczne.md).

## Hasło

HTTP Basic, użytkownik `admin`. Bez ustawionego hasła każda strona przekierowuje na `/haslo`. Hasło ma od 8 do 64 znaków i jest przechowywane jako solony skrót SHA-256 (1000 iteracji) w NVS. Po 5 błędnych próbach logowanie jest blokowane na 60 s.
Reset hasła z [konsoli](../informacje/konsola.md): `matter esp m2s passwd -`.

## Zmiana konta SUPLA

Serwer i e-mail konta ustawia strona `/` albo konsola (`m2s supla server <host>`, `m2s supla email <adres>`, potem `m2s supla restart`). Przy przejściu na nowe konto (np. z testowego na docelowe):

1. W SUPLA Cloud nowego konta włącz rejestrację nowych urządzeń na czas pierwszego połączenia.
2. Wpisz serwer i e-mail nowego konta i zrestartuj bramkę.
3. Bramka zarejestruje się jako nowe urządzenie i pokaże kanały w tej samej kolejności. Historia, nazwy i ustawienia kanałów z poprzedniego konta nie są przenoszone.

*Ten scenariusz (zmiana konta na działającej bramce) nie był jeszcze sprawdzany.*
