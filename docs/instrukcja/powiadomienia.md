# Powiadomienia (Pushover)

Bramka może wysłać powiadomienie na telefon przez usługę [Pushover](https://pushover.net). Powiadomienie wywołuje czujnik, gest pilota, przekroczenie progu pomiaru albo zdarzenie samej bramki. Ustawienia są na stronie `/powiadomienia` panelu.

- Powiadomienia **wymagają internetu**. Sterowanie lokalne (piloty, reguły czujników) działa bez niego i nie czeka na wysyłkę.
- Pushover to usługa zewnętrzna i płatna po okresie próbnym (jednorazowa opłata za aplikację na telefon). Bramka nie ma z nią nic wspólnego poza wysyłaniem wiadomości.
- Powiadomienia z aplikacji SUPLA działają niezależnie. Bramka dodaje to, czego w SUPLA nie ma: gesty pilotów i zdarzenia samej bramki.

!!! warning "Stan sprawdzenia"
    Funkcja jest nowa (wersje testowe 0.1.27). Dostarczenie powiadomienia na telefon **nie zostało jeszcze potwierdzone**; szczegóły w sekcji [Stan sprawdzenia](#stan-sprawdzenia) na końcu strony.

![Panel: powiadomienia](../img/panel-powiadomienia.png)

Na zrzucie bramka bez ustawionych kluczy konta Pushover.

## Konto Pushover

1. Załóż konto na <https://pushover.net> i zainstaluj aplikację Pushover na telefonie.
2. Po zalogowaniu na stronie Pushover widać **User Key** (klucz użytkownika, 30 znaków).
3. Utwórz aplikację: „Create an Application/API Token”. Nazwa dowolna, np. `Matter2Supla`. Po zapisaniu strona pokaże **API Token** (klucz aplikacji, 30 znaków).
4. W panelu bramki otwórz `/powiadomienia`. Wpisz klucz aplikacji i klucz użytkownika, kliknij „Zapisz dane konta”.
5. Kliknij „Wyślij wiadomość próbną”. Po kilku sekundach strona pokaże wynik, a telefon powiadomienie.
6. W sekcji „Ustawienia i zdarzenia bramki” zaznacz „Powiadomienia włączone” i kliknij „Zapisz ustawienia”.

Zamiast klucza użytkownika można wpisać klucz grupy Pushover: powiadomienie dostaną wszyscy członkowie grupy. Pole „nazwa urządzenia w Pushover” ogranicza powiadomienia do jednego telefonu; puste oznacza wszystkie.

Po zapisaniu panel pokazuje tylko cztery ostatnie znaki każdego klucza. Puste pole klucza przy kolejnym zapisie oznacza „bez zmiany”. „Usuń dane konta” kasuje klucze z bramki.

## Zdarzenia bramki

Włącza się je polami wyboru, bez reguł.

| Zdarzenie | Kiedy | Priorytet |
| --- | --- | --- |
| urządzenie niedostępne | urządzenie nie ma połączenia z bramką dłużej niż ustawiony czas (1-240 min, domyślnie 30) | zwykłe |
| urządzenie znów dostępne | wróciło urządzenie, o którym bramka wysłała „niedostępne” | ciche |
| słaba bateria | bateria czujnika albo pilota spadła do ustawionego progu (domyślnie 15 %) | zwykłe |
| restart bramki po awarii | bramka uruchomiła się po błędzie programu, zadziałaniu watchdoga albo spadku napięcia | zwykłe |
| nowa wersja firmware bramki, wynik aktualizacji urządzenia | bramka wykryła nowsze wydanie (sprawdza raz na dobę) albo skończyła się [aktualizacja urządzenia](aktualizacje-urzadzen.md) (udana lub nie) | ciche |

- Przez pierwsze 5 minut po starcie bramki „niedostępne” nie jest zgłaszane: urządzenia dopiero się łączą.
- Gdy kilka urządzeń przestaje odpowiadać w tym samym czasie, przychodzi jedna wiadomość z listą.
- Słaba bateria jest zgłaszana raz. Kolejne zgłoszenie tego samego urządzenia przyjdzie dopiero wtedy, gdy bateria wzrośnie o 10 punktów ponad próg (wymiana) i znów spadnie, albo po restarcie bramki.
- Nowa wersja jest zgłaszana raz na wersję, także po restarcie, i tylko od 9:00 do 21:00 czasu polskiego. Wydanie wykryte w nocy jest zgłaszane rano, po 9:00. Tych godzin nie da się zmienić. Wynik aktualizacji urządzenia jest zgłaszany raz, po jej zakończeniu.
- Zwykły restart (aktualizacja, zmiana ustawień, odłączenie zasilania) nie wysyła niczego.

## Reguły

Reguła łączy zdarzenie z powiadomieniem. Reguły są **niezależne od [akcji lokalnych](akcje-lokalne.md)**: ten sam czujnik może i wyłączyć gniazdko, i wysłać powiadomienie. Reguł może być do 24.

| Rodzaj | Zdarzenia |
| --- | --- |
| czujnik zalania, ruchu albo otwarcia | wykryto wodę / woda ustąpiła, wykryto ruch / ruch ustał, zamknięto / otwarto |
| gest pilota | każdy gest pilota BILRESA (np. „I krótko”, „Kanał 2: wciśnięcie”) |
| próg pomiaru | temperatura, wilgotność, CO2, pył PM2.5 albo moc czynna, napięcie, natężenie gniazdka z licznikiem energii: powyżej lub poniżej wpisanej wartości, opcjonalnie nieprzerwanie przez podaną liczbę minut |

Każda reguła ma priorytet i opcjonalny własny tekst. Bez własnego tekstu wiadomość zawiera nazwę kanału (albo pilota) i opis zdarzenia, np. „Łazienka: wykryto wodę”. Przy progu pomiaru do tekstu dochodzi zmierzona wartość.

Przy każdej regule są przyciski „Wyślij próbę” (wysyła tekst reguły z dopiskiem „próba”), „Wyłącz” / „Włącz” i „Usuń”.

### Priorytety

| Priorytet | Zachowanie w aplikacji Pushover |
| --- | --- |
| ciche | bez dźwięku i wibracji |
| zwykłe | dźwięk i wibracja według ustawień telefonu |
| ważne | omija ciche godziny ustawione w Pushover |
| alarmowe | powtarzane co minutę przez 30 minut albo do potwierdzenia w aplikacji |

### Jak działają reguły

- **Czujnik:** reguła działa w chwili zmiany stanu. Pierwszy stan po starcie bramki jest tylko punktem odniesienia i niczego nie wysyła.
- **Pilot:** powiadomienie idzie raz na gest. Obrót pokrętła to wiele zdarzeń, więc dla obrotu przyjdzie najwyżej jedno powiadomienie na minutę.
- **Próg:** powiadomienie idzie w chwili przejścia przez próg. Następne przyjdzie dopiero po powrocie wartości za próg z zapasem (histereza): 0,5 °C, 2 % wilgotności, 50 ppm CO2, 2 µg/m³ pyłu; moc czynna 5 % progu (co najmniej 1 W), napięcie 1 % progu (co najmniej 1 V), natężenie 5 % progu (co najmniej 0,05 A). Pierwszy pomiar po starcie bramki albo po włączeniu reguły jest punktem odniesienia: jeśli wartość już jest za progiem, powiadomienie nie przyjdzie. Bramka sprawdza progi co 5 sekund; gdy urządzenie nie odpowiada, reguła czeka.
- **Próg z czasem trwania:** pole „przez ile minut” (puste albo 0 = od razu, najwyżej 240). Powiadomienie przyjdzie dopiero, gdy wartość jest za progiem nieprzerwanie przez ten czas, np. „moc poniżej 5 W przez 3 min” jako koniec prania. Jeden odczyt po drugiej stronie progu zeruje odliczanie. Brak pomiaru (urządzenie niedostępne) też je zeruje: po powrocie pomiaru czas liczy się od nowa. Te same zasady mają [akcje z progów pomiarów](akcje-lokalne.md#akcje-z-progów-pomiarów), gdzie próg zamiast powiadomienia wykonuje akcję na kanale.
- Reguła, której kanał został odłączony albo pilot usunięty, jest nieaktywna.

## Ograniczenia i limity

- Ta sama reguła wysyła najwyżej jedno powiadomienie na minutę. Czujnik otwarcia, który zmienia stan kilka razy w ciągu minuty, zgłosi tylko pierwszą zmianę.
- Bramka wysyła najwyżej 240 powiadomień na godzinę. Po przekroczeniu limitu kolejne są pomijane, a następna wysłana wiadomość jest poprzedzona informacją, ile pominięto. Darmowe konto Pushover ma własny limit 10 000 wiadomości na miesiąc: przy stałym wysyłaniu 240 na godzinę wyczerpie się w niecałe dwie doby.
- Bramka sprawdza reguły powiadomień dla wszystkich kanałów, które zmieniły stan w jednym cyklu odczytu. W kolejce wysyłki czeka najwyżej 8 wiadomości. Gdy kolejka jest pełna, bramka pomija kolejną wiadomość i zapisuje ostrzeżenie w dzienniku.
- Bez internetu bramka czeka na sieć do 2 minut, potem próbuje wysłać trzy razy (odstępy 5 s i 30 s). Wiadomość, której nie udało się wysłać, przepada.
- W czasie aktualizacji firmware wysyłka czeka na jej koniec.
- Gdy Pushover odrzuci klucze (błędny klucz, skasowana aplikacja, wyczerpany miesięczny limit konta), bramka **wstrzymuje wysyłkę**. Wznawia ją po poprawieniu kluczy albo po udanej wiadomości próbnej. Powód jest na stronie `/powiadomienia`.
- Godzinę powiadomienia nadaje serwer Pushover w chwili odebrania. Wiadomość wysłana po ponowieniu ma więc godzinę późniejszą niż zdarzenie.

## Bezpieczeństwo kluczy

- Klucze są zapisane w pamięci bramki bez szyfrowania i trafiają do [kopii zapasowej](kopia-zapasowa.md) `.m2s`. Kopię trzymaj tak jak hasło.
- Kluczy nie ma w dzienniku (`/logi`) ani na stronie danych diagnostycznych (`/dev`, także w pliku `/dev/diag.txt` i liście tekstów do ukrycia `/dev/prywatne.json`). Strona `/powiadomienia` pokazuje tylko ich ostatnie 4 znaki; w całości bramka oddaje je wyłącznie w kopii zapasowej.
- Kto zna oba klucze, może wysyłać powiadomienia na Twój telefon, ale nie może ich czytać. Po wycieku wygeneruj nowy klucz aplikacji na stronie Pushover.

## Konsola

`m2s push` pokazuje stan (bez kluczy), `m2s push test` wysyła wiadomość próbną, `m2s push on` i `m2s push off` włączają i wyłączają powiadomienia. Klucze ustawia się tylko w panelu. Pozostałe polecenia: [konsola szeregowa](../informacje/konsola.md).

## Stan sprawdzenia

Stan na 12.12.2026, wersja testowa 0.1.27-dev3, bramka na XIAO ESP32-S3.

| Co | Stan |
| --- | --- |
| strona `/powiadomienia`: zapis i usuwanie kluczy, ustawienia, dodawanie, wyłączanie i usuwanie reguł trzech rodzajów, odrzucanie błędnych danych | sprawdzone na sprzęcie |
| połączenie HTTPS z Pushover i odczyt odpowiedzi | sprawdzone z celowo błędnym kluczem: odpowiedź „application token is invalid”, wstrzymanie wysyłki, brak ponowień |
| brak kluczy w `/logi` i `/dev/diag.txt` | sprawdzone |
| pamięć RAM | sprawdzone krótko po starcie ([Pamięć RAM](../dla-programistow/pamiec.md)); brak pomiaru po wielu godzinach |
| dostarczenie powiadomienia na telefon z prawdziwymi kluczami | **niesprawdzone** |
| reguły wyzwolone prawdziwym zdarzeniem (czujnik, gest pilota, próg pomiaru) | **niesprawdzone na sprzęcie** |
| progi mocy, napięcia i natężenia gniazdka z licznikiem oraz czas trwania „przez ile minut” (dodane później; sprawdzono tylko, że firmware się buduje) | **niesprawdzone na sprzęcie**, także formularz na stronie |
| zdarzenia bramki (urządzenie niedostępne i powrót, słaba bateria, restart po awarii, nowa wersja) | **niesprawdzone na sprzęcie** |
| limit 240 na godzinę, ponowienia bez internetu, wstrzymanie na czas aktualizacji | **niesprawdzone na sprzęcie** |
| zgłaszanie nowej wersji tylko od 9:00 do 21:00 (dodane 16.12.2026; sprawdzono tylko, że firmware się buduje) | **niesprawdzone na sprzęcie** |
| polecenia konsoli `m2s push` | **niesprawdzone na sprzęcie** |
