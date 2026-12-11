# Panel WWW i konsola

Panel działa po HTTP (bez HTTPS, żeby oszczędzić pamięć RAM) i **nie powinien być wystawiany do Internetu**. Adres: IP bramki w sieci lokalnej (z routera) albo `192.168.4.1` w trybie punktu dostępowego `Matter2Supla-XXXX`. Punkt dostępowy włącza się w trzech sytuacjach: bez zapisanej sieci Wi-Fi (po 90 s od startu), w trybie konfiguracji (`m2s cfgmode`) oraz awaryjnie, gdy bramka od startu przez 3 minuty ani razu nie dostała adresu z zapisanej sieci (zmienione hasło, inna nazwa sieci, wyłączony router). W tym ostatnim przypadku bramka pracuje normalnie i dalej próbuje się połączyć, a po połączeniu sama wyłącza punkt dostępowy. Dopóki bramka od startu nie dostała adresu, dane Wi-Fi poprawione na stronie `/` stosuje od razu po „Zapisz” (w ciągu kilku sekund), bez restartu. Gdy sieć zniknie w czasie pracy (np. restart routera), punktu dostępowego nie ma: bramka czeka na powrót sieci. Na liście urządzeń routera (serwer DHCP) bramka zgłasza się pod tą samą nazwą `Matter2Supla-XXXX` (XXXX to końcówka adresu MAC punktu dostępowego bramki, czyli ta sama co w nazwie jej sieci).

Tę samą sieć `Matter2Supla-XXXX` bramka wystawia też w trybie ratunkowym, gdy radio Thread nie odpowiada przy starcie. Pod `192.168.4.1` nie ma wtedy panelu, tylko strona z opisem, co sprawdzić, i przyciskiem „Spróbuj ponownie teraz”; bramka sama ponawia start co 5 min. Szczegóły: [okablowanie.md](okablowanie.md#gdy-radio-nie-odpowiada-tryb-ratunkowy).

## Strony

| Adres | Funkcja |
| --- | --- |
| `/` | ustawienia SUPLA i Wi-Fi (z portu `supla-device`, po polsku): stan urządzenia („Ostatni stan”, wersja, GUID, MAC, czas pracy), „Ustawienia Wi-Fi” (nazwa sieci, hasło, konfiguracja IP: DHCP albo adres statyczny), „Ustawienia SUPLA” (serwer, e-mail, weryfikacja certyfikatu), „Ustawienia MQTT”, przyciski „Zapisz” i „Zapisz i uruchom ponownie” oraz odnośniki do pozostałych stron |
| `/matter` | lista kanałów ze stanem i podsumowaniem (ile kanałów, ile offline), odświeżana w tle co 10 s bez przeładowania strony (licznik gniazdka pokazuje „brak pomiarów”, dopóki urządzenie nie przysłało żadnej wartości), przyciski „Lokalizuj” (urządzenie miga) i „Zamień w grupę” (pojedyncze światło -> grupa świateł), parowanie (zdjęcie kodu QR aparatem lub z galerii telefonu, kod `MT:...` albo 11-cyfrowy kod ręczny), wybór typu (domyślnie rozpoznawanie automatyczne; m.in. „Roleta na dwóch przekaźnikach”) i kanału dla żarówki, nowa grupa świateł; gdy bramka nie ma jeszcze sieci Thread, zamiast formularza parowania jest przycisk „Utwórz sieć Thread” |
| `/ota` | aktualizacja firmware: sprawdzenie najnowszej wersji w wydaniach GitHub i aktualizacja jednym przyciskiem; można też podać własny adres HTTPS pliku aplikacji albo wskazać plik aplikacji z dysku. Bramka zapisuje obraz do drugiej partycji OTA i restartuje się; przy błędzie albo awarii zostaje poprzednie firmware. Szczegóły: [aktualizacje.md](aktualizacje.md) |
| `/zaawansowane` | wybór anteny radia na XIAO ESP32-C6 (sekcja widoczna, gdy radio zgłasza płytkę z przełącznikiem antenowym; [xiao.md](xiao.md#płytki-i-anteny)), zamiana i odłączanie urządzeń (np. po awarii), przypisanie sparowanego urządzenia do kanałów innego węzła, dodanie kanałów urządzeniu sparowanemu bez kanału (rozpoznanie typu albo roleta na dwóch przekaźnikach), przypisanie żarówek do grup świateł, lokalne nazwy kanałów; pod numerem węzła marka, model i wersja firmware urządzenia (odczytane z urządzenia po połączeniu, zapamiętane w bramce); szczegóły w [urzadzenia.md](urzadzenia.md#zamiana-i-odłączanie-urządzeń) |
| `/akcje` | akcje lokalne. Czujniki: reguły „zmiana stanu czujnika zalania, ruchu albo otwarcia -> kanał i akcja” (dodawanie, wyłączanie, próba, usuwanie). Piloty: dla każdego gestu wybór kanału i akcji, nazwa pilota, stan (połączenie, bateria, ostatni gest), „Lokalizuj”, usunięcie pilota. Sekcje są domyślnie zwinięte; rozwija je kliknięcie w nagłówek albo „Rozwiń”, a przeglądarka pamięta rozwinięte. Odnośnik „Akcje” pojawia się w nawigacji po sparowaniu pierwszego pilota albo czujnika zalania, ruchu lub otwarcia; szczegóły w [urzadzenia.md](urzadzenia.md#piloty-i-akcje-lokalne) |
| `/logi` | dziennik bramki: ostatnie wpisy z pamięci (giną po restarcie), odświeżane co 2 s, z przyciskami „Wstrzymaj” i „Pobierz” (`/logi.txt`). Pomija wpisy o każdym pakiecie Matter i skanowaniu Bluetooth; ostrzeżenia i błędy są zawsze. Przydatny przy nieudanym parowaniu. Przy każdym restarcie programowym (aktualizacja, zmiana ustawień, awaria radia) bramka zapisuje koniec dziennika w pamięci trwałej: odnośnik „dziennik sprzed ostatniego restartu” (`/logi.txt?restart`). Pod dziennikiem jest historia ostatnich 16 startów bramki zapisana w pamięci trwałej (przyczyna resetu, czy było Wi-Fi, czas pracy, siła sygnału, liczba i powód rozłączeń Wi-Fi): pokazuje, co działo się, gdy bramka była niedostępna, np. restarty w pętli albo spadki napięcia. Gdy bramka przez 30 s od startu nie dostanie adresu z sieci, zapisuje w pamięci trwałej początek i koniec dziennika oraz etap startu; po następnym starcie jest on pod odnośnikiem „dziennik ostatniego startu bez Wi-Fi” (`/logi.txt?start`). Może zawierać adresy urządzeń w sieci |
| `/mapa` | mapa sieci Thread: graf połączeń (bramka, routery, urządzenia na baterii przy swoim routerze, linie w kolorze jakości łącza) i tabela łączy. Dane zbiera bramka diagnostyką sieci Thread po otwarciu strony albo przyciskiem „Odśwież mapę” (ok. 0,5-5 s); urządzenia są podpisane nazwami z panelu (dopasowanie po adresach z rejestru SRP). Jakość łącza w skali 0-3 dla obu kierunków, sygnał w dBm dla urządzeń w zasięgu bramki. Router, który nie odpowiada (np. wyłączone gniazdko), jest pokazany osobno. Kliknięcie w urządzenie na grafie zostawia tylko jego łącza; łącza między routerami można ukryć |
| `/haslo` | hasło panelu |
| `/kopia` | kopia zapasowa: pobranie pliku z całą konfiguracją bramki (`/kopia.m2s`) i odtworzenie z pliku, dostępne tylko na bramce bez sieci Thread i bez urządzeń. Szczegóły: [kopia-zapasowa.md](kopia-zapasowa.md) |
| `/dev` | strona ukryta (bez odnośnika w nawigacji, otwiera się po wpisaniu adresu): dane diagnostyczne bramki w jednym pliku tekstowym - wersja, przyczyna startu, pamięć, Wi-Fi, Thread, stan SUPLA, historia startów, kanały, urządzenia (marka i model), grupy, piloty, reguły, ostatnia mapa sieci, zrzut urządzenia, ślad ostatniej awarii i dzienniki (bieżący, sprzed restartu, ze startu bez Wi-Fi). Szczegóły niżej w sekcji [Dane diagnostyczne](#dane-diagnostyczne-dev) |

### Zrzuty ekranu

Strona główna (`/`): stan bramki, ustawienia Wi-Fi, SUPLA i MQTT oraz odnośniki do pozostałych stron. Dane sieci i konta na zrzucie są przykładowe:

![Panel: strona główna (SUPLA i Wi-Fi)](img/panel-glowna.png)

Lista kanałów, parowanie i status (`/matter`) na komputerze. Przyciski akcji mieszczą się w jednej linii; „Zamień w grupę” ma obrys, bo zmiana jest nieodwracalna (przed wykonaniem panel pyta o potwierdzenie):

![Panel: urządzenia Matter](img/panel-matter.png)

Ta sama strona na telefonie (Pixel 9a, ekran 412 px CSS). Na ekranach węższych niż 600 px każdy kanał jest kartą: numer, nazwa z numerem węzła, pod nią stan, przyciski z prawej. Żarówki grupy i licznik gniazdka są wcięte pod swoim kanałem. „Zrób zdjęcie” otwiera aparat bez HTTPS (zwykłe pole wyboru pliku z `capture`), a kod QR odczytuje przeglądarka.

<img src="img/panel-matter-telefon.png" alt="Panel: urządzenia Matter na telefonie" width="360">

W kolumnie stanu kolor pomarańczowy oznacza grupę, w której część żarówek nie odpowiada, a czerwony kanał offline. Dopisek przy węźle „adres zapamiętany (brak rejestracji SRP)” oznacza urządzenie osiągane z zapisanego adresu ([urzadzenia.md](urzadzenia.md)).

Zaawansowane (`/zaawansowane`: zamiana i odłączanie urządzeń, grupy świateł, nazwy kanałów), na komputerze i na telefonie:

![Panel: zaawansowane](img/panel-zaawansowane.png)

<img src="img/panel-zaawansowane-telefon.png" alt="Panel: zaawansowane na telefonie" width="360">

Akcje lokalne (`/akcje`: gesty przycisku podwójnego i pokrętła BILRESA z przypisanymi kanałami i akcjami, reguły czujników), na komputerze i na telefonie. Na zrzutach wszystkie sekcje są rozwinięte; domyślnie strona otwiera się ze zwiniętymi:

![Panel: akcje lokalne](img/panel-akcje.png)

<img src="img/panel-akcje-telefon.png" alt="Panel: akcje lokalne na telefonie" width="360">

Mapa sieci Thread (`/mapa`): bramka w środku, routery (żarówki, gniazdka) na niebiesko, urządzenia na baterii na szaro przy swoim routerze:

![Panel: mapa sieci Thread](img/panel-mapa.png)

Strona ukryta `/dev`: zrzut urządzenia (tu żarówka KAJPLATS) i dane diagnostyczne do pobrania albo wysłania:

![Panel: diagnostyka /dev](img/panel-dev.png)

Dziennik (`/logi`), tu wstrzymany; na zrzucie adresy w dzienniku są zamaskowane. Pod dziennikiem historia startów:

![Panel: dziennik](img/panel-logi.png)

Aktualizacja firmware (`/ota`) i hasło panelu (`/haslo`). Pod wersją panel podaje przyczynę ostatniego startu bramki (włączenie zasilania, restart programowy, błąd oprogramowania, watchdog) i czas pracy; na zrzucie rozwinięta sekcja „Aktualizacja z pliku”:

![Panel: OTA](img/panel-ota.png)

![Panel: hasło](img/panel-haslo.png)

Strona `/` (ustawienia SUPLA i Wi-Fi) pochodzi z portu `supla-device` i zawiera dane konta, więc nie ma jej na zrzutach. Biblioteka ma ją po angielsku; polskie teksty (także wpisy „Ostatni stan”: statusy połączenia z siecią i serwerem SUPLA) nakłada przy budowie łatka `patches/supla-web-polish.py`.

## Dane diagnostyczne (`/dev`)

Strona przydaje się przy zgłaszaniu problemu i przy prośbie o obsługę nowego urządzenia. Wpisz w pasku adresu `http://<adres-bramki>/dev`.

**Zrzut urządzenia** - materiał do dopisania obsługi nowego typu. Wybierz węzeł (na początku listy są urządzenia sparowane bez kanału, czyli zwykle nieobsługiwane) i kliknij „Odczytaj”. Bramka odczytuje z urządzenia wszystkie endpointy, klastry i atrybuty: typy urządzenia, obsługiwane funkcje (FeatureMap), listy atrybutów i komend oraz bieżące wartości (zakresy, jednostki, tryby). Urządzenie na baterii odpowiada dopiero po wybudzeniu, więc naciśnij na nim przycisk tuż przed odczytem (bramka czeka do 1,5 min). Wynik ma format JSON zgodny ze zrzutami projektu [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device) (klucze `endpoint/klaster/atrybut`, wczytywane komendą `import_test_node` serwera matter-server), więc obsługę można rozwijać bez fizycznego urządzenia. Już w bramce pomijane są: numer seryjny, unikalny identyfikator, nazwa i miejsce nadane w innych aplikacjach oraz klastry z danymi sieci i poświadczeniami (AccessControl, NetworkCommissioning, diagnostyka sieci, OperationalCredentials, GroupKeyManagement); ich ścieżki są wypisane w `redacted_paths`. Zrzut trafia do danych diagnostycznych (pełnych i zanonimizowanych). Osobno można go pobrać („Pobierz sam zrzut (JSON)”, `/dev/zrzut.json`) albo wysłać na matter2supla-esp.zjawa.tech („Wyślij sam zrzut”): wtedy zgłoszenie zawiera tylko zrzut, bez dzienników i reszty danych bramki, z opisem problemu, jeśli jest wpisany w polu niżej. Przed wysłaniem przeglądarka przepuszcza zrzut przez tę samą anonimizację co dane diagnostyczne; pokazuje numer zgłoszenia. Bramka pamięta jeden, ostatni zrzut, do restartu. Sprawdzone na sprzęcie: żarówki KAJPLATS (128 atrybutów, ok. 2 s, te same ścieżki co w zrzutach projektu linuksowego) i pilot BILRESA (135 atrybutów, ok. 10 s po wybudzeniu).

**Ostatnia awaria:** gdy bramka zrestartuje się przez błąd oprogramowania, zapisuje zrzut pamięci (partycja `coredump`). Dane diagnostyczne zawierają z niego nazwę zadania, adres błędu i ślad stosu; adresy rozwija się na pliku `controller.elf` tej samej wersji (np. `xtensa-esp32s3-elf-addr2line -pfiaC -e controller.elf <adresy>`). Zrzut zostaje do następnej awarii. Cały zrzut (stosy wszystkich zadań) można pobrać z `/dev/coredump.bin` i odczytać narzędziem z ESP-IDF: `esp-coredump info_corefile -t raw -c coredump.bin controller.elf`.

**Dane diagnostyczne:**

- **Pobierz pełne dane** (`/dev/diag.txt`) - plik ze wszystkimi danymi. Zawiera nazwy kanałów i pilotów, adresy w sieci, nazwę sieci Wi-Fi i dane konta SUPLA, więc zostaw go u siebie.
- **Przygotuj zanonimizowane** - przeglądarka pobiera dane i zastępuje w nich: nazwę sieci Wi-Fi, serwer i e-mail SUPLA, lokalne nazwy kanałów i pilotów (lista z `/dev/prywatne.json`), adresy e-mail, adresy IPv4 i IPv6, 16- i 32-znakowe identyfikatory szesnastkowe oraz nazwę sieci Thread. Wynik jest widoczny w podglądzie przed wysłaniem. Numery węzłów, typy urządzeń i stany zostają, bo bez nich diagnoza nie jest możliwa.
- **Pobierz zanonimizowane** - zapis wersji z podglądu do pliku (np. do załączenia w zgłoszeniu na GitHubie).
- **Wyślij na matter2supla-esp.zjawa.tech** - wysyła wersję z podglądu (z opcjonalnym opisem problemu na początku) i pokazuje numer zgłoszenia, który warto podać, opisując problem. Wysyła przeglądarka, nie bramka, więc komputer albo telefon musi mieć dostęp do internetu. Zgłoszenie trafia do autora projektu, służy tylko do diagnozy i jest usuwane po 90 dniach; usługa zgłoszeń nie zapisuje adresu IP nadawcy (zwykłe dzienniki serwera WWW przechowują go jak przy każdej stronie). Opis usługi po stronie serwera: [webflasher/README.md](../webflasher/README.md#zgłoszenia-diagnostyczne).

Anonimizacja działa na wzorcach, więc przed wysłaniem przejrzyj podgląd, zwłaszcza dzienniki.

## Hasło

HTTP Basic, użytkownik `admin`. Bez ustawionego hasła każda strona przekierowuje na `/haslo`. Hasło ma od 8 do 64 znaków i jest przechowywane jako solony skrót SHA-256 (1000 iteracji) w NVS. Po 5 błędnych próbach logowanie jest blokowane na 60 s.
Reset hasła z konsoli: `matter esp m2s passwd -`.

## Konsola szeregowa

Natywny port USB (USB Serial/JTAG), 115200 bodów. Wszystkie komendy zaczynają się od `matter esp`.

| Komenda | Działanie |
| --- | --- |
| `m2s pair <MT:kod lub 11 cyfr> [auto\|cover2\|grillplats\|relay\|light\|rgb\|none] [replace <węzeł>]` | parowanie; numer węzła nadawany automatycznie; `cover2` = dwa przekaźniki jako jeden kanał rolety (góra/dół); `none` = bez kanału (na zapas); `replace` = nowe urządzenie przejmuje kanały i miejsca w grupach podanego węzła |
| `m2s group new cct\|rgb`, `m2s group add <grupa> <węzeł> <endpoint> cct\|rgb`, `m2s group convert <kanał>`, `m2s group remove <grupa> <żarówka>`, `m2s group list` | grupy świateł (jeden kanał, wiele żarówek); parowanie do grupy: `m2s pair <kod> auto group <N>`; `convert` zamienia kanał pojedynczego światła w grupę (potem `m2s supla restart`) |
| `m2s detect <węzeł> [dry] [cover2]` | ponowne rozpoznanie typu już sparowanego urządzenia; `dry` tylko loguje wynik, bez dodawania kanałów; `cover2` = dwa przekaźniki jako roleta |
| `m2s add <węzeł> <endpoint> <typ>`, `m2s add <węzeł> <endpoint góra> cover2 <endpoint dół>` lub `m2s add <węzeł> grillplats` | ręczne dodanie kanału (typ `cover` = roleta Matter, `cover2` = roleta na dwóch przekaźnikach) |
| `m2s list` | lista kanałów wraz ze stanem |
| `m2s identify <kanał> [żarówka]` | lokalizacja (urządzenie miga 10 s); dla grupy bez numeru żarówki migają wszystkie |
| `m2s detach <węzeł>` | odłącza urządzenie: kanały zostają jako wolne (offline), żarówka znika z grup; potem `m2s supla restart` |
| `m2s replace <stary> <nowy>` | sparowany wcześniej węzeł przejmuje miejsca starego (ten sam numer = ponowne podłączenie odłączonego) |
| `m2s name <kanał> [nazwa]` | lokalna nazwa kanału (tylko panel, nie trafia do SUPLA); bez nazwy usuwa ją |
| `m2s remote`, `m2s remote bind <pilot> <gest> <kanał\|-> <akcja>`, `m2s remote name <pilot> [nazwa]`, `m2s remote remove <pilot>` | piloty i akcje lokalne: lista z gestami, przypisanie akcji do gestu (numery gestów i akcji podaje `m2s remote`), nazwa, usunięcie pilota z bramki (bez rozparowania) |
| `m2s rule`, `m2s rule add <czujnik> <zdarzenie> <kanał> <akcja>`, `m2s rule remove\|on\|off\|test <n>` | akcje z czujników: lista reguł, dodanie (zdarzenie 1 = wykryto wodę / ruch / zamknięto, 2 = woda ustąpiła / ruch ustał / otwarto), usunięcie, wyłączenie i włączenie, wykonanie na próbę |
| `m2s info` | marka, model (VID/PID) i wersja firmware sparowanych urządzeń, odczytane z klastra BasicInformation |
| `m2s mem` | raport pamięci: stosy zadań (rozmiar, najmniejszy zapas, pamięć wewnętrzna czy PSRAM) i rozkład zajętych bloków sterty wewnętrznej; ten sam raport jest w `/dev/diag.txt` |
| `m2s addr` | zapamiętane adresy węzłów i to, czy są teraz zarejestrowane w SRP |
| `m2s supla server <host>` / `email <adres>` / `status` / `restart` | konto SUPLA |
| `m2s cfgmode` | tryb konfiguracji (punkt dostępowy) |
| `m2s passwd <hasło>` / `-` | ustaw lub usuń hasło panelu |
| `diagnostics mem-dump` | statystyki pamięci |

Konsola jest na porcie USB układu S3 i uruchamia się tylko wtedy, gdy przy starcie bramki na tym porcie jest komputer (bramka czeka na niego do 1,5 s). Przy zasilaniu z ładowarki konsola jest wyłączona do następnego startu, a dziennik jest dostępny w panelu (`/logi`); żeby użyć konsoli, podłącz komputer i zrestartuj bramkę.

Radio Thread (C5 albo C6) ma osobną konsolę (115200 bodów), tylko do odczytu: przy starcie i co 10 s wypisuje linię z wersją ESP-IDF, układem i pinami UART do bramki, a przy starcie także logi ESP-IDF. Na C5 jest na wbudowanym porcie USB, na C6 na gnieździe mostka USB-UART i na wbudowanym porcie USB; patrz [faq.md](faq.md).

**Uwaga:** otwarcie portu konsoli może zresetować płytkę (zależnie od sterownika). Po otwarciu odczekaj ok. 15 s na start; kanały Thread wracają po 70-100 s. Długie linie wysyłaj znak po znaku (przerwa 8 ms), inaczej się gubią.

## Zmiana konta SUPLA

Serwer i e-mail konta ustawia strona `/` albo konsola (`m2s supla server <host>`, `m2s supla email <adres>`, potem `m2s supla restart`). Przy przejściu na nowe konto (np. z testowego na docelowe):

1. W SUPLA Cloud nowego konta włącz rejestrację nowych urządzeń na czas pierwszego połączenia.
2. Wpisz serwer i e-mail nowego konta i zrestartuj bramkę.
3. Bramka zarejestruje się jako nowe urządzenie i pokaże kanały w tej samej kolejności. Historia, nazwy i ustawienia kanałów z poprzedniego konta nie są przenoszone.

*Ten scenariusz (zmiana konta na działającej bramce) nie był jeszcze sprawdzany.*
