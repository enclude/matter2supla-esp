# Piloty i akcje lokalne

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

Celem akcji może być też [kanał wirtualny](#kanały-wirtualne): przełącznik przyjmuje „włącz”, „wyłącz” i „przełącz”, ściemniacz wirtualny także akcje jasności, a żarówka wirtualna (biel albo RGB) także akcje bieli. Kanał wirtualny nie ma akcji „lokalizuj”.

- **Kopiowanie akcji:** gdy bramka ma dwa piloty tego samego rodzaju, pod tabelą gestów jest „Skopiuj akcje” z wyborem pilota źródłowego. Przydaje się po wymianie zepsutego pilota: sparuj nowy, skopiuj do niego akcje starego, potem usuń stary. Akcje pilota docelowego są zastępowane; nazwa przechodzi tylko wtedy, gdy pilot docelowy jej nie ma.
- Każdy gest może sterować innym kanałem. Przycisk „Układ domyślny” wypełnia wszystkie gesty jednym kanałem. Przycisk podwójny: I krótko włącza, O krótko wyłącza, przytrzymanie I rozjaśnia, przytrzymanie O ściemnia, podwójne I daje biel zimniejszą, podwójne O cieplejszą. Pokrętło (każdy z 3 kanałów pilota): obrót w prawo rozjaśnia, w lewo ściemnia, wciśnięcie przełącza, podwójne wciśnięcie zmienia biel na następną, przytrzymanie wyłącza. Każdy kanał pokrętła może sterować innym światłem.
- Przytrzymanie z akcją krokową (jaśniej, ciemniej, biel cieplej, biel zimniej) powtarza krok co 0,4 s, dopóki przycisk jest trzymany (najdłużej 10 s). Obrót pokrętła z akcją krokową zmienia wartość o 4 % na ząbek.
- Akcje pilota dla światła i grupy świateł są łączone: bramka zbiera zdarzenia jednego gestu przez 60 ms i wysyła do żarówek jedno polecenie z wartością końcową, nie częściej niż co 0,2 s. Paczka ząbków pokrętła daje więc jedno polecenie (najwyżej dwa), a „przełącz” i zmiana jasności z tego samego gestu idą razem. Na skraju zakresu (jasność 100 % albo najniższa, biel najcieplejsza albo najzimniejsza) dalszy obrót pokrętła albo kolejne naciśnięcie nie wysyła polecenia.
- Wciśnięcie pokrętła i od razu obrót: obrót rozstrzyga oczekujące wciśnięcie jako „krótko”, więc jego akcja (np. przełącz) wykonuje się przed zmianą jasności, a nie pół sekundy po niej. Podwójne wciśnięcie przeplecione obrotem liczy się jako pojedyncze.
- Gdy przycisk ma akcję także na podwójne naciśnięcie, pojedyncze działa z krótkim opóźnieniem, bo pilot czeka na drugie naciśnięcie. Bez akcji „podwójnie” i „przytrzymanie” krótkie naciśnięcie działa od razu.
- Zmiana wykonana pilotem jest widoczna w SUPLA tak jak zmiana wykonana na samym urządzeniu.
- Naciśnięcia sprzed startu bramki nie są odtwarzane: po restarcie bramka pomija zdarzenia, które pilot zgłosił wcześniej.
- „Lokalizuj” przy pilocie wysyła polecenie Identify (10 s): pilot sygnalizuje się diodą. Pilot śpi, więc reaguje z opóźnieniem (na przycisku podwójnym 0,1-1,5 s).
- „Usuń pilota” usuwa pilota i jego akcje z bramki, ale go nie rozparowuje: węzeł zostaje na liście „sparowane bez kanału” w zakładce „Zaawansowane”.
- Pilotów może być do 8. Każdy zajmuje jedną sesję Matter.
- **Pokrętło BILRESA potrafi się zawiesić** (firmware 1.8.7, znany problem opisywany przez użytkowników innych systemów): przestaje odpowiadać bramce, przełącznik grup nie działa, kropki nie świecą. Pomaga wyjęcie baterii na ok. minutę, a gdy to nie wystarczy, reset fabryczny i ponowne parowanie; akcje przenosi wtedy „Skopiuj akcje”. Zdarzyło się to na dwóch pokrętłach 11.12.2026 (jedno wróciło po wyjęciu baterii); przyczyna po stronie pilota nie jest znana.

## Akcje z czujników

Na tej samej stronie `/akcje`, w sekcji „Czujniki i kanały wirtualne”, zmianie stanu czujnika zalania, ruchu albo otwarcia (oraz włączeniu albo wyłączeniu [kanału wirtualnego](#kanały-wirtualne)) można przypisać kanał i akcję (te same akcje co dla pilotów), np. „wykryto wodę -> wyłącz gniazdko”. Sprawdzone częściowo na czujniku zalania KLIPPBOK: bramka wykrywa zmianę stanu i uruchamia regułę, a akcja wykonana przyciskiem „Wykonaj” działa; czujniki ruchu i otwarcia **niesprawdzone na sprzęcie**.

| Czujnik | Zdarzenia |
| --- | --- |
| zalania | wykryto wodę, woda ustąpiła |
| ruchu | wykryto ruch, ruch ustał |
| otwarcia | otwarto, zamknięto |
| kanał wirtualny (przełącznik, ściemniacz, żarówka) | włączono, wyłączono |

- Reguła działa w chwili, gdy czujnik zgłosi zmianę stanu. Pierwszy stan po starcie bramki (także odtworzony z pamięci) jest tylko punktem odniesienia: restart bramki niczego nie przełącza. Jeśli stan zmienił się, gdy bramka była wyłączona, akcja wykona się po pierwszym zgłoszeniu czujnika.
- Jeden czujnik może mieć wiele reguł (np. zalanie: wyłącz gniazdko i włącz światło). Reguł może być do 32.
- Regułę można wyłączyć bez usuwania i wykonać na próbę przyciskiem „Wykonaj”. Reguła, której czujnik albo kanał docelowy został odłączony, jest nieaktywna.
- Akcje krokowe (jaśniej, ciemniej, zmiana bieli) wykonują jeden krok 10 %.
- Jeśli urządzenie docelowe jest w tej chwili niedostępne (np. przez pierwsze 70-100 s po restarcie bramki), bramka ponawia akcję co 5 s przez 2 minuty. Kolejna zmiana stanu tego samego czujnika anuluje czekające akcje. Piloty nie mają ponawiania: spóźnione wykonanie naciśnięcia byłoby zaskoczeniem.
- Reguły działają bez internetu i wykonują tylko akcje na kanałach. Powiadomienie na telefon (także o progu pomiaru oraz o urządzeniu niedostępnym) wysyła osobna funkcja: [Powiadomienia (Pushover)](powiadomienia.md). Akcje wyzwalane progiem pomiaru, także z czasem trwania, opisuje rozdział [Akcje z progów pomiarów](#akcje-z-progów-pomiarów).
- **Warunek.** Nowa reguła może mieć warunek „tylko gdy”: wskazany czujnik albo kanał wirtualny musi być w wybranym stanie w chwili zdarzenia, np. „wykryto ruch -> włącz światło, tylko gdy tryb nocny: włączony”. Kanał warunku musi być inny niż źródło i cel. Gdy kanał warunku nie ma jeszcze danych (czujnik tuż po starcie bramki), warunek jest niespełniony. Przycisk „Wykonaj” pomija warunek. Akcje pilotów warunków nie mają.
- **Okno godzinowe.** Reguła może działać tylko w wybranych godzinach i dniach tygodnia, np. 22:00-6:00: [Akcja tylko w wybranych godzinach](#akcja-tylko-w-wybranych-godzinach). Akcje pilotów okien nie mają (naciśnięcie przycisku jest zawsze świadome).

### Akcja tylko w wybranych godzinach

Każda reguła czujnika i każda [reguła progowa](#akcje-z-progów-pomiarów) może mieć własne **okno godzinowe**: zadziała tylko wtedy, gdy zdarzenie przypada w podanych godzinach, opcjonalnie w wybrane dni tygodnia. Godzin pilnuje sama bramka, według własnego zegara, więc okno działa bez serwera SUPLA i bez internetu (zegar musi się jednak raz ustawić po włączeniu zasilania, zob. [niżej](#zegar-bramki)). Przykład „ruch -> światło tylko w nocy”:

1. Na stronie `/akcje`, w sekcji „Czujniki i kanały wirtualne”, wybierz w formularzu „Nowa reguła” czujnik ruchu, „wykryto ruch”, żarówkę i „włącz”.
2. W polach „w godzinach od” i „do” wpisz 22:00 i 6:00. Dni zostaw wszystkie zaznaczone (codziennie) albo odznacz te, w które reguła ma nie działać.
3. „Dodaj regułę”. Lista reguł pokazuje przy niej „tylko w godzinach 22:00-6:00, codziennie” i czy teraz trwa okno.

Na zrzucie pod istniejącą regułą rozwinięte jest „dodaj okno godzinowe” z godzinami 22:00-6:00 (przed „Zapisz godziny”), a niżej formularz nowej reguły z pustym oknem:

![Panel: okno godzinowe reguły czujnika](../img/panel-akcje-okno.png)

!!! warning "Stan sprawdzenia"
    Sprawdzone na bramce (13.12.2026, czas zimowy): zegar z NTP w czasie polskim, dodanie reguły z oknem, zmiana godzin i dni, „Bez okna”, reguła z przełącznika wirtualnego pominięta poza oknem i wykonana w oknie (także w oknie przez północ). **Niesprawdzone na sprzęcie:** okna reguł progowych, reguły z fizycznego czujnika ruchu, czas letni i noc zmiany czasu, zegar z serwera SUPLA bez NTP, zachowanie przy nieustawionym zegarze, odtworzenie kopii zapasowej z oknami, polecenia konsoli. Logika „czy chwila mieści się w oknie” (okno przez północ, dni tygodnia, granice) jest sprawdzona testem na komputerze.

- **Okno.** Godzina „od” należy do okna, godzina „do” już nie: reguła z oknem 22:00-6:00 zadziała o 22:00 i o 5:59, a o 6:00 już nie. Okno może przechodzić przez północ. Dokładność: minuta.
- **Dni tygodnia** dotyczą dnia, w którym okno się **zaczyna**. Okno „22:00-6:00, pn-pt” obejmuje noc z piątku na sobotę do 6:00, a nie obejmuje poniedziałku od północy do 6:00 (ta część należy do niedzieli).
- **Cała doba w wybrane dni.** Puste godziny i tylko część dni zaznaczonych, np. sobota i niedziela, oznacza „całą dobę w te dni” (od północy do północy). Te same godziny w obu polach, np. 8:00-8:00, oznaczają 24 godziny od tej godziny. Jeśli wybierzesz tylko poniedziałek, opis „24 godziny od 8:00, pn” oznacza, że reguła działa od poniedziałku o 8:00 do wtorku tuż przed 8:00. Tak samo wyświetla to edytor kopii.
- **Bez okna.** Puste godziny i wszystkie dni zaznaczone: reguła działa zawsze, jak dotąd. Okno istniejącej reguły zmienia się bez jej usuwania: pod regułą rozwiń „dodaj okno godzinowe” albo „zmień okno godzinowe”, popraw godziny i dni, „Zapisz godziny”; „Bez okna” usuwa okno.
- **Okno ogranicza chwilę zdarzenia.** Liczy się chwila, w której czujnik zmienił stan. Zdarzenie poza oknem jest pomijane, nie odkładane: ruch o 21:50 nie włączy światła o 22:00. Warunek „tylko gdy” i okno muszą być spełnione jednocześnie.
- **Gaszenie po końcu okna.** Druga reguła „ruch ustał -> wyłącz” z tym samym oknem nie zgasi światła, jeśli ruch ustał po 6:00 (zdarzenie jest już poza oknem). Rozwiązania: reguła gasząca bez okna (zgasi też światło włączone ręcznie w dzień po każdym ruchu) albo z oknem sięgającym trochę dalej, np. 22:00-6:30.
- **Ta sama reguła w kilku oknach.** Reguły różniące się tylko oknem są osobnymi regułami, np. „ruch -> włącz” 6:00-8:00 i druga 17:00-23:00.
- Przycisk „Wykonaj” pomija okno (tak jak warunek). Gdy urządzenie docelowe było niedostępne, ponawianie akcji zdarzenia z okna trwa swoje 2 minuty także po końcu okna.
- Czas zmienia się na letni i zimowy sam. W noc zmiany czasu godziny 2:00-3:00 nie ma (marzec) albo jest dwa razy (październik); okno liczy się według wskazania zegara.

#### Zegar bramki

Bramka bierze czas z internetu (serwer NTP `pool.ntp.org`), a gdy ten nie odpowiada, z serwera SUPLA (np. własny serwer SUPLA w sieci lokalnej bez internetu). Strefa czasowa jest stała: **czas polski** (środkowoeuropejski, letni od ostatniej niedzieli marca do ostatniej niedzieli października). Innej strefy bramka nie obsługuje.

- Bieżący czas bramki i jego źródło widać na stronie `/akcje`, nad listą reguł („Czas bramki: ...”), a także w [danych diagnostycznych](../informacje/dane-diagnostyczne.md) i w poleceniu konsoli `m2s rule`.
- **Zegar nieustawiony.** Po włączeniu zasilania bramka nie zna godziny, dopóki nie połączy się z serwerem NTP albo z serwerem SUPLA. Do tego czasu **reguły z oknem godzinowym nie działają** (bezpieczniej niż działać o każdej porze); reguły bez okna działają normalnie. Panel pokazuje wtedy czerwony komunikat „Zegar bramki nieustawiony”, a przy regułach z oknem „zegar bramki nieustawiony: reguła nie zadziała”.
- Raz ustawiony zegar chodzi dalej bez internetu; bramka synchronizuje go z NTP co godzinę, gdy internet jest. Po restarcie programowym (np. po aktualizacji) zegar może zostać zachowany (panel pokazuje wtedy źródło „zegar sprzed restartu”); po odłączeniu zasilania trzeba poczekać na synchronizację.
- Czas z serwera SUPLA to czas lokalny ustawiony w koncie SUPLA Cloud. Bramka przyjmuje go tylko wtedy, gdy NTP jeszcze nie odpowiedział, i zakłada, że konto ma strefę polską.

#### Okno sterowane z SUPLA (alternatywa)

Gdy godziny mają się zmieniać według wschodu i zachodu słońca (tego bramka nie liczy) albo mają je ustawiać harmonogramy i sceny SUPLA, warunkiem reguły może być [przełącznik wirtualny](#kanały-wirtualne) włączany i wyłączany z SUPLA:

1. W zakładce „Zaawansowane”, w sekcji „Kanały wirtualne”, dodaj przełącznik, np. „noc”. Bramka się zrestartuje, a w SUPLA pojawi się nowy kanał (przekaźnik).
2. W SUPLA Cloud dodaj dla tego kanału harmonogram, np. włącz o zachodzie słońca, wyłącz o wschodzie.
3. Na stronie `/akcje` dodaj regułę: czujnik ruchu „wykryto ruch” -> żarówka „włącz”, tylko gdy „noc: włączony”.

- Godzin pilnuje wtedy serwer SUPLA, nie bramka. Gdy w chwili przełączenia z harmonogramu bramka nie ma połączenia z SUPLA, przełącznik zostaje w poprzednim stanie do następnego przełączenia. Same reguły działają bez internetu.
- Problem z gaszeniem po końcu okna jest taki sam jak przy oknie godzinowym: reguła „ruch ustał -> wyłącz” z tym samym warunkiem nie zgasi światła po wyłączeniu przełącznika.
- Stan sprawdzenia: sterowanie przełącznikiem wirtualnym z SUPLA (także harmonogramem) i reguły z czujnika ruchu nie są jeszcze sprawdzone na sprzęcie (zob. [Kanały wirtualne](#kanały-wirtualne)).

## Akcje z progów pomiarów

Na stronie `/akcje`, w sekcji „Progi pomiarów”, pomiarowi kanału można przypisać próg, kanał docelowy i akcję: gdy wartość przejdzie powyżej albo poniżej progu, bramka wykonuje akcję. Przykłady: „moc powyżej 2000 W -> wyłącz gniazdko”, „moc poniżej 5 W przez 3 min -> włącz przełącznik wirtualny »pranie skończone«”, „wilgotność powyżej 70 % -> włącz wentylator”.

![Panel: progi pomiarów, formularz nowej reguły z oknem godzinowym](../img/panel-akcje-progi.png)

Na zrzucie wypełniony, jeszcze niedodany przykład: gdy licznik choinki pokaże moc powyżej 5 W w godzinach 23:00-6:00, bramka wyłączy jej gniazdko.

!!! warning "Stan sprawdzenia"
    Sprawdzone na bramce (2026-12-13): formularz i lista na stronie `/akcje`, odrzucanie błędnych danych (próg spoza zakresu, tekst zamiast liczby, czas ponad 240 min, akcja niepasująca do kanału, duplikat), przycisk „Wykonaj”, zachowanie reguł po wgraniu nowej wersji, usuwanie. **Niesprawdzone na sprzęcie:** samoczynne zadziałanie przy przejściu przez próg, czas trwania, histereza, warunek, ponawianie, polecenia konsoli.

| Kanał źródłowy | Wielkości |
| --- | --- |
| gniazdko z licznikiem energii | moc czynna (W), napięcie (V), natężenie (A) |
| czujnik temperatury i wilgotności | temperatura (°C), wilgotność (%) |
| czujnik temperatury | temperatura (°C) |
| czujnik CO2, czujnik pyłu | CO2 (ppm), pył PM2.5 (µg/m³) |

Regułę składa się z: kanału i wielkości, kierunku („powyżej” albo „poniżej”), progu, czasu trwania w minutach, kanału docelowego, akcji, opcjonalnego warunku i opcjonalnego okna godzinowego. Próg wpisuje się w jednostkach wielkości, z przecinkiem albo kropką (np. `5`, `2000,5`, `0,25`).

- **Przejście przez próg.** Reguła działa raz, w chwili gdy wartość przejdzie przez próg. Ponownie zadziała dopiero wtedy, gdy wartość wróci za próg z zapasem (histereza, tabela niżej) i przekroczy go jeszcze raz.
- **Punkt odniesienia.** Pierwszy pomiar po starcie bramki, po dodaniu reguły albo po jej włączeniu jest tylko punktem odniesienia. Jeśli wartość już wtedy jest za progiem, reguła nie zadziała, dopóki wartość nie wróci za histerezę i nie przekroczy progu ponownie. Restart bramki niczego nie przełącza.
- **Czas trwania („przez ile minut”).** Puste pole albo 0 oznacza „od razu”. Z czasem 1-240 min reguła zadziała dopiero, gdy wartość jest za progiem nieprzerwanie przez ten czas. Jeden odczyt po drugiej stronie progu zeruje odliczanie (tu histereza nie obowiązuje). Lista reguł pokazuje, ile zostało do zadziałania.
- **Brak pomiaru.** Gdy urządzenie nie odpowiada albo nie przysłało jeszcze danej wielkości, reguła niczego nie wykonuje, a odliczanie czasu trwania jest zerowane: po powrocie pomiaru liczy się od nowa. Reguła, która już zadziałała, zostaje w tym stanie. Reguła bez czasu trwania zadziała po powrocie pomiaru, jeśli wartość jest wtedy za progiem, a przed przerwą nie była.
- **Warunek „tylko gdy”** działa jak w regułach czujników, ale jest sprawdzany w chwili, gdy reguła ma zadziałać (po upływie czasu trwania). Gdy jest wtedy niespełniony, akcja przepada; reguła zadziała przy następnym przejściu przez próg.
- **Okno godzinowe** działa jak w [regułach czujników](#akcja-tylko-w-wybranych-godzinach) i, jak warunek, jest sprawdzane w chwili, gdy reguła ma zadziałać: przy czasie trwania po jego upływie, nie na początku odliczania. Przykład: „moc poniżej 5 W przez 3 min, w godzinach 8:00-22:00” - spadek o 21:58 da zadziałanie o 22:01, czyli poza oknem, więc akcja przepada. Przejście przez próg poza oknem nie jest odkładane: jeśli o 6:00 (początek okna) wartość nadal jest za progiem, reguła nie zadziała, dopóki wartość nie wróci za histerezę i nie przekroczy progu ponownie.
- Bramka sprawdza progi co sekundę. Liczy się ostatnia wartość zgłoszona przez urządzenie, a urządzenie zgłasza pomiary we własnym rytmie, więc krótki skok mocy między dwoma zgłoszeniami może zostać niezauważony.
- Gdy urządzenie docelowe jest niedostępne, bramka ponawia akcję co 5 s przez 2 minuty, jak w regułach czujników. Powrót wartości za histerezę anuluje czekającą akcję.
- Regułę można wyłączyć bez usuwania i wykonać na próbę przyciskiem „Wykonaj” (pomija próg, czas, warunek i okno godzinowe). Reguła, której kanał źródłowy, docelowy albo kanał warunku został odłączony, jest nieaktywna.
- Reguł progowych może być do 16. Są osobną listą, niezależną od 32 reguł czujników, i trafiają do [kopii zapasowej](kopia-zapasowa.md).
- Reguła progowa i [powiadomienie o progu](powiadomienia.md#reguły) są niezależne: żeby gniazdko się wyłączyło i przyszło powiadomienie, dodaj obie.
- Uwaga na sprzężenie: reguła „moc powyżej progu -> wyłącz to samo gniazdko” wyłączy odbiornik i nie włączy go z powrotem. Dwie reguły, z których jedna włącza, a druga wyłącza to samo gniazdko według jego własnej mocy, mogą przełączać je w kółko.

| Wielkość | Histereza (powrót za próg) | Przykład |
| --- | --- | --- |
| moc czynna | 5 % progu, co najmniej 1 W | „poniżej 5 W”: ponownie po wzroście powyżej 6 W; „powyżej 2000 W”: ponownie po spadku poniżej 1900 W |
| napięcie | 1 % progu, co najmniej 1 V | „powyżej 253 V”: ponownie po spadku poniżej 250,47 V |
| natężenie | 5 % progu, co najmniej 0,05 A | „powyżej 10 A”: ponownie po spadku poniżej 9,5 A |
| temperatura | 0,5 °C | |
| wilgotność | 2 % | |
| CO2 | 50 ppm | |
| pył PM2.5 | 2 µg/m³ | |

Natężenie jest porównywane z dokładnością do 0,01 A, moc do 0,01 W, napięcie do 0,01 V.

## Kanały wirtualne

Kanał wirtualny to kanał bez urządzenia: w SUPLA wygląda i daje się sterować jak prawdziwy, ale niczego fizycznie nie przełącza. Są cztery rodzaje:

| Rodzaj | Kanał w SUPLA | Stan | Akcje lokalne (jako cel) |
| --- | --- | --- | --- |
| przełącznik | przekaźnik | włączony / wyłączony | włącz, wyłącz, przełącz |
| ściemniacz | ściemniacz (sama jasność) | włączony / wyłączony, jasność | jak przełącznik oraz jaśniej, ciemniej, jasność 100 % |
| żarówka (biel) | ściemniacz z temperaturą barwową, jak [światło z regulacją bieli](kanaly.md) | jasność, temperatura bieli | jak ściemniacz oraz biel cieplej, biel zimniej, biel: następna |
| żarówka RGB | ściemniacz z temperaturą barwową i kolorem, jak światło RGB | jasność i temperatura bieli, kolor i jego jasność | jak żarówka (biel) |

Przełącznik służy jako tryb albo flaga (np. „tryb nocny”, „urlop”). Światło wirtualne dodatkowo pamięta jasność, biel i kolor, które ustawia aplikacja, harmonogram albo scena SUPLA, pilot albo reguła.

Stan sprawdzenia:

- **Przełącznik:** sprawdzony na bramce (2026-12-12) z panelu: dodanie, przełączanie, reguła z warunkiem spełnionym i niespełnionym, stan po restarcie. **Niesprawdzone:** sterowanie z aplikacji SUPLA, z pilota i z czujnika, usuwanie i ponowne użycie wolnego kanału.
- **Ściemniacz, żarówka (biel) i żarówka RGB:** sprawdzone na bramce (2026-12-13) z panelu: dodanie trzech kanałów, rejestracja bramki w SUPLA z nowymi kanałami, przełączanie przyciskiem w panelu i stan w danych diagnostycznych. **Niesprawdzone:** sterowanie z aplikacji SUPLA (jasność, biel, kolor), akcje pilota i reguł, pamiętanie stanu po restarcie, usuwanie i ponowne użycie wolnego kanału.

Kanał wirtualny dodaje się w zakładce „Zaawansowane”, w sekcji „Kanały wirtualne” (rodzaj, nazwa, „Dodaj kanał wirtualny”). Lista pokazuje rodzaj i stan (np. „włączona, 60%, biel 40% (2994 K)”); są tam też przyciski „Przełącz” do prób i „Usuń”.

![Panel: kanały wirtualne](../img/panel-zaawansowane-kanaly-wirtualne.png)

| Do czego | Jak |
| --- | --- |
| tryb jako warunek reguły | reguła czujnika z warunkiem „tylko gdy przełącznik: włączony”; tryb włącza aplikacja, harmonogram albo scena SUPLA, pilot albo inna reguła |
| kafelek w aplikacji uruchamia akcję lokalną | reguła ze źródłem „przełącznik: włączono” albo „wyłączono”, np. włączono -> grupa świateł: biel następna |
| pilot albo czujnik daje sygnał do SUPLA | gest pilota albo reguła czujnika z celem „przełącznik” i akcją włącz, wyłącz albo przełącz; zmianę stanu widzi serwer SUPLA |
| pilot steruje jasnością widoczną w SUPLA | gesty pilota z celem „ściemniacz wirtualny” albo „żarówka wirtualna” i akcjami jaśniej, ciemniej, biel cieplej, biel zimniej |

- Stan ustawia SUPLA (aplikacja, harmonogram, scena; dla przełącznika także „włącz na czas”), akcja pilota, reguła czujnika, reguła progowa albo przycisk „Przełącz” w panelu. Stan przetrwa restart bramki i jest zapisywany 2 s po ostatniej zmianie; dla świateł wirtualnych obejmuje jasność, temperaturę bieli, kolor i ostatnią jasność, do której wraca „włącz”.
- Restart bramki nie uruchamia reguł: stan odtworzony po starcie jest tylko punktem odniesienia.
- Źródłem reguły i warunkiem jest tylko stan włączony / wyłączony. Światło wirtualne jest włączone, gdy świeci biel albo kolor; sama zmiana jasności, bieli albo koloru nie uruchamia reguł.
- Akcje lokalne na świetle wirtualnym działają jak na prawdziwym: krok 10 % (pokrętło 4 % na ząbek), „ciemniej” nie gasi (minimum 1 %) i nie zapala zgaszonego światła, „jaśniej” i „jasność 100 %” zapalają, akcje bieli zmieniają temperaturę bez zapalania. „Włącz” wraca do ostatniej jasności.
- Żarówka RGB ma dwie części, biel i kolor, które SUPLA ustawia osobno (mogą świecić obie naraz). Akcje lokalne „jaśniej”, „ciemniej” i „100 %” zmieniają te części, które świecą; „włącz” zapala to, co świeciło ostatnio (przy pierwszym użyciu biel). Koloru nie da się ustawić akcją lokalną, tylko z SUPLA.
- Kanał wirtualny nie może sterować innym kanałem wirtualnym (dowolnego rodzaju), więc reguły nie mogą się zapętlić.
- Nowy kanał wirtualny dostaje kanał SUPLA na końcu listy i bramka się restartuje. Usunięty kanał wirtualny zostawia wolny kanał (offline), który przejmie następny dodany kanał wirtualny **tego samego rodzaju**, już bez restartu i w stanie początkowym (wyłączony). Wolny kanał po przełączniku nie nadaje się dla żarówki, bo typu kanału SUPLA nie wolno zmieniać. Wolny kanał można też usunąć z SUPLA ([Usuwanie kanałów SUPLA](kanaly.md#usuwanie-kanałów-supla)); jego numer już nie wróci.
- Usunięcie kanału wirtualnego kasuje akcje pilotów, reguły czujników, reguły progowe i powiadomienia, które go używały.
- Kanałów wirtualnych może być łącznie do 16 (wszystkie rodzaje razem). Każdy zajmuje jeden z 64 kanałów bramki.
- Zmianę stanu (włączono / wyłączono) można też zgłosić na telefon: [Powiadomienia](powiadomienia.md), reguła czujnika dwustanowego ze źródłem „kanał wirtualny”.
- **Cofnięcie firmware** do wersji sprzed świateł wirtualnych, gdy takie kanały już istnieją: starsza wersja nie zna ich rodzaju i zgłosi w ich miejscu zwykły przekaźnik bez urządzenia, czego serwer SUPLA nie przyjmie (konflikt typu kanału), więc bramka nie połączy się z SUPLA do czasu powrotu do nowszej wersji. Wpisy i zapisany stan zostają nietknięte.
