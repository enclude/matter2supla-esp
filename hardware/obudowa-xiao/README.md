# Obudowa na kanapkę XIAO (druk 3D)

Obudowa na [kanapkę XIAO ESP32-S3 + XIAO ESP32-C6](../../docs/pierwsze-kroki/xiao.md#kanapka): podstawa z gniazdem antenowym RP-SMA i otworem na wtyk USB-C oraz pokrywa na trzy wkręty. Model jest parametryczny (OpenSCAD), plik [`obudowa-xiao.scad`](obudowa-xiao.scad).

> **Stan: projekt niewydrukowany i niesprawdzony na sprzęcie.** Model renderuje się jako zamknięte bryły w obu wariantach, ale nikt go jeszcze nie drukował ani nie przymierzał do płytek. Wysokość kanapki jest przyjęta, nie zmierzona; przed drukiem zmierz swoją i wpisz ją w parametry.

![Podgląd złożenia z makietami płytek](img/zlozenie.png)

![Wariant z dwoma gniazdami RP-SMA](img/dwa-gniazda.png)

## Warianty

| | Antena radia Thread (XIAO C6) | Antena Wi-Fi bramki (XIAO S3) |
| --- | --- | --- |
| domyślny (`druga_antena = false`) | gniazdo RP-SMA w tylnej ściance | antena foliowa z zestawu, naklejona na wewnętrzną stronę bocznej ścianki (pole zaznaczone płytkim wgłębieniem) |
| `druga_antena = true` | gniazdo RP-SMA w tylnej ściance | drugie gniazdo RP-SMA w tylnej ściance, 26 mm od pierwszego |

Oba warianty mają te same wymiary zewnętrzne: 54,3 x 42 x 25,4 mm przy ustawieniach domyślnych. Gniazdo Thread jest przy ściance przeciwnej do anteny foliowej, żeby anteny były od siebie jak najdalej.

Radio z anteną w gnieździe RP-SMA wymaga wybrania anteny zewnętrznej: obraz radia z anteną zewnętrzną albo wybór w panelu bramki ([Płytki i anteny](../../docs/pierwsze-kroki/xiao.md#płytki-i-anteny)).

## Co zmierzyć przed drukiem

| Parametr | Domyślnie | Co to jest |
| --- | --- | --- |
| `wys_kanapki` | 15 | wysokość od spodu dolnej płytki do końców pinów nad górną płytką; od niej zależy długość docisków w pokrywie |
| `zapas_pod` | 4 | miejsce pod dolną płytką na luty i końcówki pinów; płytka leży na podporze między rzędami pinów |
| `usb_plytka` | `dolna` | do której płytki wchodzi kabel (bramka); dla `gorna` podaj też `odstep_plytek` |
| `usb_wtyk_d` | 11 | średnica obudowy wtyku USB-C; otwór jest większy o luz, więc wtyk wchodzi w ściankę |
| `fpc_dl`, `fpc_szer` | 40, 20 | pole pod antenę foliową, z zapasem: antena z zestawu XIAO S3 ma 38 x 17 mm (zmierzone) |
| `rpsma_d` | 6,6 | otwór na gwint gniazda RP-SMA (gwint 1/4"-36, czyli 6,35 mm) |
| `rpsma_splaszczenie` | 0 | dla gniazda ze spłaszczonym gwintem: wymiar od spłaszczenia do przeciwnej strony (zwykle ok. 6,1); 0 = otwór okrągły |
| `miejsce_za` | 29 | miejsce za płytkami na korpusy gniazd i przewody antenowe |

Pozostałe parametry (grubości ścianek, luz pasowania, wkręty, wentylacja, napisy) są opisane w pliku i widoczne w oknie Customizer. Gdy parametry się wykluczają (np. otwór USB wychodzi poza dno), OpenSCAD zgłasza błąd z opisem.

## Druk i montaż

![Części ułożone do druku](img/druk.png)

- Gotowe pliki dla ustawień domyślnych są w [`stl/`](stl/): podstawa i pokrywa dla każdego wariantu (pokrywy różnią się tylko napisem). Własne wymiary: zmień parametry w OpenSCAD i wyeksportuj `czesc = "podstawa"` oraz `czesc = "pokrywa"`, albo uruchom `./export.sh -D wys_kanapki=9` (parametry po `-D`).
- Podstawa drukuje się dnem do stołu, pokrywa wierzchem do stołu. Podpory nie są potrzebne; otwory w ściankach (USB 11,6 mm, RP-SMA 6,6 mm) drukują się jako mostki.
- Wkręty: 3 szt. M3 x 8-10 z łbem stożkowym albo wkręty do plastiku 3 mm; wkręcają się w otwory 2,5 mm w słupkach.

![Rysunek złożeniowy](img/rysunek-zlozeniowy.png)

- Kolejność: gniazda RP-SMA przykręć do tylnej ścianki, antenę foliową naklej w zaznaczonym polu, przewody wepnij w gniazda u.FL płytek, kanapkę włóż skosem (gniazdo USB w otwór, potem tył w dół za ogranicznik), przykręć pokrywę. Dociski pokrywy mają 0,3 mm luzu nad pinami: nie ściskają płytek, tylko nie pozwalają im wyjść z gniazda.
