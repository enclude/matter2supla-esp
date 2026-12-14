# Parowanie

## Z panelu (zalecane)

1. Zresetuj urządzenie do trybu parowania (poniżej).
2. W panelu `/matter` rozwiń sekcję „Sparuj nowe urządzenie Matter” (na bramce bez urządzeń jest już rozwinięta), zrób zdjęcie kodu QR („Zrób zdjęcie”) albo wybierz je z galerii (albo wpisz kod `MT:...` lub 11 cyfr z naklejki, bez myślników), typ zostaw na „Rozpoznaj automatycznie”. Pole „Nazwa” możesz zostawić puste (niżej). Kliknij Paruj.
3. Parowanie trwa do 2 minut, potem bramka rozpoznaje typ, dodaje kanały, odczytuje markę i model (najwyżej 20 s) i restartuje się, żeby zarejestrować kanały w SUPLA. Po restarcie kanały są online po 70-100 s. Pilot i urządzenie parowane „bez kanału” nie dostają kanału SUPLA, więc bramka się po nich nie restartuje.
4. Jeśli bramka nie rozpozna typu, urządzenie zostaje sparowane bez kanału; zrzut jego atrybutów (strona `/dev`) pozwala dopisać obsługę: [Urządzenie nieobsługiwane](../informacje/urzadzenia.md#urządzenie-nieobsługiwane).

Urządzenia Matter na Wi-Fi (np. Sonoff MINI-RBS, MINI-R4M) paruje się tak samo; bramka przekazuje im przez Bluetooth nazwę i hasło sieci Wi-Fi, z którą sama jest połączona, więc urządzenie musi mieć zasięg tej sieci (2,4 GHz). Szczegóły: [Urządzenia Matter na Wi-Fi](../informacje/urzadzenia.md#urządzenia-matter-na-wi-fi).

Panel wzmacnia kontrast zdjęcia, więc odczytuje też blady, szary nadruk (np. piloty BILRESA). Kod QR wytrawiony laserem (żarówki) bywa mimo to nieczytelny na zdjęciu; wtedy użyj kodu ręcznego z naklejki.

![Panel: formularz parowania z polem Nazwa](../img/panel-matter-parowanie.png)

### Pole „Nazwa” (opcjonalne)

Od wersji 0.1.29 formularz ma pole **„Nazwa”** (do 32 znaków, np. „Lampa salon”). Nazwa trafia do nowych kanałów jako [nazwa kanału w panelu](../instrukcja/kanaly.md#nazwy-kanałów) i jest ich nazwą początkową w SUPLA, bo kanały rejestrują się w SUPLA dopiero po restarcie:

- pierwszy kanał urządzenia dostaje samą nazwę, kolejne nazwę z rodzajem kanału, np. gniazdko z licznikiem: „Lampa salon” i „Lampa salon - licznik” (licznik energii zawsze z dopiskiem „- licznik”, pozostałe rodzaje bez łącznika, np. „Lampa salon klimat”); drugi kanał tego samego rodzaju dostaje też numer („Lampa salon przekaźnik 2”),
- pilot dostaje tę nazwę w zakładce Akcje (bez kanału SUPLA),
- przy typie „Bez kanału”, przy żarówce dołączanej do grupy i przy zamianie urządzenia pole jest ukryte, a nazwa pomijana (kanał grupy i kanały zastępowanego urządzenia mają już nazwy); moduł aktualizacji urządzeń paruje się na osobnej stronie, bez nazwy.

Bez nazwy kanały dostają w SUPLA nazwę z modelu urządzenia, np. „KAJPLATS E27 WS G60 clear 470lm światło” ([Nazwy początkowe w SUPLA](../instrukcja/kanaly.md#nazwy-początkowe-w-supla)). Nazwę można zmienić później w Zaawansowanych, ale kanału, który już jest w SUPLA, to nie przemianuje: wtedy zmień nazwę w aplikacji SUPLA.

**Stan sprawdzenia:** formularz (pole, ukrywanie, limit długości) i odmowa przy błędnym kodzie sprawdzone na bramce testowej; **nadanie nazwy kanałom i pilotowi po prawdziwym parowaniu nie było sprawdzane** (w próbie nie parowano nowego urządzenia).

### Ponowne parowanie tego samego urządzenia

Urządzenie zresetowane i sparowane jeszcze raz bramka rozpoznaje po certyfikacie urządzenia. Nie dostaje wtedy nowych kanałów, tylko przejmuje swoje dawne (numery, nazwy, historię w SUPLA, miejsca w grupach), a pilot swoje akcje. Szczegóły: [Kanały: zamiana i odłączanie urządzeń](../instrukcja/kanaly.md#zamiana-i-odłączanie-urządzeń).

## Z konsoli

`matter esp m2s pair <MT:kod lub 11 cyfr> auto`, z nazwą: `matter esp m2s pair <kod> auto name Lampa salon` (`name` zawsze na końcu, nazwą jest cała reszta wiersza). Pozostałe polecenia: [Konsola szeregowa](../informacje/konsola.md).

## Reset do trybu parowania

| Urządzenie | Reset |
| --- | --- |
| GRILLPLATS | przytrzymaj ON/OFF ok. 10 s, włóż do prądu; okno parowania 15 min |
| KAJPLATS (żarówka) | kilka razy włącz i wyłącz zasilanie (zgodnie z instrukcją IKEA) |
| TIMMERFLOTTE, KLIPPBOK, ALPSTUGA, BILRESA | przycisk parowania wg instrukcji IKEA |
| Sonoff MINI-RBS | przytrzymaj przycisk 5 s, aż dioda zacznie migać cyklem „dwa krótkie, jeden długi”; tryb parowania trwa 10 min. Nie trzymaj dłużej niż 10 s: to włącza kalibrację rolety |
| Sonoff MINI-R4M | tryb parowania wg instrukcji Sonoff (dioda miga cyklem „dwa krótkie, jeden długi”) |

Po fabrycznym resecie urządzenie rozgłasza się pod nowym adresem BLE. Pierwsze próby bywają nieudane; ponów.

## Sieć Thread (raz)

Dopóki bramka nie ma sieci Thread, panel `/matter` pokazuje „Brak sieci Thread” i przycisk „Utwórz sieć Thread”, a formularz parowania jest ukryty (także dla urządzeń na Wi-Fi). Sieć tworzy się raz; bramka ją zapamiętuje. Ręcznie z konsoli: `matter esp ot_cli dataset init new`, `dataset commit active`, `ifconfig up`, `thread start`; po kilkunastu sekundach `matter esp ot_cli state` daje `leader`.
