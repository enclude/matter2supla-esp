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
| Switch (0x003B), typ Generic Switch | bez kanału: pilot, akcje lokalne | przycisk podwójny i pokrętło BILRESA, patrz [Piloty](../instrukcja/akcje-lokalne.md#piloty-i-akcje-lokalne) |
| WindowCovering (0x0102) | roleta („sterowanie roletą”) | pozycję prowadzi urządzenie, patrz [Rolety](#rolety); sprawdzone na Sonoff MINI-RBS (Wi-Fi) |
| dwa endpointy OnOff, wybór „Roleta na dwóch przekaźnikach” | roleta, pozycja liczona z czasu przejazdu | patrz [Rolety](#rolety); **niesprawdzone na sprzęcie** |

## Sprawdzone urządzenia

Stan na 16.12.2026: urządzenia sparowane z bramką testową (XIAO ESP32-S3 z radiem XIAO ESP32-C6, firmware 0.1.36). Nazwa, VID/PID i wersja firmware pochodzą z danych diagnostycznych bramki (sekcja „Urządzenia”, odczyt z klastra BasicInformation). Wszystkie poniższe były tego dnia online i pokazywały w panelu bieżący stan (piloty: połączone, z bateriami).

| Urządzenie (nazwa w Matter) | VID / PID | Firmware | Kanał SUPLA | Na bramce testowej |
| --- | --- | --- | --- | --- |
| IKEA of Sweden GRILLPLATS Plug | 0x117C / 0x1000 | 1.4.6, 1.4.12 | przekaźnik + licznik energii | 3 gniazdka; [wykresy mocy i energii](../instrukcja/panel.md#zrzuty-ekranu) |
| IKEA of Sweden KAJPLATS E27 WS G60 clear 470lm | 0x117C / 0x900A | 1.1.0 | ściemniacz z regulacją bieli | 2 żarówki, zaktualizowane z 1.0.28 do 1.1.0 przez [moduł aktualizacji](../instrukcja/aktualizacje-urzadzen.md) |
| IKEA of Sweden KAJPLATS GU10 WS 575lm | 0x117C / 0x9002 | 1.1.0, 1.2.0 | ściemniacz z regulacją bieli | 4 żarówki w jednej [grupie świateł](../instrukcja/kanaly.md) |
| IKEA of Sweden KAJPLATS E27 WS globe 1521lm | 0x117C / 0x9003 | 1.2.0 | ściemniacz z regulacją bieli | 2 żarówki w jednej grupie świateł |
| IKEA of Sweden TIMMERFLOTTE temp/hmd sensor | 0x117C / 0x8005 | 1.0.21 | temperatura i wilgotność, bateria | |
| IKEA of Sweden KLIPPBOK water leak sensor | 0x117C / 0x8006 | 1.0.11 | czujnik zalania, bateria | z regułą akcji lokalnej |
| IKEA of Sweden BILRESA dual button | 0x117C / 0x8001 | 1.8.5 | bez kanału: [pilot](../instrukcja/akcje-lokalne.md#piloty-i-akcje-lokalne) | 1 pilot (jasność i biel grupy) |
| IKEA of Sweden BILRESA scroll wheel | 0x117C / 0x8000 | 1.8.7 | bez kanału: pilot | 3 piloty |
| SONOFF WiFi Smart Switch (MINI-RBS, Matter przez Wi-Fi) | 0x1321 / 0x00CE | v1.0 | roleta | [Rolety](#rolety) |

Sprawdzone wcześniej, bez zapisanych VID/PID i wersji firmware: IKEA ALPSTUGA (CO2, PM2.5, temperatura i wilgotność), IKEA MYGGBETT (czujnik otwarcia), IKEA MYGGSPRAY (czujnik ruchu), Sonoff MINI-R4M (przekaźnik, Matter przez Wi-Fi) i żarówka kolorowa RGB (HS). Czujnik otwarcia, czujnik ruchu i przekaźnik są na bramce testowej, ale 16.12.2026 były offline (bramka nie odczytała ich modelu).

## Urządzenia Matter na Wi-Fi

Bramka paruje także urządzenia Matter łączące się przez Wi-Fi (np. Sonoff MINI-R4M, MINI-RBS). Przy parowaniu przekazuje urządzeniu nazwę i hasło sieci Wi-Fi, z którą sama jest połączona; urządzenie Thread dostaje jak dotąd dataset sieci Thread. Kanały są dobierane tak samo jak dla urządzeń Thread (np. MINI-R4M: przekaźnik).
- Urządzenie musi mieć zasięg sieci Wi-Fi bramki (2,4 GHz).
- Urządzenie obsługujące i Wi-Fi, i Thread łączy się z siecią, którą wskazuje jako główną (endpoint 0).
- Komunikat o etapie 40 („urządzenie łączy się przez Wi-Fi”) oznacza, że bramka nie ma zapisanych danych swojej sieci Wi-Fi.
- Rolety (WindowCovering, 0x0102, np. MINI-RBS) dostają kanał rolety, patrz [Rolety](#rolety). Roletę sparowaną wcześniej „na zapas” dodaje się w Zaawansowanych („Dodaj kanały sparowanemu urządzeniu”) bez ponownego parowania.
- Sprawdzone na sprzęcie (0.1.16-dev9/dev10, 2026-12-05): Sonoff MINI-RBS (roleta) i MINI-R4M (przekaźnik) sparowane przez Wi-Fi z panelu, rozpoznanie typu i kanały SUPLA powstają automatycznie. Sterowanie MINI-R4M z SUPLA sprawdzone przez użytkownika.

### Zgłoszenia użytkowników: Sonoff na Wi-Fi

Ocena na podstawie zrzutów urządzeń przysłanych 2026-12-12 i kodu bramki. **Poza ostatnim (ten sam model co sprawdzony MINI-RBS) żadne z tych urządzeń nie było sprawdzane przez autora na sprzęcie.**

| Urządzenie (nazwa w Matter) | Co zgłasza | Kanały w SUPLA |
| --- | --- | --- |
| Gniazdko Sonoff S61s („Smart Plug”, PID 219) | OnOff, pomiar napięcia, natężenia i mocy, energia tylko jako „oddana” | przekaźnik + licznik energii |
| Stycznik DIN („Basic DIN Rail”, PID 221) | OnOff, pomiar mocy i energii | przekaźnik + licznik energii |
| Moduł puszkowy („Smart Plug-in Unit”, PID 2) | OnOff | przekaźnik |
| „WiFi Smart Switch” (PID 206) | WindowCovering | roleta; tak samo przedstawia się MINI-RBS sprawdzony na bramce autora |

Do wersji 0.1.27 licznik gniazdka S61s był w SUPLA stale offline: kanał czekał na komplet czterech wielkości, a to gniazdko nie podaje energii pobranej. Od wersji 0.1.28 licznik bez kompletu przechodzi w stan online po 60 s od pierwszego pomiaru (brakująca wielkość ma wartość 0), a gdy urządzenie podaje wyłącznie energię oddaną, bramka pokazuje ją jako pobraną. Poprawka czeka na potwierdzenie przez użytkownika z tym gniazdkiem.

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

## Zasady

- **Kolejność kanałów SUPLA jest trwała.** Nowy kanał dopisuje się na końcu, a numer i typ kanału się nie zmieniają. Pojedynczy kanał można usunąć w SUPLA Cloud (od firmware 0.1.39, [Usuwanie kanałów SUPLA](../instrukcja/kanaly.md#usuwanie-kanałów-supla)): bramka wycofuje wtedy jego numer, a pozostałe kanały zachowują swoje numery. Zmiana typu kanału nadal powoduje konflikt kanałów.
- **Dostępność:** kanał jest offline, dopóki węzeł nie odpowiada albo nie przyszedł pierwszy pomiar. Czujniki zgłaszają tylko zmiany, więc wiek danych nie oznacza utraty łączności.
- **Jedna subskrypcja na węzeł z czujnikami.** Urządzenia dopuszczają niewiele subskrypcji na fabric (specyfikacja gwarantuje 3), więc czujniki (pomiary, bateria, OnOff) korzystają z jednej subskrypcji całego węzła. Światła subskrybują cały endpoint.
- **Jedna subskrypcja na gniazdko z licznikiem** (od 0.1.20). Przekaźnik i pomiary (moc, energia) GRILLPLATS idą jedną subskrypcją z trzema ścieżkami. Osobne subskrypcje przekaźnika, mocy i energii zrywały się albo nie dochodziły, a licznik pokazywał same zera. Dopóki urządzenie nie przyśle żadnego pomiaru, panel pokazuje „brak pomiarów”; kanał w SUPLA jest online dopiero po otrzymaniu napięcia, prądu, mocy i energii. Sprawdzone 2026-12-10 na GRILLPLATS (radio na ESP32-C6): po poprawce przychodzą wszystkie cztery wartości (odczyt pod obciążeniem: 229.0 V, 0.384 A, 38.1 W, 0.124 kWh).
- Po restarcie Thread składa się 70-100 s; do tego czasu gniazdka, światła i licznik są offline. Urządzenia na Wi-Fi wracają szybciej (MINI-RBS: ok. 10 s po starcie bramki).
- **Zapamiętane adresy urządzeń** (tylko urządzenia Thread; urządzenia na Wi-Fi bramka znajduje przez mDNS w sieci lokalnej, więc router musi przepuszczać mDNS między nimi). Bramka znajduje urządzenia Thread po rejestracjach SRP, które jej serwer SRP trzyma tylko w RAM. Po restarcie bramki każde urządzenie musi zarejestrować się od nowa, a niektóre tego nie robią (zaobserwowane po aktualizacji: gniazdko i trzy żarówki offline, choć działały w sieci Thread). Dlatego bramka zapisuje w NVS adres i port każdego urządzenia widzianego w SRP. Gdy urządzenia w SRP brakuje, łączy się z zapisanym adresem, a w panelu przy urządzeniu pojawia się dopisek „adres zapamiętany (brak rejestracji SRP)”. Gdy urządzenie zarejestruje się ponownie, bramka wraca do adresu z SRP. Pomaga to, gdy urządzenie nie zmieniło adresu, czyli nie restartowało się razem z bramką. Przez pierwszą minutę po dołączeniu bramki do sieci Thread zapisanych adresów nie używa (urządzenia rejestrują się wtedy od nowa), a potem podaje je najwyżej trzem urządzeniom na 3 s: podanie adresów wszystkich urządzeń naraz zaraz po starcie zestawiało kilkanaście sesji jednocześnie i potrafiło wywrócić bramkę (awaria w 0.1.14, poprawione). Konsola: `m2s addr`. Sprawdzone przy wyłączonym serwerze SRP (`ot_cli srp server disable`): wróciło wszystkie 7 urządzeń.
- **Czujniki pokazują po restarcie ostatni stan.** Bramka zapisuje w NVS ostatnie wartości czujników (temperatura, wilgotność, CO2, PM2.5, zalanie, ruch, otwarcie, bateria): przy każdym restarcie programowym (po parowaniu, aktualizacji, z konsoli) i co 5 minut, jeśli coś się zmieniło (inaczej raz na godzinę). Po starcie kanały czujników są od razu online z zapisanym stanem (w panelu z dopiskiem „zapisany stan”), a pierwszy raport z urządzenia go zastępuje. Stan starszy niż doba nie jest odtwarzany (czas z NTP, `pool.ntp.org`); po zaniku zasilania zapisany stan pojawia się dopiero po synchronizacji zegara. Jeśli urządzenie nie odezwie się w ciągu 10 minut od startu, kanał przechodzi w offline. Gniazdek, świateł i licznika bramka nie odtwarza, bo ich stan mógł się zmienić w czasie przerwy.
- Limit aktywnych węzłów kontrolera ustawiono na 64 (koszt pamięci ok. 45 B na slot); kanałów w rejestrze jest do 64 (protokół SUPLA dopuszcza 128).
- **Liczbę urządzeń ogranicza pula sesji Matter**, nie kanały: bramka trzyma stałą sesję z każdym urządzeniem (także gdy jego pakiety idą przez routery Thread). Pula ma 64 miejsca (domyślnie było 17), czyli ok. 60 urządzeń. Zapamiętane adresy (wyżej) oraz marka i model obejmują do 48 urządzeń. Pula kontekstów wymiany Matter ma 32 miejsca (domyślnie 8): każde polecenie w drodze, każda próba połączenia z urządzeniem offline i każdy przychodzący raport zajmuje jedno; przy 8 polecenia do grupy żarówek sterowanej pilotem nie wychodziły. Tyle samo pozycji co pula sesji ma tablica usług mDNS, w której bramka ogłasza urządzenia Thread; grupa świateł nie zajmuje sesji, każda żarówka w niej tak.

## Urządzenie nieobsługiwane

Urządzenie, którego typu bramka nie zna, zostaje sparowane bez kanału. Żeby można było dopisać jego obsługę, otwórz w panelu `http://<adres-bramki>/dev`, wybierz węzeł w sekcji „Zrzut urządzenia” i kliknij „Odczytaj” (urządzenie na baterii najpierw wybudź przyciskiem). Zrzut zawiera wszystkie endpointy, klastry, funkcje i wartości urządzenia, bez numeru seryjnego i danych sieci; wyślij go przyciskiem „Wyślij sam zrzut” (najlepiej z opisem urządzenia w polu „Opis problemu”) i podaj numer zgłoszenia, albo pobierz plik JSON i dołącz go do zgłoszenia na GitHubie. Szczegóły: [Panel WWW](../instrukcja/panel.md#dane-diagnostyczne-dev).

## Znane ograniczenia

- ALPSTUGA ma klaster OnOff na endpointcie z pomiarami; w jednej z pierwszych wersji rozpoznawania powstał z niego zbędny przekaźnik. Obecne rozpoznawanie pomija przekaźnik dla węzłów z czujnikami.
- BooleanState bez typu urządzenia (nieznany typ) zostaje czujnikiem zalania. Typ urządzenia bramka czyta z klastra Descriptor przy parowaniu.
- Brak obsługi TVOC, PM10 i AirQuality.
- Piloty: nie sprawdzono jeszcze opóźnienia pierwszego naciśnięcia po długiej bezczynności pilota; pilot nie ma kanału w SUPLA (nie wyzwala scen w Cloud).
- Tylko jeden border router (bramka sama jest nim); nie sprawdzano współpracy z innym.
- Rolety: bez nachylenia lamel (żaluzje fasadowe) i bez akcji lokalnych pilotów. **Powrót do firmware bez obsługi rolet po dodaniu kanału rolety** kończy się konfliktem kanałów w SUPLA (starsza wersja nie zna tego rodzaju i tworzy w jego miejscu przekaźnik). Ta wersja tworzy dla rodzaju, którego nie zna, kanał przekaźnika bez urządzenia (bez poleceń), żeby nie przesuwać numerów kolejnych kanałów.
