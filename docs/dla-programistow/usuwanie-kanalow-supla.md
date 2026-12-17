# Usuwanie kanałów w SUPLA - jak to zaimplementować

Opis mechanizmu, który pozwala usuwać pojedyncze kanały urządzenia w SUPLA Cloud bez kasowania całego urządzenia. Wdrożony w wersji Linux (`matter2supla-linux-device`) 2026-12-17 i sprawdzony tam na prawdziwym serwerze SUPLA. W bramce ESP wdrożony 2026-12-17 (firmware od 0.1.39); stan i różnice: [Bramka ESP](#bramka-esp-stan-wdrożenia). Instrukcja dla użytkownika: [Kanały, usuwanie kanałów SUPLA](../instrukcja/kanaly.md#usuwanie-kanałów-supla).

Źródło wiedzy: analiza kodu `SUPLA/supla-core`, `SUPLA/supla-cloud`, `SUPLA/supla-device` i `lsroka76/Z2S_Library` (Z2S robi dokładnie to samo). Przed użyciem sprawdź nazwy i sygnatury w tej wersji `supla-device`, z którą budujesz bramkę.

## Dotychczasowe założenie jest nieaktualne

Zakładaliśmy: kolejność kanałów jest trwała, kanału nie da się usunąć, a „Konflikt kanałów” kończy się usunięciem całego urządzenia z Cloud razem z historią. Na aktualnym serwerze (sprawdzone na Cloud 26.11.01) tak nie jest:

- serwer porównuje kanały po **numerze** i **typie**; luki w numeracji są dozwolone,
- kanał, który wywołał konflikt, da się usunąć w Cloud pojedynczo (zmiana w Cloud z 2024-06),
- z dwiema flagami urządzenia każdy kanał ma w Cloud działający przycisk „Usuń”, a urządzenie dowiaduje się o usunięciu przy następnej rejestracji.

Nadal obowiązuje: typu kanału pod istniejącym numerem zmienić nie wolno.

## Jak działa serwer

Rejestracja (`supla-core`, `abstract_register_device.cpp`, `add_channels()`):

- kanał wysłany przez urządzenie jest szukany po numerze; inny typ pod tym numerem = konflikt,
- numer nieznany serwerowi jest dopisywany jako nowy kanał, chyba że urządzenie ma ustawioną blokadę `channel_addition_blocked` - wtedy konflikt,
- liczba kanałów w bazie różna od liczby wysłanych = konflikt (czyli kanał, którego urządzenie przestało wysyłać, a w bazie nadal jest).

Przy konflikcie i protokole >= 25 urządzenie dostaje `TSD_SuplaRegisterDeviceResult_B` z raportem: jeden bajt na numer kanału (bit 0 = kanał istnieje na serwerze, bit 1 = zły typ), do najwyższego numeru w bazie. Serwer zapisuje też przy kanale `conflict_details`, przez co kanał staje się usuwalny w Cloud.

Usunięcie w Cloud (`supla-cloud`, `IODeviceChannel::isDeletable()`): kanał jest usuwalny, gdy ma `conflictDetails` ALBO urządzenie ma flagę `SUPLA_DEVICE_FLAG_ALWAYS_ALLOW_CHANNEL_DELETION` (0x1000) ALBO kanał ma flagę `SUPLA_CHANNEL_FLAG_ALWAYS_ALLOW_CHANNEL_DELETION` (0x0200). Po usunięciu:

- jeśli urządzenie ma flagę `SUPLA_DEVICE_FLAG_BLOCK_ADDING_CHANNELS_AFTER_DELETION` (0x2000), Cloud ustawia `channel_addition_blocked` - blokuje to dopisywanie **wszystkich** nowych kanałów do pierwszej udanej rejestracji,
- serwer zrywa połączenie urządzenia, więc rejestruje się ono od nowa,
- razem z kanałem znikają kanały o tym samym `subDeviceId` (jeśli jest używany).

Protokół nie ma polecenia „usuń kanał” w żadną stronę. Urządzenie dowiaduje się o usunięciu wyłącznie z raportu konfliktu.

## Co trzeba zrobić w firmware

W `supla-device` wszystko już jest (flagi od protokołu 25, flaga kanału od 27). Wzorzec w samej bibliotece: `src/supla/sensor/multi_ds_handler_base.cpp`.

**Wersja protokołu w `SuplaDevice.begin()` musi być co najmniej 25.** `begin()` bez argumentu to 23: urządzenie rejestruje się wtedy starym wywołaniem (`REGISTER_DEVICE_F`), serwer odpowiada na konflikt samym kodem błędu bez raportu, resolver nie jest wołany i urządzenie zostaje offline, nie wiedząc, który kanał usunięto. Wersja Linux i bramka ESP używają 28 (`wire_proto=28` w dzienniku supla-device). Skutki podniesienia z 23: od 25 rejestracja `REGISTER_DEVICE_G` z kanałami `TDS_SuplaDeviceChannel_E` (dochodzi `SubDeviceId`, u nas 0), od 28 serwer czyta listę funkcji kanałów świateł jako `RGBW_FuncList` (bity `SUPLA_RGBW_BIT_FUNC_*`, które `supla-device` i bramka i tak ustawiają).

1. **Flagi urządzenia** przed pierwszą rejestracją:

    ```cpp
    SuplaDevice.addFlags(SUPLA_DEVICE_FLAG_ALWAYS_ALLOW_CHANNEL_DELETION |
                         SUPLA_DEVICE_FLAG_BLOCK_ADDING_CHANNELS_AFTER_DELETION);
    ```

    Bez drugiej flagi usunięty kanał wróci przy następnej rejestracji jako NOWY kanał (nowe ID, bez historii i ustawień), bo urządzenie nadal go wysyła.

2. **Obsługa raportu konfliktu**: klasa dziedzicząca po `Supla::Device::ChannelConflictResolver` (`src/supla/device/channel_conflict_resolver.h`), rejestrowana przez `SuplaDevice.addChannelConflictResolver(...)`. Nie używaj `setChannelConflictResolver` - czyści listę i wyrzuca inne resolvery. Metoda `onChannelConflictReport(report, size, invalidType, missingOnServer, missingOnDevice)` dostaje surowy raport.

3. **Reakcja na „brak na serwerze”**: dla każdego lokalnego numeru, którego w raporcie nie ma (bajt 0 albo raport krótszy niż numer):
    - usuń kanał z lokalnej konfiguracji (tabela `devs` w NVS),
    - zapisz numer jako wycofany,
    - wyczyść klucze konfiguracji tego kanału (`"<numer>_<klucz>"` w pamięci `supla-device`), jeśli numer miałby być kiedyś użyty ponownie,
    - uruchom ponowną rejestrację bez tego kanału. Na ESP najprościej: zapis do NVS i restart (tak robi Z2S). Usuwanie obiektu kanału w biegu wymaga blokady timera i jest ryzykowne.

4. **Urządzenie Matter zostaje sparowane.** Usunięcie kanału w SUPLA nie wyparowuje urządzenia; endpoint trafia na listę „bez kanału” i nie jest dopisywany automatycznie. To decyzja z wersji Linux - Z2S dla odmiany usuwa wtedy także urządzenie Zigbee.

## Zasady, które przyjęliśmy w wersji Linux

- **Kanał wycofujemy automatycznie tylko wtedy**, gdy serwer zgłasza jego brak ORAZ serwer wcześniej ten numer przyjął (lista „zarejestrowane” zapisywana po każdej udanej rejestracji). Inaczej nowy kanał, odrzucony z powodu `channel_addition_blocked`, wyglądałby jak usunięty w Cloud.
- **Nowych kanałów nie dopisujemy w tej samej rejestracji co wycofanie.** Blokada dodawania znika dopiero po udanej rejestracji; nowe kanały czekają na nią.
- **Zły typ i „brak na urządzeniu” nie uruchamiają niczego automatycznie** - panel pokazuje tylko, co zrobić.
- **Numery wycofane nie wracają.** Nowy kanał dostaje zawsze najwyższy użyty numer + 1. Serwer pozwala użyć numeru ponownie (Z2S to robi), ale wymaga to czyszczenia starych kluczy konfiguracji; limit to 128 numerów (`SUPLA_CHANNELMAXCOUNT`). Uwaga dla ESP: `supla-device` sam z siebie przydziela pierwszy wolny numer (`getNextFreeChannelNumber`), więc numer trzeba ustawiać jawnie.
- **Flagi urządzenia, nie flagi kanałów.** Flaga urządzenia obejmuje wszystkie typy kanałów bez ruszania ich kodu.
- **Bez `subDeviceId`.** Serwer zapisuje go tylko przy tworzeniu kanału (istniejących nie zmienia), a Cloud grupuje wtedy kanały jako podurządzenia. Skutek: gniazdko i jego licznik usuwa się osobno.
- **Usunięcie zaczęte w panelu bramki** (kanał znika lokalnie, w Cloud zostaje) daje konflikt „brak na urządzeniu”: cała bramka jest w SUPLA offline, dopóki użytkownik nie usunie tego kanału także w Cloud. Zalecana kolejność dla użytkownika: najpierw Cloud, bramka dostosuje się sama.

## Pułapki

- **Flagi są trwałe.** Serwer łączy je z zapisanymi (`flags = flags | _flags`) i nigdy nie zdejmuje. Po pierwszej udanej rejestracji z flagą 0x2000 każde usunięcie kanału w Cloud zostawia urządzenie odrzucone, dopóki firmware nie przestanie tego kanału wysyłać. Nie wydawaj flag bez działającej obsługi raportu. W wersji Linux jest wyłącznik (`M2S_CHANNEL_DELETION=off`).
- **Usunięcie kanału kasuje jego historię w SUPLA.** Ukrycie kanału w Cloud jest bezpieczną alternatywą - warto to napisać w panelu.
- **Zero kanałów.** Sprawdź, jak firmware zachowa się po usunięciu ostatniego kanału.
- **Kopia `.m2s` i import do wersji Linux.** Format kopii i import zakładają dziś ciągłą numerację kanałów. Jeśli ESP zacznie mieć luki i numery wycofane, trzeba zapisać je w kopii i uzgodnić zmianę z importem w `matter2supla-linux-device` (`esp_import.py`).
- **Grupa, roleta na dwóch przekaźnikach, kanał wirtualny, kanał odłączony** - każdy przypadek wymaga decyzji, co się dzieje po usunięciu kanału (w wersji Linux: światła grupy i przekaźniki rolety wracają na listę „bez kanału”, kanał wirtualny i odłączony po prostu znika).

## Co potwierdzono na prawdziwym serwerze (wersja Linux, urządzenie testowe, 2026-12-17)

- rejestracja z flagami `0x3000` (protokół 28), w Cloud przycisk „Usuń” przy zwykłym kanale,
- usunięcie kanału w Cloud: raport konfliktu z brakującym numerem, wycofanie numeru i ponowna udana rejestracja po ok. 2 s; pozostałe kanały bez zmian,
- drugie usunięcie zaraz po pierwszym - tak samo,
- gniazdko zostaje po usunięciu jego licznika,
- nowy kanał dodany po usunięciach dostał kolejny numer (nie wycofany) i został przyjęty - blokada dodawania zdjęta po udanej rejestracji,
- usunięcie zaczęte po stronie bramki: urządzenie w Cloud „Konflikt - rozłączony”, przy kanale „Tego kanału brakuje na urządzeniu”; po usunięciu tego kanału w Cloud urządzenie zarejestrowało się samo przy najbliższej próbie (ponawia co ok. 60 s).

Niepotwierdzone: zachowanie aplikacji mobilnych po usunięciu, zmiana typu przez usunięcie i dodanie, starsze albo prywatne serwery SUPLA (sprzed zmian z 2024-06).

## Gdzie patrzeć w wersji Linux

Repozytorium `enclude/matter2supla-linux-device`:

- `supla-device/extensions/m2s_device/m2s_device.cpp` - flagi, resolver, zapis raportu i stanu rejestracji,
- `bridge/src/m2s_bridge/supla_status.py` - ocena raportu (co wolno wycofać automatycznie),
- `bridge/src/m2s_bridge/supla_config.py` - blokada kanałów w formacie 2 (luki, numery wycofane, zarejestrowane, wstrzymane),
- `bridge/src/m2s_bridge/manager.py` - co się dzieje z urządzeniem po wycofaniu kanału,
- `docs/informacje/jak-to-dziala.md`, sekcja „Usuwanie kanałów”.

Tam logika jest podzielona między `supla-device` i łącznik, bo to dwa procesy. W bramce ESP wszystko może siedzieć w resolverze i kodzie tabeli kanałów.

## Bramka ESP: stan wdrożenia

Wdrożone 2026-12-17 w firmware 0.1.39. Kod: `gateway/main/m2s_chdel.cpp` (stan, resolver, flagi, restart), `m2s_supla.cpp` (nagrobki, jawna numeracja, `channel_retire`), `m2s_web.cpp` (panel), `m2s_console.cpp` (`m2s chdel`), `webflasher/site/file.js` (edytor kopii).

### Numeracja i nagrobki

- Rejestr `m2s/devs` bez zmian rozmiaru (rekord 16 B, do 64 wpisów; większy blob psuje starsze firmware). Indeks wpisu = numer kanału SUPLA.
- Kanał usunięty z SUPLA zostaje w rejestrze jako **nagrobek**: `Entry::flags` bit `0x02` (`kEntryRetired`) zawsze razem z `0x01` (`kEntryDetached`), węzeł 0, rodzaj i endpoint bez zmian. Starsze firmware widzi zwykły kanał odłączony (offline, ten sam typ pod tym numerem), więc po powrocie do starszej wersji numeracja się nie przesuwa (serwer zobaczy wtedy z powrotem usunięty kanał jako nowy, jeśli nie ma flagi 0x2000, albo konflikt, jeśli ma). Wyjątek: `virtual_create` starszego firmware przejmuje pierwszy odłączony wpis tego samego rodzaju i zdejmuje tylko bit `0x01`, więc nagrobek kanału wirtualnego może wrócić do użycia jako `0x02` bez `0x01`; nowe firmware przy starcie (`registry_revive_legacy`) zdejmuje wtedy `0x02`, usuwa numer z `chret` i traktuje kanał jak zwykły (o tym, czy serwer go ma, rozstrzyga następna rejestracja).
- **Numer jest ustawiany jawnie**: przed każdym kanałem `Supla::Channel::setStartingChannelNumber(i)`, bo `supla-device` daje kanałowi pierwszy wolny numer od numeru startowego. Nagrobek i wstrzymany nowy kanał nie powstają, więc zostaje luka. Po utworzeniu bramka sprawdza `getChannelNumber() == i`; niezgodność = błąd w dzienniku, panelu i danych diagnostycznych, bez flag i bez automatycznego wycofywania. **Bez nagrobków numeracja jest identyczna jak wcześniej** (sprawdzone na bramce testowej: 20 kanałów, te same numery i typy, rejestracja udana).
- Numer usuniętego kanału nie wraca: nowe kanały dopisują się na końcu (`registry_add`), nagrobek nie blokuje ponownego dodania tego samego urządzenia, kanały wirtualne nie przejmują nagrobków (tylko zwykłe wolne kanały po usuniętym kanale wirtualnym). Limit 64 numerów obejmuje nagrobki; panel pokazuje, ile zostało.

### Stan w NVS (przestrzeń `m2s`)

| klucz | zawartość |
|---|---|
| `chst` | blob 40 B: wersja (1), flagi (bit 0 nowe kanały wstrzymane, bit 1 flagi usuwania wysłane kiedykolwiek, bit 2 tożsamość zapisana), licznik automatycznych restartów, 5 B zapasu, tożsamość 8 B, `registered` u64 (kanały przyjęte przy ostatniej udanej rejestracji), `fresh` u64 (nowe kanały jeszcze nieprzyjęte), `awaiting_cloud` u64 (usunięte w panelu, a serwer je ma) |
| `chret` | lista usuniętych kanałów, rekordy po 24 B (`ChdelRetired`): numer, przyczyna (1 SUPLA Cloud, 2 panel), rodzaj, zapas, czas uniksowy u32, węzeł u64, endpoint u16, 6 B zapasu; do 64 |
| `chdel` | u8, wyłącznik flag: 0 domyślnie (w tej wersji = wyłączone), 1 włączone, 2 wyłączone |

Tożsamość: pierwsze 8 B SHA-256(nazwa serwera małymi literami, tylko `[a-z0-9.-]`, najwyżej 100 znaków; bajt 0; GUID 16 B), ten sam wzór co `m2s_device.cpp` w wersji Linux. `registered` dotyczy tylko tej tożsamości.

Migracja: nic nie jest przepisywane. Brak `chst` = stan nieznany (do pierwszej udanej rejestracji nic nie dzieje się automatycznie). Pierwszy start nowego firmware na bramce z kanałami zapisuje `chdel = 2`, żeby przyszła wersja z flagami domyślnie włączonymi nie włączyła ich bez decyzji właściciela. Zmiana serwera albo e-maila z konsoli (`m2s supla server|email`) kasuje `registered`; zmianę serwera w stronie konfiguracji `supla-device` wykrywa skrót tożsamości.

### Działanie

- **Po udanej rejestracji** (`onRegistered` elementu `ChannelGuard`): `registered` = numery kanałów wysłanych w tym starcie, `awaiting_cloud` = 0, `fresh` bez wysłanych, blokada nowych kanałów zdjęta, licznik restartów 0. Jeśli nowe kanały czekały, restart, żeby je dopisać.
- **Raport konfliktu** (`onChannelConflictReport`, tylko gdy stan supla-device = 27): listy liczone z surowego raportu i kanałów utworzonych w tym starcie, jak `evaluate_report` w `supla_status.py`:
  - brak na serwerze i numer w `registered` (ta sama tożsamość) = usunięty w SUPLA Cloud: `channel_retire(n, cloud)`, nowe kanały wstrzymane, restart;
  - jeśli wycofanie objęłoby **wszystkie** dotychczasowe kanały, nic się nie dzieje automatycznie: panel pokazuje przycisk „Wycofaj wszystkie” z potwierdzeniem;
  - brak na serwerze nowego kanału (`fresh`) = serwer blokuje dopisywanie: nowe kanały wstrzymane, restart bez nich;
  - brak na serwerze przy stanie nieznanym, brak w bramce, zły typ, inna tożsamość: tylko komunikat w panelu i dzienniku.
- **Restart** (`chdel_restart_deferred`): nie przed zatwierdzeniem nowego firmware (`ESP_OTA_IMG_PENDING_VERIFY`, 90 s; wcześniejszy restart oznaczałby powrót do starszej wersji), potem po 1,5 s. Restart z raportu jest liczony: po 2 z rzędu bez udanej rejestracji bramka przestaje restartować się sama (komunikat w panelu). Po zleceniu restartu kolejne raporty w tym starcie są pomijane.
- **`channel_retire`** (Cloud i panel): nagrobek; grupa zostaje pusta i oznaczona `Group::reserved[0]` bit 0 (numer grupy nie wraca), jej żarówki trafiają do żarówek bez grupy; węzeł, który stracił ostatni kanał, trafia do urządzeń bez kanału (`spare`); usuwane są reguły czujników i progowe, akcje pilotów, reguły powiadomień o kanale, klucze `vl<nr>`, `rc<nr>`, bit w `vstate` i ustawienia kanału w `supla-device` (`<nr>_*`, `corr_<nr>_*`); nazwa `cn<nr>` zostaje do listy usuniętych. Usunięcie w panelu kanału, który serwer przyjął, dopisuje go do `awaiting_cloud`.
- **Flagi** `0x1000 | 0x2000` (`onInit`, przed `SuplaDevice.begin()`): tylko przy `chdel = 1`, na zatwierdzonym firmware, przy zgodnej numeracji i z tożsamością SUPLA. Resolver i usuwanie w panelu działają zawsze, także bez flag (kanał w konflikcie serwer i tak pozwala usunąć w Cloud).
- **Panel**: Zaawansowane, „Usuwanie kanałów SUPLA” (`#usuwanie`): wyłącznik flag, bieżący konflikt, wstrzymane kanały, lista usuniętych, usuwanie w panelu (z „Rozumiem” i potwierdzeniem); baner na każdej stronie przy stanie 27 albo niepustym `awaiting_cloud`; `/matter` bez nagrobków (zwinięta lista „Usunięte z SUPLA”); dane diagnostyczne: wiersz „usuwanie kanałów” i surowy raport. Strona Aktualizacja ostrzega przed firmware starszym niż 0.1.39, jeśli flagi zostały kiedyś wysłane.
- **Konsola**: `m2s chdel status|on|off|retire <kanał> tak`.

### Przypadki szczególne

- Gniazdko: przekaźnik i licznik usuwa się osobno; licznika nie da się potem dodać osobno (dodawanie kanałów wymaga urządzenia bez kanału).
- Roleta na dwóch przekaźnikach: nagrobek, pozycja `rc<nr>` skasowana, urządzenie do `spare`.
- Kanał wirtualny i kanał odłączony: znikają.
- Ostatni kanał: rejestracja z pustą listą kanałów. **Niesprawdzone na serwerze.**
- Kopia `.m2s`: kontener bez zmian (zrzut NVS), nowe klucze przechodzą same. `kept_on_reset` (czyszczenie do stanu początkowego) ich nie zachowuje. Edytor kopii zna bit `0x02` i klucze `chst`, `chret`, `chdel`; usuwanie z przenumerowaniem (zawsze z nowym GUID) usuwa też nagrobki i kasuje `chst` i `chret`, tak samo „Nadaj nowy GUID i AuthKey”. Usuwania pojedynczego kanału bez nowego GUID edytor nie ma (decyzja: nie teraz).

### Odstępstwa od planu

- `registered` jest **zastępowane** listą wysłanych kanałów przy każdej udanej rejestracji, nie sumowane: udana rejestracja oznacza, że serwer ma dokładnie te kanały.
- Wstrzymywane są wszystkie nowe kanały, także gdy wszystkie aktywne kanały są nowe: bramka zarejestruje się wtedy z pustą listą, co zdejmuje blokadę, a potem restartuje się i dopisuje nowe kanały.
- Ostrzeżenie przy aktualizacji do starszej wersji jest stałym tekstem na stronie Aktualizacja (bez porównania wersji pobieranego obrazu i bez osobnego potwierdzenia).
- Przywracanie kanału usuniętego w panelu, dopóki czeka na Cloud (decyzja 5), nie jest zrobione.

### Zmiany potrzebne w imporcie kopii ESP w wersji Linux (`esp_import.py`)

Nie wprowadzone (repozytorium `matter2supla-linux-device`); do uzgodnienia:

- **Bit `0x02` w `Entry.flags`** (nagrobek, zawsze z `0x01`): dziś import traktuje taki wpis jak kanał odłączony i tworzy w wersji Linux kanał offline pod tym numerem (`ctx.entries[d.supla_channel]`). Powinien zamiast tego zapisać numer jako wycofany w blokadzie kanałów (format 2 w `supla_config.py`: luki i numery wycofane), bez kanału, z przyczyną z `chret`, jeśli jest.
- **`chst`**: `registered` (u64 od bajtu 16) i tożsamość (8 B od bajtu 8) odpowiadają polom `registered` i `registered_for` blokady (ten sam wzór skrótu). Przenosić je tylko wtedy, gdy wersja Linux przejmuje GUID i serwer bramki ESP; inaczej pominąć (stan nieznany). `fresh` i `awaiting_cloud` odpowiadają `new` i `awaiting_cloud`; bit 0 flag (`hold_new`) można pominąć (wersja Linux sama wstrzyma nowe kanały po raporcie).
- **`chret`**: lista wycofanych numerów z przyczyną, czasem i urządzeniem (do panelu „usunięte”).
- **`chdel`**: 1 = właściciel włączył flagi (`m2s.channel_deletion: true`), 2 albo 0 = wyłączone. Bit 1 flag w `chst` (flagi wysłane) warto pokazać jako „serwer ma już flagi”.
- **Grupy**: `Group.reserved[0]` bit 0 = grupa usunięta z SUPLA (pusta); jej numer jest zajęty, ale nie tworzy kanału.

### Wersja protokołu (poprawka po pierwszym teście na .190)

Pierwsza wersja wdrożenia wołała `SuplaDevice.begin()` bez argumentu (protokół 23). Na .190 z włączonymi flagami usunięcie kanału 15 w SUPLA Cloud dało tylko „Konflikt kanałów” (stan 27) przy każdej próbie rejestracji, bez raportu i bez wycofania kanału; bramka była w Cloud „Rozłączona”. Od poprawki `m2s_supla.cpp` woła `SuplaDevice.begin(kSuplaProtoVersion)` (28). Po wgraniu: raport „Channel[15] is present on device, but missing on server side”, wycofanie 15 (nagrobek `0x03`, `chret` z przyczyną cloud), restart po 1,5 s i udana rejestracja z 19 kanałami (`Flags=0x38C0`). Firmware ≤ 0.1.38 i każda bramka, która wysłała flagi na protokole 23, po usunięciu kanału w Cloud zostaje offline do aktualizacji.

### Do sprawdzenia na prawdziwym serwerze (właściciel)

Bramka testowa .190 ma włączone flagi od 2026-12-17 (serwer ich nie zdejmie). Potwierdzone (protokół 28): rejestracja z flagami 0x3000, przycisk „Usuń” w Cloud przy zwykłym kanale, usunięcie kanału w Cloud (kanał 15, wirtualna żarówka RGB) i automatyczne wycofanie z restartem, ponowna rejestracja z 19 kanałami bez zmiany pozostałych numerów.

Nadal do sprawdzenia (lista kroków w [instrukcji](../instrukcja/kanaly.md#usuwanie-kanałów-supla)): funkcje istniejących kanałów-świateł w Cloud po przejściu z protokołu 23 na 28 (od 28 serwer czyta `FuncList` świateł jako `RGBW_FuncList`), usunięcie dwóch kanałów po kolei, licznik gniazdka, nowy kanał po usunięciu (blokada dopisywania), usunięcie w panelu i potem w Cloud, ostatni kanał (pusta lista), grupa świateł, roleta na dwóch przekaźnikach.
