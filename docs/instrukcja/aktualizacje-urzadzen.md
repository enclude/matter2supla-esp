# Aktualizacje urządzeń Matter

Bramka może zlecić aktualizację firmware sparowanych urządzeń Matter: żarówek, gniazdek, czujników i pilotów. Plików nie pobiera sama. Robi to osobny moduł **ESP32-C5 albo ESP32-C6 z programem dostawcy aktualizacji** (dostawca OTA). Bramka paruje moduł, pokazuje dostępne wersje, wskazuje urządzeniu dostawcę i śledzi postęp.

Aktualizacja firmware samej bramki jest opisana w [Wydania i aktualizacje firmware](aktualizacje.md).

!!! warning "Stan: funkcja nowa, sprawdzona tylko częściowo"
    13.12.2026 pierwsze aktualizacje przeszły do końca: bramka testowa sparowała moduł dostawcy na płytce ESP32-C5, a dwie żarówki IKEA KAJPLATS E27 zaktualizowały się z 1.0.28 do 1.1.0 po kliknięciu w panelu. Sprawdzone są parowanie modułu, zapis uprawnień, zlecenie, postęp, kolejka, czekanie zlecenia na urządzenie offline, uznanie zniknięcia urządzenia w trakcie za próbę do ponowienia i potwierdzenie nowej wersji. Ponowienie, które samo doprowadza aktualizację do końca, nie było jeszcze obserwowane od początku do końca. **Program modułu nie był jeszcze uruchamiany na ESP32-C6** (tylko zbudowany), a urządzenia na baterii (np. piloty BILRESA) i wgrywanie modułu ze strony wgrywania nie były jeszcze sprawdzane, podobnie jak wysyłka powiadomienia Pushover o wyniku. Żarówki KAJPLATS w wersji 1.0.28 często przerywają pobieranie w trakcie (niżej, „Gdy coś nie działa”). Szczegóły: [Plan: OTA urządzeń przez C6](../dla-programistow/ota-urzadzen.md#pierwsza-aktualizacja-na-sprzęcie).

## Co jest potrzebne

- Bramka z firmware z wydania następnego po 0.1.28 albo nowszego.
- Dodatkowa płytka, jedna z:
    - **ESP32-C5** z flash co najmniej 8 MB (plik aktualizacji do 3392 KB), najlepiej z PSRAM. Jedyny wariant sprawdzony na sprzęcie: płytka ESP32-C5 rev 1.0 z 16 MB flash, 8 MB PSRAM i mostkiem USB-UART CH340. Konsola z poleceniami na UART0 (TX = GPIO11, RX = GPIO12), przycisk BOOT na GPIO28. Innych płytek C5 nie sprawdzaliśmy.
    - **ESP32-C6** (tylko zbudowany, na płytce jeszcze nieuruchomiony): ESP32-C6-DevKitC-1 N8 (8 MB flash, plik do 3392 KB) albo Seeed Studio XIAO ESP32-C6 (4 MB flash, plik do 1600 KB).

    To nie jest płytka radia Thread bramki: program dostawcy wgrany na radio zastąpi radio Thread.
- Wi-Fi: moduł łączy się z tą samą siecią Wi-Fi co bramka (bramka przekazuje mu dane sieci przy parowaniu). Bramka podłączona przez Ethernet bez Wi-Fi nie sparuje dostawcy.
- Dostęp modułu do internetu: pobiera pliki z serwerów producentów.
- Urządzenie z klastrem **OTA Requestor**. Mają go m.in. żarówki KAJPLATS i piloty BILRESA (IKEA).
- Producent musi publikować pliki w rejestrze DCL (Distributed Compliance Ledger, prowadzi go CSA). IKEA publikuje, wielu producentów nie.

## Wgranie i parowanie modułu

![Strona wgrywania: sekcja modułu aktualizacji urządzeń](../img/wgrywanie-modul-aktualizacji.png)

1. Wgraj moduł ze [strony wgrywania](https://matter2supla-esp.zjawa.tech), sekcja „Moduł aktualizacji urządzeń”. Wybierz przycisk zgodny z płytką (ESP32-C5, C6 DevKitC albo XIAO C6).
2. Odczytaj kod parowania modułu. Moduł wypisuje go na konsoli co 30 s (zakładka Debug strony wgrywania, 115200 bodów), także poleceniem `otap code`. Kod jest losowy, 11 cyfr. Polecenia `otap ...` przyjmuje tylko port UART modułu (C6 DevKitC: gniazdo „UART”, C5: port mostka USB-UART); port USB (na XIAO jedyny) pokazuje sam dziennik, w tym kod parowania.
3. W panelu bramki otwórz **Aktualizacja** → **Aktualizacje urządzeń** (`/ota-urzadzenia`). Wpisz kod w polu „Kod parowania dostawcy” i kliknij **„Sparuj dostawcę”**. Moduł musi być blisko bramki (Bluetooth). Parowanie trwa do 2 minut. Bramka nie dostaje nowego kanału i nie restartuje się.
4. Po sparowaniu bramka sama zapisuje na module uprawnienia dla urządzeń (ACL). Na stronie widać stan dostawcy: online lub offline i stan uprawnień.

Z konsoli: `m2s pair <kod> otaprovider`.

Moduł ma testowy certyfikat urządzenia Matter, którego nie ma w rejestrze DCL. Zwykłe parowanie na stronie Urządzenia go odrzuci. Przy przycisku „Sparuj dostawcę” bramka przyjmuje taki certyfikat wyłącznie od urządzenia, które podaje się jako dostawca Matter2Supla (VID 0xFFF1, PID 0x8000). Inne urządzenie z testowym certyfikatem nadal nie przejdzie.

**„Odłącz dostawcę”** usuwa moduł z bramki: bramka zapomina jego numer i usuwa z modułu swoją sieć Matter. Moduł wraca wtedy do oczekiwania na parowanie. Gdy moduł był offline, przywróć jego ustawienia fabryczne ręcznie: przycisk BOOT przytrzymany 10 s.

## Lista urządzeń i dostępne wersje

![Panel: aktualizacje urządzeń](../img/panel-ota-urzadzenia.png)

Sekcja **„Urządzenia”** pokazuje sparowane urządzenia (kanały, grupy świateł, piloty) z obecną wersją firmware. Pod nazwą wersji jest jej numer (`SoftwareVersion`). Kolumna **„Dostępna”**:

| Napis | Znaczenie |
| --- | --- |
| wersja na zielono i rozmiar pliku | jest nowsza wersja z plikiem do pobrania; przycisk „Aktualizuj” |
| aktualna | w DCL nie ma nowszej wersji |
| producent nie udostępnia pliku w DCL | rejestr zna nowszą wersję, ale bez pliku (puste `otaUrl`) albo nie dla obecnej wersji urządzenia |
| producent nie publikuje modelu w DCL | rejestr nie zna modelu (HTTP 404) |
| bez aktualizacji przez Matter (brak OTA Requestor) | urządzenia nie da się aktualizować tą drogą |
| urządzenie jeszcze nie odpowiedziało | bramka nie odczytała jeszcze wersji i listy klastrów (po starcie bramki albo po aktualizacji jej firmware, do pierwszego połączenia z urządzeniem) |
| nie sprawdzano | rejestru DCL jeszcze nie sprawdzano |
| błąd zapytania do DCL | brak połączenia z rejestrem; spróbuj później |

Bramka sprawdza rejestr DCL tylko wtedy, gdy ma sparowany moduł dostawcy: zaraz po jego sparowaniu, potem raz na dobę razem ze sprawdzaniem nowej wersji własnego firmware (po restarcie pierwszy raz ok. 10 min po starcie) i po kliknięciu **„Sprawdź dostępne wersje”**. Bez modułu strona `/ota-urzadzenia` pokazuje tylko opis i formularz parowania (bez listy urządzeń i przycisków), a bramka nie wysyła do DCL żadnych zapytań. Wysyła tylko publiczne numery producenta i modelu (VID i PID), np. `https://on.dcl.csa-iot.org/dcl/model/versions/4476/36874`. Wynik jest tylko w pamięci RAM.

Rozmiar pliku jest ważny dla płytki XIAO: plik większy niż 1600 KB nie zmieści się w jej pamięci. Bramka nie wie, jaką płytkę ma dostawca. Za duży plik dostawca odrzuci przed pobraniem, a powód wypisze na swojej konsoli (`otap status`).

## Aktualizacja

1. Kliknij **„Aktualizuj”** przy urządzeniu. Przycisk jest też przy urządzeniach z napisem „nie sprawdzano”, „błąd zapytania do DCL” i „producent nie udostępnia pliku w DCL”: wtedy dostawca sam zapyta rejestr i, jeśli pliku nie ma, odpowie urządzeniu, że aktualizacji nie ma.
2. Bramka sprawdza, czy dostawca jest sparowany, online i ma zapisane uprawnienia oraz czy urządzenie ma klaster OTA Requestor. Jeśli coś się nie zgadza, strona mówi wprost, czego brakuje.
3. Urządzenie zasilane z sieci dostaje od razu wskazanie dostawcy (polecenie `AnnounceOTAProvider`). Pyta go o aktualizację, pobiera plik, wgrywa go i uruchamia się ponownie.
4. Urządzenie na baterii, które śpi długo (np. pilot BILRESA): strona prosi o **naciśnięcie przycisku na urządzeniu** (pilot: dowolny przycisk albo obrót pokrętła). Bramka czeka do 15 minut. Po naciśnięciu prosi urządzenie, żeby nie zasypiało, i wskazuje mu dostawcę. W czasie pobierania co 15 s ponawia prośbę o pozostanie aktywnym.
5. Sekcja **„Bieżąca aktualizacja”** pokazuje stan urządzenia (zapytanie do dostawcy, pobieranie, wgrywanie), postęp w procentach i opis. Strona odświeża się co 5 s.
6. Aktualizacja jest udana dopiero wtedy, gdy bramka odczyta z urządzenia nową wersję. Wynik trafia do sekcji **„Ostatnie aktualizacje”** (tylko do restartu bramki) i do dziennika.

Zasady:

- Naraz trwa jedna aktualizacja. Kolejne czekają w kolejce (do 8).
- **Ponawianie.** Gdy próba nie uda się z przyczyny przejściowej (pobieranie przerwane albo zatrzymane, urządzenie zrestartowało się w trakcie, zniknęło z sieci na ponad 5 minut, nie zapytało dostawcy w ciągu 10 minut), bramka sama ponawia aktualizację, łącznie najwyżej 5 prób na jedno zlecenie. Ponowienie trafia na koniec kolejki i rusza najwcześniej minutę po porażce, więc inne zlecenia nie czekają. Strona pokazuje „Próba N z 5” i powód porażki poprzedniej próby, a „Ostatnie aktualizacje” jeden wpis na zlecenie z liczbą prób. Powiadomienie Pushover przychodzi tylko o wyniku końcowym.
- Bez ponawiania kończą się: brak nowszej wersji albo pliku w DCL, odpowiedź dostawcy „brak aktualizacji”, brak dostawcy lub jego uprawnień, odrzucenie polecenia przez urządzenie, brak naciśnięcia przycisku na urządzeniu na baterii, brak potwierdzenia nowej wersji po wgraniu, limit 60 minut jednej próby, „Przerwij i wyczyść kolejkę”.
- **Urządzenie offline.** Zlecenie dla urządzenia, które bramka widzi jako offline, czeka w kolejce, aż urządzenie wróci (najwyżej 30 minut), i nie zużywa przy tym próby; to samo, gdy urządzenie offline nie odebrało wskazania dostawcy. Inne zlecenia w tym czasie idą normalnie. Całe zlecenie ze wszystkimi próbami ma limit 4 godzin. Kolejka i zaplanowane ponowienia są tylko w pamięci: restart bramki je kasuje (zlecenie trzeba wtedy dodać od nowa).
- Limit jednej próby to 60 minut. Urządzenie na baterii pobiera plik przez Thread wolno: pilot BILRESA (ok. 840 KB) może potrzebować kilkunastu minut albo więcej. Przerwana łączność zaczyna pobieranie od zera.
- **„Przerwij i wyczyść kolejkę”** kończy śledzenie w bramce. Urządzenie, które już pobiera plik, może dokończyć aktualizację samo.
- Gdy dostawca nie odpowiada na zapytanie urządzenia od razu (sprawdza DCL albo pobiera plik z serwera producenta), urządzenie pyta ponownie po ok. 2 minutach.
- Gdy urządzenie przerwie próbę, ale samo spróbuje ponownie (np. po restarcie modułu dostawcy), bramka czeka na to 2 minuty i śledzi dalej. Strona pokazuje wtedy „bramka czeka 2 minuty, czy zacznie ponownie samo”.
- Żarówka KAJPLATS E27 (plik 1.1.0, ok. 734 KB) pobierała plik ok. 5 minut; cała aktualizacja z restartem żarówki trwała ok. 6,5 minuty.
- Przy urządzeniu na baterii strona ostrzega, gdy bateria ma 30% lub mniej. Przy pilotach BILRESA słabe baterie przerywały pobieranie. Pomagały świeże baterie alkaliczne, pilot blisko routera Thread i wyjęcie baterii na 30 s po nieudanej próbie.
- Bramka nie wpisuje dostawcy do ustawień urządzeń na stałe (`DefaultOTAProviders`). Urządzenia nie aktualizują się więc same, tylko po kliknięciu.

Powiadomienie Pushover o wyniku aktualizacji przychodzi przy zdarzeniu „dostępna nowa wersja firmware bramki, wynik aktualizacji urządzenia” ([Powiadomienia](powiadomienia.md)).

## Gdy coś nie działa

| Komunikat | Co zrobić |
| --- | --- |
| Brak dostawcy OTA | sparuj moduł (wyżej) |
| Dostawca OTA jest offline | sprawdź zasilanie modułu i zasięg Wi-Fi; bramka łączy się z nim co 30 s |
| Dostawca nie ma zapisanych uprawnień dla urządzeń (ACL) | bramka ponawia zapis co 10 min (do 5 razy); jeśli nie pomaga, odłącz dostawcę, przywróć ustawienia fabryczne modułu i sparuj go ponownie |
| Węzeł nie ma klastra OTA Requestor | urządzenia nie da się aktualizować przez Matter |
| Urządzenie nie odebrało wskazania dostawcy | urządzenie jest offline; sprawdź je na stronie Urządzenia |
| Urządzenie nie zapytało dostawcy w ciągu 10 minut | urządzenie nie łączy się z dostawcą; urządzenia Thread łączą się z nim przez router graniczny bramki |
| Dostawca nie dał urządzeniu pliku | w DCL nie ma nowszej wersji dla tego urządzenia, plik jest za duży dla płytki dostawcy albo pobieranie się nie udało; szczegóły na konsoli dostawcy (`otap status`) |
| Urządzenie przerwało aktualizację: błąd pobierania | bramka sama ponawia (do 5 prób); gdy wszystkie się nie udadzą: słaby zasięg albo bateria, spróbuj później. Żarówki KAJPLATS 1.0.28 często przestają pobierać w połowie pliku i po ok. 6 minutach zgłaszają ten błąd; kolejna próba zaczyna od zera |
| Pobieranie przerwane: urządzenie uruchomiło się ponownie albo straciło łączność | bramka sama ponawia (do 5 prób); dostawca ma już plik. Żarówka, która po przerwanej aktualizacji zniknęła z sieci (offline na stronie Urządzenia), wraca po wyłączeniu i włączeniu zasilania |

Konsola bramki: `m2s ota list`, `m2s ota check`, `m2s ota start <węzeł>`, `m2s ota status`, `m2s ota stop`, `m2s ota forget` ([Konsola szeregowa](../informacje/konsola.md)). Stan dostawcy, wynik DCL i ostatnie aktualizacje są też w [danych diagnostycznych](../informacje/dane-diagnostyczne.md).
