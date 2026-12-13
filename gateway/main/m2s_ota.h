// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Aktualizacje firmware sparowanych urządzeń Matter przez osobny moduł ESP32-C5 albo ESP32-C6 będący dostawcą OTA (ota-provider/). Plan i opis
// działania: docs/dla-programistow/ota-urzadzen.md.
//
// Bramka zostaje samym kontrolerem: paruje dostawcę (m2s_pair, profil "otaprovider"), zapisuje na nim ACL dla urządzeń, sprawdza
// dostępne wersje w rejestrze DCL (tylko przy sparowanym dostawcy: zaraz po sparowaniu, raz na dobę i na żądanie), na żądanie użytkownika wysyła urządzeniu AnnounceOTAProvider i śledzi
// przebieg (UpdateState, zdarzenia klastra OTA Requestor). Jedna aktualizacja naraz, reszta czeka w kolejce. Sukces potwierdza tylko
// nowy odczyt SoftwareVersion.
//
// Logika działa w wątku stosu Matter (zegar co 1 s i odpowiedzi kontrolera), zapytania do DCL w zadaniu ze stosem w PSRAM (bez flash).
// W NVS jest tylko węzeł dostawcy (m2s/otaprov); stan aktualizacji, wynik DCL i historia są w RAM (giną przy restarcie).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m2s {

// VID/PID modułu dostawcy (testowy certyfikat DAC z connectedhomeip, patrz ota-provider/sdkconfig.defaults).
constexpr uint16_t kOtaProviderVid = 0xFFF1;
constexpr uint16_t kOtaProviderPid = 0x8000;

// Wołać raz przy starcie, pod blokadą stosu Matter (po uruchomieniu kontrolera).
void ota_start();

// ---- dostawca ----
uint64_t ota_provider_node();  // 0 = brak
// Zapis węzła dostawcy po sparowaniu (NVS: wołać z zadania ze stosem w pamięci wewnętrznej, np. wątku Matter).
bool ota_provider_set(uint64_t node);
// Odłączenie dostawcy: bramka zapomina węzeł i próbuje usunąć swoją sieć Matter z modułu (RemoveFabric; moduł wraca do parowania).
// Wołać z zadania ze stosem w pamięci wewnętrznej. false, gdy trwa aktualizacja.
bool ota_provider_forget();

enum OtaAcl : uint8_t { kAclUnknown = 0, kAclBusy = 1, kAclOk = 2, kAclError = 3 };
struct OtaProviderStatus {
  uint64_t node;
  bool online;
  uint32_t since_s;  // ile sekund trwa bieżący stan online/offline
  uint8_t acl;       // OtaAcl
  char acl_error[96];
  char software[64];  // wersja programu modułu (SoftwareVersionString), "" = jeszcze nie odczytana
};
void ota_provider_status(OtaProviderStatus* out);

// ---- wersje z rejestru DCL ----
// Stan modelu w DCL.
enum OtaDcl : uint8_t {
  kDclNone = 0,      // nie sprawdzano
  kDclOk = 1,        // odpowiedź z listą wersji
  kDclNotFound = 2,  // HTTP 404: producent nie publikuje tego modelu w DCL
  kDclError = 3,     // błąd połączenia albo odpowiedzi
};
// Sprawdza w DCL modele urządzeń (blokuje do kilkudziesięciu sekund). Wołać z zadania bez dostępu do flash (stos w PSRAM).
// Bez sparowanego dostawcy nic nie wysyła (bramka bez modułu aktualizacji nie pyta DCL).
void ota_dcl_check();
// To samo w osobnym zadaniu; false, gdy sprawdzanie już trwa albo nie ma dostawcy.
bool ota_dcl_check_async();
bool ota_dcl_busy();
// Ile sekund temu skończyło się ostatnie sprawdzanie (UINT32_MAX = nie było od startu).
uint32_t ota_dcl_age_s();

// ---- urządzenia ----
// Węzły w użyciu (kanały, grupy, piloty), bez dostawcy. Zwraca liczbę.
int ota_nodes(uint64_t* out, int max);

enum OtaDevState : uint8_t {
  kDevNoInfo = 0,       // brak odczytu (urządzenie nie odpowiedziało od sparowania)
  kDevNoRequestor = 1,  // brak klastra OTA Requestor: nie da się aktualizować przez Matter
  kDevUnknownList = 2,  // nie odczytano jeszcze listy klastrów (po aktualizacji bramki: do pierwszego połączenia)
  kDevNotChecked = 3,   // DCL jeszcze nie sprawdzony
  kDevDclMissing = 4,   // model nieznany w DCL (404)
  kDevDclError = 5,     // błąd zapytania DCL
  kDevNoFiles = 6,      // DCL zna model, ale bez plików (puste otaUrl) albo bez wersji dla obecnej wersji urządzenia
  kDevUpToDate = 7,     // brak nowszej wersji
  kDevAvailable = 8,    // jest nowsza wersja z plikiem
};
struct OtaDevice {
  uint64_t node;
  uint16_t vid, pid;
  char name[64];      // marka i model
  char current[24];   // SoftwareVersionString
  uint32_t version;   // SoftwareVersion (0 = nieznany)
  bool has_version;
  bool lit;           // bateryjne z długim uśpieniem: start po naciśnięciu przycisku
  int battery;        // procent, -1 = nieznany (zasilane z sieci albo brak raportu)
  uint8_t state;      // OtaDevState
  uint32_t avail;     // dostępna wersja (kDevAvailable)
  char avail_str[24];
  uint32_t avail_size;  // otaFileSize z DCL (0 = nie podano)
  char newest_str[24];  // najnowsza wersja w DCL (także bez pliku), "" = brak
};
bool ota_device(uint64_t node, OtaDevice* out);

// ---- aktualizacja ----
// Zleca aktualizację węzła (kolejka, gdy trwa inna). 0 = przyjęte; -1 = odrzucone (powód w msg).
int ota_request_start(uint64_t node, char* msg, size_t size);
// Zleca aktualizację wielu węzłów naraz (aktualizacja zbiorcza). Zwraca liczbę przyjętych; msg = podsumowanie.
int ota_request_bulk(const uint64_t* nodes, int n, char* msg, size_t size);
// Czy węzeł czeka w kolejce (bez bieżącej aktualizacji).
bool ota_is_queued(uint64_t node);
// Przerywa bieżącą aktualizację (bramka przestaje ją śledzić; urządzenie może ją dokończyć samo) i czyści kolejkę.
bool ota_request_stop();  // false = nic nie trwało ani nie czekało

enum OtaJobState : uint8_t {
  kJobIdle = 0,
  kJobWaitWake = 1,    // urządzenie LIT: czeka na naciśnięcie przycisku
  kJobAnnounce = 2,    // wysyłanie AnnounceOTAProvider
  kJobWaitQuery = 3,   // ogłoszono dostawcę, czekamy, aż urządzenie zapyta
  kJobRunning = 4,     // zapytanie, pobieranie, wgrywanie
  kJobVerify = 5,      // urządzenie wgrywa i restartuje się: czekamy na nową wersję
};
// Duża (ok. 1,5 KB): trzymać w PSRAM, nie na stosie.
struct OtaJobStatus {
  uint8_t state;       // OtaJobState
  uint64_t node;
  char name[64];
  uint32_t from, target;  // target 0 = nieznana
  int update_state;    // UpdateState z urządzenia (-1 = brak)
  int progress;        // UpdateStateProgress 0-100 (-1 = brak)
  uint32_t elapsed_s;
  char message[160];   // co się dzieje / co zrobić
  int attempt;         // numer próby bieżącego zlecenia (1..attempts_max)
  int attempts_max;
  char prev_fail[120]; // powód porażki poprzedniej próby ("" = pierwsza próba)
  uint64_t queue[8];
  uint8_t queue_attempt[8];     // numer próby, którą zacznie wpis (1 = nowe zlecenie)
  bool queue_offline[8];        // urządzenie offline: wpis czeka, aż wróci
  uint32_t queue_wait_s[8];     // za ile sekund wpis może ruszyć (przerwa przed ponowieniem), 0 = od razu
  char queue_prev_fail[8][120]; // powód porażki poprzedniej próby wpisu ("" = nowe zlecenie)
  int queued;                   // wszystkie wpisy kolejki; tablice wyżej mają tylko pierwsze 8
};
void ota_job_status(OtaJobStatus* out);

struct OtaHistory {
  uint64_t node;
  char name[48];
  uint32_t from, to;   // to = wersja po aktualizacji (0 = nieznana)
  bool ok;
  uint32_t ago_s;      // ile sekund temu się skończyła
  uint32_t took_s;     // od zlecenia do wyniku (wszystkie próby)
  uint8_t attempts;    // ile prób
  char message[120];
};
// Ostatnie aktualizacje od startu bramki (od najnowszej). Zwraca liczbę.
int ota_history(OtaHistory* out, int max);

// Nazwa stanu UpdateState (klaster 0x002A), np. „pobieranie”.
const char* ota_update_state_name(int state);
// Wersja liczbowa z napisem z DCL albo w postaci liczbowej, gdy napisu brak (do opisów).
void ota_version_text(uint32_t version, const char* str, char* buf, size_t size);

// Konsola (m2s ota ...) i dane diagnostyczne (/dev/diag.txt).
void ota_print_list();
void ota_print_status();
// Wypisuje sekcję danych diagnostycznych przez out (wiersze zakończone \n).
void ota_diag(void (*out)(void* ctx, const char* line), void* ctx);

// ---- zgłoszenia z wątku stosu Matter (m2s_supla) ----
// Urządzenie dało znać o sobie (subskrypcja nawiązana, naciśnięcie przycisku): budzi oczekującą aktualizację urządzenia LIT.
void ota_on_activity(uint64_t node);
// Zmiana stanu online urządzenia (subskrypcja nawiązana albo zerwana). Zlecenia urządzeń offline czekają w kolejce na powrót.
void ota_on_online(uint64_t node, bool online);
void ota_on_battery(uint64_t node, int percent);

}  // namespace m2s
