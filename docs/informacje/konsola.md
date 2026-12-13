# Konsola szeregowa

Natywny port USB (USB Serial/JTAG), 115200 bodów.

Każde polecenie wpisuje się z przedrostkiem `matter esp`, np. `matter esp m2s ota status` albo `matter esp diagnostics mem-dump`. Samo `m2s ...` konsola odrzuca. W tabeli niżej i na innych stronach przedrostek bywa pominięty dla czytelności: `m2s list` oznacza `matter esp m2s list`.

| Polecenie | Działanie |
| --- | --- |
| `m2s pair <MT:kod lub 11 cyfr> [auto\|cover2\|grillplats\|relay\|light\|rgb\|none\|otaprovider] [group <numer>] [replace <węzeł>] [name <nazwa>]` | parowanie; numer węzła nadawany automatycznie; `cover2` = dwa przekaźniki jako jeden kanał rolety (góra/dół); `none` = bez kanału (na zapas); `otaprovider` = moduł ESP32-C5 albo ESP32-C6 z programem dostawcy aktualizacji, bez kanału i bez restartu ([Aktualizacje urządzeń](../instrukcja/aktualizacje-urzadzen.md)); `replace` = nowe urządzenie przejmuje kanały i miejsca w grupach podanego węzła; `name` = nazwa nowych kanałów (też nazwa początkowa w SUPLA) albo nowego pilota, jak pole „Nazwa” w panelu; zawsze na końcu, nazwą jest cała reszta wiersza, np. `m2s pair <kod> name Lampa salon` (niesprawdzone z prawdziwym urządzeniem) |
| `m2s group new cct\|rgb`, `m2s group add <grupa> <węzeł> <endpoint> cct\|rgb`, `m2s group convert <kanał>`, `m2s group remove <grupa> <żarówka>`, `m2s group list` | grupy świateł (jeden kanał, wiele żarówek); parowanie do grupy: `m2s pair <kod> auto group <N>`; `convert` zamienia kanał pojedynczego światła w grupę (potem `m2s supla restart`) |
| `m2s detect <węzeł> [dry] [cover2] [group <numer>]` | ponowne rozpoznanie typu już sparowanego urządzenia; `dry` tylko loguje wynik, bez dodawania kanałów; `cover2` = dwa przekaźniki jako roleta |
| `m2s add <węzeł> <endpoint> <typ>`, `m2s add <węzeł> <endpoint góra> cover2 <endpoint dół>` lub `m2s add <węzeł> grillplats` | ręczne dodanie kanału (typ `cover` = roleta Matter, `cover2` = roleta na dwóch przekaźnikach) |
| `m2s list` | lista kanałów: węzeł, endpoint, rodzaj (numer i nazwa, także kanałów wirtualnych) i stan |
| `m2s identify <kanał> [żarówka]` | lokalizacja (urządzenie miga 10 s); dla grupy bez numeru żarówki migają wszystkie |
| `m2s detach <węzeł>` | odłącza urządzenie: kanały zostają jako wolne (offline), żarówka znika z grup; potem `m2s supla restart` |
| `m2s replace <stary> <nowy>` | sparowany wcześniej węzeł przejmuje miejsca starego (ten sam numer = ponowne podłączenie odłączonego) |
| `m2s name <kanał> [nazwa]` | nazwa kanału w panelu, wysyłana też do SUPLA jako nazwa początkowa (serwer przyjmuje ją tylko dla kanału bez nazwy, [Nazwy kanałów](../instrukcja/kanaly.md#nazwy-kanałów)); bez nazwy usuwa ją |
| `m2s remote`, `m2s remote bind <pilot> <gest> <kanał\|-> <akcja>`, `m2s remote name <pilot> [nazwa]`, `m2s remote remove <pilot>` | piloty i akcje lokalne: lista z gestami, przypisanie akcji do gestu (numery akcji i gestów przycisku podwójnego podaje `m2s remote`; pokrętło: kanał pilota od 0 razy 5 plus 0 obrót w prawo, 1 w lewo, 2 wciśnięcie, 3 podwójnie, 4 przytrzymanie), nazwa, usunięcie pilota z bramki (bez rozparowania) |
| `m2s rule`, `m2s rule add <czujnik> <zdarzenie> <kanał> <akcja> [<kanał warunku> <stan 0\|1>]`, `m2s rule remove\|on\|off\|test <n>` | akcje z czujników: lista reguł, dodanie (zdarzenie 1 = wykryto wodę / ruch / zamknięto / włączono, 2 = woda ustąpiła / ruch ustał / otwarto / wyłączono; opcjonalny warunek: kanał czujnika albo kanału wirtualnego i wymagany stan), usunięcie, wyłączenie i włączenie, wykonanie na próbę |
| `m2s rule ladd <kanał> <pomiar> <1\|2> <próg> <minuty> <kanał docelowy> <akcja> [<kanał warunku> <stan 0\|1>]`, `m2s rule lremove\|lon\|loff\|ltest <n>` | [akcje z progów pomiarów](../instrukcja/akcje-lokalne.md#akcje-z-progów-pomiarów) (listę pokazuje `m2s rule`, pod regułami czujników): dodanie (pomiar: 1 temperatura, 2 wilgotność, 3 CO2, 4 PM2.5, 17 moc czynna, 18 napięcie, 19 natężenie; 1 = powyżej, 2 = poniżej; próg w jednostkach wielkości, np. `5` albo `2000.5`; minuty 0 = od razu, najwyżej 240), usunięcie, włączenie i wyłączenie, wykonanie na próbę. Niesprawdzone na sprzęcie |
| `m2s push`, `m2s push test`, `m2s push on\|off` | powiadomienia Pushover: stan (bez kluczy), wiadomość próbna, włączenie i wyłączenie; klucze ustawia się tylko w panelu (`/powiadomienia`) |
| `m2s stats`, `m2s stats on\|off` | [licznik działających bramek](../instrukcja/aktualizacje.md#licznik-działających-bramek): stan, wysyłane wartości (losowy identyfikator, wersja, płytka) i czas od ostatniego zgłoszenia; włączenie i wyłączenie (wyłączenie kasuje identyfikator) |
| `m2s info` | marka, model (VID/PID) i wersja firmware sparowanych urządzeń, odczytane z klastra BasicInformation, oraz numer wersji (`SoftwareVersion`) i znaczniki aktualizacji (OTA Requestor, ICD, LIT) |
| `m2s ota list`, `m2s ota check`, `m2s ota start <węzeł>`, `m2s ota status`, `m2s ota stop`, `m2s ota forget` | [aktualizacje urządzeń](../instrukcja/aktualizacje-urzadzen.md) przez dostawcę OTA: lista urządzeń z obecną i dostępną wersją, sprawdzenie rejestru DCL (wynik po kilkunastu sekundach w `list`; bez sparowanego dostawcy odmowa), zlecenie aktualizacji (kolejka), stan dostawcy z bieżącą aktualizacją (numer próby z 5 i powód porażki poprzedniej), kolejką (ponowienia, czekanie na urządzenie offline) i ostatnimi wynikami z liczbą prób, przerwanie z wyczyszczeniem kolejki, odłączenie dostawcy. Sprawdzone z dostawcą na płytce ESP32-C5 (bez `forget`) |
| `m2s mem` | raport pamięci: stosy zadań (rozmiar, najmniejszy zapas, pamięć wewnętrzna czy PSRAM) i rozkład zajętych bloków sterty wewnętrznej; ten sam raport jest w `/dev/diag.txt` |
| `m2s addr` | zapamiętane adresy węzłów i to, czy są teraz zarejestrowane w SRP |
| `m2s supla server <host>` / `email <adres>` / `status` / `restart` | konto SUPLA |
| `m2s cfgmode` | tryb konfiguracji (punkt dostępowy) |
| `m2s passwd <hasło>` / `-` | ustaw lub usuń hasło panelu |
| `diagnostics mem-dump` | statystyki pamięci |

Konsola jest na porcie USB układu S3 i uruchamia się tylko wtedy, gdy przy starcie bramki na tym porcie jest komputer (bramka czeka na niego do 1,5 s). Przy zasilaniu z ładowarki konsola jest wyłączona do następnego startu, a dziennik jest dostępny w panelu (`/logi`); żeby użyć konsoli, podłącz komputer i zrestartuj bramkę.

Radio Thread (C5 albo C6) ma osobną konsolę (115200 bodów), tylko do odczytu: przy starcie i co 10 s wypisuje linię z wersją ESP-IDF, układem i pinami UART do bramki, a przy starcie także logi ESP-IDF. Na C5 jest na wbudowanym porcie USB, na C6 na gnieździe mostka USB-UART i na wbudowanym porcie USB; patrz [Skąd wiem, że radio w ogóle działa?](../instrukcja/rozwiazywanie-problemow.md#skąd-wiem-że-radio-w-ogóle-działa).

**Uwaga:** otwarcie portu konsoli może zresetować płytkę (zależnie od sterownika). Po otwarciu odczekaj ok. 15 s na start; kanały Thread wracają po 70-100 s. Długie linie wysyłaj znak po znaku (przerwa 8 ms), inaczej się gubią.
