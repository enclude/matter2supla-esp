# Matter2Supla ESP

Matter2Supla ESP to bramka między urządzeniami **Matter** (przez Thread i przez Wi-Fi) a systemem [SUPLA](https://www.supla.org). Działa na dwóch płytkach ESP32: **ESP32-S3** prowadzi bramkę, a **ESP32-C5** albo **ESP32-C6** jest radiem Thread. Nie potrzebujesz Raspberry Pi, Linuksa ani osobnego huba producenta.

## Co robi bramka

- Jest kontrolerem Matter i border routerem Thread: urządzenia parujesz z bramką, nie z hubem producenta.
- Tworzy kanał SUPLA dla każdej funkcji urządzenia, więc gniazdko, żarówka albo czujnik wyglądają w aplikacji SUPLA jak każde inne urządzenie SUPLA.
- Działa w obie strony: pomiary i stany idą do SUPLA, a włączanie, ściemnianie i sterowanie roletą wracają do urządzenia.
- Ma własny panel WWW: kanały, parowanie z kodu QR, akcje lokalne pilotów, czujników i progów pomiarów (np. mocy gniazdka), także tylko w wybranych godzinach ([okno godzinowe](instrukcja/akcje-lokalne.md#akcja-tylko-w-wybranych-godzinach), nowe, sprawdzone częściowo), kanały wirtualne (przełącznik, ściemniacz, żarówka), powiadomienia na telefon (Pushover), mapa sieci Thread, dziennik, kopia zapasowa.
- Sama sprawdza nowe wydania na GitHubie; aktualizację uruchamiasz jednym przyciskiem w panelu, bez kasowania ustawień.
- Nowość, sprawdzona tylko częściowo (od wersji 0.1.29): [aktualizuje firmware urządzeń Matter](instrukcja/aktualizacje-urzadzen.md) przez osobny moduł ESP32-C5 albo ESP32-C6. Przeszły aktualizacje dwóch żarówek IKEA KAJPLATS E27 z modułem na ESP32-C5, jedynym wariantem sprawdzonym na sprzęcie; moduł na ESP32-C6 (tylko zbudowany) i urządzenia na baterii nie były jeszcze sprawdzane.
- Plik kopii zapasowej można przejrzeć i poprawić w przeglądarce ([edytor kopii](instrukcja/kopia-zapasowa.md#podgląd-i-zmiana-pliku-w-przeglądarce)); plik zmieniony w edytorze odtworzył się na bramce testowej ze zmianami i bez ponownego parowania urządzeń.

![Panel: urządzenia Matter](img/panel-matter.png)

## Od czego zacząć

<div class="grid cards" markdown>

- **Pierwszy raz?** Zacznij od [Wybierz sprzęt](pierwsze-kroki/sprzet.md), potem idź po kolei przez dział „Pierwsze kroki”.
- **Czy moje urządzenie jest obsługiwane?** Sprawdź [Obsługiwane urządzenia](informacje/urzadzenia.md): lista sprawdzonych urządzeń i rodzaje kanałów.
- **Coś nie działa?** Zajrzyj do [Rozwiązywanie problemów](instrukcja/rozwiazywanie-problemow.md) albo otwórz zakładkę [Debug](https://matter2supla-esp.zjawa.tech/debug.html) na stronie wgrywania.

</div>

## Pomoc i zgłoszenia

- Wgrywanie z przeglądarki: [matter2supla-esp.zjawa.tech](https://matter2supla-esp.zjawa.tech).
- Błędy i brakujące urządzenia: [zgłoszenia GitHub](https://github.com/enclude/matter2supla-esp/issues). Do zgłoszenia dołącz dane diagnostyczne z panelu (strona `/dev`, opis w [Panel WWW](instrukcja/panel.md#dane-diagnostyczne-dev)).
- Pliki firmware: [wydania GitHub](https://github.com/enclude/matter2supla-esp/releases).
- Wersja bramki na Raspberry Pi i Linuksa: [matter2supla-linux-device](https://github.com/enclude/matter2supla-linux-device).

!!! note "Skąd ten układ dokumentacji"
    Układ działów (Pierwsze kroki, Instrukcja, Informacje, Dla programistów) wzorujemy na dokumentacji bramki Zigbee [Z2S Gateway](https://lsroka76.github.io/Z2S_Library/), żeby projekty w ekosystemie SUPLA czytało się podobnie. Treść i wygląd są nasze.

!!! tip "Reading in another language"
    Dokumentacja jest po polsku. Przeglądarka może ją przetłumaczyć (Chrome, Edge: prawy przycisk → **Przetłumacz**). Nazwy z panelu bramki i polecenia zostają bez tłumaczenia, bo panel też jest po polsku.
