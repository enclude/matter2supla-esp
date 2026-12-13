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

### Akcja tylko w wybranych godzinach

Reguły bramki nie znają godziny: nie ma w nich harmonogramu ani okna czasowego. Okno czasowe daje [przełącznik wirtualny](#kanały-wirtualne) włączany i wyłączany harmonogramem SUPLA i użyty jako warunek reguły. Przykład „ruch -> światło tylko w nocy”:

1. W zakładce „Zaawansowane”, w sekcji „Kanały wirtualne”, dodaj przełącznik, np. „noc”. Bramka się zrestartuje, a w SUPLA pojawi się nowy kanał (przekaźnik).
2. W SUPLA Cloud dodaj dla tego kanału harmonogram: włącz o 22:00, wyłącz o 6:00.
3. Na stronie `/akcje`, w sekcji „Czujniki i kanały wirtualne”, dodaj regułę: czujnik ruchu „wykryto ruch” -> żarówka „włącz”, tylko gdy „noc: włączony”.
4. Do gaszenia dodaj drugą regułę „ruch ustał” -> żarówka „wyłącz”. Z tym samym warunkiem nie zgasi światła, które świeciło w chwili końca okna (o 6:00 warunek jest już niespełniony); bez warunku zgasi światło po każdym ruchu, także włączone ręcznie w dzień.

- Godzin pilnuje serwer SUPLA, nie bramka. Gdy w chwili przełączenia z harmonogramu bramka nie ma połączenia z SUPLA, przełącznik zostaje w poprzednim stanie do następnego przełączenia. Same reguły działają bez internetu.
- Ten sam warunek działa w [regułach progowych](#akcje-z-progów-pomiarów).
- Stan sprawdzenia: sterowanie przełącznikiem wirtualnym z SUPLA (także harmonogramem) i reguły z czujnika ruchu nie są jeszcze sprawdzone na sprzęcie (zob. [Kanały wirtualne](#kanały-wirtualne)).

## Akcje z progów pomiarów

Na stronie `/akcje`, w sekcji „Progi pomiarów”, pomiarowi kanału można przypisać próg, kanał docelowy i akcję: gdy wartość przejdzie powyżej albo poniżej progu, bramka wykonuje akcję. Przykłady: „moc powyżej 2000 W -> wyłącz gniazdko”, „moc poniżej 5 W przez 3 min -> włącz przełącznik wirtualny »pranie skończone«”, „wilgotność powyżej 70 % -> włącz wentylator”.

![Panel: progi pomiarów z przykładową regułą](../img/panel-akcje-progi.png)

!!! warning "Stan sprawdzenia"
    Sprawdzone na bramce (2026-12-13): formularz i lista na stronie `/akcje`, odrzucanie błędnych danych (próg spoza zakresu, tekst zamiast liczby, czas ponad 240 min, akcja niepasująca do kanału, duplikat), przycisk „Wykonaj”, zachowanie reguł po wgraniu nowej wersji, usuwanie. **Niesprawdzone na sprzęcie:** samoczynne zadziałanie przy przejściu przez próg, czas trwania, histereza, warunek, ponawianie, polecenia konsoli.

| Kanał źródłowy | Wielkości |
| --- | --- |
| gniazdko z licznikiem energii | moc czynna (W), napięcie (V), natężenie (A) |
| czujnik temperatury i wilgotności | temperatura (°C), wilgotność (%) |
| czujnik temperatury | temperatura (°C) |
| czujnik CO2, czujnik pyłu | CO2 (ppm), pył PM2.5 (µg/m³) |

Regułę składa się z: kanału i wielkości, kierunku („powyżej” albo „poniżej”), progu, czasu trwania w minutach, kanału docelowego, akcji i opcjonalnego warunku. Próg wpisuje się w jednostkach wielkości, z przecinkiem albo kropką (np. `5`, `2000,5`, `0,25`).

- **Przejście przez próg.** Reguła działa raz, w chwili gdy wartość przejdzie przez próg. Ponownie zadziała dopiero wtedy, gdy wartość wróci za próg z zapasem (histereza, tabela niżej) i przekroczy go jeszcze raz.
- **Punkt odniesienia.** Pierwszy pomiar po starcie bramki, po dodaniu reguły albo po jej włączeniu jest tylko punktem odniesienia. Jeśli wartość już wtedy jest za progiem, reguła nie zadziała, dopóki wartość nie wróci za histerezę i nie przekroczy progu ponownie. Restart bramki niczego nie przełącza.
- **Czas trwania („przez ile minut”).** Puste pole albo 0 oznacza „od razu”. Z czasem 1-240 min reguła zadziała dopiero, gdy wartość jest za progiem nieprzerwanie przez ten czas. Jeden odczyt po drugiej stronie progu zeruje odliczanie (tu histereza nie obowiązuje). Lista reguł pokazuje, ile zostało do zadziałania.
- **Brak pomiaru.** Gdy urządzenie nie odpowiada albo nie przysłało jeszcze danej wielkości, reguła niczego nie wykonuje, a odliczanie czasu trwania jest zerowane: po powrocie pomiaru liczy się od nowa. Reguła, która już zadziałała, zostaje w tym stanie. Reguła bez czasu trwania zadziała po powrocie pomiaru, jeśli wartość jest wtedy za progiem, a przed przerwą nie była.
- **Warunek „tylko gdy”** działa jak w regułach czujników, ale jest sprawdzany w chwili, gdy reguła ma zadziałać (po upływie czasu trwania). Gdy jest wtedy niespełniony, akcja przepada; reguła zadziała przy następnym przejściu przez próg.
- Bramka sprawdza progi co sekundę. Liczy się ostatnia wartość zgłoszona przez urządzenie, a urządzenie zgłasza pomiary we własnym rytmie, więc krótki skok mocy między dwoma zgłoszeniami może zostać niezauważony.
- Gdy urządzenie docelowe jest niedostępne, bramka ponawia akcję co 5 s przez 2 minuty, jak w regułach czujników. Powrót wartości za histerezę anuluje czekającą akcję.
- Regułę można wyłączyć bez usuwania i wykonać na próbę przyciskiem „Wykonaj” (pomija próg, czas i warunek). Reguła, której kanał źródłowy, docelowy albo kanał warunku został odłączony, jest nieaktywna.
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
- Nowy kanał wirtualny dostaje kanał SUPLA na końcu listy i bramka się restartuje. Kanałów SUPLA nie da się usunąć: usunięty kanał wirtualny zostawia wolny kanał (offline), który przejmie następny dodany kanał wirtualny **tego samego rodzaju**, już bez restartu i w stanie początkowym (wyłączony). Wolny kanał po przełączniku nie nadaje się dla żarówki, bo typu kanału SUPLA nie wolno zmieniać.
- Usunięcie kanału wirtualnego kasuje akcje pilotów, reguły czujników, reguły progowe i powiadomienia, które go używały.
- Kanałów wirtualnych może być łącznie do 16 (wszystkie rodzaje razem). Każdy zajmuje jeden z 64 kanałów bramki.
- Zmianę stanu (włączono / wyłączono) można też zgłosić na telefon: [Powiadomienia](powiadomienia.md), reguła czujnika dwustanowego ze źródłem „kanał wirtualny”.
- **Cofnięcie firmware** do wersji sprzed świateł wirtualnych, gdy takie kanały już istnieją: starsza wersja nie zna ich rodzaju i zgłosi w ich miejscu zwykły przekaźnik bez urządzenia, czego serwer SUPLA nie przyjmie (konflikt typu kanału), więc bramka nie połączy się z SUPLA do czasu powrotu do nowszej wersji. Wpisy i zapisany stan zostają nietknięte.
