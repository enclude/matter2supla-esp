# Obsługiwane urządzenia

Typ urządzenia bramka rozpoznaje sama po parowaniu: czyta listę klastrów każdego endpointu (Descriptor `ServerList`) i dobiera kanały. Ręcznie: `matter esp m2s add <węzeł> <endpoint> relay|meter|light|rgb|climate|temp|co2|pm25|leak|motion|contact|cover` albo `matter esp m2s add <węzeł> <endpoint góra> cover2 <endpoint dół>` (gniazdko GRILLPLATS, czyli przekaźnik na endpoincie 1 i licznik na endpoincie 2: `matter esp m2s add <węzeł> grillplats`). Próba rozpoznawania bez zapisu: `matter esp m2s detect <węzeł> dry` (loguje, co zostałoby dodane; kanały SUPLA są trwałe), albo wymuszenie typu przy parowaniu w panelu.

| Klaster Matter | Kanał SUPLA | Uwagi |
| --- | --- | --- |
| OnOff (0x0006) bez poziomu | przekaźnik | |
| ElectricalPowerMeasurement / EnergyMeasurement (0x0090, 0x0091) | licznik energii, jedna faza | V, A, W, kWh |
| OnOff + LevelControl + ColorControl (temperatura barwowa) | ściemniacz z regulacją bieli | biel 0 = ciepła, 100 = zimna (454..153 mired) |
| jw. + kolor HS | ściemniacz z bielą i kolorem (RGB) | kolor wysyłany jako odcień/nasycenie; tryb tylko XY zostaje kanałem bieli |
| TemperatureMeasurement (0x0402) | temperatura (z wilgotnością w jednym kanale, jeśli jest 0x0405) | |
| RelativeHumidity (0x0405) | wilgotność | |
| CarbonDioxide (0x040D) | pomiar ogólny, ppm | |
| PM2.5 (0x042A) | pomiar ogólny, µg/m³ | |
| BooleanState (0x0045), typ urządzenia „czujnik zalania” (0x0043) | czujnik zalania | alarm = woda wykryta; sprawdzone na KLIPPBOK |
| BooleanState (0x0045), typ urządzenia „kontaktron” (0x0015) | czujnik otwarcia drzwi (funkcję można zmienić w Cloud na okno itp.) | wartość „zamknięte” = true; sprawdzone na IKEA MYGGBETT |
| OccupancySensing (0x0406), bit 0 | czujnik ruchu | sprawdzone na IKEA MYGGSPRAY |
| PowerSource (0x002F), BatPercentRemaining | poziom baterii kanału | tylko urządzenia bateryjne |
| Switch (0x003B), typ Generic Switch | bez kanału: pilot, akcje lokalne | przycisk podwójny i pokrętło BILRESA, patrz [Piloty](#piloty-i-akcje-lokalne) |
| WindowCovering (0x0102) | roleta („sterowanie roletą”) | pozycję prowadzi urządzenie, patrz [Rolety](#rolety); sprawdzone na Sonoff MINI-RBS (Wi-Fi) |
| dwa endpointy OnOff, wybór „Roleta na dwóch przekaźnikach” | roleta, pozycja liczona z czasu przejazdu | patrz [Rolety](#rolety); **niesprawdzone na sprzęcie** |

## Urządzenia Matter na Wi-Fi

Bramka paruje także urządzenia Matter łączące się przez Wi-Fi (np. Sonoff MINI-R4M, MINI-RBS). Przy parowaniu przekazuje urządzeniu nazwę i hasło sieci Wi-Fi, z którą sama jest połączona; urządzenie Thread dostaje jak dotąd dataset sieci Thread. Kanały są dobierane tak samo jak dla urządzeń Thread (np. MINI-R4M: przekaźnik).
- Urządzenie musi mieć zasięg sieci Wi-Fi bramki (2,4 GHz).
- Urządzenie obsługujące i Wi-Fi, i Thread łączy się z siecią, którą wskazuje jako główną (endpoint 0).
- Komunikat o etapie 40 („urządzenie łączy się przez Wi-Fi”) oznacza, że bramka nie ma zapisanych danych swojej sieci Wi-Fi.
- Rolety (WindowCovering, 0x0102, np. MINI-RBS) dostają kanał rolety, patrz [Rolety](#rolety). Roletę sparowaną wcześniej „na zapas” dodaje się w Zaawansowanych („Dodaj kanały sparowanemu urządzeniu”) bez ponownego parowania.
- Sprawdzone na sprzęcie (0.1.16-dev9/dev10, 2026-12-05): Sonoff MINI-RBS (roleta) i MINI-R4M (przekaźnik) sparowane przez Wi-Fi z panelu, rozpoznanie typu i kanały SUPLA powstają automatycznie. Sterowanie MINI-R4M z SUPLA sprawdzone przez użytkownika.

## Rolety

Roleta Matter sprawdzona na Sonoff MINI-RBS z silnikiem (0.1.16-dev10, 2026-12-05): otwórz, zamknij i stop z aplikacji SUPLA, kierunek zgodny, po kalibracji przyciskiem pozycja widoczna w panelu i w SUPLA. Ustawienie pozycji pośredniej z SUPLA (`GoToLiftPercentage`) jeszcze niesprawdzone. Roleta na dwóch przekaźnikach: **niesprawdzona na sprzęcie**.

Pozycja ma w Matter i w SUPLA ten sam kierunek: **0 = otwarta (podniesiona), 100 % = zamknięta**. Matter podaje ją w setnych procenta (`CurrentPositionLiftPercent100ths`, 0-10000; stałe `WC_PERCENT100THS_MIN_OPEN = 0` i `WC_PERCENT100THS_MAX_CLOSED = 10000` w connectedhomeip, `WindowCoveringCluster.h`), SUPLA w procentach (`RollerShutterInterface`: „0 = open; 100 = closed”, `TDSC_RollerShutterValue` w `proto.h`). Bramka tylko dzieli przez 100 (z zaokrągleniem), bez odwracania.

### Roleta Matter (klaster WindowCovering, np. Sonoff MINI-RBS)

- Rozpoznawana automatycznie po klastrze 0x0102; dostaje kanał „sterowanie roletą” (w Cloud można zmienić funkcję na markizę, zasłonę, bramę rolowaną itp.).
- Z SUPLA: otwórz, zamknij, stop, „otwórz albo stop” / „zamknij albo stop”, krok po kroku i ustawienie pozycji. Komendy Matter: `UpOrOpen`, `DownOrClose`, `StopMotion`, `GoToLiftPercentage`. Pozycja 0 i 100 % idzie jako `UpOrOpen` / `DownOrClose`, pośrednia jako `GoToLiftPercentage`, o ile urządzenie zgłasza funkcję pozycjonowania (FeatureMap, bit PA_LF); bez niej pozycja pośrednia jest pomijana (wpis w dzienniku).
- Do SUPLA: pozycja (`CurrentPositionLiftPercent100ths`, a gdy go brak, `CurrentPositionLiftPercentage`), ruch (`OperationalStatus`: otwiera / zamyka, potrzebne do „zamknij albo stop”), online/offline jak w innych kanałach. Pozycja nieznana (null, np. roleta nieskalibrowana) = w SUPLA pozycja -1 (aplikacja pokazuje brak kalibracji).
- **Kalibracja i czasy przejazdu są po stronie urządzenia.** Kanał ma flagę `SUPLA_CHANNEL_FLAG_TIME_SETTING_NOT_AVAILABLE`, więc Cloud nie powinien pytać o czasy otwierania i zamykania; opcji odwrócenia silnika i przycisków bramka nie zgłasza (ustawia się je w samym urządzeniu).
- **Kalibracja przyciskiem na urządzeniu, nie z SUPLA Cloud.** Według instrukcji Sonoff MINI-RBS sparowany z platformą Matter kalibruje się wyłącznie przyciskiem. Sprawdzone 2026-12-05: zapis atrybutu `Mode` z bitem 1 (CalibrationMode) przełącza MINI-RBS w stan „nie gotowy” (`ConfigStatus` 25 -> 24), ale ręczne przejazdy do krańców kalibracji nie kończą. Dlatego kanał nie ma flagi `SUPLA_CHANNEL_FLAG_CALCFG_RECALIBRATE`, a polecenie kalibracji z Cloud bramka odrzuca. Dopóki urządzenie zgłasza tryb kalibracji (`Mode` bit 1 albo `ConfigStatus` bez bitu Operational), kanał ma flagę „kalibracja w toku”, a panel pokazuje „kalibracja w toku”. Świeży MINI-RBS (nieskalibrowany) zgłasza pozycję 50 % i nie zmienia jej podczas ruchu.
- **Kalibracja MINI-RBS** (instrukcja Sonoff, help.sonoff.tech/docs/mini-rbs):
  - automatyczna: przytrzymać przycisk ponad 10 s, aż dioda zacznie powoli pulsować; sterownik sam przejeżdża do krańców; trzy mignięcia = koniec;
  - ręczna: przytrzymać przycisk ponad 10 s (dioda pulsuje), krótko nacisnąć; otworzyć roletę całkowicie i krótko nacisnąć (trzy mignięcia); sterownik sam zamyka roletę, po zamknięciu znowu krótko nacisnąć (trzy mignięcia);
  - silnik nie powinien jechać w jedną stronę dłużej niż 2 minuty (sterownik zatrzymuje go sam).
- **Łącznik ścienny MINI-RBS** (instrukcja Sonoff): zaciski S1 (do przodu) i S2 (wstecz). Obsługiwane są trzypozycyjny łącznik kołyskowy (bistabilny; ustawienie fabryczne, „Edge Mode”) i przycisk chwilowy (monostabilny).
  - Zmiana trybu: trzy krótkie naciśnięcia przycisku na sterowniku, niebieska dioda mignie 3 razy. Tryby zmieniają się po kolei: Edge -> Pulse -> Following -> Edge. Jeśli łącznik nie działa jak trzeba, zmień tryb jeszcze raz lub dwa.
  - Instrukcja nie opisuje dokładnie trybów Pulse i Following (np. działania przytrzymania); niesprawdzone.
  - Roleta jedzie w złą stronę: przy wyłączonym zasilaniu zamień przewody silnika Lout1 i Lout2.
  - Ruch z łącznika ściennego powinien być widoczny w SUPLA, bo sterownik zgłasza pozycję i ruch przez Matter; niesprawdzone.
- SUPLA Cloud może nadal pokazywać przy kanale przycisk „Kalibruj” (zaobserwowane po aktualizacji do 0.1.16-dev10 na kanale zarejestrowanym wcześniej). Bramka odpowiada na to polecenie „nieobsługiwane” i nic nie wysyła do urządzenia.
- Gdyby urządzenie zostało w trybie kalibracji Matter (np. po kalibracji z Cloud we wcześniejszej wersji bramki), wyłącza się go z konsoli USB: `matter esp controller write-attr <węzeł> <endpoint> 0x0102 0x0017 {"0:U8":0}`.
- Do urządzenia trafiają tylko polecenia z serwera SUPLA; konfiguracja kanału przy rejestracji (supla-device wysyła wtedy „stop”) nie jest przekazywana.
- Rolet nie da się (jeszcze) przypisać do akcji pilotów.

### Roleta na dwóch przekaźnikach (podwójny przekaźnik)

Urządzenie z dwoma endpointami OnOff domyślnie dostaje **dwa osobne kanały** (przekaźnik albo światło, jak dotąd). Przy parowaniu można zamiast tego wybrać typ **„Roleta na dwóch przekaźnikach (góra/dół)”** (konsola: `m2s pair <kod> cover2`; urządzenie już sparowane bez kanału: Zaawansowane, „Dodaj kanały sparowanemu urządzeniu”, albo `m2s detect <węzeł> cover2`). Wtedy powstaje **jeden kanał rolety**:
- przekaźnik o niższym numerze endpointu = góra, wyższy = dół (odwrotne podłączenie silnika poprawia się w Cloud opcją „odwrócony silnik”); kolejne przekaźniki urządzenia zostają osobnymi kanałami,
- pozycję liczy bramka z **czasów otwierania i zamykania ustawionych w SUPLA Cloud** (silnik czasowy `Supla::Control::RollerShutter` z supla-device, ten sam co w sterownikach rolet SUPLA: kalibracja przejazdem do krańca, margines czasu, odwrócenie silnika, ponowna kalibracja z Cloud). Do czasu ustawienia czasów roleta jedzie tylko do końca (otwórz / zamknij) i zatrzymuje się po 60 s,
- **blokada**: przekaźnik jest włączany dopiero, gdy drugi potwierdzi raportem, że jest wyłączony; bez potwierdzenia w ciągu 3 s ruch jest przerywany. Oba włączone naraz (np. przyciski na urządzeniu bez własnej blokady) = bramka natychmiast wyłącza oba,
- przekaźnik włączony albo wyłączony nie przez bramkę (przycisk na urządzeniu, przekaźnik włączony w chwili restartu bramki) jest traktowany jak ruch w tę stronę albo stop, więc pozycja dalej się liczy, a limit czasu ruchu wyłącza zapomniany przekaźnik,
- pozycja i czasy są zapisywane w NVS po zatrzymaniu, więc po restarcie bramki roleta nie wymaga kalibracji (jeśli Cloud przyśle inne czasy niż zapisane, kalibracja jest potrzebna jak w każdym sterowniku),
- **ograniczenia**: dokładność pozycji zależy od opóźnień Matter/Wi-Fi (zwykle dziesiątki-setki ms) i od tego, czy bramka ma łączność w chwili zatrzymania; przy utracie łączności w trakcie ruchu przekaźnik zostaje włączony do czasu, aż sam silnik zatrzyma się na wyłączniku krańcowym, a pozycja jest potem nieznana (kalibracja przy następnym ruchu). Silnik musi mieć wyłączniki krańcowe (standard w silnikach rurowych). Jeśli urządzenie ma własną blokadę przekaźników albo automatyczne wyłączenie, warto je włączyć.

## Grupy świateł (wiele żarówek w jednym kanale)

Grupa to **jeden kanał SUPLA** sterujący kilkoma żarówkami (do 8 w grupie, do 16 grup). Grupa jest **jednorodna**: same żarówki z regulacją bieli albo same RGB.
- **Sterowanie:** komenda z SUPLA (jasność, biel, kolor, wyłączenie) trafia do każdej żarówki z grupy, która odpowiada. Rozsyłanie idzie po kolei, więc przy kilku żarówkach zapalają się z niewielkim opóźnieniem jedna po drugiej.
- **Stan:** kanał jest online, gdy odpowiada choć jedna żarówka. „Włączona” oznacza, że świeci choć jedna; jasność i biel to średnie z odpowiadających żarówek (jasność ze świecących). Tryb koloru wybiera większość. Po komendzie przez 3 s ignorujemy stany pośrednie, żeby suwak nie skakał.
- **Tworzenie:** panel `/matter` (pod formularzem parowania „Nowa grupa świateł”, przycisk „Utwórz grupę”) albo konsola `m2s group new cct|rgb`. Kanał grupy jest dopisywany na końcu rejestru od razu, ale rejestruje się w SUPLA po restarcie bramki.
- **Zamiana kanału światła w grupę:** przycisk „Zamień w grupę” przy kanale pojedynczego światła (konsola: `m2s group convert <kanał>`, potem `m2s supla restart`). Pojedyncze światło i grupa mają w SUPLA kanał tego samego typu, więc wpis rejestru jest przepisywany w miejscu: numer kanału, nazwa i historia w SUPLA zostają, a za kanałem stoi nowa grupa z tą żarówką. Zmiana jest jednokierunkowa; bramka restartuje się sama.
- **Zmiana przypisania do grup:** Zaawansowane, sekcja „Grupy świateł”: przy każdej żarówce pola wyboru grup jej rodzaju; zaznaczenie dodaje do grupy, odznaczenie usuwa (przeniesienie = odznacz jedną, zaznacz drugą). Zapis jednym przyciskiem, potem restart bramki. Żarówka bez grupy i bez własnego kanału zostaje na liście jako „bez grupy i bez kanału” (do 16 pozycji), więc można ją przypisać z powrotem bez ponownego parowania. Żarówka z własnym kanałem zachowuje go także po dodaniu do grupy. Sprawdzone na bramce (2026-12-01): usunięcie żarówki z grupy i ponowne dodanie.
- **Dodawanie żarówek:** przy parowaniu wybierz w panelu „Kanał SUPLA dla żarówki” -> „dołącz do grupy N” (konsola: `m2s pair <kod> auto group <N>`). Rodzaj żarówki (biel albo RGB) musi pasować do grupy, inaczej parowanie kończy się komunikatem o niezgodności. Żarówka, która już ma własny kanał, zostaje przy nim; do grupy można dodać ją ręcznie: `m2s group add <N> <węzeł> <endpoint> cct|rgb` (będzie wtedy w obu kanałach). Skład grupy zmienia się po restarcie.
- **Numeracja:** w panelu grupy są numerowane od 1, w konsoli od 0 (`group 0` to „Grupa 1”).
- **Sprawdzone na sprzęcie:** dwie grupy żarówek KAJPLATS WS (4 i 2 żarówki), sterowane z panelu i pilotami BILRESA; grup RGB nie sprawdzano. `m2s group list` pokazuje skład grup.

## Zamiana i odłączanie urządzeń

Kanałów SUPLA nie wolno usuwać ani zmieniać ich typu (patrz Zasady), ale **urządzenie za kanałem można zmienić**: wpis rejestru jest przepisywany w miejscu, a numer kanału, nazwa i historia w SUPLA zostają. Wszystko jest w zakładce **Zaawansowane** (`/zaawansowane`); każda zmiana kończy się restartem bramki.

- **Zamień** (np. gniazdko po awarii): przycisk przy węźle otwiera formularz parowania w trybie zamiany. Nowe urządzenie jest parowane, bramka rozpoznaje jego typ i podpina je pod wszystkie kanały i miejsca w grupach starego węzła (gniazdko: przekaźnik i licznik). Rodzaje muszą się zgadzać (przekaźnik za przekaźnik, światło z bielą za takie samo, RGB za RGB, czujnik za taki sam czujnik, roleta za roletę; roleta na dwóch przekaźnikach wymaga urządzenia z dwoma przekaźnikami), inaczej nic się nie zmienia, a nowe urządzenie zostaje sparowane bez kanału. Dodatkowe funkcje nowego urządzenia są pomijane. Konsola: `m2s pair <kod> auto replace <stary węzeł>`.
- **Odłącz**: kanały węzła zostają w SUPLA jako wolne (stale offline, bez subskrypcji i bez poleceń), a żarówka znika z grup („Usuń z grupy” dla żarówek tylko w grupie). Wolne kanały przejmuje potem nowe urządzenie przez „Podłącz nowe”, a to samo urządzenie wraca przez „Podłącz ponownie”. Konsola: `m2s detach <węzeł>`, `m2s group remove <grupa> <żarówka>`.
- **Parowanie bez kanału** (na zapas): w formularzu parowania typ „Bez kanału (na zapas, do późniejszej zamiany)”, konsola `m2s pair <kod> none`. Urządzenie jest sparowane, ale nie dostaje kanału SUPLA i bramka się nie restartuje; jego numer węzła trafia na listę „sparowane bez kanału” w Zaawansowanych (do 8 pozycji, najstarsza wypada). Gdy stare urządzenie się zepsuje, wystarczy „Przypisz” bez ponownego parowania.
- **Dodaj kanały sparowanemu urządzeniu**: urządzenie sparowane bez kanału (np. roleta sparowana „na zapas”) dostaje kanały jak przy parowaniu (rozpoznanie typu albo roleta na dwóch przekaźnikach); kanały dopisują się na końcu listy. Konsola: `m2s detect <węzeł> [cover2]`.
- **Przypisz sparowane urządzenie**: urządzenie sparowane bez kanału albo takie, które przy zamianie nie przejęło kanałów (np. nie udało się odczytać typu): wybierz zastępowany węzeł i numer nowego (pole podpowiada węzły sparowane bez kanału). Konsola: `m2s replace <stary> <nowy>`.
- **Bramka nie rozparowuje urządzeń** (nie wysyła RemoveFabric). Odłączone urządzenie, jeśli działa, zachowuje wpis fabric bramki; przed parowaniem gdzie indziej zresetuj je do ustawień fabrycznych.
- **Marka i model:** po połączeniu z urządzeniem (raz na start bramki) bramka odczytuje z klastra BasicInformation (endpoint 0) nazwę producenta, nazwę produktu, VID/PID i wersję firmware i zapamiętuje je w pamięci trwałej. W Zaawansowanych są pod numerem węzła (np. „IKEA of Sweden KAJPLATS GU10 WS 575lm, fw 1.1.0”), także gdy urządzenie jest offline. Pierwszy odczyt następuje ok. 45 s po starcie bramki; urządzenie na baterii może podać dane dopiero po wybudzeniu. Nazwę produktu podaje samo urządzenie, np. Sonoff MINI-RBS przedstawia się jako „SONOFF WiFi Smart Switch”. Urządzenie sparowane bez kanału (na zapas) nie ma subskrypcji, więc nie ma też tych danych. Konsola: `m2s info`.
- Numery węzłów nie są używane ponownie: bramka zapisuje ostatni nadany numer, więc urządzenie sparowane bez kanału nie zderzy się z kolejnym.
- **Sprawdzone na bramce (2026-11-30):** odłączenie światła (kanał wolny, offline), odrzucenie zamiany światła na czujnik (niezgodny rodzaj, bez zmian), ponowne podłączenie (kanał wraca online), usunięcie żarówki z grupy i dodanie jej z powrotem. **Niesprawdzone:** zamiana na fizycznie nowe urządzenie (parowanie w trybie zamiany).

## Piloty i akcje lokalne

Pilot Matter (typ Generic Switch, np. IKEA BILRESA) **nie dostaje kanału SUPLA**. Po sparowaniu trafia do rejestru pilotów, a w panelu pojawia się zakładka „Akcje” (`/akcje`). Tam każdemu gestowi pilota przypisuje się kanał bramki i akcję. Akcje wykonuje sama bramka: działają bez serwera SUPLA i bez internetu, a zapisane ustawienia obowiązują od razu, bez restartu.

| Pilot | Gesty | Stan |
| --- | --- | --- |
| BILRESA przycisk podwójny (E2489 / E2622) | przyciski I i O: krótko, podwójnie, przytrzymanie (6 gestów) | sprawdzone na sprzęcie |
| BILRESA pokrętło (E2490 / E2704) | 3 kanały pilota: obrót w prawo, obrót w lewo, wciśnięcie, wciśnięcie podwójne, przytrzymanie (15 gestów) | sprawdzone na sprzęcie |

Parowanie jak każdego urządzenia, z typem „rozpoznaj automatycznie”; bramka po nim się nie restartuje. Pilot innego układu (inna liczba przycisków) zostaje sparowany, ale bez obsługi.

| Akcja | Światło i grupa świateł | Przekaźnik |
| --- | --- | --- |
| włącz, wyłącz, przełącz | tak | tak |
| jaśniej, ciemniej (krok 10 %; ciemniej nie gasi światła, jaśniej włącza zgaszone) | tak | - |
| jasność 100 % | tak | - |
| biel cieplej, biel zimniej (krok 10 % zakresu) | tak | - |
| biel: następna (ciepła -> neutralna -> zimna) | tak | - |
| lokalizuj (urządzenie miga przez 10 s) | tak | tak |

- **Kopiowanie akcji:** gdy bramka ma dwa piloty tego samego rodzaju, pod tabelą gestów jest „Skopiuj akcje” z wyborem pilota źródłowego. Przydaje się po wymianie zepsutego pilota: sparuj nowy, skopiuj do niego akcje starego, potem usuń stary. Akcje pilota docelowego są zastępowane; nazwa przechodzi tylko wtedy, gdy pilot docelowy jej nie ma.
- Każdy gest może sterować innym kanałem. Przycisk „Układ domyślny” wypełnia wszystkie gesty jednym kanałem. Przycisk podwójny: I krótko włącza, O krótko wyłącza, przytrzymanie I rozjaśnia, przytrzymanie O ściemnia, podwójne I daje biel zimniejszą, podwójne O cieplejszą. Pokrętło (każdy z 3 kanałów pilota): obrót w prawo rozjaśnia, w lewo ściemnia, wciśnięcie przełącza, podwójne wciśnięcie daje jasność 100 %, przytrzymanie zmienia biel na następną. Każdy kanał pokrętła może sterować innym światłem.
- Przytrzymanie z akcją krokową (jaśniej, ciemniej, biel cieplej, biel zimniej) powtarza krok co 0,4 s, dopóki przycisk jest trzymany (najdłużej 10 s). Obrót pokrętła z akcją krokową zmienia wartość o 4 % na ząbek.
- Akcje pilota dla światła i grupy świateł są łączone: bramka zbiera zdarzenia jednego gestu przez 60 ms i wysyła do żarówek jedno polecenie z wartością końcową, nie częściej niż co 0,2 s. Paczka ząbków pokrętła daje więc jedno polecenie (najwyżej dwa), a „przełącz” i zmiana jasności z tego samego gestu idą razem.
- Wciśnięcie pokrętła i od razu obrót: obrót rozstrzyga oczekujące wciśnięcie jako „krótko”, więc jego akcja (np. przełącz) wykonuje się przed zmianą jasności, a nie pół sekundy po niej. Podwójne wciśnięcie przeplecione obrotem liczy się jako pojedyncze.
- Gdy przycisk ma akcję także na podwójne naciśnięcie, pojedyncze działa z krótkim opóźnieniem, bo pilot czeka na drugie naciśnięcie. Bez akcji „podwójnie” i „przytrzymanie” krótkie naciśnięcie działa od razu.
- Zmiana wykonana pilotem jest widoczna w SUPLA tak jak zmiana wykonana na samym urządzeniu.
- Naciśnięcia sprzed startu bramki nie są odtwarzane: po restarcie bramka pomija zdarzenia, które pilot zgłosił wcześniej.
- „Lokalizuj” przy pilocie wysyła polecenie Identify (10 s): pilot sygnalizuje się diodą. Pilot śpi, więc reaguje z opóźnieniem (na przycisku podwójnym 0,1-1,5 s).
- „Usuń pilota” usuwa pilota i jego akcje z bramki, ale go nie rozparowuje: węzeł zostaje na liście urządzeń zapasowych.
- Pilotów może być do 8. Każdy zajmuje jedną sesję Matter.
- **Pokrętło BILRESA potrafi się zawiesić** (firmware 1.8.7, znany problem opisywany przez użytkowników innych systemów): przestaje odpowiadać bramce, przełącznik grup nie działa, kropki nie świecą. Pomaga wyjęcie baterii na ok. minutę, a gdy to nie wystarczy, reset fabryczny i ponowne parowanie; akcje przenosi wtedy „Skopiuj akcje”. Zdarzyło się to na dwóch pokrętłach 11.12.2026 (jedno wróciło po wyjęciu baterii); przyczyna po stronie pilota nie jest znana.

### Akcje z czujników

Na tej samej stronie `/akcje`, w sekcji „Czujniki”, zmianie stanu czujnika zalania, ruchu albo otwarcia można przypisać kanał i akcję (te same akcje co dla pilotów), np. „wykryto wodę -> wyłącz gniazdko”. Sprawdzone częściowo na czujniku zalania KLIPPBOK: bramka wykrywa zmianę stanu i uruchamia regułę, a akcja wykonana przyciskiem „Wykonaj” działa; czujniki ruchu i otwarcia **niesprawdzone na sprzęcie**.

| Czujnik | Zdarzenia |
| --- | --- |
| zalania | wykryto wodę, woda ustąpiła |
| ruchu | wykryto ruch, ruch ustał |
| otwarcia | otwarto, zamknięto |

- Reguła działa w chwili, gdy czujnik zgłosi zmianę stanu. Pierwszy stan po starcie bramki (także odtworzony z pamięci) jest tylko punktem odniesienia: restart bramki niczego nie przełącza. Jeśli stan zmienił się, gdy bramka była wyłączona, akcja wykona się po pierwszym zgłoszeniu czujnika.
- Jeden czujnik może mieć wiele reguł (np. zalanie: wyłącz gniazdko i włącz światło). Reguł może być do 32.
- Regułę można wyłączyć bez usuwania i wykonać na próbę przyciskiem „Wykonaj”. Reguła, której czujnik albo kanał docelowy został odłączony, jest nieaktywna.
- Akcje krokowe (jaśniej, ciemniej, zmiana bieli) wykonują jeden krok 10 %.
- Jeśli urządzenie docelowe jest w tej chwili niedostępne (np. przez pierwsze 70-100 s po restarcie bramki), bramka ponawia akcję co 5 s przez 2 minuty. Kolejna zmiana stanu tego samego czujnika anuluje czekające akcje. Piloty nie mają ponawiania: spóźnione wykonanie naciśnięcia byłoby zaskoczeniem.
- Reguły działają bez internetu, ale nie zastępują powiadomień z aplikacji SUPLA. Nie ma progów na pomiarach (temperatura, wilgotność, CO2), opóźnień ani zdarzenia „czujnik offline”.

## Nazwy kanałów

W Zaawansowanych (sekcja „Nazwy kanałów”) każdy kanał może dostać nazwę do 32 znaków, np. „Salon - sufit”. Nazwa jest **widoczna tylko w panelu bramki** (lista kanałów, Zaawansowane, wybór grupy przy parowaniu): nie trafia do SUPLA, a nazwy nadane w aplikacji SUPLA nie wracają do bramki. Zapis działa od razu, bez restartu; pusta nazwa usuwa nazwę. Nazwa należy do kanału, więc zostaje po zamianie urządzenia. Konsola: `m2s name <kanał> [nazwa]`.

## Zasady

- **Kolejność kanałów SUPLA jest trwała.** Kanał można tylko dopisać na końcu; usunięcie lub zmiana typu powoduje konflikt i wymaga usunięcia urządzenia w SUPLA Cloud razem z historią.
- **Dostępność:** kanał jest offline, dopóki węzeł nie odpowiada albo nie przyszedł pierwszy pomiar. Czujniki zgłaszają tylko zmiany, więc wiek danych nie oznacza utraty łączności.
- **Jedna subskrypcja na węzeł z czujnikami.** Urządzenia dopuszczają niewiele subskrypcji na fabric (specyfikacja gwarantuje 3), więc czujniki (pomiary, bateria, OnOff) korzystają z jednej subskrypcji całego węzła. Światła subskrybują cały endpoint.
- **Jedna subskrypcja na gniazdko z licznikiem** (od 0.1.20). Przekaźnik i pomiary (moc, energia) GRILLPLATS idą jedną subskrypcją z trzema ścieżkami. Osobne subskrypcje przekaźnika, mocy i energii zrywały się albo nie dochodziły, a licznik pokazywał same zera. Dopóki urządzenie nie przyśle żadnego pomiaru, panel pokazuje „brak pomiarów”; kanał w SUPLA jest online dopiero po otrzymaniu napięcia, prądu, mocy i energii. Sprawdzone 2026-12-10 na GRILLPLATS (radio na ESP32-C6): po poprawce przychodzą wszystkie cztery wartości (odczyt pod obciążeniem: 229.0 V, 0.384 A, 38.1 W, 0.124 kWh).
- Po restarcie Thread składa się 70-100 s; do tego czasu gniazdka, światła i licznik są offline. Urządzenia na Wi-Fi wracają szybciej (MINI-RBS: ok. 10 s po starcie bramki).
- **Zapamiętane adresy urządzeń** (tylko urządzenia Thread; urządzenia na Wi-Fi bramka znajduje przez mDNS w sieci lokalnej, więc router musi przepuszczać mDNS między nimi). Bramka znajduje urządzenia Thread po rejestracjach SRP, które jej serwer SRP trzyma tylko w RAM. Po restarcie bramki każde urządzenie musi zarejestrować się od nowa, a niektóre tego nie robią (zaobserwowane po aktualizacji: gniazdko i trzy żarówki offline, choć działały w sieci Thread). Dlatego bramka zapisuje w NVS adres i port każdego urządzenia widzianego w SRP. Gdy urządzenia w SRP brakuje, łączy się z zapisanym adresem, a w panelu przy urządzeniu pojawia się dopisek „adres zapamiętany (brak rejestracji SRP)”. Gdy urządzenie zarejestruje się ponownie, bramka wraca do adresu z SRP. Pomaga to, gdy urządzenie nie zmieniło adresu, czyli nie restartowało się razem z bramką. Przez pierwszą minutę po dołączeniu bramki do sieci Thread zapisanych adresów nie używa (urządzenia rejestrują się wtedy od nowa), a potem podaje je najwyżej trzem urządzeniom na 3 s: podanie adresów wszystkich urządzeń naraz zaraz po starcie zestawiało kilkanaście sesji jednocześnie i potrafiło wywrócić bramkę (awaria w 0.1.14, poprawione). Konsola: `m2s addr`. Sprawdzone przy wyłączonym serwerze SRP (`ot_cli srp server disable`): wróciło wszystkie 7 urządzeń.
- **Czujniki pokazują po restarcie ostatni stan.** Bramka zapisuje w NVS ostatnie wartości czujników (temperatura, wilgotność, CO2, PM2.5, zalanie, ruch, otwarcie, bateria): przy każdym restarcie programowym (po parowaniu, aktualizacji, z konsoli) i co 5 minut, jeśli coś się zmieniło (inaczej raz na godzinę). Po starcie kanały czujników są od razu online z zapisanym stanem (w panelu z dopiskiem „zapisany stan”), a pierwszy raport z urządzenia go zastępuje. Stan starszy niż doba nie jest odtwarzany (czas z NTP, `pool.ntp.org`); po zaniku zasilania zapisany stan pojawia się dopiero po synchronizacji zegara. Jeśli urządzenie nie odezwie się w ciągu 10 minut od startu, kanał przechodzi w offline. Gniazdek, świateł i licznika bramka nie odtwarza, bo ich stan mógł się zmienić w czasie przerwy.
- Limit aktywnych węzłów kontrolera ustawiono na 64 (koszt pamięci ok. 45 B na slot); kanałów w rejestrze jest do 64 (protokół SUPLA dopuszcza 128).
- **Liczbę urządzeń ogranicza pula sesji Matter**, nie kanały: bramka trzyma stałą sesję z każdym urządzeniem (także gdy jego pakiety idą przez routery Thread). Pula ma 64 miejsca (domyślnie było 17), czyli ok. 60 urządzeń; tyle samo pozycji ma tablica usług mDNS, w której bramka ogłasza urządzenia Thread; grupa świateł nie zajmuje sesji, każda żarówka w niej tak.

## Urządzenie nieobsługiwane

Urządzenie, którego typu bramka nie zna, zostaje sparowane bez kanału. Żeby można było dopisać jego obsługę, otwórz w panelu `http://<adres-bramki>/dev`, wybierz węzeł w sekcji „Zrzut urządzenia” i kliknij „Odczytaj” (urządzenie na baterii najpierw wybudź przyciskiem). Zrzut zawiera wszystkie endpointy, klastry, funkcje i wartości urządzenia, bez numeru seryjnego i danych sieci; wyślij go przyciskiem „Wyślij sam zrzut” (najlepiej z opisem urządzenia w polu „Opis problemu”) i podaj numer zgłoszenia, albo pobierz plik JSON i dołącz go do zgłoszenia na GitHubie. Szczegóły: [panel.md](panel.md#dane-diagnostyczne-dev).

## Znane ograniczenia

- ALPSTUGA ma klaster OnOff na endpointcie z pomiarami; w jednej z pierwszych wersji rozpoznawania powstał z niego zbędny przekaźnik. Obecne rozpoznawanie pomija przekaźnik dla węzłów z czujnikami.
- BooleanState bez typu urządzenia (nieznany typ) zostaje czujnikiem zalania. Typ urządzenia bramka czyta z klastra Descriptor przy parowaniu.
- Brak obsługi TVOC, PM10 i AirQuality.
- Piloty: nie sprawdzono jeszcze opóźnienia pierwszego naciśnięcia po długiej bezczynności pilota; pilot nie ma kanału w SUPLA (nie wyzwala scen w Cloud).
- Tylko jeden border router (bramka sama jest nim); nie sprawdzano współpracy z innym.
- Rolety: bez nachylenia lamel (żaluzje fasadowe) i bez akcji lokalnych pilotów. **Powrót do firmware bez obsługi rolet po dodaniu kanału rolety** kończy się konfliktem kanałów w SUPLA (starsza wersja nie zna tego rodzaju i tworzy w jego miejscu przekaźnik). Ta wersja tworzy dla rodzaju, którego nie zna, kanał przekaźnika bez urządzenia (bez poleceń), żeby nie przesuwać numerów kolejnych kanałów.
