# Parowanie

## Z panelu (zalecane)

1. Zresetuj urządzenie do trybu parowania (poniżej).
2. W panelu `/matter` zrób zdjęcie kodu QR („Zrób zdjęcie”) albo wybierz je z galerii (albo wpisz kod `MT:...` lub 11 cyfr z naklejki, bez myślników), typ zostaw na „Rozpoznaj automatycznie”, kliknij Paruj.
3. Parowanie trwa do 2 minut, potem bramka rozpoznaje typ, dodaje kanały i restartuje się, żeby zarejestrować je w SUPLA. Po restarcie kanały są online po 70-100 s. Pilot i urządzenie parowane „bez kanału” nie dostają kanału SUPLA, więc bramka się po nich nie restartuje.
4. Jeśli bramka nie rozpozna typu, urządzenie zostaje sparowane bez kanału; zrzut jego atrybutów (strona `/dev`) pozwala dopisać obsługę: [Urządzenie nieobsługiwane](../informacje/urzadzenia.md#urządzenie-nieobsługiwane).

Urządzenia Matter na Wi-Fi (np. Sonoff MINI-RBS, MINI-R4M) paruje się tak samo; bramka przekazuje im przez Bluetooth nazwę i hasło sieci Wi-Fi, z którą sama jest połączona, więc urządzenie musi mieć zasięg tej sieci (2,4 GHz). Szczegóły: [Urządzenia Matter na Wi-Fi](../informacje/urzadzenia.md#urządzenia-matter-na-wi-fi).

Panel wzmacnia kontrast zdjęcia, więc odczytuje też blady, szary nadruk (np. piloty BILRESA). Kod QR wytrawiony laserem (żarówki) bywa mimo to nieczytelny na zdjęciu; wtedy użyj kodu ręcznego z naklejki.

## Z konsoli

`matter esp m2s pair <MT:kod lub 11 cyfr> auto`. Pozostałe polecenia: [Konsola szeregowa](../informacje/konsola.md).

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
