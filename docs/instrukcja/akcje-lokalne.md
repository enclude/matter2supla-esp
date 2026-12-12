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

Celem akcji „włącz”, „wyłącz” i „przełącz” może być też [przełącznik wirtualny](#przełączniki-wirtualne).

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

Na tej samej stronie `/akcje`, w sekcji „Czujniki i przełączniki wirtualne”, zmianie stanu czujnika zalania, ruchu albo otwarcia (oraz [przełącznika wirtualnego](#przełączniki-wirtualne)) można przypisać kanał i akcję (te same akcje co dla pilotów), np. „wykryto wodę -> wyłącz gniazdko”. Sprawdzone częściowo na czujniku zalania KLIPPBOK: bramka wykrywa zmianę stanu i uruchamia regułę, a akcja wykonana przyciskiem „Wykonaj” działa; czujniki ruchu i otwarcia **niesprawdzone na sprzęcie**.

| Czujnik | Zdarzenia |
| --- | --- |
| zalania | wykryto wodę, woda ustąpiła |
| ruchu | wykryto ruch, ruch ustał |
| otwarcia | otwarto, zamknięto |
| przełącznik wirtualny | włączono, wyłączono |

- Reguła działa w chwili, gdy czujnik zgłosi zmianę stanu. Pierwszy stan po starcie bramki (także odtworzony z pamięci) jest tylko punktem odniesienia: restart bramki niczego nie przełącza. Jeśli stan zmienił się, gdy bramka była wyłączona, akcja wykona się po pierwszym zgłoszeniu czujnika.
- Jeden czujnik może mieć wiele reguł (np. zalanie: wyłącz gniazdko i włącz światło). Reguł może być do 32.
- Regułę można wyłączyć bez usuwania i wykonać na próbę przyciskiem „Wykonaj”. Reguła, której czujnik albo kanał docelowy został odłączony, jest nieaktywna.
- Akcje krokowe (jaśniej, ciemniej, zmiana bieli) wykonują jeden krok 10 %.
- Jeśli urządzenie docelowe jest w tej chwili niedostępne (np. przez pierwsze 70-100 s po restarcie bramki), bramka ponawia akcję co 5 s przez 2 minuty. Kolejna zmiana stanu tego samego czujnika anuluje czekające akcje. Piloty nie mają ponawiania: spóźnione wykonanie naciśnięcia byłoby zaskoczeniem.
- Reguły działają bez internetu i wykonują tylko akcje na kanałach. Powiadomienie na telefon (także o progu pomiaru oraz o urządzeniu niedostępnym) wysyła osobna funkcja: [Powiadomienia (Pushover)](powiadomienia.md). Akcje wyzwalane progiem pomiaru, także z czasem trwania, opisuje rozdział [Akcje z progów pomiarów](#akcje-z-progów-pomiarów).
- **Warunek.** Nowa reguła może mieć warunek „tylko gdy”: wskazany czujnik albo przełącznik wirtualny musi być w wybranym stanie w chwili zdarzenia, np. „wykryto ruch -> włącz światło, tylko gdy tryb nocny: włączony”. Kanał warunku musi być inny niż źródło i cel. Gdy kanał warunku nie ma jeszcze danych (czujnik tuż po starcie bramki), warunek jest niespełniony. Przycisk „Wykonaj” pomija warunek. Akcje pilotów warunków nie mają.

## Akcje z progów pomiarów

Na stronie `/akcje`, w sekcji „Progi pomiarów”, pomiarowi kanału można przypisać próg, kanał docelowy i akcję: gdy wartość przejdzie powyżej albo poniżej progu, bramka wykonuje akcję. Przykłady: „moc powyżej 2000 W -> wyłącz gniazdko”, „moc poniżej 5 W przez 3 min -> włącz przełącznik wirtualny »pranie skończone«”, „wilgotność powyżej 70 % -> włącz wentylator”.

!!! warning "Stan sprawdzenia"
    Funkcja jest nowa. **Niesprawdzone na sprzęcie:** cała funkcja (formularz i lista na stronie `/akcje`, wykrywanie przejścia przez próg, czas trwania, histereza, warunek, ponawianie, polecenia konsoli). Sprawdzono tylko, że firmware się buduje.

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

## Przełączniki wirtualne

Przełącznik wirtualny to kanał-przekaźnik bez urządzenia: w SUPLA wygląda jak zwykły przekaźnik, ale niczego fizycznie nie przełącza. Służy jako tryb albo flaga (np. „tryb nocny”, „urlop”). Sprawdzone na bramce (2026-12-12) z panelu: dodanie, przełączanie, reguła z warunkiem spełnionym i niespełnionym, stan po restarcie. **Niesprawdzone:** sterowanie z aplikacji SUPLA, z pilota i z czujnika, usuwanie i ponowne użycie wolnego kanału.

Dodaje się go w zakładce „Zaawansowane”, w sekcji „Przełączniki wirtualne” (nazwa, „Dodaj przełącznik”). Tam też jest przycisk „Przełącz” do prób i „Usuń”.

| Do czego | Jak |
| --- | --- |
| tryb jako warunek reguły | reguła czujnika z warunkiem „tylko gdy przełącznik: włączony”; tryb włącza aplikacja, harmonogram albo scena SUPLA, pilot albo inna reguła |
| kafelek w aplikacji uruchamia akcję lokalną | reguła ze źródłem „przełącznik: włączono” albo „wyłączono”, np. włączono -> grupa świateł: biel następna |
| pilot albo czujnik daje sygnał do SUPLA | gest pilota albo reguła czujnika z celem „przełącznik” i akcją włącz, wyłącz albo przełącz; zmianę stanu widzi serwer SUPLA |

- Stan ustawia SUPLA (aplikacja, harmonogram, scena, także „włącz na czas”), akcja pilota, reguła czujnika albo przycisk „Przełącz” w panelu. Stan przetrwa restart bramki i jest zapisywany 2 s po ostatniej zmianie.
- Restart bramki nie uruchamia reguł: stan odtworzony po starcie jest tylko punktem odniesienia.
- Przełącznik wirtualny nie może sterować innym przełącznikiem wirtualnym, więc reguły nie mogą się zapętlić.
- Nowy przełącznik dostaje kanał SUPLA na końcu listy i bramka się restartuje. Kanałów SUPLA nie da się usunąć: usunięty przełącznik zostawia wolny kanał (offline), który przejmie następny dodany przełącznik, już bez restartu i w stanie „wyłączony”.
- Usunięcie przełącznika kasuje akcje pilotów, reguły czujników, reguły progowe i powiadomienia, które go używały.
- Przełączników może być do 16. Każdy zajmuje jeden z 64 kanałów bramki.
- Zmianę stanu przełącznika można też zgłosić na telefon: [Powiadomienia](powiadomienia.md), reguła czujnika dwustanowego ze źródłem „przełącznik wirtualny”.
