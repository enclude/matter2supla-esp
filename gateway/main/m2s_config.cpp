// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later

#include "m2s_config.h"

#include <esp_log.h>
#include <esp_random.h>
#include <string.h>
#include <supla-common/proto.h>

static const char* TAG = "m2s_cfg";
static const char kNamespace[] = "supla";

bool M2sConfig::init() {
  if (handle_ != 0) {
    return true;
  }
  esp_err_t err = nvs_open(kNamespace, NVS_READWRITE, &handle_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "nvs_open(%s): %s", kNamespace, esp_err_to_name(err));
    initResult = false;
    return false;
  }
  initResult = true;
  setConfigInitDone(true);
  return true;
}

void M2sConfig::removeAll() {
  if (handle_ != 0) {
    nvs_erase_all(handle_);
    nvs_commit(handle_);
  }
}

void M2sConfig::commit() {
  if (handle_ != 0) {
    nvs_commit(handle_);
  }
}

// supla-device woła to przy starcie, gdy nie odczyta GUID albo AuthKey. Nową tożsamość dostaje tylko bramka bez konta SUPLA
// (pierwsze uruchomienie, czyszczenie do stanu początkowego). Bramka z zapisanym e-mailem albo serwerem była już zarejestrowana:
// brak GUID oznacza uszkodzone albo niepełne NVS, a nowy GUID zrobiłby z niej w SUPLA Cloud nowe urządzenie, bez reakcji,
// powiadomień i scen starego. Wtedy odmawiamy: supla-device zgłasza brak GUID (status 22) i nie łączy się z serwerem, panel
// pokazuje ostrzeżenie, a tożsamość wraca z kopii zapasowej.
bool M2sConfig::generateGuidAndAuthkey() {
  if (getStringSize("email") > 1 || getStringSize("suplaserver") > 1) {
    identityMissing_ = true;
    ESP_LOGE(TAG, "brak GUID albo AuthKey w konfiguracji bramki z kontem SUPLA: nie tworzę nowej tożsamości (odtwórz kopię zapasową)");
    return false;
  }
  char guid[SUPLA_GUID_SIZE];
  char authkey[SUPLA_AUTHKEY_SIZE];
  esp_fill_random(guid, sizeof(guid));
  esp_fill_random(authkey, sizeof(authkey));
  return setGUID(guid) && setAuthKey(authkey);
}

// Każdy zapis kończy się commitem: konfiguracja zmienia się rzadko (rejestracja, nazwy), więc nie ma obaw o zużycie flash.
bool M2sConfig::setString(const char* key, const char* value) {
  return handle_ != 0 && nvs_set_str(handle_, key, value) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}

bool M2sConfig::getString(const char* key, char* value, size_t maxSize) {
  if (handle_ == 0) return false;
  size_t len = maxSize;
  return nvs_get_str(handle_, key, value, &len) == ESP_OK;
}

int M2sConfig::getStringSize(const char* key) {
  if (handle_ == 0) return -1;
  size_t len = 0;
  return nvs_get_str(handle_, key, nullptr, &len) == ESP_OK ? static_cast<int>(len) : -1;
}

bool M2sConfig::setBlob(const char* key, const char* value, size_t blobSize) {
  return handle_ != 0 && nvs_set_blob(handle_, key, value, blobSize) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}

bool M2sConfig::getBlob(const char* key, char* value, size_t blobSize) {
  if (handle_ == 0) return false;
  size_t len = blobSize;
  return nvs_get_blob(handle_, key, value, &len) == ESP_OK;
}

int M2sConfig::getBlobSize(const char* key) {
  if (handle_ == 0) return -1;
  size_t len = 0;
  return nvs_get_blob(handle_, key, nullptr, &len) == ESP_OK ? static_cast<int>(len) : -1;
}

bool M2sConfig::getInt8(const char* key, int8_t* result) { return handle_ != 0 && nvs_get_i8(handle_, key, result) == ESP_OK; }
bool M2sConfig::getUInt8(const char* key, uint8_t* result) { return handle_ != 0 && nvs_get_u8(handle_, key, result) == ESP_OK; }
bool M2sConfig::getInt32(const char* key, int32_t* result) { return handle_ != 0 && nvs_get_i32(handle_, key, result) == ESP_OK; }
bool M2sConfig::getUInt32(const char* key, uint32_t* result) { return handle_ != 0 && nvs_get_u32(handle_, key, result) == ESP_OK; }

bool M2sConfig::setInt8(const char* key, const int8_t value) {
  return handle_ != 0 && nvs_set_i8(handle_, key, value) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}
bool M2sConfig::setUInt8(const char* key, const uint8_t value) {
  return handle_ != 0 && nvs_set_u8(handle_, key, value) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}
bool M2sConfig::setInt32(const char* key, const int32_t value) {
  return handle_ != 0 && nvs_set_i32(handle_, key, value) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}
bool M2sConfig::setUInt32(const char* key, const uint32_t value) {
  return handle_ != 0 && nvs_set_u32(handle_, key, value) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}

bool M2sConfig::eraseKey(const char* key) {
  if (handle_ == 0) return false;
  esp_err_t err = nvs_erase_key(handle_, key);
  if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) {
    nvs_commit(handle_);
    return true;
  }
  return false;
}
