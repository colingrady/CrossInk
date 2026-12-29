#pragma once

#include <ArduinoJson.h>
#include <ObfuscationUtils.h>

#include <limits>
#include <string>

namespace shared_credential {

// Shared SD stores must keep the XOR/base64 payload readable by CrossPoint.
// Length and CRC32 are siblings, not part of the encoded password itself.
enum class Field { Password, HeaderValue };

void write(JsonObject object, Field field, const std::string& value);
std::string read(JsonVariantConst object, Field field, bool& needsResave, obfuscation::DecodeStatus& status,
                 size_t maxLength = std::numeric_limits<size_t>::max());

}  // namespace shared_credential
