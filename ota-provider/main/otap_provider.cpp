// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Klaster OTA Software Update Provider (0x0029): obsługa QueryImage, ApplyUpdateRequest, NotifyUpdateApplied i wysyłka pliku BDX.
//
// Gotowe z connectedhomeip/ESP-Matter: serwer klastra (dekodowanie poleceń, sprawdzanie pól, ACL), sesja BDX (chip::bdx::Responder,
// TransferSession: negocjacja, bloki, limity czasu), budowa adresu bdx:// (chip::bdx::MakeURI). Układ klasy BDX jak w
// OtaBdxSender z komponentu esp_matter_ota_provider. Własne: decyzja, co odpowiedzieć (plik w partycji, zadanie DCL w tle, Busy),
// czytanie bloków z flash z obsługą przesunięcia (StartOffset, BlockQueryWithSkip), jedna sesja naraz z rezerwacją i dziennik.
//
// Odpowiedzi na QueryImage idą od razu (urządzenie czeka ok. 2 s). Gdy pliku jeszcze nie ma, dostawca uruchamia w tle zapytanie
// do DCL i pobieranie, a urządzeniu odpowiada Busy z DelayedActionTime 120 s; urządzenie (DefaultOTARequestor z connectedhomeip)
// pyta ponownie po co najmniej 120 s, najwyżej 3 razy.

#include "otap.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <app/clusters/ota-provider/ota-provider-delegate.h>
#include <app/server/Server.h>
#include <crypto/RandUtils.h>
#include <platform/CHIPDeviceLayer.h>
#include <protocols/bdx/BdxTransferSession.h>
#include <protocols/bdx/BdxUri.h>
#include <protocols/bdx/TransferFacilitator.h>
#include <protocols/interaction_model/StatusCode.h>

static const char* TAG = "otap";

using namespace chip;
using namespace chip::app::Clusters::OtaSoftwareUpdateProvider;
using chip::bdx::StatusCode;
using chip::bdx::TransferControlFlags;
using chip::bdx::TransferSession;
using chip::Protocols::InteractionModel::Status;

namespace otap {
namespace {

constexpr uint32_t kBusyDelaySec = 120;                        // dolna granica w DefaultOTARequestor
constexpr int64_t kReserveTimeoutUs = 90LL * 1000000;          // od UpdateAvailable do pierwszej wiadomości BDX
constexpr int64_t kIdleTimeoutUs = 6LL * 60 * 1000000;         // brak ruchu w trwającej sesji BDX
constexpr int64_t kNoUpdateTtlUs = 60LL * 60 * 1000000;        // "brak nowszej wersji" pamiętane 1 h
constexpr int64_t kErrorTtlUs = 10LL * 60 * 1000000;           // błąd DCL/pobierania pamiętany 10 min
// Blok BDX 1024 B. Mniejszy blok (512 B) nie pomógł: ginęły krótkie wiadomości BlockQuery od urządzenia, a mniejszy blok
// to więcej takich wiadomości (próba 13.12.2026). Urządzenie może zaproponować mniejszy blok i wtedy obowiązuje jego wartość.
constexpr uint16_t kMaxBlockSize = 1024;
// Urządzenie potwierdziło blok, ale nie prosi o następny: po tym czasie dostawca sam podaje sobie prośbę o kolejny blok
// (jakby przyszła BlockQuery) i wysyła go. Czas dłuższy niż wszystkie powtórzenia MRP urządzenia (ok. 25 s), żeby spóźniona
// prawdziwa prośba nie przyszła już po wysłaniu bloku.
constexpr int64_t kKickAfterUs = 40LL * 1000000;
// Jeden blok bez prośby na przestój. Kolejne nie mają sensu: jeśli urządzenie nie potwierdziło tego bloku (próba 13.12.2026:
// żarówka zawieszona, MRP bez potwierdzenia), następny blok poszedłby z pominięciem poprzedniego.
constexpr int kKickMax = 1;
constexpr System::Clock::Timeout kBdxTimeout = System::Clock::Seconds16(5 * 60);   // specyfikacja: co najmniej 5 min

int64_t now_us() { return esp_timer_get_time(); }

// --- Wysyłka BDX z partycji ---

class BdxSender : public chip::bdx::Responder {
 public:
  // Rezerwuje sesję dla węzła (po UpdateAvailable). Inny węzeł dostaje Busy, dopóki sesja trwa albo rezerwacja nie wygaśnie.
  bool Reserve(const ScopedNodeId& peer, uint32_t size) {
    if (IsBusy() && !(peer_ == peer)) return false;
    if (reserved_) Release("ponowne zapytanie tego samego urządzenia");
    BitFlags<TransferControlFlags> flags(TransferControlFlags::kReceiverDrive);
    if (PrepareForTransfer(&DeviceLayer::SystemLayer(), chip::bdx::TransferRole::kSender, flags, kMaxBlockSize, kBdxTimeout,
                           System::Clock::Milliseconds32(50)) != CHIP_NO_ERROR) {
      ESP_LOGE(TAG, "BDX: nie udało się przygotować sesji");
      return false;
    }
    reserved_ = true;
    started_ = false;
    peer_ = peer;
    size_ = size;
    offset_ = 0;
    next_log_ = 0;
    blocks_sent_ = 0;
    awaiting_query_ = kick_pending_ = false;
    kicks_ = 0;
    reserved_at_ = last_activity_ = now_us();
    return true;
  }

  // Sesja trwa (z kontrolą wygaśnięcia rezerwacji i bezczynności).
  bool IsBusy() {
    if (!reserved_) return false;
    const int64_t now = now_us();
    if (!started_ && now - reserved_at_ > kReserveTimeoutUs) {
      Release("urządzenie nie zaczęło pobierania po UpdateAvailable");
    } else if (started_ && now - last_activity_ > kIdleTimeoutUs) {
      Release("brak ruchu w sesji BDX");
    }
    return reserved_;
  }

  void Release(const char* why) {
    if (!reserved_) return;
    ESP_LOGI(TAG, "BDX: koniec sesji z węzłem %016" PRIX64 " (%s), wysłano %" PRIu64 " / %" PRIu32 " B", peer_.GetNodeId(), why,
             offset_, size_);
    ResetTransfer();
    if (mExchangeCtx != nullptr) {
      mExchangeCtx->Close();
      mExchangeCtx = nullptr;
    }
    reserved_ = started_ = false;
  }

  void PrintStatus() {
    if (!IsBusy()) {
      printf("otap: BDX: brak sesji\n");
      return;
    }
    printf("otap: BDX: wezel %016" PRIX64 ", %s, wyslano %" PRIu64 " / %" PRIu32 " B, ostatni ruch %d s temu\n", peer_.GetNodeId(),
           started_ ? "pobiera" : "zarezerwowana, czeka na start", offset_, size_, (int)((now_us() - last_activity_) / 1000000));
  }

 private:
  void OnResponseTimeout(Messaging::ExchangeContext*) override {
    mExchangeCtx = nullptr;
    Release("urządzenie przestało odpowiadać");
  }

  // Przerwanie sesji raportem stanu BDX (wyśle go następny cykl odpytywania, potem Release w kMsgToSend).
  void Abort(StatusCode code) {
    if (mTransfer.AbortTransfer(code) != CHIP_NO_ERROR) Release("nie udało się przerwać sesji");
  }

  // Żarówki IKEA KAJPLATS (1.0.28) czasem nie proszą o kolejny blok, choć potwierdziły poprzedni (w licznikach wiadomości
  // urządzenia brakuje wtedy jednej wiadomości, która nie przychodzi też jako powtórzenie), a po 5-6 min przerywają pobieranie,
  // które przy następnej próbie zaczyna się od zera (13.12.2026). Dostawca podaje wtedy swojej sesji BDX prośbę
  // o kolejny blok i wysyła go bez prośby. Urządzenie, które na ten blok czeka, przyjmuje go i pobiera dalej; urządzenie, które
  // nie czeka, odpowie raportem błędu i sesja się skończy (szybciej niż po 5 min).
  void Kick() {
    System::PacketBufferHandle buf = System::PacketBufferHandle::New(sizeof(uint32_t));
    if (buf.IsNull()) return;
    const uint32_t counter = blocks_sent_;
    uint8_t* p = buf->Start();
    p[0] = counter & 0xff;
    p[1] = (counter >> 8) & 0xff;
    p[2] = (counter >> 16) & 0xff;
    p[3] = (counter >> 24) & 0xff;
    buf->SetDataLength(sizeof(uint32_t));
    PayloadHeader header;
    header.SetMessageType(chip::bdx::MessageType::BlockQuery);
    kicks_++;
    kick_pending_ = true;
    ESP_LOGW(TAG, "BDX: węzeł %016" PRIX64 " nie prosi o blok %" PRIu32 " od %d s: wysyłam go bez prośby",
             peer_.GetNodeId(), counter, (int)((now_us() - last_block_us_) / 1000000));
    last_block_us_ = now_us();
    const CHIP_ERROR err = mTransfer.HandleMessageReceived(header, std::move(buf), System::SystemClock().GetMonotonicTimestamp());
    if (err != CHIP_NO_ERROR) {
      kick_pending_ = false;
      ESP_LOGE(TAG, "BDX: wysłanie bloku bez prośby nieudane: %" CHIP_ERROR_FORMAT, err.Format());
    }
  }

  void SendBlock() {
    const uint16_t block = mTransfer.GetTransferBlockSize();
    const uint32_t len = offset_ >= size_ ? 0 : static_cast<uint32_t>(std::min<uint64_t>(block, size_ - offset_));
    System::PacketBufferHandle buf = System::PacketBufferHandle::New(block);
    if (buf.IsNull() || (len > 0 && store_read(static_cast<uint32_t>(offset_), buf->Start(), len) != ESP_OK)) {
      ESP_LOGE(TAG, "BDX: nie udało się odczytać bloku z flash (przesunięcie %" PRIu64 ")", offset_);
      Abort(StatusCode::kTransferFailedUnknownError);
      return;
    }
    TransferSession::BlockData data;
    data.Data = buf->Start();
    data.Length = len;
    data.IsEof = offset_ + len >= size_;
    if (mTransfer.PrepareBlock(data) != CHIP_NO_ERROR) {
      ESP_LOGE(TAG, "BDX: PrepareBlock nieudane");
      Abort(StatusCode::kTransferFailedUnknownError);
      return;
    }
    offset_ += len;
    blocks_sent_++;
    last_block_us_ = now_us();
    awaiting_query_ = !data.IsEof;
    if (size_ > 0 && offset_ * 10 / size_ >= next_log_) {
      ESP_LOGI(TAG, "BDX: wysłano %" PRIu64 " / %" PRIu32 " B (%d%%)", offset_, size_, (int)(offset_ * 100 / size_));
      next_log_ = offset_ * 10 / size_ + 1;
    }
  }

  void HandleTransferSessionOutput(TransferSession::OutputEvent& event) override {
    if (event.EventType != TransferSession::OutputEventType::kNone) last_activity_ = now_us();
    switch (event.EventType) {
      case TransferSession::OutputEventType::kNone:
        if (started_ && awaiting_query_ && kicks_ < kKickMax && now_us() - last_block_us_ > kKickAfterUs) Kick();
        break;
      case TransferSession::OutputEventType::kMsgToSend: {
        if (mExchangeCtx == nullptr) {
          ESP_LOGE(TAG, "BDX: brak kontekstu wymiany");
          return;
        }
        Messaging::SendFlags flags;
        const bool status_report = event.msgTypeData.HasMessageType(Protocols::SecureChannel::MsgType::StatusReport);
        // Blok wysłany bez prośby (Kick): wymiana nadal czeka na odpowiedź na poprzedni blok, a drugiego oczekiwania
        // ExchangeContext nie przyjmie (CHIP_ERROR_INCORRECT_STATE).
        if (!status_report && !mExchangeCtx->IsResponseExpected()) flags.Set(Messaging::SendMessageFlags::kExpectResponse);
        const CHIP_ERROR err = mExchangeCtx->SendMessage(event.msgTypeData.ProtocolId, event.msgTypeData.MessageType,
                                                         std::move(event.MsgData), flags);
        if (err != CHIP_NO_ERROR) {
          ESP_LOGE(TAG, "BDX: wysłanie wiadomości nieudane: %" CHIP_ERROR_FORMAT, err.Format());
          Release("błąd wysyłania");
        } else if (status_report) {
          mExchangeCtx = nullptr;   // po raporcie stanu wymiana zamyka się sama
          Release("przerwano (raport stanu)");
        }
        break;
      }
      case TransferSession::OutputEventType::kInitReceived: {
        const bool peer_ok = mExchangeCtx != nullptr && mExchangeCtx->HasSessionHandle() &&
                             mExchangeCtx->GetSessionHandle()->GetPeer() == peer_;
        const uint64_t start = event.transferInitData.StartOffset;
        if (!peer_ok) {
          ESP_LOGW(TAG, "BDX: pobieranie zaczął inny węzeł niż ten, który dostał UpdateAvailable: odrzucone");
          Abort(StatusCode::kUnexpectedMessage);
          break;
        }
        if (start >= size_) {
          ESP_LOGW(TAG, "BDX: przesunięcie startu %" PRIu64 " poza plikiem", start);
          Abort(StatusCode::kStartOffsetNotSupported);
          break;
        }
        TransferSession::TransferAcceptData accept;
        accept.ControlMode = TransferControlFlags::kReceiverDrive;   // OTA: zawsze odbiorca prosi o bloki
        accept.MaxBlockSize = mTransfer.GetTransferBlockSize();
        accept.StartOffset = start;
        accept.Length = size_ - start;
        if (mTransfer.AcceptTransfer(accept) != CHIP_NO_ERROR) {
          ESP_LOGE(TAG, "BDX: AcceptTransfer nieudane");
          Release("błąd negocjacji");
          break;
        }
        started_ = true;
        offset_ = start;
        next_log_ = size_ ? offset_ * 10 / size_ + 1 : 0;
        ESP_LOGI(TAG, "BDX: węzeł %016" PRIX64 " zaczyna pobieranie: %.*s, od bajtu %" PRIu64 ", blok %u B", peer_.GetNodeId(),
                 (int)event.transferInitData.FileDesLength, reinterpret_cast<const char*>(event.transferInitData.FileDesignator),
                 start, mTransfer.GetTransferBlockSize());
        break;
      }
      case TransferSession::OutputEventType::kQueryReceived:
        if (!kick_pending_) kicks_ = 0;
        kick_pending_ = awaiting_query_ = false;
        SendBlock();
        break;
      case TransferSession::OutputEventType::kQueryWithSkipReceived:
        kicks_ = 0;
        kick_pending_ = awaiting_query_ = false;
        offset_ = std::min<uint64_t>(offset_ + event.bytesToSkip.BytesToSkip, size_);
        SendBlock();
        break;
      case TransferSession::OutputEventType::kAckReceived:
        break;
      case TransferSession::OutputEventType::kAckEOFReceived:
        ESP_LOGI(TAG, "BDX: węzeł %016" PRIX64 " pobrał cały plik", peer_.GetNodeId());
        Release("plik wysłany");
        break;
      case TransferSession::OutputEventType::kStatusReceived:
        ESP_LOGW(TAG, "BDX: urządzenie przerwało pobieranie (kod 0x%04x)", static_cast<unsigned>(event.statusData.statusCode));
        Release("przerwane przez urządzenie");
        break;
      case TransferSession::OutputEventType::kInternalError:
        Release("błąd wewnętrzny BDX");
        break;
      case TransferSession::OutputEventType::kTransferTimeout:
        Release("przekroczony czas BDX");
        break;
      default:
        ESP_LOGW(TAG, "BDX: nieobsługiwane zdarzenie %d", static_cast<int>(event.EventType));
        break;
    }
  }

  bool reserved_ = false;
  bool started_ = false;
  ScopedNodeId peer_;
  uint32_t size_ = 0;
  uint64_t offset_ = 0;
  uint64_t next_log_ = 0;
  int64_t reserved_at_ = 0;
  int64_t last_activity_ = 0;
  uint32_t blocks_sent_ = 0;      // numer następnego bloku (licznik BlockQuery)
  int64_t last_block_us_ = 0;
  bool awaiting_query_ = false;   // blok wysłany, czekamy na prośbę o następny
  bool kick_pending_ = false;     // prośba podana przez dostawcę (Kick), nie przez urządzenie
  int kicks_ = 0;
};

BdxSender g_bdx;

// --- Pamięć wyników DCL (brak nowszej wersji, błędy) ---

struct LookupEntry {
  uint16_t vid, pid;
  uint32_t current;
  LookupResult result;
  int64_t at;
};
LookupEntry g_lookups[8];
int g_lookup_next = 0;

const LookupEntry* lookup_find(uint16_t vid, uint16_t pid, uint32_t current) {
  const int64_t now = now_us();
  for (const auto& e : g_lookups) {
    if (e.at == 0 || e.vid != vid || e.pid != pid || e.current != current) continue;
    const int64_t ttl = e.result == LookupResult::kNoUpdate ? kNoUpdateTtlUs : kErrorTtlUs;
    if (now - e.at < ttl) return &e;
  }
  return nullptr;
}

void lookup_done(uint16_t vid, uint16_t pid, uint32_t current, LookupResult result, const Candidate* cand) {
  if (result == LookupResult::kReady) {
    ESP_LOGI(TAG, "gotowe: %04x/%04x wersja %" PRIu32 " (%s) czeka na ponowne zapytanie urządzenia", vid, pid, cand->version,
             cand->version_str);
    return;
  }
  ESP_LOGI(TAG, "%04x/%04x dla wersji %" PRIu32 ": %s", vid, pid, current,
           result == LookupResult::kNoUpdate ? "brak nowszej wersji z plikiem w DCL" : "błąd (szczegóły wyżej), ponowna próba za 10 min");
  g_lookups[g_lookup_next] = {vid, pid, current, result, now_us()};
  g_lookup_next = (g_lookup_next + 1) % (int)(sizeof(g_lookups) / sizeof(g_lookups[0]));
}

bool applicable(const StoredFile& f, uint16_t vid, uint16_t pid, uint32_t current) {
  return f.valid && f.vid == vid && f.pid == pid && f.version > current && current >= f.min_applicable &&
         current <= f.max_applicable;
}

// --- Delegat klastra ---

class Delegate : public chip::app::Clusters::OTAProviderDelegate {
 public:
  void HandleQueryImage(chip::app::CommandHandler* cmd, const chip::app::ConcreteCommandPath& path,
                        const Commands::QueryImage::DecodableType& data) override {
    const Access::SubjectDescriptor sd = cmd->GetSubjectDescriptor();
    const ScopedNodeId peer(sd.subject, sd.fabricIndex);
    ESP_LOGI(TAG, "QueryImage od węzła %016" PRIX64 ": VID %04x PID %04x wersja %" PRIu32, sd.subject,
             static_cast<unsigned>(data.vendorID), data.productID, data.softwareVersion);
    bool bdx = false;
    auto it = data.protocolsSupported.begin();
    while (it.Next()) bdx |= it.GetValue() == DownloadProtocolEnum::kBDXSynchronous;
    if (!bdx) {
      Reply(cmd, path, OTAQueryStatus::kDownloadProtocolNotSupported, "urządzenie nie obsługuje BDX");
      return;
    }
    const uint16_t vid = static_cast<uint16_t>(data.vendorID);
    if (store_job_running()) {
      Reply(cmd, path, OTAQueryStatus::kBusy, "trwa sprawdzanie DCL albo pobieranie pliku");
      return;
    }
    const StoredFile f = store_file();
    if (applicable(f, vid, data.productID, data.softwareVersion)) {
      if (!g_bdx.Reserve(peer, f.size)) {
        Reply(cmd, path, OTAQueryStatus::kBusy, "trwa wysyłka pliku do innego urządzenia");
        return;
      }
      SendUpdateAvailable(cmd, path, sd.fabricIndex, f);
      return;
    }
    const LookupEntry* e = lookup_find(vid, data.productID, data.softwareVersion);
    if (e) {
      Reply(cmd, path, OTAQueryStatus::kNotAvailable,
            e->result == LookupResult::kNoUpdate ? "brak nowszej wersji w DCL" : "ostatnia próba nieudana (ponowienie za kilka minut)");
      return;
    }
    if (g_bdx.IsBusy()) {
      // Nowy plik zastąpiłby ten, który właśnie idzie do innego urządzenia.
      Reply(cmd, path, OTAQueryStatus::kBusy, "trwa wysyłka pliku do innego urządzenia");
      return;
    }
    if (store_job_start(vid, data.productID, data.softwareVersion, lookup_done) != ESP_OK) {
      Reply(cmd, path, OTAQueryStatus::kBusy, "nie udało się uruchomić zadania");
      return;
    }
    Reply(cmd, path, OTAQueryStatus::kBusy, "sprawdzam DCL i pobieram plik, urządzenie zapyta ponownie");
  }

  void HandleApplyUpdateRequest(chip::app::CommandHandler* cmd, const chip::app::ConcreteCommandPath& path,
                                const Commands::ApplyUpdateRequest::DecodableType& data) override {
    const bool token_ok = data.updateToken.data_equal(ByteSpan(token_));
    ESP_LOGI(TAG, "ApplyUpdateRequest od węzła %016" PRIX64 ": wersja %" PRIu32 "%s: Proceed", cmd->GetSubjectDescriptor().subject,
             data.newVersion, token_ok ? "" : " (inny token niż ostatnio wydany)");
    // Zawsze Proceed: o tym, czy aktualizować, decyduje bramka (AnnounceOTAProvider dopiero po kliknięciu w panelu).
    Commands::ApplyUpdateResponse::Type response;
    response.action = OTAApplyUpdateAction::kProceed;
    response.delayedActionTime = 0;
    cmd->AddResponse(path, response);
  }

  void HandleNotifyUpdateApplied(chip::app::CommandHandler* cmd, const chip::app::ConcreteCommandPath& path,
                                 const Commands::NotifyUpdateApplied::DecodableType& data) override {
    ESP_LOGI(TAG, "NotifyUpdateApplied od węzła %016" PRIX64 ": działa wersja %" PRIu32, cmd->GetSubjectDescriptor().subject,
             data.softwareVersion);
    cmd->AddStatus(path, Status::Success);
  }

 private:
  void Reply(chip::app::CommandHandler* cmd, const chip::app::ConcreteCommandPath& path, OTAQueryStatus status, const char* why) {
    Commands::QueryImageResponse::Type response;
    response.status = status;
    if (status == OTAQueryStatus::kBusy) response.delayedActionTime.Emplace(kBusyDelaySec);
    ESP_LOGI(TAG, "QueryImageResponse: %s (%s)",
             status == OTAQueryStatus::kBusy ? "Busy" : status == OTAQueryStatus::kNotAvailable ? "NotAvailable" : "DownloadProtocolNotSupported",
             why);
    cmd->AddResponse(path, response);
  }

  void SendUpdateAvailable(chip::app::CommandHandler* cmd, const chip::app::ConcreteCommandPath& path, FabricIndex fabric,
                           const StoredFile& f) {
    const FabricInfo* info = Server::GetInstance().GetFabricTable().FindFabricWithIndex(fabric);
    if (!info) {
      g_bdx.Release("brak fabric");
      cmd->AddStatus(path, Status::Failure);
      return;
    }
    snprintf(designator_, sizeof(designator_), "m2s-%04x-%04x-%" PRIu32 ".ota", f.vid, f.pid, f.version);
    MutableCharSpan uri(uri_);
    if (chip::bdx::MakeURI(info->GetNodeId(), CharSpan::fromCharString(designator_), uri) != CHIP_NO_ERROR) {
      g_bdx.Release("błąd adresu");
      cmd->AddStatus(path, Status::Failure);
      return;
    }
    for (auto& b : token_) b = Crypto::GetRandU8();
    Commands::QueryImageResponse::Type response;
    response.status = OTAQueryStatus::kUpdateAvailable;
    response.imageURI.Emplace(CharSpan(uri.data(), uri.size()));
    response.softwareVersion.Emplace(f.version);
    response.softwareVersionString.Emplace(CharSpan(f.version_str, strnlen(f.version_str, 64)));
    response.updateToken.Emplace(ByteSpan(token_));
    ESP_LOGI(TAG, "QueryImageResponse: UpdateAvailable, wersja %" PRIu32 " (%s), %" PRIu32 " B, %.*s", f.version, f.version_str,
             f.size, (int)uri.size(), uri.data());
    cmd->AddResponse(path, response);
  }

  char designator_[48] = {};
  char uri_[96] = {};
  uint8_t token_[32] = {};
};

Delegate g_delegate;

}  // namespace

void* provider_delegate() {
  return static_cast<chip::app::Clusters::OTAProviderDelegate*>(&g_delegate);
}

esp_err_t provider_init(uint16_t endpoint) {
  const CHIP_ERROR err = Server::GetInstance().GetExchangeManager().RegisterUnsolicitedMessageHandlerForProtocol(
      Protocols::BDX::Id, &g_bdx);
  if (err != CHIP_NO_ERROR) {
    ESP_LOGE(TAG, "rejestracja BDX nieudana: %" CHIP_ERROR_FORMAT, err.Format());
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "dostawca OTA gotowy: klaster 0x0029 na endpoincie %u", endpoint);
  return ESP_OK;
}

void provider_print_status() {
  const StoredFile f = store_file();
  if (f.valid) {
    printf("otap: plik: VID %04x PID %04x wersja %" PRIu32 " (%s), %" PRIu32 " B, dla wersji %" PRIu32 "-%" PRIu32 "\n", f.vid,
           f.pid, f.version, f.version_str, f.size, f.min_applicable, f.max_applicable);
  } else {
    printf("otap: plik: brak\n");
  }
  printf("otap: miejsce na plik: %" PRIu32 " KB\n", store_capacity() / 1024);
  if (store_job_running()) {
    uint32_t done, total;
    store_job_progress(&done, &total);
    printf("otap: zadanie DCL/pobieranie trwa: %" PRIu32 " / %" PRIu32 " KB\n", done / 1024, total / 1024);
  }
  g_bdx.PrintStatus();
  printf("otap: sparowany: %s (fabric: %u)\n", Server::GetInstance().GetFabricTable().FabricCount() ? "tak" : "nie",
         (unsigned)Server::GetInstance().GetFabricTable().FabricCount());
  printf("otap: pamiec wewnetrzna: wolne %u KB, najmniej od startu %u KB, najwiekszy blok %u KB",
         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
         (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  if (heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0) {
    printf("; PSRAM: wolne %u z %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024));
  }
  printf("\n");
}

}  // namespace otap
