// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Kod parowania dostawcy: losowy kod (passcode) i dyskryminator generowane przy pierwszym starcie i zapisane w NVS (przestrzeń "otap",
// poza danymi Matter, więc przywrócenie ustawień fabrycznych Matter go nie zmienia; zmienia go dopiero wgranie z wymazaniem flash).
// Dzięki temu każdy moduł ma własny kod do naklejki, a nie wspólny kod testowy z przykładów ESP-Matter.

#include "otap.h"

#include <stdio.h>
#include <string.h>

#include <bootloader_random.h>
#include <esp_log.h>
#include <esp_matter_providers.h>
#include <esp_random.h>
#include <nvs.h>

#include <crypto/CHIPCryptoPAL.h>
#include <lib/support/Span.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/CommissionableDataProvider.h>
#include <setup_payload/OnboardingCodesUtil.h>
#include <setup_payload/SetupPayload.h>

static const char* TAG = "otap_code";

namespace otap {
namespace {

constexpr uint32_t kIterations = 1000;   // minimum ze specyfikacji; liczenie weryfikatora na C6 trwa ułamek sekundy
constexpr size_t kSaltLen = 16;

class CodeProvider : public chip::DeviceLayer::CommissionableDataProvider {
 public:
  void Load() {
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open("otap", NVS_READWRITE, &h) == ESP_OK) {
      size_t salt_len = sizeof(salt_);
      ok = nvs_get_u32(h, "pin", &pin_) == ESP_OK && nvs_get_u16(h, "disc", &disc_) == ESP_OK &&
           nvs_get_blob(h, "salt", salt_, &salt_len) == ESP_OK && salt_len == kSaltLen &&
           chip::SetupPayload::IsValidSetupPIN(pin_) && disc_ <= 0xFFF;
      if (!ok) {
        // Generator sprzętowy. Radio jeszcze nie działa, więc na czas losowania włączone jest źródło entropii z ADC
        // (bootloader_random_enable), bez niego liczby przed startem Wi-Fi nie są w pełni losowe.
        bootloader_random_enable();
        do {
          pin_ = 1 + esp_random() % 99999998;
        } while (!chip::SetupPayload::IsValidSetupPIN(pin_));
        disc_ = esp_random() & 0xFFF;
        esp_fill_random(salt_, sizeof(salt_));
        bootloader_random_disable();
        ok = nvs_set_u32(h, "pin", pin_) == ESP_OK && nvs_set_u16(h, "disc", disc_) == ESP_OK &&
             nvs_set_blob(h, "salt", salt_, sizeof(salt_)) == ESP_OK && nvs_commit(h) == ESP_OK;
        ESP_LOGI(TAG, "nowy kod parowania zapisany w NVS (%s)", ok ? "ok" : "BŁĄD zapisu");
      }
      nvs_close(h);
    }
    if (!ok) ESP_LOGE(TAG, "brak zapisanego kodu parowania: kod zmieni się po restarcie");
  }

  CHIP_ERROR GetSetupDiscriminator(uint16_t& setupDiscriminator) override {
    setupDiscriminator = disc_;
    return CHIP_NO_ERROR;
  }
  CHIP_ERROR SetSetupDiscriminator(uint16_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
  CHIP_ERROR GetSpake2pIterationCount(uint32_t& iterationCount) override {
    iterationCount = kIterations;
    return CHIP_NO_ERROR;
  }
  CHIP_ERROR GetSpake2pSalt(chip::MutableByteSpan& saltBuf) override {
    return chip::CopySpanToMutableSpan(chip::ByteSpan(salt_), saltBuf);
  }
  CHIP_ERROR GetSpake2pVerifier(chip::MutableByteSpan& verifierBuf, size_t& outVerifierLen) override {
    // Weryfikator SPAKE2+ liczony przy pierwszym użyciu (w zadaniu CHIP, po inicjalizacji kryptografii) i trzymany w RAM.
    if (!verifier_ready_) {
      chip::Crypto::Spake2pVerifier verifier;
      ReturnErrorOnFailure(verifier.Generate(kIterations, chip::ByteSpan(salt_), pin_));
      chip::MutableByteSpan out(verifier_);
      ReturnErrorOnFailure(verifier.Serialize(out));
      verifier_ready_ = true;
    }
    outVerifierLen = sizeof(verifier_);
    return chip::CopySpanToMutableSpan(chip::ByteSpan(verifier_), verifierBuf);
  }
  CHIP_ERROR GetSetupPasscode(uint32_t& setupPasscode) override {
    setupPasscode = pin_;
    return CHIP_NO_ERROR;
  }
  CHIP_ERROR SetSetupPasscode(uint32_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }

 private:
  uint32_t pin_ = 0;
  uint16_t disc_ = 0;
  uint8_t salt_[kSaltLen] = {};
  uint8_t verifier_[chip::Crypto::kSpake2p_VerifierSerialized_Length] = {};
  bool verifier_ready_ = false;
};

CodeProvider g_provider;

}  // namespace

void code_init() {
  g_provider.Load();
  esp_matter::set_custom_commissionable_data_provider(&g_provider);
}

void code_print() {
  char qr[128];
  char manual[32];
  chip::MutableCharSpan qr_span(qr), manual_span(manual);
  const auto flags = chip::RendezvousInformationFlags(chip::RendezvousInformationFlag::kBLE);
  chip::DeviceLayer::PlatformMgr().LockChipStack();
  const bool ok = GetQRCode(qr_span, flags) == CHIP_NO_ERROR && GetManualPairingCode(manual_span, flags) == CHIP_NO_ERROR;
  chip::DeviceLayer::PlatformMgr().UnlockChipStack();
  if (!ok) {
    printf("otap: nie udalo sie utworzyc kodu parowania\n");
    return;
  }
  printf("otap: kod parowania QR %.*s  kod reczny %.*s\n", (int)qr_span.size(), qr_span.data(), (int)manual_span.size(),
         manual_span.data());
}

}  // namespace otap
