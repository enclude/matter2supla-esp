# Panel WWW i konsola

Panel działa po HTTP (bez HTTPS, żeby oszczędzić pamięć RAM) i **nie powinien być wystawiany do Internetu**. Adres: IP bramki w sieci lokalnej (z routera) albo `192.168.4.1` w trybie punktu dostępowego `Matter2Supla-XXXX`, który włącza się tylko bez zapisanej sieci Wi-Fi albo w trybie konfiguracji.

## Strony

| Adres | Funkcja |
| --- | --- |
| `/` | ustawienia SUPLA i Wi-Fi (z portu `supla-device`) |
| `/matter` | lista kanałów ze stanem (odświeżana co 30 s), przyciski „Lokalizuj” (urządzenie miga) i „Zamień w grupę” (pojedyncze światło -> grupa świateł), parowanie (zdjęcie kodu QR aparatem lub z galerii telefonu, kod `MT:...` albo 11-cyfrowy kod ręczny), wybór typu (domyślnie rozpoznawanie automatyczne) i kanału dla żarówki, nowa grupa świateł |
| `/ota` | aktualizacja firmware: sprawdzenie najnowszej wersji w wydaniach GitHub i aktualizacja jednym przyciskiem; można też podać własny adres HTTPS pliku aplikacji albo wskazać plik aplikacji z dysku. Bramka zapisuje obraz do drugiej partycji OTA i restartuje się; przy błędzie albo awarii zostaje poprzednie firmware. Szczegóły: [aktualizacje.md](aktualizacje.md) |
| `/zaawansowane` | zamiana i odłączanie urządzeń (np. po awarii), przypisanie sparowanego urządzenia do kanałów innego węzła, przypisanie żarówek do grup świateł, lokalne nazwy kanałów; szczegóły w [urzadzenia.md](urzadzenia.md#zamiana-i-odłączanie-urządzeń) |
| `/akcje` | akcje lokalne. Czujniki: reguły „zmiana stanu czujnika zalania, ruchu albo otwarcia -> kanał i akcja” (dodawanie, wyłączanie, próba, usuwanie). Piloty: dla każdego gestu wybór kanału i akcji, nazwa pilota, stan (połączenie, bateria, ostatni gest), „Lokalizuj”, usunięcie pilota. Sekcje są domyślnie zwinięte; rozwija je kliknięcie w nagłówek albo „Rozwiń”, a przeglądarka pamięta rozwinięte. Odnośnik „Akcje” pojawia się w nawigacji po sparowaniu pierwszego pilota albo czujnika zalania, ruchu lub otwarcia; szczegóły w [urzadzenia.md](urzadzenia.md#piloty-i-akcje-lokalne) |
| `/logi` | dziennik bramki: ostatnie wpisy z pamięci (giną po restarcie), odświeżane co 2 s, z przyciskami „Wstrzymaj” i „Pobierz” (`/logi.txt`). Pomija wpisy o każdym pakiecie Matter i skanowaniu Bluetooth; ostrzeżenia i błędy są zawsze. Przydatny przy nieudanym parowaniu. Przy każdym restarcie programowym (aktualizacja, zmiana ustawień, awaria radia) bramka zapisuje koniec dziennika w pamięci trwałej: odnośnik „dziennik sprzed ostatniego restartu” (`/logi.txt?restart`). Pod dziennikiem jest historia ostatnich 16 startów bramki zapisana w pamięci trwałej (przyczyna resetu, czy było Wi-Fi, czas pracy, siła sygnału, liczba i powód rozłączeń Wi-Fi): pokazuje, co działo się, gdy bramka była niedostępna, np. restarty w pętli albo spadki napięcia. Gdy bramka przez 30 s od startu nie dostanie adresu z sieci, zapisuje w pamięci trwałej początek i koniec dziennika oraz etap startu; po następnym starcie jest on pod odnośnikiem „dziennik ostatniego startu bez Wi-Fi” (`/logi.txt?start`). Może zawierać adresy urządzeń w sieci |
| `/mapa` | mapa sieci Thread: graf połączeń (bramka, routery, urządzenia na baterii przy swoim routerze, linie w kolorze jakości łącza) i tabela łączy. Dane zbiera bramka diagnostyką sieci Thread po otwarciu strony albo przyciskiem „Odśwież mapę” (ok. 0,5-5 s); urządzenia są podpisane nazwami z panelu (dopasowanie po adresach z rejestru SRP). Jakość łącza w skali 0-3 dla obu kierunków, sygnał w dBm dla urządzeń w zasięgu bramki. Router, który nie odpowiada (np. wyłączone gniazdko), jest pokazany osobno. Kliknięcie w urządzenie na grafie zostawia tylko jego łącza; łącza między routerami można ukryć |
| `/haslo` | hasło panelu |

### Zrzuty ekranu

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

Aktualizacja firmware (`/ota`) i hasło panelu (`/haslo`). Pod wersją panel podaje przyczynę ostatniego startu bramki (włączenie zasilania, restart programowy, błąd oprogramowania, watchdog) i czas pracy; na zrzucie rozwinięta sekcja „Aktualizacja z pliku”:

Mapa sieci Thread (`/mapa`): bramka w środku, routery (żarówki, gniazdka) na niebiesko, urządzenia na baterii na szaro przy swoim routerze:

![Panel: mapa sieci Thread](img/panel-mapa.png)

![Panel: OTA](img/panel-ota.png)

![Panel: hasło](img/panel-haslo.png)

Strona `/` (ustawienia SUPLA i Wi-Fi) pochodzi z portu `supla-device` i zawiera dane konta, więc nie ma jej na zrzutach.

## Hasło

HTTP Basic, użytkownik `admin`. Bez ustawionego hasła każda strona przekierowuje na `/haslo`. Hasło jest przechowywane jako solony skrót SHA-256 (1000 iteracji) w NVS. Po 5 błędnych próbach logowanie jest blokowane na 60 s.
Reset hasła z konsoli: `matter esp m2s passwd -`.

## Konsola szeregowa

Natywny port USB (USB Serial/JTAG), 115200 bodów. Wszystkie komendy zaczynają się od `matter esp`.

| Komenda | Działanie |
| --- | --- |
| `m2s pair <MT:kod lub 11 cyfr> [auto\|grillplats\|relay\|light\|rgb\|none] [replace <węzeł>]` | parowanie; numer węzła nadawany automatycznie; `none` = bez kanału (na zapas); `replace` = nowe urządzenie przejmuje kanały i miejsca w grupach podanego węzła |
| `m2s group new cct\|rgb`, `m2s group add <grupa> <węzeł> <endpoint> cct\|rgb`, `m2s group convert <kanał>`, `m2s group remove <grupa> <żarówka>`, `m2s group list` | grupy świateł (jeden kanał, wiele żarówek); parowanie do grupy: `m2s pair <kod> auto group <N>`; `convert` zamienia kanał pojedynczego światła w grupę (potem `m2s supla restart`) |
| `m2s detect <węzeł> [dry]` | ponowne rozpoznanie typu już sparowanego urządzenia; `dry` tylko loguje wynik, bez dodawania kanałów |
| `m2s add <węzeł> <endpoint> <typ>` lub `m2s add <węzeł> grillplats` | ręczne dodanie kanału |
| `m2s list` | lista kanałów wraz ze stanem |
| `m2s identify <kanał> [żarówka]` | lokalizacja (urządzenie miga 10 s); dla grupy bez numeru żarówki migają wszystkie |
| `m2s detach <węzeł>` | odłącza urządzenie: kanały zostają jako wolne (offline), żarówka znika z grup; potem `m2s supla restart` |
| `m2s replace <stary> <nowy>` | sparowany wcześniej węzeł przejmuje miejsca starego (ten sam numer = ponowne podłączenie odłączonego) |
| `m2s name <kanał> [nazwa]` | lokalna nazwa kanału (tylko panel, nie trafia do SUPLA); bez nazwy usuwa ją |
| `m2s remote`, `m2s remote bind <pilot> <gest> <kanał\|-> <akcja>`, `m2s remote name <pilot> [nazwa]`, `m2s remote remove <pilot>` | piloty i akcje lokalne: lista z gestami, przypisanie akcji do gestu (numery gestów i akcji podaje `m2s remote`), nazwa, usunięcie pilota z bramki (bez rozparowania) |
| `m2s rule`, `m2s rule add <czujnik> <zdarzenie> <kanał> <akcja>`, `m2s rule remove\|on\|off\|test <n>` | akcje z czujników: lista reguł, dodanie (zdarzenie 1 = wykryto wodę / ruch / zamknięto, 2 = woda ustąpiła / ruch ustał / otwarto), usunięcie, wyłączenie i włączenie, wykonanie na próbę |
| `m2s addr` | zapamiętane adresy węzłów i to, czy są teraz zarejestrowane w SRP |
| `m2s supla server <host>` / `email <adres>` / `status` / `restart` | konto SUPLA |
| `m2s cfgmode` | tryb konfiguracji (punkt dostępowy) |
| `m2s passwd <hasło>` / `-` | ustaw lub usuń hasło panelu |
| `diagnostics mem-dump` | statystyki pamięci |

Konsola jest na porcie USB układu S3 i uruchamia się tylko wtedy, gdy przy starcie bramki na tym porcie jest komputer (bramka czeka na niego do 1,5 s). Przy zasilaniu z ładowarki konsola jest wyłączona do następnego startu, a dziennik jest dostępny w panelu (`/logi`); żeby użyć konsoli, podłącz komputer i zrestartuj bramkę.

**Uwaga:** otwarcie portu konsoli może zresetować płytkę (zależnie od sterownika). Po otwarciu odczekaj ok. 15 s na start; kanały Thread wracają po 70-100 s. Długie linie wysyłaj znak po znaku (przerwa 8 ms), inaczej się gubią.

## Zmiana konta SUPLA

Serwer i e-mail konta ustawia strona `/` albo konsola (`m2s supla server <host>`, `m2s supla email <adres>`, potem `m2s supla restart`). Przy przejściu na nowe konto (np. z testowego na docelowe):

1. W SUPLA Cloud nowego konta włącz rejestrację nowych urządzeń na czas pierwszego połączenia.
2. Wpisz serwer i e-mail nowego konta i zrestartuj bramkę.
3. Bramka zarejestruje się jako nowe urządzenie i pokaże kanały w tej samej kolejności. Historia, nazwy i ustawienia kanałów z poprzedniego konta nie są przenoszone.

*Ten scenariusz (zmiana konta na działającej bramce) nie był jeszcze sprawdzany.*
