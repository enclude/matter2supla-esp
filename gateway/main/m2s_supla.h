// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Klient SUPLA: kanały sterowane przez Matter i rejestr urządzeń zapisany w NVS.
#pragma once

#include <esp_err.h>
#include <stddef.h>
#include <stdint.h>

namespace m2s {

constexpr int kMaxEntries = 64;
constexpr uint8_t kKindRelay = 1;
constexpr uint8_t kKindMeter = 2;
constexpr uint8_t kKindClimate = 5;  // temperatura + wilgotność (jeden kanał SUPLA)
constexpr uint8_t kKindThermo = 6;   // sama temperatura
constexpr uint8_t kKindCo2 = 7;      // CO2 w ppm (kanał pomiarowy ogólnego przeznaczenia)
constexpr uint8_t kKindPm25 = 8;     // pył PM2.5 w µg/m3 (kanał pomiarowy ogólnego przeznaczenia)
constexpr uint8_t kKindMotion = 10;   // czujnik ruchu (OccupancySensing)
constexpr uint8_t kKindContact = 11;  // czujnik otwarcia drzwi/okna (BooleanState, true = zamknięte)
constexpr uint8_t kKindLeak = 9;     // czujnik zalania (BooleanState, true = wykryto wodę)
constexpr uint8_t kKindRgbLight = 4;  // światło kolorowe (biel + kolor HS)
constexpr uint8_t kKindLightGroup = 12;     // grupa świateł z regulacją bieli: jeden kanał SUPLA, wiele żarówek (endpoint wpisu = numer grupy)
constexpr uint8_t kKindRgbLightGroup = 13;  // grupa świateł kolorowych
constexpr uint8_t kKindLight = 3;  // światło z regulacją bieli (OnOff + LevelControl + ColorControl)
constexpr uint8_t kKindCover = 14;        // roleta Matter (WindowCovering 0x0102): pozycję i kalibrację prowadzi urządzenie
constexpr uint8_t kKindCoverRelays = 15;  // roleta na dwóch przekaźnikach OnOff (endpoint wpisu = góra, reserved2 = endpoint dół);
                                          // pozycję liczy bramka z czasów przejazdu ustawionych w SUPLA Cloud
constexpr uint8_t kKindVirtual = 16;      // przełącznik wirtualny: kanał-przekaźnik bez urządzenia (węzeł 0, endpoint = numer kolejny)
// Światła wirtualne: kanały światła bez urządzenia (węzeł 0, endpoint = numer kolejny w swoim rodzaju). Osobne numery rodzaju, a nie
// podtyp kKindVirtual: firmware sprzed tych rodzajów potraktuje wpis jak każdy nieznany rodzaj (kanał bez urządzenia), zamiast wziąć
// go za przełącznik i oddać jego wolny kanał nowemu przełącznikowi.
constexpr uint8_t kKindVirtualDimmer = 17;  // ściemniacz wirtualny: sama jasność
constexpr uint8_t kKindVirtualLight = 18;   // żarówka wirtualna: jasność i temperatura bieli (kanał jak kKindLight)
constexpr uint8_t kKindVirtualRgb = 19;     // żarówka wirtualna RGB: biel i kolor (kanał jak kKindRgbLight)
// Kanał wirtualny dowolnego rodzaju (przełącznik albo światło).
constexpr bool is_virtual_kind(uint8_t kind) {
  return kind == kKindVirtual || kind == kKindVirtualDimmer || kind == kKindVirtualLight || kind == kKindVirtualRgb;
}

struct Entry {
  uint64_t node;
  uint16_t endpoint;
  uint8_t kind;  // 1 = przekaźnik OnOff, 2 = licznik energii (klastry 0x0090/0x0091), 3 = światło z regulacją bieli
  uint8_t flags;  // kEntryDetached: urządzenie odłączone, kanał wolny (offline) do ponownego użycia; kEntryRetired: kanał usunięty z SUPLA
  uint32_t reserved2;  // kKindCoverRelays: endpoint przekaźnika „dół”; pozostałe rodzaje: 0
};
constexpr uint8_t kEntryDetached = 0x01;
// Kanał usunięty z SUPLA (nagrobek): wpis zostaje w rejestrze, żeby numery dalszych kanałów się nie przesunęły, ale bramka nie tworzy
// dla niego kanału i nie wysyła go do serwera. Zawsze razem z kEntryDetached, z węzłem 0 (rodzaj i endpoint bez zmian): firmware sprzed
// usuwania kanałów widzi zwykły kanał odłączony (offline, ten sam typ pod tym samym numerem), a kod sprawdzający kEntryDetached sam
// pomija nagrobki. Numer usuniętego kanału nie wraca: nowe kanały dopisują się na końcu rejestru. Wyjątek: firmware <= 0.1.38 może
// użyć nagrobka kanału wirtualnego jak zwykłego odłączonego wpisu (virtual_create zdejmuje tylko kEntryDetached); sam kEntryRetired
// bez kEntryDetached znaczy więc kanał przywrócony przez starsze firmware i przy starcie wraca do zwykłych kanałów.
constexpr uint8_t kEntryRetired = 0x02;
inline bool entry_retired(const Entry* e) { return e != nullptr && (e->flags & kEntryRetired) != 0; }

// Rejestr urządzeń (indeks = numer kanału SUPLA; wolno tylko dopisywać na końcu, usunięty kanał zostaje jako nagrobek kEntryRetired).
// registry_count() liczy też nagrobki (to granica numerów), active_count() tylko kanały nieusunięte.
int registry_count();
int active_count();
const Entry* registry_get(int index);
// extra trafia do Entry::reserved2 (dla kKindCoverRelays endpoint przekaźnika „dół”).
bool registry_add(uint64_t node, uint16_t endpoint, uint8_t kind, uint32_t extra = 0);
// Wpis ma w tym starcie bramki kanał supla-device (false: kanał usunięty, nowy kanał wstrzymany do udanej rejestracji albo zadanie
// SUPLA jeszcze nie utworzyło kanałów).
bool entry_has_channel(int index);
// Numery kanałów supla-device zgadzają się z rejestrem (sprawdzane przy tworzeniu kanałów; false = błąd, bez flag usuwania kanałów).
bool channel_numbering_ok();
// Usuwa kanał z SUPLA po stronie bramki (nagrobek): urządzenie zostaje sparowane (węzeł bez kanału trafia do urządzeń bez kanału,
// żarówki grupy do żarówek bez grupy), a akcje pilotów, reguły, powiadomienia i ustawienia kanału (także w supla-device) są usuwane.
// Kanał znika z rejestracji po restarcie bramki (restart zleca wywołujący). reason: kRetireCloud (usunięty w SUPLA Cloud, z raportu
// konfliktu) albo kRetirePanel (usunięty w panelu bramki; serwer ma go dalej, dopóki nie usunie się go w Cloud).
constexpr uint8_t kRetireCloud = 1;
constexpr uint8_t kRetirePanel = 2;
bool channel_retire(int index, uint8_t reason);

// Grupy świateł: jednorodne (same żarówki z bielą albo same RGB), jedna grupa = jeden kanał SUPLA. Członkowie zapisani w NVS; zmiana składu
// działa po restarcie bramki. Numeracja grup od 0; kanał grupy powstaje przy jej utworzeniu, a usunięcie kanału grupy z SUPLA
// (channel_retire) zostawia pustą grupę oznaczoną jako usunięta (group_retired), żeby numery dalszych grup się nie zmieniły.
constexpr int kMaxGroups = 16;
constexpr int kMaxMembers = 8;
struct GroupMember {
  uint64_t node;
  uint16_t endpoint;
  uint16_t reserved;
};
struct Group {
  uint8_t kind;  // kKindLight albo kKindRgbLight: rodzaj członków
  uint8_t count;
  uint8_t reserved[2];
  GroupMember m[kMaxMembers];
};
int group_count();
const Group* group_get(int index);
// Grupa usunięta z SUPLA (Group::reserved[0] bit 0, bez członków): numer grupy nie wraca, nie przyjmuje żarówek.
bool group_retired(int index);
// Tworzy pustą grupę i dopisuje jej kanał na końcu rejestru. Zwraca numer grupy albo -1.
int group_create(uint8_t member_kind);
// Dodaje żarówkę do grupy (rodzaj musi się zgadzać z rodzajem grupy). Zwraca true, gdy dodano (false: duplikat, pełna grupa, zły rodzaj).
bool group_add_member(int group, uint64_t node, uint16_t endpoint, uint8_t member_kind);
// Zamienia kanał pojedynczego światła w kanał nowej grupy (ten sam numer i typ kanału SUPLA) z tą żarówką jako pierwszym członkiem.
// Zwraca numer grupy (od 0) albo -1. Działa po restarcie bramki.
int group_from_channel(int index);
// Usuwa żarówkę z grupy (numer członka od 0); kanał grupy zostaje. Działa po restarcie bramki.
bool group_remove_member(int group, int member);
// Przypisanie żarówki do grup: bit g maski = grupa g. Liczą się tylko grupy rodzaju żarówki (kind: kKindLight / kKindRgbLight).
struct BulbAssign {
  uint64_t node;
  uint16_t endpoint;
  uint8_t kind;
  uint32_t mask;
};
// Ustawia skład grup dla wielu żarówek naraz (jeden zapis). Zwraca liczbę zmian (0 = bez zmian) albo -1 (opis w msg, nic nie zmieniono).
// Żarówka bez własnego kanału, która nie należy już do żadnej grupy, trafia na listę żarówek bez grupy. Działa po restarcie bramki.
int groups_assign(const BulbAssign* list, int n, char* msg, size_t msg_size);
// Żarówki bez kanału i bez grupy (usunięte z grup), do ponownego przypisania; pomija te, które znów są w użyciu.
struct LooseBulb {
  uint64_t node;
  uint16_t endpoint;
  uint8_t kind;
  uint8_t reserved;
  uint32_t reserved2;
};
int loose_bulbs(LooseBulb* out, int max);

// ---- kanały wirtualne ----
// Kanał bez urządzenia: przełącznik (kanał-przekaźnik), ściemniacz, żarówka z regulacją bieli albo żarówka RGB (is_virtual_kind).
// Stan ustawia SUPLA (aplikacja, harmonogram, scena), pilot albo reguła. Włączenie i wyłączenie może uruchamiać reguły (m2s_rules.h),
// a stan włączony/wyłączony może być warunkiem reguły. Stan (także jasność, biel i kolor) przetrwa restart bramki (NVS).
constexpr int kMaxVirtual = 16;  // łącznie, wszystkie rodzaje
int virtual_count();  // nieusunięte
// Tworzy kanał wirtualny rodzaju kind. Najpierw używa wolnego kanału po usuniętym kanale wirtualnym tego samego rodzaju (działa od
// razu, *restart = false), inaczej dopisuje kanał na końcu rejestru (działa po restarcie bramki, *restart = true).
// Zwraca numer kanału albo -1 (zły rodzaj, limit, brak miejsca).
int virtual_create(uint8_t kind, const char* name, bool* restart);
// Usuwa kanał wirtualny: kanał zostaje w SUPLA jako wolny (offline), a akcje pilotów, reguły czujników, reguły progowe i powiadomienia,
// które go używały, są usuwane. Działa od razu.
bool virtual_remove(int index);
// Zleca zmianę stanu z dowolnego zadania (panel): akcja kActOn / kActOff / kActToggle; wykonuje ją zadanie SUPLA.
bool virtual_request(int index, uint8_t action);

// Nazwa kanału w panelu bramki ("" = brak nazwy). Jest też nazwą początkową kanału w SUPLA (przyjmowaną przez serwer tylko dla kanału
// bez nazwy, czyli przy pierwszej rejestracji); nazwy nadanej w SUPLA nie zmienia. Limit: 71 bajtów UTF-8 (32 znaki w panelu).
constexpr size_t kChannelNameMax = 72;  // bajty z zakończeniem
const char* channel_name(int index);
bool channel_set_name(int index, const char* name);

// Oczyszcza nazwę wpisaną przez użytkownika: bez znaków sterujących i skrajnych spacji, skrócona do size-1 bajtów na granicy znaku UTF-8.
void clean_name(const char* name, char* out, size_t size);

// ---- akcje lokalne (piloty; patrz m2s_remote.h) ----
// Czy kanał przyjmuje daną akcję (LocalAction): przekaźnik tylko włącz/wyłącz/przełącz/lokalizuj, światło i grupa świateł wszystkie.
// Kanały wirtualne bez „lokalizuj”: przełącznik włącz/wyłącz/przełącz, ściemniacz także jasność, żarówki także biel.
// Kanały odłączone, liczniki i czujniki nie przyjmują żadnej.
bool channel_action_allowed(int index, uint8_t action);
// Rodzaj celu akcji: 0 = kanał nie może być celem, 1 = przekaźnik, 2 = światło albo grupa świateł, 3 = przełącznik wirtualny,
// 4 = ściemniacz wirtualny, 5 = żarówka wirtualna (biel albo RGB).
int channel_action_class(int index);
// Stan czujnika dwustanowego (zalanie, ruch, otwarcie) albo kanału wirtualnego (włączony / wyłączony): 1 / 0 albo -1, gdy kanał
// nie jest takim kanałem lub nie ma jeszcze danych.
int channel_binary_value(int index);
// Pomiar kanału w setnych częściach jednostki; what = kod pomiaru z m2s_level.h: temperatura, wilgotność, CO2, PM2.5 (SensorValue)
// albo moc czynna, napięcie, natężenie licznika energii (kMeasurePower, kMeasureVoltage, kMeasureCurrent).
// false, gdy kanał nie mierzy tej wielkości, urządzenie nie odpowiada albo nie ma jeszcze danych.
bool channel_measure(int index, int what, int32_t* centi);
// Wykonuje akcję na kanale; amount = krok w procentach dla akcji krokowych. Wołać tylko z zadania SUPLA.
bool channel_run_action(int index, uint8_t action, int amount);
// Energia pobrana licznika energii w mWh (historia zużycia w panelu); false, gdy kanał nie jest licznikiem, nie odpowiada albo nie
// podał jeszcze energii.
bool channel_energy(int index, int64_t* mWh);

// ---- sterowanie kanałami z panelu WWW ----
// Rodzaj sterowania kanałem w panelu.
constexpr int kCtlNone = 0;    // bez sterowania (czujnik, licznik, kanał odłączony)
constexpr int kCtlSwitch = 1;  // włącz / wyłącz (przekaźnik, przełącznik wirtualny)
constexpr int kCtlDimmer = 2;  // włącz / wyłącz i jasność (ściemniacz wirtualny)
constexpr int kCtlLight = 3;   // włącz / wyłącz, jasność i biel (światło, grupa świateł, żarówki wirtualne)
constexpr int kCtlCover = 4;   // roleta: otwórz, stop, zamknij, pozycja
int channel_control_class(int index);
// Polecenia panelu (tylko w RAM, nie są akcjami lokalnymi z NVS); value: jasność 1-100, biel 0-100 (0 = ciepła), pozycja rolety
// 0-100 (0 = otwarta, 100 = zamknięta).
enum PanelCommand : uint8_t {
  kPanelOn = 1,
  kPanelOff,
  kPanelToggle,
  kPanelLevel,
  kPanelWhite,
  kPanelOpen,
  kPanelClose,
  kPanelStop,
  kPanelPosition,
};
// Stan kanału dla kontrolek panelu; -1 = nieznany albo kanał nie ma tej wielkości. Z dowolnego zadania.
struct ControlState {
  int8_t on, level, white, position;
  bool can_position;  // roleta umie jechać do pozycji pośredniej
};
bool channel_control_state(int index, ControlState* st);
// Zleca polecenie panelu z dowolnego zadania; wykonuje je zadanie SUPLA (zwykle w ciągu kilkudziesięciu ms). false: kanał nie przyjmuje
// takiego polecenia albo kolejka jest pełna.
bool channel_request(int index, uint8_t cmd, int value);

// ---- odłączanie i zamiana urządzeń (urządzenie za kanałem można zmienić bez zmiany kanału; usuwanie kanału: channel_retire) ----
// Odłącza węzeł: jego kanały zostają w SUPLA jako wolne (offline), a z grup jest usuwany. Urządzenia nie rozparowuje
// (jego pamięć fabric zostaje; do ponownego użycia gdzie indziej trzeba je zresetować). Zwraca liczbę zmienionych kanałów i członkostw.
int node_detach(uint64_t node);
// Rodzaj kanału znaleziony na nowym urządzeniu (wynik rozpoznawania typu).
struct FoundChannel {
  uint16_t endpoint;
  uint8_t kind;  // jak Entry::kind (dla żarówek kKindLight / kKindRgbLight)
  uint16_t endpoint2;  // kKindCoverRelays: endpoint przekaźnika „dół” (inaczej 0)
};
// Podpina nowy węzeł pod kanały i członkostwa w grupach starego węzła (także odłączonego): każdemu kanałowi starego węzła musi
// odpowiadać kanał tego samego rodzaju na nowym, inaczej nic się nie zmienia. Zwraca liczbę przepiętych pozycji albo -1 (opis w msg).
// old_node == new_node: ponowne podłączenie odłączonego urządzenia.
int node_replace(uint64_t old_node, uint64_t new_node, const FoundChannel* found, int found_count, char* msg, size_t msg_size);
// Nazwa rodzaju kanału po polsku (np. „przekaźnik”, „licznik energii”).
const char* kind_name(uint8_t kind);
// Krótka nazwa rodzaju do nazw kanałów (np. „licznik”, „światło”, „zalanie”).
const char* kind_short_name(uint8_t kind);
// Dopisek rodzaju w nazwach kanałów: krótka nazwa rodzaju, a dla licznika energii „- licznik” („Lampa salon - licznik”).
const char* kind_caption_suffix(uint8_t kind);
// name + " " + suffix w buforze size (z zakończeniem): nazwa skrócona na granicy znaku UTF-8 tak, żeby dopisek się zmieścił.
void name_with_suffix(const char* name, const char* suffix, char* out, size_t size);
// Nazwa początkowa kanału wysłana do SUPLA w tym starcie bramki ("" przed startem zadania SUPLA). Zasady: m2s_supla.cpp.
const char* channel_initial_caption(int index);
// Węzeł jest w użyciu: ma nieodłączony kanał albo należy do grupy.
bool node_in_use(uint64_t node);
// Najwyższy numer węzła, jaki kiedykolwiek nadano (także urządzeniom bez kanału); nowy węzeł dostaje następny.
uint64_t node_id_next();
void node_id_commit(uint64_t node);
// Urządzenia sparowane bez kanału (na zapas, do późniejszej zamiany). Lista w NVS; spare_list pomija węzły, które już są w użyciu.
void spare_add(uint64_t node);
int spare_list(uint64_t* out, int max);

// Uruchamia zadanie supla-device. Wołać po starcie kontrolera Matter.
void supla_start();

// Konfiguracja konta (zapis w NVS, skutkuje po restarcie).
bool supla_set_server(const char* server);
bool supla_set_email(const char* email);
// Krótki opis stanu kanału (do panelu WWW).
void entry_describe(int index, char* buf, size_t size);
// Światła: liczba żarówek kanału (1 dla pojedynczej, wiele dla grupy), 0 dla pozostałych rodzajów.
int entry_member_count(int index);
// Opis i kolor wskaźnika (0xRRGGBB, -1 gdy brak) jednej żarówki kanału; zwraca false poza zakresem.
bool entry_member_info(int index, int member, uint64_t* node, uint16_t* endpoint, char* desc, size_t size, int32_t* color);
// Kolor wskaźnika całego kanału światła (0xRRGGBB), -1 gdy zgaszone, bez danych albo kanał nie jest światłem.
int32_t entry_color(int index);
// Lokalizacja: urządzenia kanału sygnalizują się przez 10 s (member -1 = wszystkie żarówki kanału). Zwraca false, gdy kanał nie jest sterowalny.
bool entry_identify(int index, int member);
void supla_print_status();
// Nazwa sieci Wi-Fi, serwer i e-mail konta SUPLA (do anonimizacji danych diagnostycznych).
void supla_private_strings(char* ssid, size_t ssid_size, char* server, size_t server_size, char* email, size_t email_size);
int supla_status_code();
// true: bramka z kontem SUPLA nie ma w konfiguracji GUID albo AuthKey i nie łączy się z SUPLA (nowa tożsamość zablokowana).
bool supla_identity_missing();
// Wejście w tryb konfiguracji (punkt dostępowy i panel), jak po przytrzymaniu przycisku w supla-device.
void supla_request_config_mode();

}  // namespace m2s
