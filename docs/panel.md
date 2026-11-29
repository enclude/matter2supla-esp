# Panel WWW i konsola

Panel działa po HTTP (bez HTTPS, żeby oszczędzić pamięć RAM) i **nie powinien być wystawiany do Internetu**. Adres: IP bramki w sieci lokalnej (z routera) albo `192.168.4.1` w trybie punktu dostępowego `Matter2Supla-XXXX`, który włącza się tylko bez zapisanej sieci Wi-Fi albo w trybie konfiguracji.

## Strony

| Adres | Funkcja |
| --- | --- |
| `/` | ustawienia SUPLA i Wi-Fi (z portu `supla-device`) |
| `/matter` | lista kanałów ze stanem, parowanie (zdjęcie kodu QR z galerii telefonu, kod `MT:...` lub 11-cyfrowy kod ręczny), wybór typu (domyślnie rozpoznawanie automatyczne) |
| `/ota` | aktualizacja firmware: sprawdzenie najnowszej wersji w wydaniach GitHub i aktualizacja jednym przyciskiem; można też podać własny adres HTTPS pliku aplikacji. Bramka zapisuje obraz do drugiej partycji OTA i restartuje się; przy błędzie albo awarii zostaje poprzednie firmware. Szczegóły: [aktualizacje.md](aktualizacje.md) |
| `/haslo` | hasło panelu |

### Zrzuty ekranu

Lista kanałów, parowanie i status (`/matter`):

![Panel: urządzenia Matter](img/panel-matter.png)

Aktualizacja firmware (`/ota`) i hasło panelu (`/haslo`):

![Panel: OTA](img/panel-ota.png)

![Panel: hasło](img/panel-haslo.png)

Strona `/` (ustawienia SUPLA i Wi-Fi) pochodzi z portu `supla-device` i zawiera dane konta, więc nie ma jej na zrzutach.

## Hasło

HTTP Basic, użytkownik `admin`. Bez ustawionego hasła każda strona przekierowuje na `/haslo`. Hasło jest przechowywane jako solony skrót SHA-256 (1000 iteracji) w NVS. Po 5 błędnych próbach logowanie jest blokowane na 60 s.
Reset hasła z konsoli: `matter esp m2s passwd -`.

## Konsola szeregowa

Natywny port USB (USB Serial/JTAG), 115200 bodów. Wszystkie komendy zaczynają się od `matter esp`.

| Komenda | Działanie |
| --- | --- |
| `m2s pair <MT:kod lub 11 cyfr> [auto\|grillplats\|relay\|light\|rgb]` | parowanie; numer węzła nadawany automatycznie |
| `m2s group new cct\|rgb`, `m2s group add <grupa> <węzeł> <endpoint> cct\|rgb`, `m2s group list` | grupy świateł (jeden kanał, wiele żarówek); parowanie do grupy: `m2s pair <kod> auto group <N>` |
| `m2s detect <węzeł> [dry]` | ponowne rozpoznanie typu już sparowanego urządzenia; `dry` tylko loguje wynik, bez dodawania kanałów |
| `m2s add <węzeł> <endpoint> <typ>` lub `m2s add <węzeł> grillplats` | ręczne dodanie kanału |
| `m2s list` | lista kanałów wraz ze stanem |
| `m2s supla server <host>` / `email <adres>` / `status` / `restart` | konto SUPLA |
| `m2s cfgmode` | tryb konfiguracji (punkt dostępowy) |
| `m2s passwd <hasło>` / `-` | ustaw lub usuń hasło panelu |
| `diagnostics mem-dump` | statystyki pamięci |

**Uwaga:** otwarcie portu konsoli może zresetować płytkę (zależnie od sterownika). Po otwarciu odczekaj ok. 15 s na start; kanały Thread wracają po 70-100 s. Długie linie wysyłaj znak po znaku (przerwa 8 ms), inaczej się gubią.

## Zmiana konta SUPLA

Serwer i e-mail konta ustawia strona `/` albo konsola (`m2s supla server <host>`, `m2s supla email <adres>`, potem `m2s supla restart`). Przy przejściu na nowe konto (np. z testowego na docelowe):

1. W SUPLA Cloud nowego konta włącz rejestrację nowych urządzeń na czas pierwszego połączenia.
2. Wpisz serwer i e-mail nowego konta i zrestartuj bramkę.
3. Bramka zarejestruje się jako nowe urządzenie i pokaże kanały w tej samej kolejności. Historia, nazwy i ustawienia kanałów z poprzedniego konta nie są przenoszone.

*Ten scenariusz (zmiana konta na działającej bramce) nie był jeszcze sprawdzany.*
