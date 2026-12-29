#include "SharedCredential.h"

#include <Logging.h>

#include <cstring>
#include <string_view>

namespace shared_credential {
namespace {
struct Keys {
  const char* encoded;
  const char* length;
  const char* crc;
};

constexpr Keys keys(Field field) {
  return field == Field::Password ? Keys{"password_obf", "password_len", "password_crc32"}
                                  : Keys{"value_obf", "value_len", "value_crc32"};
}

// IEEE CRC-32 as used by CrossPoint's CredentialIntegrity.h (#2834).
// This detects accidental corruption, not malicious tampering.
constexpr uint32_t crc32(std::string_view data) {
  uint32_t crc = 0xFFFFFFFFU;
  for (const char value : data) {
    crc ^= static_cast<uint8_t>(value);
    for (unsigned bit = 0; bit < 8; ++bit) {
      const uint32_t mask = 0U - (crc & 1U);
      crc = (crc >> 1U) ^ (0xEDB88320U & mask);
    }
  }
  return ~crc;
}
}  // namespace

void write(JsonObject object, Field field, const std::string& value) {
  const auto key = keys(field);
  object[key.encoded] = obfuscation::obfuscateSharedToBase64(value);
  object[key.length] = value.size();
  object[key.crc] = crc32(value);
}

std::string read(JsonVariantConst object, Field field, bool& needsResave, obfuscation::DecodeStatus& status,
                 size_t maxLength) {
  using obfuscation::DecodeStatus;
  const auto key = keys(field);
  const auto length = object[key.length];
  const auto checksum = object[key.crc];
  const bool hasLength = !length.isUnbound();
  const bool hasChecksum = !checksum.isUnbound();
  if (hasLength || hasChecksum) {
    // An explicit integrity field is authoritative: never fall back to plaintext
    // or CPV1 after a malformed length, invalid base64, or failed checksum.
    status = DecodeStatus::INVALID;
    const auto encoded = object[key.encoded];
    if ((hasLength && !length.is<size_t>()) || (hasChecksum && !checksum.is<uint32_t>()) ||
        !encoded.is<const char*>()) {
      LOG_ERR("OBF", "Invalid shared credential metadata");
      return {};
    }
    if (hasLength && length.as<size_t>() > maxLength) {
      status = DecodeStatus::TOO_LONG;
      return {};
    }
    const auto encodedText = encoded.as<JsonString>();
    if (strlen(encodedText.c_str()) != encodedText.size()) {
      LOG_ERR("OBF", "Invalid shared credential encoding");
      return {};
    }
    auto value = obfuscation::deobfuscateSharedFromBase64(encodedText.c_str(), maxLength, &status);
    if (status == DecodeStatus::INVALID || status == DecodeStatus::TOO_LONG) return {};
    if ((hasLength && value.size() != length.as<size_t>()) ||
        (hasChecksum && crc32(value) != checksum.as<uint32_t>())) {
      LOG_ERR("OBF", "Shared credential integrity mismatch");
      status = DecodeStatus::INVALID;
      return {};
    }
    status = value.empty() ? DecodeStatus::EMPTY : DecodeStatus::VALIDATED;
    needsResave |= !hasLength || !hasChecksum;
    return value;
  }

  // No sidecars: migrate both original CrossPoint payloads and existing CPV1
  // CrossInk payloads. Keep the previous decoder's rejection of corrupt CPV1.
  auto value = obfuscation::deobfuscateFromBase64(object[key.encoded] | "", maxLength, &status);
  if (status == DecodeStatus::TOO_LONG) return {};
  if (field == Field::Password && (status == DecodeStatus::INVALID || status == DecodeStatus::EMPTY || value.empty())) {
    const char* legacy = object["password"] | "";
    if (strlen(legacy) > maxLength) {
      status = DecodeStatus::TOO_LONG;
      return {};
    }
    if (*legacy) {
      value = legacy;
      status = DecodeStatus::LEGACY;
    }
  }
  if (status != DecodeStatus::INVALID) needsResave = true;
  return value;
}
}  // namespace shared_credential
