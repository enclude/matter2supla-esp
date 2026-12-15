// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Konfiguracja supla-device (serwer, e-mail, GUID, AUTHKEY, stan kanałów) w NVS, w przestrzeni nazw "supla"
// domyślnej partycji. Zastępuje NvsConfig z portu ESP-IDF, który zakłada własne partycje i szyfrowanie.
#pragma once

#include <nvs.h>
#include <supla/storage/config.h>

class M2sConfig : public Supla::Config {
 public:
  M2sConfig() = default;
  bool init() override;
  void removeAll() override;
  bool isConfigModeSupported() override { return false; }
  bool generateGuidAndAuthkey() override;
  void commit() override;

  bool setString(const char* key, const char* value) override;
  bool getString(const char* key, char* value, size_t maxSize) override;
  int getStringSize(const char* key) override;
  bool setBlob(const char* key, const char* value, size_t blobSize) override;
  bool getBlob(const char* key, char* value, size_t blobSize) override;
  int getBlobSize(const char* key) override;
  bool getInt8(const char* key, int8_t* result) override;
  bool getUInt8(const char* key, uint8_t* result) override;
  bool getInt32(const char* key, int32_t* result) override;
  bool getUInt32(const char* key, uint32_t* result) override;
  bool setInt8(const char* key, const int8_t value) override;
  bool setUInt8(const char* key, const uint8_t value) override;
  bool setInt32(const char* key, const int32_t value) override;
  bool setUInt32(const char* key, const uint32_t value) override;
  bool eraseKey(const char* key) override;

  // true: brakuje GUID albo AuthKey bramki z kontem SUPLA, a generateGuidAndAuthkey() odmówiło nowej tożsamości.
  bool identityMissing() const { return identityMissing_; }

 private:
  nvs_handle_t handle_ = 0;
  bool identityMissing_ = false;
};
