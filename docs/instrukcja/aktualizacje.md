# Wydania i aktualizacje firmware

## Skąd bramka bierze aktualizacje

Bramka sprawdza **wydania GitHub** repozytorium, a nie żadną stronę:
- plik `version.json` z `https://github.com/enclude/matter2supla-esp/releases/latest/download/` zawiera numer najnowszej wersji,
- sam firmware (`gateway-esp32s3-app.bin`) jest pod tym samym adresem.

Adresy `latest/download` przekierowują na najnowsze wydanie (bez limitów API GitHuba). Bramka pobiera je po HTTPS (certyfikaty z wbudowanego pakietu).

W panelu `/ota`:
- widać wersję firmware i przycisk **„Sprawdź dostępną wersję”**,
- jeśli jest nowsza, pojawia się przycisk **„Zaktualizuj do najnowszej wersji z GitHuba”**,
- raz na dobę (pierwszy raz 10 min po starcie) bramka sprawdza sama i na stronie `/matter` pokazuje baner „Dostępna aktualizacja”; **niczego nie instaluje bez Twojego kliknięcia**,
- „Aktualizacja z własnego adresu” (HTTPS) zostaje do własnych plików.
- pod aktualizacją jest suwak [licznika działających bramek](#licznik-działających-bramek) (dobowe zgłoszenie z losowym identyfikatorem i wersją; domyślnie włączone).
- „Aktualizacja z pliku”: wskazujesz w przeglądarce plik aplikacji `gateway-esp32s3-app.bin` (z wydania albo z własnej budowy), a strona wysyła go do bramki w kawałkach; działa bez dostępu bramki do internetu. Bramka odrzuca pełny obraz `gateway-esp32s3.bin` i firmware innego projektu, a po zapisie sprawdza sumę obrazu. Wysyłanie trwa ok. 4 minuty (sprawdzone: 3 MB w 3 min 40 s) i wymaga otwartej strony. Przez pierwsze 90 s po poprzedniej aktualizacji bramka nie przyjmuje kolejnej.

Aktualizacja zapisuje sam obraz aplikacji do drugiej partycji (OTA), ustawienia (Wi-Fi, SUPLA, parowania Matter, hasło) zostają.

## Licznik działających bramek

Żeby autor projektu wiedział, ile bramek działa i na jakich wersjach firmware, bramka **raz na dobę zgłasza się do licznika** na serwerze projektu. Opcja jest **domyślnie włączona** i wyłącza się ją jednym suwakiem.

Co dokładnie jest wysyłane (jedno żądanie `POST https://matter2supla-esp.zjawa.tech/api/ping`, treść JSON):

| Pole | Zawartość | Przykład |
|---|---|---|
| `id` | losowy identyfikator instalacji: 16 znaków szesnastkowych z generatora losowego układu | `3f9c0a51d27e84b6` |
| `v` | wersja firmware | `1.2.3` |
| `b` | rodzaj płytki bramki: `devkitc` albo `xiao` | `xiao` |

Nic więcej: żadnych nazw, liczby i typów urządzeń, adresów, danych Wi-Fi, GUID ani konta SUPLA, lokalizacji. Identyfikator **nie pochodzi** z adresu MAC, GUID SUPLA ani innych danych urządzenia; służy tylko do tego, żeby ta sama bramka nie była liczona wielokrotnie. Jak każde połączenie z internetem, żądanie przychodzi z Twojego publicznego adresu IP, ale licznik go nie zapisuje: przechowuje identyfikator, godzinę ostatniego zgłoszenia (zaokrągloną do pełnej godziny), wersję i płytkę, a wpisy bez zgłoszenia od 90 dni usuwa. Serwer WWW strony nie prowadzi dziennika tych żądań; serwer pośredniczący przed nim (HTTPS) może, jak przy każdej stronie, odnotować adres i czas połączenia, ale nie widzi w dzienniku treści żądania, czyli identyfikatora. Opis usługi: [webflasher/README.md](https://github.com/enclude/matter2supla-esp/blob/main/webflasher/README.md#licznik-działających-bramek).

Kiedy: w tym samym cyklu co sprawdzanie nowej wersji, czyli pierwszy raz ok. 10 min po starcie bramki, potem co dobę (nie częściej niż raz na 20 h; przycisk „Sprawdź dostępną wersję” niczego nie wysyła). W czasie aktualizacji firmware zgłoszenie czeka. Nieudane zgłoszenie nie jest ponawiane do następnej doby i niczego w pracy bramki nie zmienia.

Jak wyłączyć: panel `/ota`, sekcja **„Licznik działających bramek”**, suwak „Zgłaszaj tę bramkę do licznika”. Sekcja pokazuje wysyłane wartości, w tym bieżący identyfikator. Wyłączenie **kasuje identyfikator** z bramki i od tej chwili bramka nie łączy się z licznikiem; ponowne włączenie tworzy nowy identyfikator (pierwsze zgłoszenie przy najbliższym dobowym sprawdzeniu). Kto wyłączy opcję w ciągu pierwszych 10 minut po pierwszym uruchomieniu, nie wyśle niczego. Z konsoli: `m2s stats`, `m2s stats on|off`.

Pozostałe zasady:

- Identyfikator nie trafia do [kopii zapasowej](kopia-zapasowa.md) (bramka odtworzona z kopii tworzy własny); samo ustawienie włączone albo wyłączone jest w kopii.
- W danych diagnostycznych (`/dev/diag.txt`) jest tylko stan licznika (włączony albo wyłączony, czas od ostatniego udanego zgłoszenia), bez identyfikatora; anonimizacja i tak go zastępuje.
- Zbiorcze liczby (bez identyfikatorów) są publiczne pod adresem <https://matter2supla-esp.zjawa.tech/api/stats>; liczbę bramek z ostatniej doby pokazuje też [strona wgrywania](https://matter2supla-esp.zjawa.tech).

!!! info "Stan"
    Usługa licznika działa na serwerze projektu od 12.12.2026. Funkcja jest sprawdzona na bramce (XIAO, wersja rozwojowa): zgłoszenie ok. 10 min po starcie z odpowiedzią HTTP 200 i bramka policzona w `/api/stats` (12.12.2026); wyłączenie i ponowne włączenie suwakiem, polecenia konsoli i brak identyfikatora w pliku kopii zapasowej (potwierdzone przez autora 13.12.2026).

## Rollback

Po aktualizacji nowy obraz jest „do weryfikacji”. Jeśli bramka zrestartuje się wcześniej niż po 90 s pracy (awaria, pętla restartów), bootloader sam wraca do poprzedniej wersji. Po 90 s stabilnej pracy nowy obraz jest potwierdzany. Wymaga bootloadera z obsługą rollbacku (konfiguracja `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`); starsze płytki wgraj raz z bootloaderem (`esptool write-flash 0x0 <bootloader> 0x30000 <aplikacja>`, bez kasowania) albo przez stronę wgrywania.

## Jak wydać nową wersję

1. Upewnij się, że `main` jest wypchnięty i zielony (workflow `firmware` buduje każdy push).
2. Utwórz tag zgodny z wersjonowaniem semantycznym i wypchnij go: `git tag v1.2.3 && git push origin v1.2.3`.
3. Workflow `firmware` buduje firmware (wersja z tagu trafia do obrazu, panelu i SUPLA), tworzy pliki (`scripts/make-release-assets.sh`) i **wydanie GitHub** z plikami `gateway-esp32s3.bin` (pełny obraz dla DevKitC N16R8), `gateway-esp32s3-xiao.bin` (pełny obraz dla XIAO ESP32-S3), `gateway-esp32s3-app.bin` (OTA, wspólny dla obu płytek), `version.json` i `SHA256SUMS`. W wydaniu są też obrazy `ota-provider-esp32c6.bin` i `ota-provider-esp32c6-xiao.bin`: osobny moduł ESP32-C6 do aktualizacji urządzeń Matter. Bramka obsługuje tę funkcję od wydania następnego po 0.1.28. Jest sprawdzona tylko częściowo: aktualizacje żarówek przeszły z modułem na próbnej płytce ESP32-C5, ale program modułu na ESP32-C6, urządzenia na baterii i wgrywanie modułu ze strony wgrywania nie były jeszcze sprawdzane. Opis dla użytkownika: [Aktualizacje urządzeń](aktualizacje-urzadzen.md), plan: [Plan: OTA urządzeń przez C6](../dla-programistow/ota-urzadzen.md).
4. Bramki zobaczą nową wersję przy następnym sprawdzeniu.
5. Strona wgrywania pobiera nowe wydanie sama (`webflasher/auto-update.sh` z crona, co 3 godziny). Ręcznie: w katalogu `webflasher/` na serwerze strony `./fetch-release.sh && docker compose up -d --build` (patrz [webflasher/README.md](https://github.com/enclude/matter2supla-esp/blob/main/webflasher/README.md)).

Budowa lokalna: `scripts/build-gateway.sh` (wersja z `git describe`, np. `1.2.3-4-gabcdef`; `M2S_VERSION=... scripts/build-gateway.sh` wymusza wersję), potem `scripts/make-release-assets.sh <wersja>` tworzy `dist/`.

## Firmware radia Thread

Wydanie GitHub i aktualizacja z panelu dotyczą tylko bramki (ESP32-S3). Firmware radia (`ot_rcp` na ESP32-C5 albo C6) nie jest plikiem wydania i bramka go nie aktualizuje: buduje je strona wgrywania (`webflasher/build-rcp.sh`) i wgrywa się je z tej strony kablem USB. Po zmianie w obrazie radia (np. UART na GPIO23/GPIO22 dla C6 albo baner z wersją i pinami na konsoli, obie z 10.12.2026, albo model płytki w wersji radia i wybór anteny z panelu, z 11.12.2026) radio trzeba wgrać ze strony ponownie; ustawień bramki to nie zmienia.

## Bezpieczeństwo i plan

- Transport: HTTPS do GitHuba z weryfikacją certyfikatu; integralność obrazu sprawdza ESP-IDF (suma w obrazie).
- **Brak podpisu obrazu.** Autentyczność opiera się na tym, że bramka pobiera wydania z repozytorium projektu na GitHubie przez HTTPS. Planowany jest podpis (ECDSA, klucz prywatny w sekrecie GitHub Actions, klucz publiczny w firmware) oraz blokada downgrade'u.
- `version.json` zawiera też sumę SHA-256 pliku aplikacji (do ręcznej weryfikacji).
