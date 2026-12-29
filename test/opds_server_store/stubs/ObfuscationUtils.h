#pragma once
#include <string>
namespace obfuscation {
enum class DecodeStatus { INVALID, EMPTY, LEGACY, VALIDATED, TOO_LONG };
inline std::string obfuscateToBase64(const std::string& value) { return value.empty() ? "" : "~" + value; }
inline std::string obfuscateSharedToBase64(const std::string& value) { return value.empty() ? "" : "!" + value; }
inline std::string decodeStub(const char* value, size_t maxLength, DecodeStatus* status, bool validated) {
  if (!*value) {
    *status = DecodeStatus::EMPTY;
    return {};
  }
  if (*value != '!' && (!validated || *value != '~')) {
    *status = DecodeStatus::INVALID;
    return {};
  }
  std::string decoded = value + 1;
  if (decoded.size() > maxLength) {
    *status = DecodeStatus::TOO_LONG;
    return {};
  }
  *status = *value == '~' ? DecodeStatus::VALIDATED : DecodeStatus::LEGACY;
  return decoded;
}
inline std::string deobfuscateFromBase64(const char* value, size_t maxLength, DecodeStatus* status) {
  return decodeStub(value, maxLength, status, true);
}
inline std::string deobfuscateSharedFromBase64(const char* value, size_t maxLength, DecodeStatus* status) {
  return decodeStub(value, maxLength, status, false);
}
}  // namespace obfuscation
