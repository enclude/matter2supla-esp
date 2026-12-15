# Plan: aktualizacje OTA urządzeń Matter przez osobne C6

Plan funkcji w budowie. Opisuje, co trzeba zrobić, żeby bramka aktualizowała firmware sparowanych urządzeń Matter (żarówek, gniazdek, czujników, pilotów BILRESA). Dostawcą plików jest osobny moduł ESP32-C6.

Stan (13.12.2026): **pierwsza aktualizacja przeszła do końca na sprzęcie.** Bramka testowa sparowała dostawcę (na ESP32-C5, [Wariant ESP32-C5](#wariant-esp32-c5)), zapisała mu ACL, a dwie żarówki IKEA KAJPLATS E27 przeszły z 1.0.28 na 1.1.0 po kliknięciu w panelu (druga po czekaniu zlecenia na jej powrót do sieci); bramka potwierdziła nową wersję odczytem `SoftwareVersion` ([Pierwsza aktualizacja na sprzęcie](#pierwsza-aktualizacja-na-sprzęcie)). Żarówki KAJPLATS 1.0.28 często przestają pobierać w połowie pliku (błąd po stronie urządzenia); obejście w dostawcy ma nieznaną skuteczność, a bramka ponawia nieudaną aktualizację (do 5 prób, sprawdzone tylko czekanie na urządzenie offline). Od wersji 0.1.29 wariant C5 jest oficjalny: w wydaniach i na stronie wgrywania obok C6. **Na ESP32-C6 program dostawcy nie był jeszcze uruchamiany** (tylko budowa), urządzenia na baterii (BILRESA, `StayActiveRequest`) i wgrywanie ze strony wgrywania też są niesprawdzone. Postęp: [Etapy](#etapy). Opis dla użytkownika: [Aktualizacje urządzeń](../instrukcja/aktualizacje-urzadzen.md).

Strona `/ota` w panelu aktualizuje tylko firmware samej bramki i tego planu nie dotyczy.

## Jak działa OTA w Matter

| Rola | Klaster | Kto |
| --- | --- | --- |
| OTA Requestor (pyta o aktualizację, pobiera plik) | 0x002A | urządzenie |
| OTA Provider (odpowiada, wysyła plik) | 0x0029 | moduł C6 |
| Kontroler (wskazuje urządzeniu dostawcę, pilnuje przebiegu) | - | bramka |

Przebieg:

1. Kontroler wysyła do urządzenia `AnnounceOTAProvider` z identyfikatorem węzła dostawcy. Drugi sposób to wpis w atrybucie `DefaultOTAProviders` urządzenia: wtedy urządzenie samo pyta co jakiś czas (zwykle raz na dobę).
2. Urządzenie nawiązuje sesję CASE z dostawcą i wysyła `QueryImage` (VendorID, ProductID, obecna wersja). Dostawca odpowiada `UpdateAvailable` i adresem `bdx://<węzeł dostawcy>/<plik>`.
3. Urządzenie pobiera plik po kawałkach protokołem BDX. To urządzenie prosi o kolejne bloki.
4. Urządzenie wysyła `ApplyUpdateRequest`, dostawca odpowiada `Proceed`. Urządzenie sprawdza podpis pliku, wgrywa go, restartuje się i wysyła `NotifyUpdateApplied`.

Pliki `.ota` pochodzą z rejestru DCL (Distributed Compliance Ledger) prowadzonego przez CSA. Producent publikuje w nim dla każdej wersji pola `otaUrl`, `otaFileSize`, `otaChecksum` i zakres wersji, z których wolno aktualizować. Nie każdy producent tam publikuje. IKEA publikuje: Home Assistant znalazł w DCL BILRESA 1.9.15.

## Dlaczego osobne C6, a nie OTA w bramce

Bramka jest samym kontrolerem (`CONFIG_ESP_MATTER_ENABLE_MATTER_SERVER=n` w `gateway/sdkconfig.defaults`). Dostawca OTA to klaster serwerowy, który przyjmuje polecenia od urządzeń. Żeby nim być, bramka musiałaby:

- włączyć tryb serwera Matter;
- ogłaszać się w sieci jako węzeł (`_matter._tcp`), żeby urządzenia ją znalazły;
- prowadzić listę uprawnień (ACL) dla urządzeń.

Pamięci by wystarczyło. Plik zmieści się w PSRAM (wolne 7,4 MB), a zapas na kod w slocie aplikacji to 0,8-1 MB. Niewiadomą jest koszt trybu serwera w pamięci wewnętrznej, gdzie minimum od startu to 116 KB ([Pamięć RAM](pamiec.md)). Większym problemem jest ryzyko dla istniejących instalacji: nie wiadomo, czy włączenie serwera obok komisarza w ESP-Matter 1.6 nie zmieni tożsamości bramki w jej sieci Matter. To mogłoby wymusić ponowne parowanie urządzeń.

Osobny moduł C6 jest zwykłym urządzeniem Matter. Tryb serwera, ogłaszanie się w sieci i ACL dostaje gotowe z ESP-Matter. Bramka zostaje kontrolerem i dostaje tylko kilka nowych poleceń. Tak samo robił python-matter-server w Home Assistancie: dostawca OTA był tam osobnym węzłem.

Bez żadnych zmian w firmware działa obejście: urządzenie dodaje się na czas aktualizacji do drugiego kontrolera (np. Home Assistanta), bo Matter pozwala na kilku administratorów. Brakuje do tego tylko polecenia otwarcia okna parowania (`OpenCommissioningWindow`) w panelu bramki.

## Układ

```mermaid
flowchart LR
  NET["DCL i serwer producenta<br/>(internet)"] -- HTTPS --> C6["ESP32-C6<br/>OTA Provider"]
  C6 -- "Wi-Fi" --> S3["Bramka ESP32-S3<br/>kontroler + border router"]
  S3 -- "AnnounceOTAProvider,<br/>StayActiveRequest,<br/>subskrypcja postępu" --> D["Urządzenie Matter<br/>(OTA Requestor)"]
  D -- "QueryImage, BDX<br/>(przez border router)" --> C6
```

- C6 łączy się po Wi-Fi z siecią domową. Potrzebuje internetu, a pobieranie pliku z internetu przez Thread byłoby zbyt wolne.
- Urządzenia Thread łączą się z C6 przez border router bramki. Adres C6 znajdują przez DNS-SD (rejestr mDNS w sieci Wi-Fi, przekazywany przez bramkę).
- Obecny moduł radia przy bramce (C5 albo C6 z `ot_rcp`) nie może być dostawcą. To musi być osobna płytka.

## Sprzęt C6

| Płytka | Flash | PSRAM | Uwagi |
| --- | --- | --- | --- |
| XIAO ESP32-C6 | 4 MB | brak | program w jednym slocie (bez OTA samego C6), na plik 1,56 MB; mieści pliki IKEA z DCL (750-840 KB), większe mogą się nie zmieścić |
| ESP32-C6-DevKitC-1 N8 | 8 MB | brak | dwa sloty programu (miejsce na OTA samego C6), na plik 3,31 MB, zalecana |

Program dostawcy ma 1 954 192 B (1,86 MB; budowa z 13.12.2026, ESP-Matter 1.6, ESP-IDF 5.5.5). To jeden program dla obu płytek. Tabele partycji:

| Partycja | DevKitC-1 N8 (`partitions_otap.csv`) | XIAO (`partitions_otap_xiao.csv`) |
| --- | --- | --- |
| `nvs` | `0x9000`, 64 KB | to samo |
| `otadata` | `0x19000`, 8 KB | to samo |
| `phy_init` | `0x1B000`, 4 KB | to samo |
| `ota_0` (program) | `0x20000`, 2,25 MB | to samo |
| `ota_1` | `0x260000`, 2,25 MB | brak |
| `otafile` (plik aktualizacji) | `0x4A0000`, 3392 KB | `0x260000`, 1600 KB |
| `coredump` | `0x7F0000`, 64 KB | `0x3F0000`, 64 KB |

W slocie programu zostaje 396 KB zapasu (17%). Partycja `otafile` ma typ `data` i własny podtyp `0x40`, program szuka jej po nazwie.

Plik trzymamy w partycji danych we flash, bo C6 nie ma PSRAM. Naraz trzymamy jeden plik (jedna aktualizacja naraz). Plik zostaje po aktualizacji, żeby kolejne urządzenie tego samego modelu nie pobierało go drugi raz.

**Antena XIAO ESP32-C6.** Wi-Fi i Bluetooth idą przez ten sam przełącznik antenowy co radio Thread. Działa dopiero po ustawieniu GPIO3 = 0 (GPIO14 = 0: antena na płytce, 1: gniazdo u.FL). Program rozpoznaje XIAO tak samo jak obraz radia (`webflasher/build-rcp.sh`, po rezystorach na GPIO3 i GPIO14) i włącza antenę na płytce. Gniazdo u.FL nie jest obsługiwane. Na DevKitC te piny zostają wejściami.

### Wariant ESP32-C5

Wariant na ESP32-C5: ten sam program, inny układ docelowy (nakładka `sdkconfig.overlay.c5`, budowa `scripts/build-ota-provider.sh c5` albo `all`, wynik `out/ota-provider/ota-provider-esp32c5.bin`, [Budowanie](budowanie.md#dostawca-ota-esp32-c6-i-esp32-c5)). Powstał do prób bez wolnej płytki C6 i jako jedyny działał na sprzęcie, więc od 13.12.2026 (decyzja właściciela) jest oficjalną opcją: workflow **firmware** buduje go razem z C6, `ota-provider-esp32c5.bin` trafia do wydania i `SHA256SUMS`, a strona wgrywania ma dla niego przycisk (`manifest-ota-provider-c5.json`, `chipFamily` ESP32-C5, obraz scalony od adresu 0 z bootloaderem od `0x2000` w środku, tak jak obraz radia C5; ESP Web Tools 10.5.2 obsługuje C5).

Wspierana płytka: każda z układem ESP32-C5 i flash co najmniej 8 MB. Sprawdzona tylko płytka próbna (ESP32-C5 rev 1.0, flash 16 MB, PSRAM 8 MB, mostek USB-UART CH340 na UART0). Konsola z poleceniami jest na domyślnych pinach UART0 układu (TX = GPIO11, RX = GPIO12), na które płytki z mostkiem USB-UART zwykle go wyprowadzają (tak też ESP32-C5-DevKitC-1, gniazdo „UART”; tej płytki nie mieliśmy); dziennik idzie też na wbudowany port USB. Przycisk BOOT to pin rozruchowy GPIO28, wspólny dla płytek C5. O innych płytkach C5 nic nie wiemy. ESP-Matter 1.6 obsługuje C5 z Wi-Fi (przykład `light` ma konfigurację dla `esp32c5`), budowa przechodzi bez zmian w kodzie poza wymienionymi niżej.

| Co | C5 | C6 |
| --- | --- | --- |
| Flash w nagłówku, tabela partycji | 8 MB, `partitions_otap.csv` (jak DevKitC C6), więc obraz pasuje do płytek z flash 8 MB i większym | jak wyżej |
| Bootloader w obrazie scalonym | od `0x2000` | od `0x0` |
| Konsola z poleceniami (UART0) | TX = GPIO11, RX = GPIO12 (płytka próbna: mostek CH340) | TX = GPIO16, RX = GPIO17 |
| Przycisk BOOT | GPIO28 | GPIO9 |
| Rozpoznanie XIAO i antena | brak | jak wyżej |
| PSRAM | używana, jeśli jest (`CONFIG_SPIRAM_IGNORE_NOTFOUND`), bloki od 4 KB idą do PSRAM | brak |
| Pamięć wewnętrzna wolna po starcie (bez Wi-Fi) | ok. 56 KB | niezmierzona |
| Pamięć wewnętrzna w pracy (sparowany, Wi-Fi, BDX) | wolne 81-86 KB, najmniej 30 KB, przy pobieraniu HTTPS z serwera IKEA najmniej 15 KB, największy blok 23-31 KB | niezmierzona |

C5 ma mniej pamięci wewnętrznej niż C6 (statycznie zajęte 214 KB z 313 KB wg `idf.py size`; program C5 ma 2 010 944 B). Dlatego wariant C5 używa PSRAM, jeśli płytka ją ma: bufor TLS przy pobieraniu pliku (ok. 16 KB) trafia wtedy do PSRAM. Bez PSRAM pobieranie przez TLS może nie zmieścić się w pamięci; niesprawdzone. Nawet z PSRAM pobieranie z `ota.matter.ikea.com` (TLS 1.3) zbija wolną pamięć wewnętrzną do ok. 15 KB (pomiar 13.12.2026): działa, ale z małym zapasem.

Wgrywanie: przycisk „Wgraj moduł na ESP32-C5” na stronie wgrywania (od wydania z obrazem C5) albo `esptool --chip esp32c5 write-flash 0x0 out/ota-provider/ota-provider-esp32c5.bin` (port mostka USB-UART). Obraz scalony obejmuje też pusty obszar NVS, więc po wgraniu moduł jest niesparowany i ma nowy kod parowania.

## Firmware dostawcy (`ota-provider/`)

Katalog w repo obok `gateway/`. Budowa: `scripts/build-ota-provider.sh` (opis w [Budowanie](budowanie.md#dostawca-ota-esp32-c6-i-esp32-c5)). Szkielet (węzeł Matter, parowanie, Wi-Fi, ogłaszanie w sieci, ACL, serwer klastra 0x0029, sesja BDX) jest gotowy z ESP-Matter i connectedhomeip. Własny kod to decyzja, co odpowiedzieć na `QueryImage`, rejestr DCL, pobieranie do partycji, wysyłka z partycji i kod parowania (szczegóły w [Rozpoznanie](#rozpoznanie-etap-0)).

| Plik | Zawartość |
| --- | --- |
| `main/app_main.cpp` | węzeł, klaster 0x0029 i typ urządzenia OTA Provider (0x0014) na endpoincie 0, antena XIAO, baner z kodem parowania, przycisk BOOT, polecenia konsoli |
| `main/otap_provider.cpp` | delegat klastra (`QueryImage`, `ApplyUpdateRequest`, `NotifyUpdateApplied`), wysyłka BDX z partycji |
| `main/otap_store.cpp` | zapytania do DCL, wybór wersji, pobieranie HTTPS do partycji, kontrola rozmiaru, sumy i nagłówka pliku |
| `main/otap_code.cpp` | losowy kod parowania zapisany w NVS |

Co robi (na ESP32-C5 sprawdzone wszystko poza przyciskiem BOOT i odłączaniem w bramce: [Pierwsze uruchomienie](#pierwsze-uruchomienie-esp32-c5), [Pierwsza aktualizacja na sprzęcie](#pierwsza-aktualizacja-na-sprzęcie); na C6 nic):

1. **Wi-Fi i parowanie.** Przy pierwszym starcie ogłasza się przez BLE do parowania. Kod parowania (QR i kod ręczny) wypisuje na konsoli co 30 s, dopóki nie jest sparowany (po sparowaniu baner co 10 min). Kod jest losowany przy pierwszym starcie i zapisany w NVS (przestrzeń `otap`), więc każdy moduł ma własny kod do naklejki. Przywrócenie ustawień fabrycznych Matter go nie zmienia. Zmienia go wymazanie flash albo wgranie obrazu scalonego od adresu 0 (obraz obejmuje pusty obszar NVS). Okno parowania po starcie jest otwarte 15 min (`CONFIG_CHIP_DISCOVERY_TIMEOUT_SECS`); niesparowany moduł otwiera je od nowa, więc da się go sparować w dowolnej chwili. Po odłączeniu w bramce (usunięcie ostatniej sieci Matter) moduł restartuje się, bo Bluetooth jest zwolniony po parowaniu, i znów czeka na parowanie z tym samym kodem. Bramka paruje C6 tak jak urządzenie Wi-Fi (`m2s_pair`, sieć Wi-Fi bramki).
2. **Certyfikat urządzenia (DAC).** Testowy z connectedhomeip (`CONFIG_EXAMPLE_DAC_PROVIDER`): DAC „Matter Dev DAC 0xFFF1/0x8000”, PAI „Matter Dev PAI 0xFFF1 no PID”, PAA „Matter Test PAA” oraz testowa deklaracja certyfikacji. Dlatego VID/PID dostawcy to 0xFFF1/0x8000. Sieć Matter jest prywatna, więc certyfikacja CSA nie jest potrzebna. Komisarz bramki **odrzuci** ten certyfikat bez zmiany w bramce: patrz [Atestacja przy parowaniu dostawcy](#atestacja-przy-parowaniu-dostawcy).
3. **Obsługa `QueryImage`:**
   - zapytanie do DCL o wersje modelu: `GET https://on.dcl.csa-iot.org/dcl/model/versions/{vid}/{pid}`, potem szczegóły wybranej wersji: `.../{vid}/{pid}/{softwareVersion}`;
   - wybór najnowszej wersji, w której `softwareVersionValid` jest prawdą, `otaUrl` nie jest puste, a obecna wersja urządzenia mieści się w zakresie `minApplicableSoftwareVersion`-`maxApplicableSoftwareVersion`;
   - pobranie pliku z `otaUrl` do partycji (HTTPS, przekierowania), sprawdzenie rozmiaru i sumy `otaChecksum` (typ z `otaChecksumType`, zwykle SHA-256);
   - odpowiedź `UpdateAvailable` z adresem BDX, gdy plik jest gotowy. Jeśli pobieranie jeszcze trwa: `Busy` z `DelayedActionTime`, wtedy urządzenie zapyta ponownie;
   - brak nowszej wersji: `NotAvailable`.
4. **BDX.** Wysyłka pliku z partycji, bloki do 1024 B. Jedna sesja naraz, kolejne zapytania dostają `Busy`. Gdy urządzenie potwierdzi blok, ale przez 40 s nie poprosi o następny, dostawca wysyła następny blok bez prośby, najwyżej jeden na przestój ([Pierwsza aktualizacja na sprzęcie](#pierwsza-aktualizacja-na-sprzęcie)).
5. **`ApplyUpdateRequest`.** Zawsze `Proceed`. O tym, czy aktualizować, decyduje bramka: wysyła `AnnounceOTAProvider` dopiero po kliknięciu w panelu.
6. **ACL.** Domyślnie ma tylko wpis administratora (bramki). Wpis dla urządzeń dopisuje bramka po parowaniu (patrz niżej).
7. **Dziennik na konsoli:** zapytania, pobieranie, postęp BDX, błędy. Przydaje się przy uruchamianiu.

Wgrywanie: ze strony wgrywania (sekcja „Moduł aktualizacji urządzeń (opcjonalny)”, osobne przyciski dla DevKitC i XIAO, widoczne dopiero w wydaniu z plikami dostawcy) albo `esptool write-flash 0x0 out/ota-provider/ota-provider-esp32c6.bin`.

### Jak dostawca odpowiada na `QueryImage`

Urządzenie czeka na odpowiedź ok. 2 s (`kExpectedIMProcessingTime` w connectedhomeip), a zapytania do DCL i pobranie pliku trwają dłużej. Dlatego dostawca odpowiada od razu, a pracę sieciową robi w tle:

1. Trwa zapytanie do DCL albo pobieranie: `Busy`, `DelayedActionTime` = 120 s.
2. Plik w partycji pasuje (ten sam VID/PID, wersja pliku wyższa niż wersja urządzenia, wersja urządzenia w zakresie `min/maxApplicableSoftwareVersion` z DCL): `UpdateAvailable` z adresem `bdx://<węzeł dostawcy>/m2s-<vid>-<pid>-<wersja>.ota`, wersją i tokenem. Jeśli trwa wysyłka do innego urządzenia: `Busy`.
3. Ten sam model i wersja urządzenia miały niedawno wynik „brak nowszej wersji” (pamiętany 1 h) albo błąd (10 min): `NotAvailable`.
4. W przeciwnym razie dostawca uruchamia w tle zapytanie do DCL i pobranie pliku, a urządzeniu odpowiada `Busy` (120 s). Nowego pliku nie zaczyna pobierać, dopóki trwa wysyłka starego.
5. Urządzenie bez BDX w `ProtocolsSupported`: `DownloadProtocolNotSupported`.

Urządzenia z `DefaultOTARequestor` z connectedhomeip po `Busy` pytają ponownie po `max(120 s, DelayedActionTime)`, najwyżej 3 razy. Pierwsza aktualizacja danego modelu trwa więc co najmniej 2 minuty dłużej niż kolejne. Plik zostaje w partycji także po restarcie C6 (opis w NVS, suma SHA-256 sprawdzana przy starcie). Jeśli plik pasuje do zapytania, dostawca nie pyta DCL drugi raz, nawet gdy w DCL jest już nowsza wersja; nowsza trafi do urządzenia przy następnej aktualizacji.

Wi-Fi dostawcy działa bez oszczędzania energii (`WIFI_PS_NONE`), włączane kilka sekund po starcie, gdy Bluetooth jest już zwolniony (przy działającym BLE ESP-IDF tego nie pozwala). Rezerwacja sesji BDX: po `UpdateAvailable` sesja czeka na urządzenie 90 s. Trwająca sesja jest zamykana po 6 min bez ruchu (sam BDX ma 5 min). Dostawca przyjmuje `StartOffset` z `ReceiveInit` i `BlockQueryWithSkip`, więc urządzenie może wznowić pobieranie, jeśli to obsługuje. Pobieranie zaczęte przez inny węzeł niż ten, który dostał `UpdateAvailable`, jest odrzucane.

### Konsola dostawcy

UART0 (115200 bodów, DevKitC: gniazdo „UART”, piny TX = GPIO16, RX = GPIO17; na C5: TX = GPIO11, RX = GPIO12) przyjmuje polecenia. Wbudowany port USB (DevKitC: gniazdo „USB”, XIAO: jedyne gniazdo) pokazuje ten sam dziennik, ale poleceń nie przyjmuje. Dlatego kod parowania pojawia się na konsoli sam. Linię kończy znak CR (Enter); po każdym poleceniu konsola wypisuje `Done` i znak zachęty `>`. Znaki wysłane w pierwszych sekundach po restarcie, zanim konsola wystartuje, giną.

| Polecenie | Działanie |
| --- | --- |
| `otap status` | plik w partycji (VID, PID, wersja, rozmiar, zakres wersji), postęp pobierania, sesja BDX, czy sparowany, wolna pamięć (wewnętrzna i PSRAM), od 0.1.36 adresy IPv6 Wi-Fi z rodzajem (link-local, ULA, globalny, nieprawidłowy) |
| `otap code` | kod parowania (QR i ręczny) |
| `otap erase` | usuwa plik z listy (następne zapytanie pobierze go od nowa) |
| `matter help`, `matter esp help` | polecenia connectedhomeip i ESP-Matter, np. `matter onboardingcodes ble`, `matter esp wifi connect <sieć> <hasło>`, `matter esp factoryreset`; `otap ...` działa też jako `matter esp otap ...` |

Adresy IPv6 (`otap_net.cpp`, od 0.1.36): moduł ogłasza w mDNS tylko adresy link-local, ULA (`fc00::/7`) i globalne (`2000::/3`). Polityka adresów minimal mDNS z connectedhomeip jest opakowana filtrem po starcie Matter. Powód: router z IPv6 włączonym w sieci lokalnej, ale bez prefiksu od operatora, potrafi ogłaszać prefiks `0:0:0:0::/64` (zakres zarezerwowany `::/8`). Moduł buduje z niego adres, a router graniczny bramki przyjmuje ten prefiks jako prefiks sieci Wi-Fi i nie ogłasza własnego ULA. Urządzenia Thread dostawały wtedy w DNS-SD tylko adres, pod który pakiety nie docierały (zgłoszenie z 14.12.2026: konsola modułu bez żadnego `Sigma1` od urządzenia w trakcie próby). Po zmianie adresu moduł ostrzega na konsoli o takim prefiksie i o braku adresu ULA albo globalnego. Bramka w tej sytuacji opisuje porażkę aktualizacji jako nieprawidłowy prefiks IPv6 z routera (`brdiag_bad_onlink_prefix()`). Od 0.1.37 router graniczny bramki pomija taki prefiks (łatka OpenThread `patches/ot-ra-reserved-prefix.py`, [Łatki](latki-ble.md)) i ogłasza własny prefiks ULA, więc moduł ma obok adresu z nieprawidłowego prefiksu adres ULA osiągalny z sieci Thread. Dane diagnostyczne pokazują wtedy pominięty prefiks z poradą naprawy routera.

Przycisk BOOT przytrzymany 10 s przywraca ustawienia fabryczne Matter (moduł znika z sieci bramki i czeka na parowanie).

Polecenia konsoli wykonuje wątek Matter (connectedhomeip przekazuje linię przez `ScheduleWork`), więc ich obsługa działa pod blokadą stosu CHIP i nie może jej brać drugi raz.

### Pierwsze uruchomienie (ESP32-C5)

13.12.2026, płytka ESP32-C5 (rev. v1.0, flash 16 MB, PSRAM 8 MB, mostek USB-UART CH340 na UART0), obraz `ota-provider-esp32c5.bin` wgrany po wymazaniu flash. Sprawdzone na konsoli UART0:

- start bez awarii i bez restartów: bootloader, tabela partycji (`otafile` 3392 KB od `0x4A0000`), PSRAM 8 MB, nowy kod parowania zapisany w NVS, Wi-Fi w trybie stacji (bez zapisanej sieci), serwer Matter, `dostawca OTA gotowy: klaster 0x0029 na endpoincie 0`;
- ogłaszanie do parowania: `CHIPoBLE advertising started` (przez 30 s co 25 ms, potem co 500 ms) i DNS-SD `_matterc._udp` z VID 0xFFF1, PID 0x8000 i dyskryminatorem z NVS;
- baner co 30 s z kodem QR i ręcznym; kod QR rozkodowany ręcznie zgadza się z kodem ręcznym i ogłaszanym dyskryminatorem (przepływ standardowy, parowanie przez BLE);
- polecenia `otap status`, `otap code`, `otap`, `matter esp otap status`, `matter help`, `matter esp help`.

Błędy znalezione przy tym i poprawione (dotyczą też C6):

- polecenia `otap ...` brały blokadę stosu CHIP, którą wątek Matter już trzymał: każde polecenie zawiesiłoby cały stos Matter;
- polecenie `otap` było dostępne tylko jako `matter esp otap` (konsola ESP-Matter dodaje polecenia pod `matter esp`); teraz jest też samo `otap`;
- okno parowania zamykało się 15 min po starcie i moduł przestawał się ogłaszać, choć baner dalej podawał kod; poprawka sprawdzona na C5 (okno otwiera się od razu ponownie, ogłaszanie przez Bluetooth wraca);
- po odłączeniu w bramce moduł nie wróciłby do parowania przez Bluetooth (Bluetooth zwolniony po pierwszym parowaniu); poprawka (restart) niesprawdzona, bo wymaga parowania;
- `scripts/build-ota-provider.sh` kopiował źródła z zachowaną datą (`cp -p`), więc budowa przyrostowa potrafiła pominąć zmieniony plik.

Nadal niesprawdzone (także na C5): przycisk BOOT, odłączenie w bramce, cokolwiek na C6. Wi-Fi, parowanie, ACL, `QueryImage`, DCL, pobieranie i BDX: [Pierwsza aktualizacja na sprzęcie](#pierwsza-aktualizacja-na-sprzęcie).

### Pierwsza aktualizacja na sprzęcie

13.12.2026: bramka testowa (ESP32-S3, firmware 0.1.29), dostawca na ESP32-C5 (jak wyżej, Wi-Fi tej samej sieci), żarówki IKEA KAJPLATS E27 WS G60 (VID 0x117C, PID 0x900A, Thread, zasilane z sieci) w wersji 1.0.28 (16777256). Plik 1.1.0 (16842752) z DCL ma 751 728 B.

Przebieg udanej aktualizacji (druga żarówka, zlecona przyciskiem w panelu, dostawca miał już plik w partycji):

| Czas | Co |
| --- | --- |
| 0 s | „Aktualizuj” w panelu: zlecenie, `AnnounceOTAProvider` przyjęte w 0,8 s, subskrypcja postępu |
| 0,9 s | urządzenie: Idle -> Querying; to zapytanie poszło starą sesją CASE (dostawca był wcześniej restartowany) |
| 53 s | błąd zapytania: zdarzenie `DownloadError` (z liczbą bajtów z poprzedniej, przerwanej próby) i Idle z powodem `Failure`; po 0,2 s urządzenie samo pyta ponownie nową sesją, bramka czeka dalej |
| 56 s | `QueryImage` -> `UpdateAvailable` (plik już w partycji), Querying -> Downloading |
| 56-360 s | BDX: 735 bloków po 1024 B w 304 s (ok. 2,5 KB/s), mediana czasu blok -> prośba o następny 0,36 s; postęp w panelu co 1% |
| 360 s | `ApplyUpdateRequest` -> `Proceed`, Downloading -> Applying |
| 391 s | urządzenie po restarcie; bramka odczytała `SoftwareVersion` = 16842752: sukces, opis urządzenia odświeżony (fw 1.1.0), wpis w historii (Pushover na bramce testowej wyłączony, wysyłka powiadomienia niesprawdzona) |

Pierwsza próba z plikiem nieobecnym w partycji: `QueryImage` -> `Busy` (powód `DelayByProvider`), w tle DCL (2 zapytania, ok. 5 s) i pobranie pliku z `ota.matter.ikea.com` (9 s, suma SHA-256 zgodna), po 120 s ponowne zapytanie urządzenia.

Błędy znalezione i poprawione:

- **TLS 1.3.** `ota.matter.ikea.com` przyjmuje tylko TLS 1.3 (na TLS 1.2 odpowiada alertem „protocol version”, w mbedtls `-0x7780`), a dostawca miał tylko TLS 1.2. DCL działało, pobieranie pliku nie. Poprawka: `CONFIG_MBEDTLS_SSL_PROTO_TLS1_3=y` w `ota-provider/sdkconfig.defaults` (program większy o ok. 48 KB, slot ma nadal 15% wolnego).
- **Bramka: porażka po pierwszej nieudanej próbie urządzenia.** Po restarcie dostawcy pierwsze zapytanie urządzenia kończy się błędem i Idle, a urządzenie samo pyta ponownie po chwili. Bramka kończyła wtedy aktualizację jako nieudaną i przestawała śledzić pobieranie, które właśnie trwało. Poprawka: po powrocie do Idle bez wgrania bramka czeka 2 min, czy urządzenie nie zacznie od nowa („urządzenie ponawia aktualizację samo”), i dopiero potem zgłasza porażkę. Sprawdzone.
- **Bramka: opis przerwanego pobierania.** Gdy urządzenie zrestartowało się w trakcie pobierania (stan Idle z atrybutu, bez zdarzenia), opis mówił o braku pliku u dostawcy; teraz „pobieranie przerwane (N%), urządzenie uruchomiło się ponownie albo straciło łączność”. Nieudane wpisy historii nie pokazują już wersji docelowej „0”.

Żarówki przestają pobierać w trakcie pliku. Na 8 prób pobierania 7 stanęło: po 5%, 42%, 48%, 72% (dwa razy), 81% i 92% pliku; ósma przeszła do końca. Za każdym razem tak samo: urządzenie potwierdza ostatni blok, ale nie prosi o następny (w liczniku wiadomości urządzenia brakuje jednej wiadomości, a urządzenie jej nie powtarza), po 5-6 min zgłasza `DownloadError` z powodem `TimeOut` i przy następnej próbie zaczyna od bajtu 0 (`DefaultOTARequestor` nie wznawia pobierania). Raz żarówka zrestartowała się w trakcie (42%), a raz zniknęła z sieci na stałe (81%) i nie wróciła przez ponad godzinę; to drugie zgłaszają też użytkownicy Home Assistant (KAJPLATS niedostępna w trakcie aktualizacji, wraca dopiero po odłączeniu zasilania). Próby po stronie dostawcy:

- blok 512 B zamiast 1024 B: nie pomógł (stanęło po 5%), wrócił 1024 B;
- Wi-Fi dostawcy bez oszczędzania energii: opóźnienie spadło z ok. 0,41 do 0,36 s, przestoje dalej się zdarzały (72%), zostaje;
- blok bez prośby po 40 s ciszy: pierwsza wersja nie wysłała bloku (wymiana czekała już na odpowiedź, `CHIP_ERROR_INCORRECT_STATE`), poprawiona wersja wysłała blok w późniejszej próbie, ale zawieszona żarówka go nie potwierdziła i potem zniknęła z sieci, więc **skuteczność obejścia jest nieznana**; od tej próby dostawca wysyła najwyżej jeden blok na przestój, a bramka sama ponawia nieudaną aktualizację ([Stan w bramce](#stan-w-bramce), ponawianie).

Pamięć w trakcie aktualizacji: bramka 141-142 KB wolnej pamięci wewnętrznej (minimum od startu 111 KB, największy blok 72 KB), stos `CHIP` 8,5 KB wolnego, stos serwera WWW 2,0-2,3 KB wolnego z 6 KB, bez zmian względem pracy bez aktualizacji. Dostawca: wyżej, w tabeli C5.

## Zmiany w bramce

### Parowanie i konfiguracja dostawcy

- Profil parowania `otaprovider` w `m2s_pair`: dostawca OTA nie tworzy kanałów SUPLA, bramka się nie restartuje. Numer węzła jest w NVS (`m2s/otaprov`, u64), więc wchodzi do kopii zapasowej (`m2s_backup` kopiuje całą przestrzeń `m2s`). Zrobione, opis w [Stan w bramce](#stan-w-bramce).
- Po parowaniu bramka zapisuje na C6 listę ACL (klaster 0x001F, atrybut `ACL`, endpoint 0). Zapisuje się całą listę, więc trzeba zachować wpis administratora:
  - wpis 1: `Administer`, `CASE`, podmiot = węzeł bramki (istniejący);
  - wpis 2: `Operate`, `CASE`, pusta lista podmiotów (każdy węzeł tej sieci Matter), cel = klaster 0x0029 na endpoincie 0.
  Pusta lista podmiotów pasuje do każdego węzła z tym samym trybem uwierzytelnienia w tej samej sieci Matter (fabric): tak działa `AccessControl::CheckACL` w connectedhomeip (podmioty są sprawdzane tylko, gdy lista nie jest pusta). Sprawdzone 13.12.2026 z dostawcą na C5: żarówka wysłała `QueryImage`.
- Odłączenie dostawcy: bramka kasuje klucz `otaprov` i wysyła do modułu `RemoveFabric` (`unpair` z ESP-Matter). Moduł wraca do oczekiwania na parowanie.

### Atestacja przy parowaniu dostawcy

Bramka sprawdza certyfikaty urządzeń w rejestrze DCL MainNet (`CONFIG_DCL_ATTESTATION_TRUST_STORE=y` w `gateway/sdkconfig.defaults.m2s`). Testowego PAA dostawcy („Matter Test PAA”, identyfikator klucza `6A:FD:22:77:1F:51:1F:EC:BF:16:41:97:67:10:DC:DC:31:A1:71:7E`) nie ma w DCL MainNet (zapytanie `dcl/pki/certificates?subjectKeyId=...` z 13.12.2026 zwraca pustą listę). Parowanie przez obecne `pairing_command` z ESP-Matter skończy się więc na etapie atestacji (`kPaaNotFound`). Testową deklarację certyfikacji bramka przyjmuje (`CONFIG_ESP_MATTER_COMMISSIONER_SUPPORT_TEST_CD` domyślnie włączone).

Rozwiązanie po stronie bramki (zrobione i sprawdzone z dostawcą na C5 13.12.2026): profil parowania dostawcy przekazuje do `PairDevice` parametry z `SetDeviceAttestationDelegate(...)`. Delegat w `OnDeviceAttestationCompleted` sprawdza, że VID/PID z atestacji to 0xFFF1/0x8000, i woła `ContinueCommissioningAfterDeviceAttestation(device, AttestationVerificationResult::kSuccess)`. Tak connectedhomeip pozwala kontrolerowi świadomie przyjąć urządzenie mimo błędu atestacji (`DeviceCommissioner::OnDeviceAttestationInformationVerification`). Zwykłe urządzenia dalej przechodzą pełną kontrolę. Opakowanie `pairing_command` z ESP-Matter składa `CommissioningParameters` samo i nie pozwala dodać delegata, więc profil dostawcy woła `DeviceCommissioner::PairDevice` bezpośrednio (`pair_provider` w `m2s_pair.cpp`), z odbiorcą wyników z `pairing_command`. Delegat ma `FailSafeExpiryTimeoutSecs()` = brak, więc po nieudanej kontroli atestacji connectedhomeip woła go od razu, bez przedłużania fail-safe (po udanej nie woła go wcale). VID/PID delegat bierze z odczytu BasicInformation (`AttestationDeviceInfo::BasicInformationVendorId/ProductId`). Gorsza droga to własny magazyn PAA z testowym PAA dla wszystkich parowań: testowy klucz jest publiczny, więc bramka przyjmowałaby każde urządzenie z testowym certyfikatem.

### Informacje o wersjach

- `m2s_devinfo` czyta dziś `SoftwareVersionString` (napis). Do porównań potrzebny jest liczbowy `SoftwareVersion` (klaster 0x0028, atrybut 0x0009). Zrobione: odczyt razem z resztą BasicInformation, zapis w osobnym kluczu NVS `devota`.
- Czy urządzenie ma klaster 0x002A na endpoincie 0: odczyt `ServerList` z Descriptor (0x001D). Urządzenia bez niego nie dają się aktualizować przez Matter i panel nie pokazuje dla nich przycisku. Zrobione (ten sam odczyt).
- Dostępna wersja do pokazania w panelu: bramka sama pyta DCL o VID i PID (lekkie zapytanie JSON, bufory w PSRAM, w tym samym zadaniu co sprawdzanie aktualizacji bramki, raz na dobę). Tylko przy sparowanym dostawcy (decyzja właściciela 13.12.2026): bez modułu bramka nie wysyła do DCL nic, a po sparowaniu pierwsze sprawdzenie rusza od razu. Dzięki temu bramka nie musi pytać C6, a C6 nie potrzebuje własnego klastra.

### Rozpoczęcie aktualizacji

1. Użytkownik klika „Aktualizuj” przy urządzeniu.
2. Urządzenie zasilane z sieci: bramka od razu wysyła `AnnounceOTAProvider` (klaster 0x002A, polecenie 0x00): `ProviderNodeID` = węzeł C6, `VendorID` = VID bramki, `AnnouncementReason` = `UpdateAvailable` (1), `Endpoint` = 0 (endpoint klastra 0x0029 na C6).
3. Urządzenie bateryjne z długim uśpieniem (LIT, np. BILRESA): śpi i nie odbierze polecenia. Panel prosi: „Naciśnij przycisk na pilocie”. Gdy przyjdzie zdarzenie z pilota (subskrypcja w `m2s_remote`), bramka od razu wysyła `StayActiveRequest`, a po nim `AnnounceOTAProvider`.

Nie wpisujemy `DefaultOTAProviders`. Wtedy urządzenia nie aktualizują się same w nocy, tylko po kliknięciu. Do decyzji, czy kiedyś dać opcję aktualizacji automatycznych.

### Budzenie urządzeń bateryjnych

- Typ urządzenia: klaster ICD Management (0x0046), `FeatureMap` (bit LIT) i `OperatingMode`.
- W czasie aktualizacji, dopóki `UpdateState` jest w stanie „Querying”, „DelayedOnQuery”, „Downloading” albo „Applying”: `StayActiveRequest` (polecenie 0x03, `StayActiveDuration` = 30000 ms) co 15 s. BILRESA obiecuje w odpowiedzi 30 s (`PromisedActiveDuration`). Następne polecenie wysyłamy po połowie obiecanego czasu.
- Ogólny limit czasu, np. 60 minut, potem przerwanie i komunikat.
- Przy słabej baterii (klaster Power Source, `BatPercentRemaining`) panel ostrzega przed startem. Przy BILRESA słabe baterie przerywały pobieranie na 452 bajtach.

### Postęp i wynik

- Subskrypcja na czas aktualizacji: atrybuty `UpdateState` (0x0002) i `UpdateStateProgress` (0x0003) klastra 0x002A.
- Zdarzenia `StateTransition`, `DownloadError` i `VersionApplied` do dziennika (`m2s_log`) i do panelu.
- Po restarcie urządzenia: nowy odczyt `SoftwareVersion` i porównanie z oczekiwaną wersją. To jest jedyny pewny dowód sukcesu.
- Jedna aktualizacja naraz w całej bramce (kolejka). Tak samo robi Home Assistant.
- Powiadomienie Pushover o zakończeniu (`m2s_notify`, zdarzenie „nowa wersja firmware”). Zrobione.

### Panel i konsola

- Strona „Aktualizacje urządzeń”. Zrobiona jako osobna strona `/ota-urzadzenia` (odnośnik na `/ota`). Zawartość: stan dostawcy (sparowany, online), lista urządzeń z obecną i dostępną wersją, przycisk „Aktualizuj”, pasek postępu, ostatni błąd.
- Konsola: `m2s ota list`, `m2s ota check`, `m2s ota start <węzeł>`, `m2s ota status`, `m2s ota stop`. Zrobione (także `m2s ota forget`), opis w [Konsola szeregowa](../informacje/konsola.md).
- Dane diagnostyczne (`/dev/diag.txt`): węzeł dostawcy, ostatnie aktualizacje i ich wynik. Zrobione (sekcja „Aktualizacje urządzeń (dostawca OTA)”, także wynik DCL i stan każdego urządzenia).

### Pamięć bramki

Szacunek: niewielki koszt w pamięci wewnętrznej. Polecenia i subskrypcje idą przez istniejący kontroler, a jego alokacje są w PSRAM (`CONFIG_CHIP_MEM_ALLOC_MODE_EXTERNAL`). Odpowiedzi DCL i bufory TLS trzymamy w PSRAM. Logika aktualizacji działa na stosie Matter albo w zadaniu ze stosem w PSRAM, o ile nie dotyka flash. Pomiar po wdrożeniu: [Pamięć RAM](pamiec.md#stan-bieżący).

## Stan w bramce

Kod z 13.12.2026 (wersja 0.1.29). Pliki:

| Plik | Zawartość |
| --- | --- |
| `gateway/main/m2s_ota.cpp`, `m2s_ota.h` | dostawca (węzeł, subskrypcja stanu online, ACL), sprawdzanie DCL, kolejka i przebieg aktualizacji, historia, konsola, sekcja danych diagnostycznych |
| `gateway/main/m2s_pair.cpp` | profil `otaprovider`: `PairDevice` z delegatem atestacji ([Atestacja przy parowaniu dostawcy](#atestacja-przy-parowaniu-dostawcy)) |
| `gateway/main/m2s_devinfo.cpp` | odczyt `SoftwareVersion`, `ServerList` z endpointu 0 i trybu ICD; rekordy `devota` |
| `gateway/main/m2s_web.cpp` | strona `/ota-urzadzenia`, ramka z odnośnikiem na `/ota`, sekcja w `/dev/diag.txt`, sprawdzanie DCL w zadaniu `m2s_upd` |
| `gateway/main/m2s_supla.cpp` | zgłoszenia do `m2s_ota`: urządzenie online, zdarzenie pilota (budzi urządzenie LIT), poziom baterii |
| `gateway/main/m2s_notify.cpp` | powiadomienie Pushover o wyniku (zdarzenie „nowa wersja firmware”, bez zmiany formatu NVS) |

**NVS** (przestrzeń `m2s`, więc w kopii zapasowej):

- `otaprov` (u64): numer węzła dostawcy; brak klucza = brak dostawcy.
- `devota` (blob, rekordy po 16 B, do 48): `node` u64, `version` u32 (`SoftwareVersion`), `flags` u8, 3 B zapasu. Bity `flags`: 0x01 wersja odczytana, 0x02 odczytano `ServerList` endpointu 0, 0x04 jest klaster 0x002A (OTA Requestor), 0x08 jest klaster 0x0046 (ICD Management), 0x10 urządzenie LIT (`OperatingMode` = LIT, a bez tego atrybutu bit LITS w `FeatureMap`). Rekord `devinfo` (96 B) bez zmian, więc edytor kopii (`webflasher/site/file.js`) dostał tylko opisy nowych kluczy.

Stan aktualizacji, wynik DCL, historia (8 ostatnich) i poziomy baterii są tylko w RAM (PSRAM) i giną przy restarcie.

**Wątki.** Logika działa w wątku Matter: zegar `SystemLayer` co 1 s i odpowiedzi kontrolera. Panel i konsola tylko zlecają (kolejka, flagi pod muteksem rekurencyjnym). Zapytania do DCL idą w zadaniu ze stosem w PSRAM (`m2s_upd` raz na dobę po sprawdzeniu wersji bramki, stos zwiększony z 6 do 8 KB; `m2s_dcl`, 8 KB, na żądanie i zaraz po sparowaniu dostawcy). Bez dostawcy (`otaprov` w NVS) `ota_dcl_check` od razu wraca, a „Sprawdź” w panelu i `m2s ota check` odmawiają; odłączenie dostawcy kasuje wyniki DCL z RAM. Odczyt `SoftwareVersion` i listy klastrów urządzeń (`m2s_devinfo`, raz na start bramki, tylko w sieci domowej) zostaje także bez dostawcy: kosztuje jeden odczyt na urządzenie, a po sparowaniu lista urządzeń i zapytanie DCL (najstarsza wersja modelu) są gotowe od razu. Te zadania nie dotykają flash: wynik trafia tylko do RAM. Zapis NVS (`otaprov`) robi wątek Matter po parowaniu albo serwer WWW przy odłączaniu.

**Dostawca.** Subskrypcja `SoftwareVersion` dostawcy (bez automatycznego wznawiania) wyznacza stan online: nawiązana = online, zerwana albo brak połączenia = offline, nowa próba co 30 s. Gdy dostawca jest online, a stan ACL nieznany, bramka czyta listę ACL (0x001F/0x0000), pomija wpisy innych sieci Matter (odczyt bez filtra sieci zwraca je bez pól), sprawdza, czy jest jej wpis `Administer` i czy wpis dla urządzeń już jest, i zapisuje całą listę z dopisanym wpisem `Operate`/`CASE`/bez podmiotów/cel 0x0029 na endpoincie 0. Bez wpisu administratora bramki nie zapisuje (zapis odebrałby jej dostęp). Po błędzie ponawia co 10 min, najwyżej 5 razy od startu.

**DCL.** Modele urządzeń z klastrem OTA Requestor (albo jeszcze bez odczytu listy klastrów), bez testowych VID 0xFFF1-0xFFF4, najwyżej 16 modeli. Dla modelu: lista wersji, potem szczegóły najwyżej 4 najnowszych, nowszych niż najstarsza wersja urządzeń tego modelu (najnowszej zawsze). JSON jest czytany ręcznie (bez cJSON, które bierze małe bloki z pamięci wewnętrznej). Wersja dostępna dla urządzenia: najnowsza z `softwareVersionValid`, niepustym `otaUrl` i obecną wersją w zakresie min-max (ta sama reguła co w dostawcy). Chwilowy błąd nie kasuje poprzedniego wyniku.

**Przebieg aktualizacji.** Przed startem: dostawca sparowany, online, ACL zapisane; urządzenie z odczytaną listą klastrów i klastrem 0x002A. Potem:

1. Urządzenie LIT: czekanie do 15 min na zdarzenie z urządzenia (zdarzenie pilota albo nawiązana subskrypcja), wtedy `StayActiveRequest` (30000 ms), w jego odpowiedzi `AnnounceOTAProvider`. Brak odpowiedzi na `AnnounceOTAProvider` wraca do czekania na przycisk.
2. Subskrypcja `UpdateState`, `UpdateStateProgress` i zdarzeń klastra 0x002A (zdarzenia pilne, automatyczne wznawianie, bo urządzenie restartuje się po wgraniu). Zdarzenia z pierwszego raportu (sprzed tej aktualizacji) są pomijane po numerze zdarzenia.
3. `AnnounceOTAProvider`: `ProviderNodeID` = dostawca, `VendorID` = `CONFIG_ESP_MATTER_CONTROLLER_VENDOR_ID`, `AnnouncementReason` = 1, `Endpoint` = 0.
4. Urządzenie LIT: `StayActiveRequest` co 15 s (albo po połowie obiecanego czasu) aż do wgrywania.
5. `UpdateState` Querying/DelayedOnQuery/Downloading: etap „w toku”; Applying albo zdarzenie `VersionApplied`: odczyt `SoftwareVersion` co 20 s. Wersja wyższa niż przed aktualizacją = sukces (także gdy przyjdzie z odczytu co minutę przy zerwanej subskrypcji). Powrót do Idle bez wgrywania = porażka z opisem (powód ze `StateTransition`, `DownloadError`), ale dopiero po 2 min: jeśli w tym czasie urządzenie samo zacznie od nowa (Querying), aktualizacja trwa dalej.
6. Limity: 10 min od ogłoszenia do pierwszego zapytania urządzenia, 20 min od wgrywania do nowej wersji, 60 min jedna próba, 4 h całe zlecenie (przy 5 próbach po ok. 15 min to ok. 75 min plus zapas na kilka powrotów urządzenia offline, do 30 min każdy). Po sukcesie bramka odczytuje opis urządzenia od nowa (nowa wersja w panelu, w `m2s info` i w NVS).

**Ponawianie** (decyzja właściciela 13.12.2026, po przestojach BDX żarówek KAJPLATS). Zlecenie ma do 5 prób (stała `kAttemptsMax`; pierwotnie 3, zmienione decyzją właściciela 13.12.2026). Koniec próby jest klasyfikowany:

| Koniec próby | Rodzaj | Co dalej |
| --- | --- | --- |
| Idle po `DownloadError`, po Downloading (także restart urządzenia w trakcie, Idle z samego atrybutu), powód `Failure` albo `TimeOut` | przejściowy | po 2 min czekania, czy urządzenie nie ponowi samo, kolejna próba |
| Urządzenie offline (`m2s_supla`) ponad 5 min w trakcie zapytania lub pobierania | przejściowy | kolejna próba, start po powrocie online |
| Brak zapytania urządzenia w 10 min od `AnnounceOTAProvider` | przejściowy | kolejna próba |
| Brak połączenia przy `AnnounceOTAProvider`, a bramka widzi urządzenie jako offline | przejściowy, bez zużycia próby | czekanie na powrót online; urządzenie „online”, które nie odbiera, zużywa próbę |
| Idle z powodem `Success` bez pobierania (dostawca: `NotAvailable`), `DelayByProvider`, polecenie odrzucone, brak dostawcy/ACL, brak przycisku (LIT), brak nowej wersji 20 min po wgraniu, 60 min próby, „Przerwij” | trwały | wynik końcowy |

Przejściowa porażka nie trafia do historii ani do powiadomienia: zlecenie wraca na **koniec kolejki** z kolejnym numerem próby i z przerwą 60 s, więc ponawiane zlecenie nie zagładza następnych (każde zlecenie przed nim dostaje swoją próbę). Kolejka wybiera wpis, który może ruszyć (po przerwie i z urządzeniem online albo o nieznanym stanie), z pierwszeństwem dla modelu (VID/PID) ostatnio rozpoczętej aktualizacji: dostawca trzyma jeden plik, więc zmiana modelu kosztuje nowe pobieranie i `Busy` 120 s. Gdy wpis tego samego modelu czeka tylko na koniec przerwy przed ponowieniem, kolejka nie zaczyna innego modelu (czeka najwyżej 60 s). Limit 4 h zlecenia liczy się od początku pierwszej próby, nie od wstawienia do kolejki. Zmiany kolejności i aktualizacja zbiorcza z 13.12.2026 są niesprawdzone na sprzęcie w pełnym przebiegu. Wpis urządzenia offline czeka najwyżej 30 min (potem wynik końcowy „offline przez 30 minut”) i nie blokuje innych. Stan online bramka zna z `m2s_supla` (`ota_on_online`, tablica 48 węzłów w PSRAM). Wynik końcowy: jeden wpis historii z liczbą prób i czasem od zlecenia, jedno powiadomienie. Panel, `m2s ota status` i `/dev/diag.txt` pokazują „próba N z 5” (liczba z `kAttemptsMax`), powód porażki poprzedniej próby i stan wpisów kolejki. Formaty NVS bez zmian; kolejka z ponowieniami jest tylko w PSRAM i ginie przy restarcie bramki. Dostawca wysyła najwyżej jeden blok bez prośby na przestój (wcześniej 3): w próbie 13.12.2026 zawieszona żarówka nie potwierdziła wysłanego bloku (MRP bez potwierdzenia), więc kolejne bloki szłyby z pominięciem niepotwierdzonego.

Jedna aktualizacja naraz, kolejka do 32 węzłów (`kQueueMax`; stan dla panelu i konsoli ma pierwsze 8 wpisów i liczbę wszystkich). Aktualizacja zbiorcza w panelu (pola wyboru, przyciski typów, akcja `bulk` z listą węzłów) to wiele zwykłych zleceń naraz (`ota_request_bulk`). „Przerwij” kończy śledzenie i czyści kolejkę; urządzenie, które już pobiera, może dokończyć samo. Ostrzeżenie o baterii w panelu przy urządzeniu LIT z baterią do 30%.

**Odstępstwa od planu.**

- Przycisk „Aktualizuj” jest też przy urządzeniach bez wyniku DCL, z błędem DCL albo bez pliku w DCL: dostawca i tak pyta DCL sam, a odpowiedź „brak aktualizacji” wraca do panelu jako wynik. Gdy dostawca nie jest gotowy, przycisk zostaje, a bramka odrzuca zlecenie z powodem.
- Strona jest osobna (`/ota-urzadzenia`, odnośnik na `/ota`), bez pozycji w nawigacji.
- Powiadomienie o wyniku używa istniejącego zdarzenia „nowa wersja firmware” (bit 0x08), żeby nie zmieniać formatu `NotifyConfig`.
- Bramka nie sprawdza rozmiaru pliku względem płytki dostawcy (nie zna jej); panel pokazuje rozmiar z DCL i limity obu płytek.
- Historia aktualizacji jest tylko w RAM.

## Rozpoznanie (etap 0)

Stan na 13.12.2026. Źródła ESP-Matter z obrazu `espressif/esp-matter:release-v1.6_idf_v5.5.5` (ten sam, którym budujemy bramkę), zapytania do DCL MainNet (`https://on.dcl.csa-iot.org`).

### Co jest w ESP-Matter 1.6

- Przykład `examples/ota_provider` jest i buduje się na ESP-IDF 5.5.5. Używa komponentu `components/esp_matter_ota_provider` (`EspOtaProvider`, `OtaBdxSender`), który pyta DCL (`/dcl/model/versions/{vid}/{pid}` i `/dcl/model/versions/{vid}/{pid}/{wersja}`) i wysyła plik przez BDX. Lista układów przykładu nie zawiera ESP32-C6, ale to tylko domyślna lista w `CMakeLists.txt`.
- Komponentu nie użyliśmy, bo:
  - nie zapisuje pliku: przekazuje strumień HTTPS prosto do BDX, więc każde urządzenie pobiera plik z internetu od nowa, a zerwanie Wi-Fi w trakcie przerywa aktualizację;
  - nie sprawdza `otaFileSize` ani `otaChecksum` i nie pomija wersji z pustym `otaUrl`;
  - wstrzymuje odpowiedź na `QueryImage` na czas zapytań HTTPS do DCL, a urządzenie czeka na nią ok. 2 s;
  - ma bufor 1 KB na odpowiedź JSON, a rezerwacja sesji BDX nie wygasa, jeśli urządzenie nie zacznie pobierania.
- Z gotowych części korzystamy: węzeł i parowanie z ESP-Matter, serwer klastra 0x0029 z connectedhomeip (`OTAProviderDelegate`), sesja BDX (`bdx::Responder`, `TransferSession`, `MakeURI`), parser nagłówka pliku (`OTAImageHeaderParser`), klient HTTPS z ESP-IDF z wbudowanym zestawem certyfikatów, cJSON, konsola ESP-Matter. Układ zapytań do DCL jest wzięty z komponentu.

### Odpowiedzi DCL

`GET /dcl/model/versions/4476/{pid}` zwraca listę wersji (`modelVersions.softwareVersions`), a `GET /dcl/model/versions/4476/{pid}/{wersja}` szczegóły wersji (`modelVersion`). Nazwy pól potwierdzone: `softwareVersion`, `softwareVersionString`, `softwareVersionValid`, `otaUrl`, `otaFileSize`, `otaChecksum`, `otaChecksumType`, `minApplicableSoftwareVersion`, `maxApplicableSoftwareVersion`, `cdVersionNumber`, `releaseNotesUrl`. Uwaga: `otaFileSize` przychodzi jako napis (`"858117"`), nie liczba. Nieznany model albo brak wersji: HTTP 404.

| Model (VID 4476 = IKEA) | PID | Wersje w DCL | Plik najnowszej |
| --- | --- | --- | --- |
| BILRESA scroll wheel | 32768 (0x8000) | 1.8.7 (17301511, bez `otaUrl`), 1.9.15 (17367055) | 858 117 B, dla wersji 17301509-17367054 |
| KAJPLATS E27 WS G60 clear 470lm | 36874 (0x900A) | 1.0.28 (16777256, bez `otaUrl`), 1.1.0 (16842752) | 751 728 B, dla wersji 0-16842751 |
| KAJPLATS GU10 WS 575lm | 36866 (0x9002) | 1.1.0 (16842752, bez `otaUrl`), 1.2.0 (16908288) | 797 428 B, dla wersji 0-16908287 |

- Pliki leżą na `https://ota.matter.ikea.com/files/...`. Plik KAJPLATS E27 1.1.0 pobrany próbnie: HTTP 200 bez przekierowania, rozmiar zgodny z DCL, SHA-256 zgodna z `otaChecksum` (base64, `otaChecksumType` = 1, czyli SHA-256), nagłówek zaczyna się od `1E F1 EE 1B` (plik Matter OTA).
- Certyfikaty: `ota.matter.ikea.com` prowadzi do GTS Root R4, `on.dcl.csa-iot.org` do Amazon Root CA 1. Oba są w zestawie certyfikatów ESP-IDF, którego używa dostawca.
- Rozmiar pliku BILRESA w DCL (858 117 B) różni się od podanego w zgłoszeniu Home Assistant (858 020 B). Dostawca porównuje z DCL.
- Wpisy z pustym `otaUrl` występują w DCL, więc dostawca je pomija (bierze najnowszą wersję z `softwareVersionValid` i niepustym `otaUrl`, dla której wersja urządzenia mieści się w zakresie).

### Co jest sprawdzone

| Co | Jak | Stan |
| --- | --- | --- |
| Budowa `ota-provider` dla obu płytek, obrazy scalone | `scripts/build-ota-provider.sh` | sprawdzone (lokalnie) |
| Budowa wariantu ESP32-C5, pliki wydania i manifest strony wgrywania | `scripts/build-ota-provider.sh all`, `make-release-assets.sh` z `M2S_REQUIRE_OTA_PROVIDER=1`, `prepare-gateway-firmware.sh`, strona z atrapami manifestów w Chromium (komplet, bez C5, bez C6, bez żadnego) | sprawdzone lokalnie 13.12.2026; w CI jeszcze nie uruchomione |
| Pola i ścieżki DCL, pliki IKEA, suma SHA-256 | zapytania `curl` | sprawdzone |
| Brak testowego PAA w DCL MainNet | zapytanie `dcl/pki` | sprawdzone |
| Pusta lista podmiotów w ACL | kod connectedhomeip, `QueryImage` od żarówki | sprawdzone 13.12.2026 (C5) |
| Start, ogłaszanie BLE i DNS-SD, kod parowania, konsola | ESP32-C5, konsola UART0 ([Pierwsze uruchomienie](#pierwsze-uruchomienie-esp32-c5)) | sprawdzone 13.12.2026 (tylko C5) |
| Start na C6, Wi-Fi, parowanie, antena XIAO | | niesprawdzone na sprzęcie |
| Wi-Fi, parowanie przez bramkę z delegatem atestacji, ACL | ESP32-C5 i bramka testowa | sprawdzone 13.12.2026 (C5) |
| `QueryImage` (`Busy`, `UpdateAvailable`), DCL i pobieranie HTTPS do partycji, BDX, `ApplyUpdateRequest` | ESP32-C5, żarówki KAJPLATS E27 1.0.28 -> 1.1.0 ([Pierwsza aktualizacja na sprzęcie](#pierwsza-aktualizacja-na-sprzęcie)) | sprawdzone 13.12.2026 (C5) |
| Odłączenie dostawcy w bramce: `RemoveFabric`, restart dostawcy po 2 s, ponowne ogłaszanie przez BLE z tym samym kodem, ponowne parowanie (nowy numer węzła), ACL i pierwsze sprawdzenie DCL po parowaniu | ESP32-C5 i bramka testowa, „Odłącz dostawcę” w panelu, potem formularz z kodem z adresu | sprawdzone 13.12.2026 (C5). Uwaga: przy parowaniu dostawca wypisał „okno parowania zamknięte bez parowania: otwieram je ponownie” (okno zamyka się już po ustanowieniu sesji PASE, a tabela fabric jest jeszcze pusta); parowanie i tak doszło do końca |
| Przycisk BOOT (przywrócenie ustawień fabrycznych) | | niesprawdzone na sprzęcie |
| Strona wgrywania: rozpoznawanie kodu i stanu dostawcy w konsoli (`otap-code.js`), ramka kodu, podpowiedzi, przejście do panelu (`#kod=...`) | logika w Node na prawdziwych zapisach konsoli C5 (start niesparowany i sparowany, `otap status`, `otap code`, odłączenie i ponowne parowanie); ramka w Chromium na tych zapisach z atrapą portu Web Serial; kod odczytany tą logiką z konsoli C5 użyty do parowania | sprawdzone 13.12.2026 (C5); prawdziwy port Web Serial w Chrome, C6 i XIAO ESP32-C6 z samym USB niesprawdzone |
| Panel bramki: kod z fragmentu adresu w formularzu dostawcy, usunięcie fragmentu, zły format, dostawca już sparowany, fragment po logowaniu HTTP Basic | bramka testowa, Chromium | sprawdzone 13.12.2026; przekierowanie na `/haslo` (bramka bez hasła) tylko analizą |
| Anonimizacja zakładki Debug: kod QR i ręczny, dyskryminator, nazwa sieci przy parowaniu | test w Node na tych samych zapisach i zapisie konsoli bramki z parowania | sprawdzone 13.12.2026 |
| Wgrywanie ze strony wgrywania | | niesprawdzone na sprzęcie |
| Bramka: `SoftwareVersion`, klaster 0x002A, tryb LIT w `devota` | bramka testowa, 16 urządzeń IKEA i Sonoff | sprawdzone 13.12.2026 |
| Bramka: sprawdzanie DCL i wybór dostępnej wersji | bramka testowa, 9 modeli (np. KAJPLATS E27 1.0.28 -> 1.1.0, GU10 1.1.0 -> 1.2.0, BILRESA -> 1.9.15) | sprawdzone 13.12.2026 |
| Bramka: strona `/ota-urzadzenia` bez dostawcy, odmowy z powodem, dane diagnostyczne | bramka testowa | sprawdzone 13.12.2026 |
| Bramka bez dostawcy po zmianie „zapytania do DCL tylko przy sparowanym dostawcy”: `/ota-urzadzenia` tylko z opisem i formularzem parowania, `m2s ota check` odmawia, `m2s ota status` i dane diagnostyczne: „DCL: nie sprawdzam (brak dostawcy)”, w dzienniku brak zapytań do DCL | bramka testowa świeżo po wymazaniu flash (0.1.28-24-g5f3f79f) | sprawdzone 13.12.2026 |
| Dostawca z kopii zapasowej: po odtworzeniu kopii bramka widzi sparowany moduł (online po ok. 30 s, ACL zapisane) bez ponownego parowania | bramka testowa, dostawca C5, dwa odtworzenia | sprawdzone 13.12.2026 |
| Bramka: parowanie dostawcy z delegatem atestacji (błąd atestacji 101 `kPaaNotFound` przyjęty), stan online, odczyt i zapis ACL | bramka testowa, dostawca C5 | sprawdzone 13.12.2026 |
| Bramka: `AnnounceOTAProvider`, subskrypcja postępu, stany i zdarzenia, kolejka (druga żarówka czekała na pierwszą), przerwanie, potwierdzenie wersji odczytem `SoftwareVersion`, odświeżenie opisu, historia, panel i konsola w trakcie | bramka testowa, KAJPLATS E27 | sprawdzone 13.12.2026 |
| Bramka, ponawianie: urządzenie offline ponad 5 min w trakcie pobierania uznane za próbę przejściową (wtedy jeszcze z limitem 3 prób: próba 1 z 3, wpis „ponowienie, próba 2 z 3, czeka, aż urządzenie będzie online” w panelu, `m2s ota status` i diagnostyce, bez wpisu historii); zlecenie dla urządzenia offline czeka w kolejce i rusza samo po jego powrocie (1258: 6 min czekania, potem pobieranie bez przestoju, 1.0.28 → 1.1.0); historia z liczbą prób | bramka testowa, KAJPLATS E27 | sprawdzone 13.12.2026 |
| Bramka, ponawianie: druga i trzecia próba wykonana do końca, ponowienie po `DownloadError`/`TimeOut`, przerwa 60 s, kolejność z innymi zleceniami, limit 30 min offline, czekanie po braku połączenia przy `AnnounceOTAProvider`, jedno powiadomienie na zlecenie | | niesprawdzone na sprzęcie (restart bramki po zmianie programu skasował kolejkę z próbą 2) |
| Dostawca: blok bez prośby po 40 s przestoju | dostawca C5, KAJPLATS E27 | wysłany, ale żarówka już nie odpowiadała (zawieszona, potem offline); skuteczność nieznana. Teraz jeden na przestój |
| Bramka: `StayActiveRequest` i budzenie urządzeń LIT, powiadomienie Pushover o wyniku | | niesprawdzone na sprzęcie |

## Etapy

Każdy etap kończy się sprawdzeniem na sprzęcie.

| Etap | Zakres | Gotowe, gdy | Stan |
| --- | --- | --- | --- |
| 0. Rozpoznanie | przykład dostawcy w ESP-Matter 1.6, zapytanie do DCL o BILRESA i żarówkę IKEA, rozmiary plików | wiadomo, z czego budujemy i ile flash trzeba na C6 | zrobione 13.12.2026 ([Rozpoznanie](#rozpoznanie-etap-0)) |
| 1. Dostawca na C6 | `ota-provider/` buduje się i startuje, Wi-Fi, ogłoszenie do parowania | C6 sparowany przez `chip-tool` albo bramkę | firmware napisany, budowa przechodzi lokalnie (krok w workflow `firmware` dodany, jeszcze nie uruchomiony); wariant ESP32-C5 sparowany przez bramkę i działa (13.12.2026), od tego dnia oficjalny (wydania, strona wgrywania); C6 **niesprawdzone na sprzęcie** |
| 2. Ręczna aktualizacja | bramka: parowanie dostawcy, zapis ACL na C6, `m2s ota start` wysyła `AnnounceOTAProvider` | żarówka zasilana z sieci aktualizuje się, nowa wersja widoczna w `m2s info` | zrobione 13.12.2026 z dostawcą na ESP32-C5: KAJPLATS E27 1.0.28 -> 1.1.0; żarówki często przerywają pobieranie (błąd urządzenia; skuteczność obejścia w dostawcy nieznana, bramka ponawia próbę sama) |
| 3. Postęp | subskrypcja `UpdateState` i zdarzeń, `m2s ota status`, kolejka | postęp i błędy widać na konsoli, druga aktualizacja czeka na pierwszą | zrobione 13.12.2026 (sprawdzone na bramce testowej: postęp co 1%, opisy błędów, kolejka, ponowienie przez urządzenie) |
| 4. Urządzenia bateryjne | wykrycie LIT, start po naciśnięciu przycisku, `StayActiveRequest` | BILRESA aktualizuje się do końca | kod napisany 13.12.2026; wykrycie LIT sprawdzone (4 piloty BILRESA); budzenie i `StayActiveRequest` **niesprawdzone na sprzęcie** |
| 5. Panel i wydanie | strona w panelu, wersje z DCL, kopia zapasowa, dokumentacja w „Instrukcji”, wgrywanie C6 ze strony wgrywania | funkcja opisana i dostępna dla użytkowników | strona `/ota-urzadzenia`, sprawdzanie DCL, dane diagnostyczne i opis w „Instrukcji” zrobione 13.12.2026 (panel sprawdzony też z dostawcą w trakcie aktualizacji); wgrywanie C6 ze strony zrobione (sekcja „w przygotowaniu”), niesprawdzone na płytce |

## Ryzyka i otwarte pytania

- **Własny kod dostawcy.** Przykład z ESP-Matter był za słaby (patrz [Rozpoznanie](#rozpoznanie-etap-0)), więc logika `QueryImage`, pobieranie i BDX z partycji są napisane od nowa na bazie `OTAProviderDelegate` i `bdx::Responder`. Na ESP32-C5 działa (pierwsza aktualizacja 13.12.2026); na C6 jeszcze nie uruchamiany.
- **Pamięć RAM C6.** Statycznie zajęte 228 KB z 452 KB (raport `idf.py size`). Ile zostaje na stercie przy Wi-Fi, Matter i połączeniu TLS w trakcie pobierania, trzeba zmierzyć na płytce (`otap status` pokazuje wolną pamięć). Na C5 po starcie, bez Wi-Fi i przed parowaniem, zostaje ok. 56 KB pamięci wewnętrznej, w pracy 81-86 KB, ale pobieranie HTTPS (TLS 1.3) zbija minimum do ok. 15 KB.
- **Producenci spoza DCL.** Urządzenia, których producent nie publikuje `otaUrl`, nie dostaną aktualizacji tą drogą. Panel powinien to mówić wprost („producent nie udostępnia aktualizacji w DCL”).
- **Rozmiar plików.** Na XIAO C6 plik większy niż 1600 KB się nie zmieści (DevKitC: 3392 KB). Dostawca odrzuca taki plik przed pobraniem (komunikat na konsoli, potem `NotAvailable`). Panel powinien to sprawdzić przed startem (`otaFileSize` z DCL), ale nie zna płytki dostawcy: C6 musiałby ją podawać (np. w `NodeLabel`).
- **Czas.** Urządzenia bateryjne pobierają plik przez Thread wolno, BILRESA (858 KB) może zająć kilkanaście minut lub więcej. Przerwanie łączności zaczyna pobieranie od zera (`DefaultOTARequestor` nie wznawia).
- **Przestoje BDX po stronie urządzenia.** Żarówki KAJPLATS 1.0.28 w 7 z 8 prób przestały prosić o kolejne bloki ([Pierwsza aktualizacja na sprzęcie](#pierwsza-aktualizacja-na-sprzęcie)); jedna zniknęła z sieci do odłączenia zasilania. Skuteczność obejścia dostawcy (jeden blok bez prośby po 40 s) jest nieznana. Bramka ponawia nieudaną aktualizację do 5 prób ([Stan w bramce](#stan-w-bramce), ponawianie); kolejna próba zaczyna od zera, więc szansa na sukces zależy od długości pliku.
- **Znane problemy BILRESA:** przerwanie na 452 bajtach przy słabych bateriach, nieudane wgrywanie po pobraniu. Pomagały świeże baterie alkaliczne, pilot blisko routera granicznego i wyjęcie baterii na 30 s. Uwzględnić w komunikatach panelu.
- **Bezpieczeństwo.** Urządzenie samo sprawdza podpis pliku, więc zły plik nie zostanie wgrany. Sumę z DCL i tak sprawdzamy na C6, żeby nie wysyłać uszkodzonego pliku.
- **Dostępność C6.** Gdy C6 jest offline, bramka odrzuca „Aktualizuj” z powodem, a panel pokazuje stan dostawcy.
- **Zapis ACL.** Bramka zapisuje całą listę ACL jednym zapisem (mieści się w jednej wiadomości). Gdyby lista była dłuższa i kontroler podzielił zapis na części, pierwsza część (pusta lista) odebrałaby bramce prawo administratora przed dopisaniem reszty. Przy dwóch-trzech wpisach to nie grozi; na bramce testowej zapis przeszedł jedną wiadomością w ok. 1 s (lista z wpisem bramki i wpisem dla urządzeń).

## Źródła

- [ha-bilresa-updater](https://github.com/CaelanBorowiec/ha-bilresa-updater): budzenie BILRESA przez `StayActiveRequest` w czasie OTA.
- [home-assistant/core#182955](https://github.com/home-assistant/core/issues/182955): BILRESA 1.9.15 z DCL, błąd na 452 bajtach, rozmiar pliku 858020 B (DCL podaje 858117 B), VID 4476, PID 32768.
- [Wątek na forum Home Assistant](https://community.home-assistant.io/t/ikea-1-9-15-update-for-bilresa-fails/1009674?page=2): obejścia przy nieudanych aktualizacjach BILRESA.
