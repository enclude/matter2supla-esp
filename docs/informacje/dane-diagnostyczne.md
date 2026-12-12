# Dane diagnostyczne: co trafia na serwer projektu

Strona opisuje, jakie dane mogą trafić od Ciebie na serwer projektu `matter2supla-esp.zjawa.tech` przy zgłaszaniu problemu: co zawierają, co jest w nich zastępowane, co zostaje i kto je widzi. Opis powstał z kodu (panel bramki `gateway/main/m2s_web.cpp`, strona wgrywania `webflasher/site/`, usługa `webflasher/diag/diag_server.py`, `webflasher/nginx.conf`).

**Bramka sama nie wysyła żadnych danych diagnostycznych.** Każde zgłoszenie wysyła przeglądarka, po kliknięciu przycisku i potwierdzeniu w oknie. Są trzy drogi:

| Droga | Gdzie | Co wychodzi | Anonimizacja | Kto widzi i jak długo |
| --- | --- | --- | --- | --- |
| „Wyślij na matter2supla-esp.zjawa.tech” | panel bramki, strona `/dev` | tekst z podglądu: dane diagnostyczne bramki po anonimizacji i opcjonalny opis problemu | zawsze, w przeglądarce, z podglądem przed wysłaniem | autor projektu; plik na serwerze, usuwany po 90 dniach |
| „Wyślij sam zrzut” | panel bramki, strona `/dev` | zrzut atrybutów jednego urządzenia Matter i opcjonalny opis problemu | zawsze, w przeglądarce, bez podglądu | jak wyżej |
| „Wyślij do nas” | strona wgrywania, zakładka Debug | zapis konsoli szeregowej płytki i opcjonalny opis | opcjonalna (pole domyślnie zaznaczone), tylko e-mail oraz końcówki adresów MAC i IPv4 | jak wyżej |
| „Udostępnij podgląd na żywo” | strona wgrywania, zakładka Debug | zapis konsoli szeregowej, na bieżąco | ta sama opcja co wyżej | każdy, kto ma link; tylko w pamięci serwera, najwyżej 2 godziny i 10 minut |

Plików pobieranych na dysk (`/dev/diag.txt`, „Pobierz zanonimizowane”, `/dev/zrzut.json`, `/dev/coredump.bin`, `/logi.txt`, „Pobierz plik” w zakładce Debug) nikt nie wysyła: zostają u Ciebie, dopóki sam ich komuś nie przekażesz.

Poza diagnostyką bramka łączy się z serwerem projektu tylko raz na dobę ([licznik działających bramek](../instrukcja/aktualizacje.md#licznik-działających-bramek), do wyłączenia suwakiem), a nową wersję sprawdza na GitHubie ([Skąd bramka bierze aktualizacje](../instrukcja/aktualizacje.md#skąd-bramka-bierze-aktualizacje)).

## Panel bramki (`/dev`)

Obsługa strony: [Panel WWW, Dane diagnostyczne](../instrukcja/panel.md#dane-diagnostyczne-dev).

### Jak powstaje zgłoszenie

1. „Przygotuj zanonimizowane”: przeglądarka pobiera z bramki pełne dane (`/dev/diag.txt`) i listę Twoich tekstów do ukrycia (`/dev/prywatne.json`). Oba pliki zostają w przeglądarce.
2. Skrypt strony zastępuje w danych teksty z listy i wzorce adresów ([tabela niżej](#co-zastępuje-anonimizacja)) i pokazuje wynik w polu podglądu.
3. „Wyślij na matter2supla-esp.zjawa.tech”: po potwierdzeniu przeglądarka wysyła dokładnie tekst z podglądu, poprzedzony opisem problemu, jeśli go wpisałeś.

Żądanie to `POST https://matter2supla-esp.zjawa.tech/api/diag` z treścią `text/plain`. Strona nie dodaje do niego ciasteczek, identyfikatorów ani własnych nagłówków. Przeglądarka dopisuje nagłówki standardowe, w tym `Origin` i `Referer` z adresem, pod którym masz otwarty panel (np. `http://192.168.1.20/`), oraz `User-Agent`; jak każde połączenie, żądanie przychodzi z Twojego publicznego adresu IP. Co z tego zostaje na serwerze: [Serwer](#serwer-co-jest-zapisywane).

Lista `/dev/prywatne.json` zawiera: nazwę sieci Wi-Fi, serwer i e-mail SUPLA, lokalne nazwy kanałów, nazwy pilotów, klucz aplikacji i klucz użytkownika Pushover, nazwę urządzenia Pushover, identyfikator licznika bramek i własne teksty reguł powiadomień. Bramka podaje ją tylko przeglądarce zalogowanej do panelu; lista nie jest wysyłana na serwer projektu.

### Co zawiera pełny plik

Kolumna „Po anonimizacji” mówi, co z danej sekcji zostaje w wysyłanej wersji.

| Sekcja `diag.txt` | Zawartość | Po anonimizacji |
| --- | --- | --- |
| nagłówek | wersja firmware, data i godzina budowy, wersja ESP-IDF, partycja; czas pracy i przyczyna startu; wolna pamięć; zapas stosu serwera WWW; Wi-Fi: siła sygnału i kanał (bez nazwy sieci); Thread: rola, kanał, RLOC16; wersja firmware radia z modelem płytki; kod stanu SUPLA i liczba kanałów; stan licznika bramek (bez identyfikatora) | bez zmian |
| Starty | do 16 ostatnich startów: przyczyna resetu, czy było Wi-Fi, czas pracy, siła sygnału, liczba i powód rozłączeń Wi-Fi | bez zmian |
| Pamięć | zadania systemu (nazwa, stos, zapas) i rozkład sterty wewnętrznej | bez zmian |
| Kanały SUPLA | numer kanału, rodzaj, numer węzła, endpoint, znacznik „odłączony”, lokalna nazwa, bieżący stan (online lub offline, wartości, dla licznika energii także pomiary, których urządzenie nie podało) | nazwa zastąpiona, reszta zostaje |
| Urządzenia | numer węzła, producent, model, VID, PID, wersja firmware urządzenia | bez zmian |
| Grupy świateł | rodzaj grupy i lista żarówek (węzeł/endpoint) | bez zmian |
| Piloty | rodzaj, numer węzła, liczba endpointów, bateria, stan połączenia, nazwa; gesty z przypisanym kanałem i akcją | nazwa zastąpiona, reszta zostaje |
| Reguły czujników, Reguły progowe | kanał źródłowy, zdarzenie albo pomiar z progiem i czasem, kanał docelowy, akcja, warunek, czy włączona | bez zmian |
| Powiadomienia (Pushover) | czy dane konta są wpisane (same klucze nie są wypisywane), czy włączone, maska zdarzeń bramki, progi niedostępności i baterii; liczniki wysyłek; wynik ostatniej wysyłki (kod HTTP i komunikat błędu); reguły: źródło (nazwa kanału albo pilota), priorytet, własny tekst | nazwy i własne teksty zastąpione, reszta zostaje |
| Mapa sieci Thread | ostatnia zebrana mapa: routery (RLOC16, numer węzła, siła sygnału, jakość łączy) i urządzenia podrzędne (RLOC16, rodzic, jakość, zasilanie, numer węzła) | bez zmian |
| Ostatnia awaria | z zapisu `coredump`: nazwa zadania, adres i przyczyna błędu, ślad stosu, początek skrótu pliku ELF | bez zmian |
| Zrzut urządzenia | ostatni zrzut atrybutów z sekcji „Zrzut urządzenia”, jeśli był robiony ([niżej](#zrzut-urządzenia)) | wzorce jak w całym pliku |
| Dzienniki | trzy zapisy: sprzed ostatniego restartu programowego, z ostatniego startu bez Wi-Fi, bieżący (do 48 KB, wpisy obcięte do 200 znaków, bez wpisów o każdym pakiecie Matter i skanowaniu Bluetooth) | wzorce jak w całym pliku |

W dziennikach są między innymi: adres IP bramki, nazwa sieci Wi-Fi, nazwa serwera SUPLA, GUID urządzenia SUPLA (wpis `GUID: ...` przy starcie), nazwa hosta bramki `Matter2Supla-XXXX`, numery węzłów, producent i model sparowanych urządzeń, adresy IPv6 urządzeń Thread, zdarzenia czujników i reguł (numer kanału, zdarzenie, wartość pomiaru) oraz treść każdego wysyłanego powiadomienia. Nie ma w nich hasła Wi-Fi, hasła panelu, klucza AuthKey SUPLA, kluczy Pushover ani kodów parowania: kod bramki ich nie wypisuje. Wpisów bibliotek (ESP-IDF, ESP-Matter, OpenThread) nie sprawdzaliśmy wiersz po wierszu, dlatego przed wysłaniem warto przejrzeć podgląd.

### Co zastępuje anonimizacja

Anonimizację robi skrypt strony `/dev` w przeglądarce, nie bramka. Kolejność jak w tabeli.

| Co | Zastąpione przez | Uwagi |
| --- | --- | --- |
| teksty z listy `/dev/prywatne.json` (nazwa Wi-Fi, serwer i e-mail SUPLA, nazwy kanałów i pilotów, klucze i nazwa urządzenia Pushover, identyfikator licznika, własne teksty powiadomień) | `[ukryte]` | każde wystąpienie w całym pliku, także w dziennikach; tylko teksty o długości co najmniej 3 znaków, wielkość liter musi się zgadzać |
| adresy e-mail | `[e-mail]` | |
| adresy IPv6 i adresy MAC zapisane z dwukropkami | `[adres]` | |
| adresy IPv4 | `[IPv4]` | także inne napisy z czterech liczb rozdzielonych kropkami, np. czteroczłonowa wersja firmware urządzenia |
| ciągi 32 znaków szesnastkowych | `[id]` | np. GUID SUPLA w dzienniku |
| ciągi 16 znaków szesnastkowych, także z `0x` | `[id]` | np. adresy rozszerzone Thread, identyfikatory fabric; ciągi zaczynające się od ośmiu zer zostają (tak wyglądają numery węzłów) |
| nazwa sieci Thread w domyślnej postaci `OpenThread-xxxx` | `[sieć Thread]` | |

### Co zostaje i może wskazywać na Ciebie

- **Opis problemu** (do 2000 znaków) idzie bez zmian. Nie wpisuj w nim niczego, czego nie chcesz przekazać.
- Nazwy krótsze niż 3 znaki (kanału, pilota, sieci Wi-Fi) nie są zastępowane.
- Numery węzłów i endpointy, rodzaje kanałów, producent, model i wersja firmware każdego urządzenia: razem opisują, co masz w domu.
- Reguły czujników, progów i pilotów (który kanał co przełącza, progi, czasy) oraz ustawienia powiadomień, bez nazw i własnych tekstów.
- Treść powiadomień w dzienniku w części, która nie jest nazwą ani Twoim tekstem: rodzaj zdarzenia, wartości pomiarów, liczba minut.
- Sieć: kanał i siła sygnału Wi-Fi, powody rozłączeń, kanał Thread, RLOC16 bramki i urządzeń, jakość łączy, nazwa hosta `Matter2Supla-XXXX` (dwa ostatnie bajty adresu MAC bramki).
- Wersja firmware bramki z datą budowy, wersja radia i model płytki, czasy pracy i historia startów.
- Identyfikatory w innej postaci niż wzorce z tabeli: adresy MAC bez dwukropków, ciągi szesnastkowe innej długości, nazwa sieci Thread inna niż domyślna.
- W zrzucie urządzenia: wszystko, czego bramka nie pominęła ([niżej](#zrzut-urządzenia)).

Jeśli coś z tej listy Ci przeszkadza, użyj „Pobierz zanonimizowane”, popraw plik w edytorze i prześlij go inną drogą (np. w zgłoszeniu na GitHubie).

### Zrzut urządzenia

Zrzut (`/dev/zrzut.json`, do 128 KB) to wszystkie atrybuty wybranego urządzenia Matter: endpointy, typy, klastry, listy atrybutów i komend oraz bieżące wartości. Już w bramce pomijane są:

- klastry AccessControl (31), NetworkCommissioning (49), GeneralDiagnostics (51), diagnostyka Thread, Wi-Fi i Ethernet (53, 54, 55), OperationalCredentials (62) i GroupKeyManagement (63), w całości;
- w klastrach BasicInformation (40) i BridgedDeviceBasicInformation (57): nazwa (NodeLabel), miejsce (Location), numer seryjny (SerialNumber) i unikalny identyfikator (UniqueID).

Ścieżki pominiętych atrybutów (same numery, bez wartości) są wypisane w polu `redacted_paths`. Zostają: numer węzła, producent, model, VID, PID, wersje sprzętu i firmware, data produkcji i pozostałe pola BasicInformation, wartości wszystkich innych klastrów (stany, pomiary, ustawienia, tryby), w tym klastry producenta oraz etykiety z klastrów FixedLabel i UserLabel, jeśli urządzenie je ma. Ciągi bajtów są zapisane w base64, więc wzorce anonimizacji ich nie rozpoznają.

Na końcu zrzutu bramka dopisuje własne dane o tym węźle: rodzaj płytki bramki, kanały utworzone dla urządzenia (numer, rodzaj, endpoint, znacznik „odłączony”, bieżący stan z wartościami; bez nazw) oraz ścieżki atrybutów, których urządzenie nie podało, z kodem błędu.

Zrzut trafia do danych diagnostycznych (pełnych i zanonimizowanych). „Wyślij sam zrzut” wysyła tylko nagłówek z numerem węzła, modelem, VID, PID i wersją firmware urządzenia, zrzut po tej samej anonimizacji co wyżej oraz opis problemu, bez dzienników i reszty danych bramki. Ta droga nie pokazuje podglądu; treść możesz wcześniej obejrzeć przyciskiem „Pobierz sam zrzut (JSON)” (plik pobrany jest przed anonimizacją).

### Pliki, które zostają u Ciebie

| Plik | Zawartość | Uwagi |
| --- | --- | --- |
| `/dev/diag.txt` („Pobierz pełne dane”) | wszystko z tabeli wyżej bez anonimizacji | zawiera nazwy, adresy, nazwę sieci Wi-Fi, serwer SUPLA i GUID; nie zawiera haseł ani kluczy Pushover |
| `/dev/coredump.bin` | surowy zapis pamięci po ostatniej awarii (stosy zadań) | nie jest anonimizowany i może zawierać dowolne dane, które w chwili awarii były w pamięci zadań; przekazuj go tylko na prośbę i bezpośrednio |
| `/logi.txt` | dziennik bramki | to samo co sekcje dzienników w `diag.txt`, bez anonimizacji |

## Strona wgrywania, zakładka Debug

Zakładka [Debug](https://matter2supla-esp.zjawa.tech/debug.html) pokazuje to, co płytka podłączona kablem wypisuje na port szeregowy. Zapis jest w pamięci karty przeglądarki (do 20 000 ostatnich wierszy) i nigdzie nie wychodzi, dopóki nie klikniesz „Wyślij do nas” albo „Udostępnij podgląd na żywo”.

### Co jest w zapisie konsoli

Wszystko, co płytka wypisała od połączenia: komunikaty startu i pracy bramki albo radia, odpowiedzi na polecenia wpisane w polu pod konsolą oraz wiersze dopisane przez stronę (połączenie z prędkością i identyfikatorem USB adaptera, reset, rozłączenie, numer wysłanego zgłoszenia). Każdy wiersz ma godzinę z zegara komputera.

Konsola bramki zawiera więcej niż dziennik w panelu, bo nie pomija żadnych wpisów. Są w niej między innymi: nazwa sieci Wi-Fi, adresy IP i MAC, nazwa serwera SUPLA, GUID urządzenia SUPLA (wpis `GUID: ...` przy starcie), numery węzłów, producent i model urządzeń, adresy IPv6 w sieci Thread, treść wysyłanych powiadomień, a po poleceniach także to, co one wypisują:

| Polecenie | Co wypisuje |
| --- | --- |
| `m2s list`, `m2s remote` | lokalne nazwy kanałów i pilotów |
| `m2s supla status` | serwer i e-mail konta SUPLA |
| `m2s stats` | identyfikator licznika bramek |
| `m2s addr` | adresy IPv6 urządzeń Thread |
| `m2s info` | producent, model i wersja firmware urządzeń |
| `m2s push` | stan powiadomień, bez kluczy |

Żadne polecenie `m2s` nie wypisuje hasła Wi-Fi, hasła panelu, klucza AuthKey SUPLA ani kluczy Pushover. Jeśli wpisywałeś polecenie z hasłem albo kodem parowania (`m2s passwd <hasło>`, `m2s pair <kod>`) albo polecenia OpenThread pokazujące dane sieci Thread, sprawdź przed wysłaniem, czy nie ma ich w zapisie; przycisk „Wyczyść” usuwa zapis z pamięci strony.

Konsola radia (C5 albo C6) zawiera baner z wersją ESP-IDF, układem i pinami oraz logi ESP-IDF tej płytki.

### Opcja ukrywania adresów

Pole „ukryj adresy e-mail oraz końcówki adresów MAC i IP” jest domyślnie zaznaczone i dotyczy wysyłki, pobranego pliku i podglądu na żywo. Działa w przeglądarce i robi tylko trzy rzeczy:

| Co | Wynik |
| --- | --- |
| adres e-mail | `<e-mail>` |
| adres MAC zapisany z dwukropkami albo myślnikami | zostają trzy pierwsze bajty (producent), reszta to `xx:xx:xx` |
| adres IPv4 | zostają dwie pierwsze liczby, reszta to `.x.x` |

Nie są ukrywane: nazwa sieci Wi-Fi, nazwa serwera SUPLA, GUID, adresy IPv6, nazwa hosta, nazwy kanałów i pilotów, identyfikator licznika, numery węzłów ani nic z tego, co sam wpisałeś. Po odznaczeniu pola zapis idzie bez zmian (strona ostrzega o tym w oknie potwierdzenia).

### „Wyślij do nas”

Po potwierdzeniu przeglądarka wysyła `POST https://matter2supla-esp.zjawa.tech/api/diag` (ta sama usługa co zgłoszenia z panelu) z treścią:

- nagłówek: źródło („konsola strony wgrywania”), czas z zegara komputera, identyfikator USB adaptera płytki (VID:PID), czy anonimizacja była włączona, opis problemu (do 500 znaków, bez zmian);
- zapis konsoli: najnowsza część, najwyżej 480 KB.

### „Udostępnij podgląd na żywo”

- Strona losuje klucz sesji (zostaje w karcie przeglądarki) i co 1,5 s dosyła na serwer nowe wiersze konsoli, **razem z tym, co było na ekranie przed kliknięciem**. Opcja ukrywania adresów jest stosowana do każdej wysyłanej porcji według bieżącego stanu pola.
- Dostajesz link `.../podglad.html#<identyfikator>`. **Kto ma link, widzi zapis**: nie ma logowania ani hasła. Oglądający nie może niczego wysłać do płytki, może pobrać zapis do pliku.
- Serwer trzyma zapis tylko w pamięci (ostatnie 512 tys. znaków na sesję), nie zapisuje go na dysk.
- Koniec: przycisk „Zakończ udostępnianie”, zamknięcie karty albo limit 2 godzin. Zapis znika z serwera 10 minut po zakończeniu albo po ostatniej porcji danych. Restart usługi kasuje wszystkie podglądy.
- Limity: 5 podglądów naraz, 20 nowych na godzinę (łącznie dla wszystkich użytkowników).

## Serwer: co jest zapisywane

Usługa zgłoszeń (`webflasher/diag/diag_server.py`) działa za serwerem nginx strony (`webflasher/nginx.conf`), a ten za serwerem pośredniczącym z certyfikatem HTTPS (poza repozytorium).

| Miejsce | Co zapisuje |
| --- | --- |
| usługa zgłoszeń, plik zgłoszenia | wyłącznie treść żądania, bez zmian, jako plik `<data>-<godzina UTC>-<6 losowych znaków>.txt`; nazwa jest numerem zgłoszenia, który widzisz po wysłaniu. Bez adresu IP i bez nagłówków |
| usługa zgłoszeń, dziennik | godzina, numer zgłoszenia i rozmiar; wiersz żądania (metoda i ścieżka) z kodem odpowiedzi, bez adresu klienta. Przy podglądzie na żywo ścieżka zawiera identyfikator podglądu |
| nginx strony | nie przekazuje usłudze adresu klienta (czyści `X-Forwarded-For`). Dla podglądu na żywo i licznika bramek dziennik dostępu jest wyłączony; **dla `/api/diag` nie jest**, więc zostaje zwykły wpis dziennika dostępu nginx (w domyślnym formacie obrazu: czas, wiersz żądania, kod, rozmiar, nagłówki `Referer` i `User-Agent` oraz `X-Forwarded-For`, czyli adres klienta, jeśli podaje go serwer pośredniczący). Treści zgłoszenia w nim nie ma |
| serwer pośredniczący | poza repozytorium; jak przy każdej stronie może odnotować adres IP i czas połączenia |

Dzienniki kontenerów są ograniczone do dwóch plików po 5 MB (starsze wpisy są nadpisywane).

**Jak długo.** Zgłoszenia starsze niż 90 dni usługa usuwa przy przyjmowaniu kolejnego zgłoszenia (nie ma osobnego zegara sprzątania), więc stare pliki znikają przy pierwszym zgłoszeniu po upływie terminu. Podgląd na żywo: [wyżej](#udostępnij-podgląd-na-żywo).

**Kto ma dostęp.** Zgłoszenia czyta autor projektu: z konsoli serwera albo przez listę plików na osobnym porcie, który nginx udostępnia tylko adresom z sieci lokalnej serwera (bez logowania, tylko do odczytu) i który nie jest podpięty pod publiczną domenę. Publicznie dostępne są wyłącznie strona wgrywania, przyjmowanie zgłoszeń (`/api/diag`), podgląd na żywo (`/api/live/`) i licznik (`/api/ping`, `/api/stats`); zgłoszenia nie da się pobrać przez publiczny adres.

**Limity.** Zgłoszenie do 512 KB i tylko tekst UTF-8 ze znacznikiem danych bramki w pierwszych 4 KB; 30 zgłoszeń na godzinę i 6 na minutę łącznie od wszystkich użytkowników; najwyżej 1000 plików i 200 MB. Po przekroczeniu limitu strona pokazuje błąd i proponuje pobranie pliku. Szczegóły i zmienne konfiguracyjne: [webflasher/README.md](https://github.com/enclude/matter2supla-esp/blob/main/webflasher/README.md#zgłoszenia-diagnostyczne).
