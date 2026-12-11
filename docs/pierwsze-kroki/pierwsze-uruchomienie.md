# Pierwsze uruchomienie

Nowa bramka nie zna Twojej sieci Wi-Fi, więc wystawia własną, w której wpisujesz dane Wi-Fi i konta SUPLA.

## 1. Pozwól na nowe urządzenia w SUPLA Cloud

SUPLA Cloud przyjmuje nowe urządzenie tylko wtedy, gdy włączona jest rejestracja nowych urządzeń. Zaloguj się do [SUPLA Cloud](https://cloud.supla.org) i włącz ją, zanim przejdziesz dalej.

Zanotuj przy okazji **adres serwera SUPLA** (np. `svr12.supla.org`); przyda się w kroku 3.

## 2. Połącz się z siecią bramki

Zasil połączone płytki ([Okablowanie i zasilanie](okablowanie.md)). Bez zapisanej sieci Wi-Fi bramka po 90 s od startu otwiera punkt dostępowy `Matter2Supla-XXXX`.

Połącz z nim telefon albo komputer i otwórz w przeglądarce `http://192.168.4.1`.

!!! note "Strona zamiast panelu?"
    Gdy radio Thread nie odpowiada przy starcie (brak radia, zamienione TX/RX, radio bez firmware), bramka wystawia tę samą sieć w **trybie ratunkowym**: pod `192.168.4.1` jest wtedy strona z opisem, co sprawdzić. Szczegóły: [Gdy radio nie odpowiada](okablowanie.md#gdy-radio-nie-odpowiada-tryb-ratunkowy).

## 3. Wpisz Wi-Fi i konto SUPLA

| Pole | Co wpisać |
| --- | --- |
| nazwa sieci i hasło Wi-Fi | sieć domowa (2,4 GHz) |
| serwer SUPLA | adres serwera z SUPLA Cloud |
| e-mail | adres e-mail konta SUPLA |

Zapisz. Bramka łączy się z Wi-Fi i z SUPLA, a punkt dostępowy znika. W routerze (lista klientów DHCP) bramka jest widoczna pod tą samą nazwą `Matter2Supla-XXXX`.

Ten sam punkt dostępowy pojawia się też później, gdy bramka przez 3 minuty od startu nie połączy się z zapisaną siecią (np. po zmianie hasła Wi-Fi), i znika po połączeniu.

## 4. Ustaw hasło panelu

Otwórz panel pod adresem IP bramki w sieci domowej. Bez hasła każda strona przekierowuje na `/haslo`. Ustaw hasło (8-64 znaki); użytkownik to `admin`.

Panel działa po HTTP i **nie powinien być wystawiany do Internetu**. Opis wszystkich stron: [Panel WWW](../instrukcja/panel.md).

## 5. Utwórz sieć Thread

Na stronie `/matter` kliknij `Utwórz sieć Thread`. Robi się to raz; bramka zapamiętuje sieć. Dopóki sieci nie ma, formularz parowania jest ukryty (także dla urządzeń na Wi-Fi).

Dalej: [Parowanie](parowanie.md).
