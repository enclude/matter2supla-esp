# Obudowa na kanapkę XIAO (druk 3D)

Obudowa na [kanapkę XIAO ESP32-S3 + XIAO ESP32-C6](../../docs/pierwsze-kroki/xiao.md#kanapka): podstawa z gniazdem antenowym RP-SMA i otworem na wtyk USB-C oraz pokrywa na trzy wkręty. Model jest parametryczny (OpenSCAD), plik [`obudowa-xiao.scad`](obudowa-xiao.scad).

> **Stan: poprawione gniazdo płytki niesprawdzone wydrukiem.** Pierwsza wersja (13.12.2026) była wydrukowana i przymierzona: kanapka nie mieściła się między ścianką z otworem USB a ogranicznikiem z tyłu (opis w sekcji [Gniazdo płytki](#gniazdo-płytki)). Gniazdo jest poprawione, a wymiary sprawdzone obliczeniowo (makiety płytek nie przecinają podstawy ani pokrywy), ale poprawionej wersji nikt jeszcze nie drukował. Wysokość kanapki i występ gniazda USB są przyjęte, nie zmierzone; przed drukiem zmierz swoją kanapkę i wpisz wymiary w parametry.

![Podgląd złożenia z makietami płytek](img/zlozenie.png)

![Wariant z dwoma gniazdami RP-SMA](img/dwa-gniazda.png)

## Warianty

| | Antena radia Thread (XIAO C6) | Antena Wi-Fi bramki (XIAO S3) |
| --- | --- | --- |
| domyślny (`druga_antena = false`) | gniazdo RP-SMA w tylnej ściance | antena foliowa z zestawu, naklejona na wewnętrzną stronę bocznej ścianki (pole zaznaczone płytkim wgłębieniem) |
| `druga_antena = true` | gniazdo RP-SMA w tylnej ściance | drugie gniazdo RP-SMA w tylnej ściance, 26 mm od pierwszego |

Oba warianty mają te same wymiary zewnętrzne: 56,1 x 42 x 25,4 mm przy ustawieniach domyślnych (pierwsza wersja miała 54,3 mm długości). Gniazdo Thread jest przy ściance przeciwnej do anteny foliowej, żeby anteny były od siebie jak najdalej.

Radio z anteną w gnieździe RP-SMA wymaga wybrania anteny zewnętrznej: obraz radia z anteną zewnętrzną albo wybór w panelu bramki ([Płytki i anteny](../../docs/pierwsze-kroki/xiao.md#płytki-i-anteny)).

## Co zmierzyć przed drukiem

| Parametr | Domyślnie | Co to jest |
| --- | --- | --- |
| `wys_kanapki` | 15 | wysokość od spodu dolnej płytki do końców pinów nad górną płytką; od niej zależy długość docisków w pokrywie |
| `usb_wystep` | 1,5 | o ile metalowe gniazdo USB-C wystaje przed krawędź laminatu; o tyle płytki są odsunięte od przedniej ścianki |
| `odstep_plytek` | 12,2 | odległość między górnymi powierzchniami obu płytek; od niej zależy, czy gniazdo USB górnej płytki mieści się pod pokrywą (wycięcie w wardze pokrywy) |
| `zapas_pod` | 4 | miejsce pod dolną płytką na luty i końcówki pinów; płytka leży na podporze między rzędami pinów |
| `usb_plytka` | `dolna` | do której płytki wchodzi kabel (bramka); dla `gorna` podaj też `odstep_plytek` |
| `usb_wtyk_d` | 11 | średnica obudowy wtyku USB-C; otwór jest większy o luz, więc wtyk wchodzi w ściankę |
| `fpc_dl`, `fpc_szer` | 40, 20 | pole pod antenę foliową, z zapasem: antena z zestawu XIAO S3 ma 38 x 17 mm (zmierzone) |
| `rpsma_d` | 6,6 | otwór na gwint gniazda RP-SMA (gwint 1/4"-36, czyli 6,35 mm) |
| `rpsma_splaszczenie` | 0 | dla gniazda ze spłaszczonym gwintem: wymiar od spłaszczenia do przeciwnej strony (zwykle ok. 6,1); 0 = otwór okrągły |
| `miejsce_za` | 29 | miejsce za płytkami na korpusy gniazd i przewody antenowe |

Pozostałe parametry (grubości ścianek, luz pasowania, wkręty, wentylacja, napisy) są opisane w pliku i widoczne w oknie Customizer. Gdy parametry się wykluczają (np. otwór USB wychodzi poza dno), OpenSCAD zgłasza błąd z opisem.

## Gniazdo płytki

XIAO ESP32-S3, ESP32-C6 i ESP32-C5 mają według kart Seeed ten sam laminat 21 x 17,8 mm, a metalowe gniazdo USB-C (ok. 9 x 3,2 mm) wystaje przed jego krawędź o ok. 1,5 mm. W kanapce obie płytki leżą tak samo, więc przed przednią ścianką stoją dwa gniazda USB, a otwór jest tylko na jedno.

**Błąd pierwszej wersji.** Laminat dolnej płytki stał przy samej ściance, a ogranicznik był 21,3 mm od niej (21 mm laminatu i 0,3 mm luzu). Gniazdo dolnej płytki wchodziło w otwór, ale gniazdo górnej trafiało w pełną ściankę nad otworem (i w wargę pokrywy), więc kanapka cofała się o występ gniazda i potrzebowała ok. 22,5 mm. Do tego luz 0,3 mm na całą długość zjada zwykła tolerancja druku FDM.

**Teraz** obie płytki są odsunięte od ścianki o występ gniazda i luz, a ogranicznik stoi za laminatem z tym samym luzem:

| | Pierwsza wersja | Teraz |
| --- | --- | --- |
| ścianka - przednia krawędź laminatu | 0 (gniazdo w otworze) | 1,8 mm (`usb_wystep` + `luz_plytki`), gniazdo 0,3 mm od ścianki |
| ścianka - ogranicznik | 21,3 mm | 23,1 mm (`usb_wystep` + 21 + 2 x `luz_plytki`) |
| luz laminatu z tyłu | 0,3 mm, a po cofnięciu przez gniazdo brak | 0,3 mm |
| prowadnice boczne (rozstaw) | 18,4 mm | 18,4 mm (17,8 + 2 x `luz_plytki`) |
| warga pokrywy przy gnieździe górnej płytki | koliduje | wycięcie 11 mm |

Wtyk kabla wchodzi teraz w otwór głębiej: ścianka 2 mm plus 0,3 mm do gniazda. Kabel z obudową wtyku szerszą niż otwór (11,6 mm) nie dojdzie do gniazda.

| Parametr | Domyślnie | Co to jest |
| --- | --- | --- |
| `luz_plytki` | 0,3 | luz montażowy płytki z przodu, z tyłu i z każdego boku; przy ciasnym druku zwiększ do 0,4-0,5 |
| `docisk_luz` | 0,3 | luz docisków pokrywy nad końcami pinów; 0 = dotykają; z podkładką z pianki ustaw grubość podkładki minus ściśnięcie (pianka 1 mm: 0,5) |

Długość gniazda sprawdzisz suwmiarką po wydruku: od wewnętrznej strony przedniej ścianki do ogranicznika powinno być 23,1 mm, a kanapka powinna mieć ok. 0,6 mm luzu wzdłuż (gniazdo USB 0,3 mm od ścianki, laminat 0,3 mm od ogranicznika).

### Docisk płytki mostkiem na śrubach

Rozważony i niedodany. Pomysł: osobny płaskownik przykręcany dwoma wkrętami do słupków po bokach płytki, jak odciążka przewodu we wtyczce. W tej obudowie to nie pasuje:

- Dolnej płytki (bramki) nie da się docisnąć od góry, bo 12 mm nad nią leży górna płytka. Mostek dociskałby górną płytkę albo końce pinów, czyli robiłby to samo co dociski pokrywy.
- Między końcami pinów a spodem pokrywy są 2 mm, a gniazdo USB górnej płytki sięga 0,4 mm pod pokrywę. Mostek o rozpiętości ok. 26 mm (płytka i dwa słupki) miałby tam najwyżej 1,5 mm grubości i uginałby się, zamiast dociskać.
- Słupki po bokach płytki (po ok. 8 mm wolnego miejsca między prowadnicą a ścianką) musiałyby mieć ok. 19 mm wysokości. Z jednej strony stałyby przed polem anteny foliowej (wkręty to metal tuż przy antenie), z drugiej przy przewodzie do gniazda RP-SMA. Górą przechodzą przewody u.FL.

Zamiast tego pokrywa ma dwa dociski nad rzędami pinów, a ich luz ustawia `docisk_luz`. Gdy kanapka ma się nie ruszać nawet o luz, podklej na dociski piankę (np. taśmę EVA) 1 mm i ustaw `docisk_luz = 0.5`: pokrywa dociśnie kanapkę przez listwy pinów, pianka ściśnie się o ok. 0,5 mm i zniesie różnice wysokości. Prostsza droga bez przeliczania modelu: kawałek pianki wciśnięty między górną płytkę a pokrywę obok gniazda u.FL.

## Druk i montaż

![Części ułożone do druku](img/druk.png)

- Gotowe pliki dla ustawień domyślnych są w [`stl/`](stl/): podstawa i pokrywa dla każdego wariantu (pokrywy różnią się tylko napisem). Własne wymiary: zmień parametry w OpenSCAD i wyeksportuj `czesc = "podstawa"` oraz `czesc = "pokrywa"`, albo uruchom `./export.sh -D wys_kanapki=9` (parametry po `-D`).
- Podstawa drukuje się dnem do stołu, pokrywa wierzchem do stołu. Podpory nie są potrzebne; otwory w ściankach (USB 11,6 mm, RP-SMA 6,6 mm) drukują się jako mostki.
- Wkręty: 3 szt. M3 x 8-10 z łbem stożkowym albo wkręty do plastiku 3 mm; wkręcają się w otwory 2,5 mm w słupkach.

![Rysunek złożeniowy](img/rysunek-zlozeniowy.png)

- Kolejność: gniazda RP-SMA przykręć do tylnej ścianki, antenę foliową naklej w zaznaczonym polu, przewody wepnij w gniazda u.FL płytek, kanapkę włóż skosem (gniazdami USB do przedniej ścianki, potem tył w dół za ogranicznik), przykręć pokrywę. Dociski pokrywy mają 0,3 mm luzu nad pinami (`docisk_luz`): nie ściskają płytek, tylko nie pozwalają im wyjść z gniazda.

## Klucz do nakrętki RP-SMA od wewnątrz

![Klucz na nakrętce w obudowie, w położeniu środkowym i skrajnych (+-18°)](img/klucz-rpsma.png)

Od wewnątrz oś gniazda jest 6 mm od bocznej ścianki, a nakrętka 8 mm sięga narożnikiem 4,6 mm od osi. Zwykły klucz płaski się tam nie zmieści (na szczękę od strony ścianki zostaje ok. 1,4 mm), więc klucz w [`klucz-rpsma.scad`](klucz-rpsma.scad) (gotowy plik: [`stl/klucz-rpsma.stl`](stl/klucz-rpsma.stl)) jest zrobiony inaczej:

- **Głowa to pierścień 12-kątny ze szczeliną od strony ścianki.** Nie wsuwa się go z boku, tylko zakłada przez szczelinę na przewód antenowy i nasuwa wzdłuż gniazda na nakrętkę. 12 kątów chwyta nakrętkę co 30°.
- **Zarys jest przycięty pod obrót o +-18°** (36°, czyli więcej niż potrzebne 30°): w całym zakresie klucz ma co najmniej 0,3 mm od bocznej ścianki, dna i słupka wkrętu.
- **Trzonek** jest wąski (6 mm) tam, gdzie przechodzi między górną krawędzią ścianki a słupkiem, i odchylony o 7° w stronę środka obudowy.

Użycie, przy zdjętej pokrywie:

1. Nakrętkę nakręć palcami do oporu.
2. Załóż klucz przez szczelinę na przewód, szczeliną w stronę bocznej ścianki i trzonkiem do góry. Nasuń go wzdłuż gniazda na nakrętkę, aż oprze się o tylną ściankę.
3. Obróć klucz o ok. 30°, zsuń go z nakrętki, obróć z powrotem i nasuń ponownie. Powtarzaj do dokręcenia. Gniazdo z płaskim gwintem w otworze ze spłaszczeniem (`rpsma_splaszczenie`) nie obraca się. Okrągłe przytrzymaj od zewnątrz za nakrętkę zewnętrzną.

Najłatwiej dokręcić nakrętkę przed włożeniem kanapki, zanim wtyk u.FL trafi do płytki. Wtedy klucz zakłada się od końca przewodu. Drugie gniazdo (`druga_antena = true`) jest przy przeciwnej ściance: ten sam klucz, tylko odwrócony na drugą stronę.

Druk: na płasko, bez podpór, 5 mm grubości. Gniazdo klucza ma od strony stołu fazkę 0,4 mm na „stopę słonia” pierwszej warstwy. Wypełnienie co najmniej 50% albo 4 obwody. Klucz jest z plastiku: wystarcza do dokręcenia nakrętki, ale nie do zrywania zapieczonej.

| Parametr | Domyślnie | Co to jest |
| --- | --- | --- |
| `klucz`, `luz` | 8; 0,15 | nakrętka pod klucz i luz na stronę; zmierz suwmiarką, bywają też 7,9 mm (5/16") |
| `os_scianka`, `os_dno`, `os_slupek`, `os_krawedz` | 6; 9,5; 9,5; 11,5 | odległości od osi gniazda do bocznej ścianki, dna, słupka wkrętu i górnej krawędzi podstawy (z ustawień domyślnych obudowy; po zmianie obudowy przelicz wg wzorów w pliku) |
| `wahniecie` | 18 | obrót w każdą stronę bez zawadzania, co najmniej 15 |
| `grubosc` | 5 | grubość klucza; nakrętka ma ok. 2 mm, reszta obejmuje gwint za nią |

Stan: model wygenerowany i sprawdzony obliczeniowo (zarys obracany o +-18° nie dotyka ścianki, dna ani słupka; nakrętka 8 mm wchodzi w gniazdo w obu położeniach co 30°). Klucz nie był jeszcze drukowany ani przymierzany.
