#pragma once

#include <cmath>
#include <cstdint>

namespace SleepProgressPolicy {
struct Budget {
  uint32_t started;
  bool (*cancelCharging)(void*) = nullptr;
  void* context = nullptr;
  uint32_t lastPoll = started;
  bool cancelled = false;

  bool shouldStop(const uint32_t now) {
    // Include Wi-Fi setup. Only an interruptible charging pass gets extra time.
    if (cancelled || now - started >= (cancelCharging ? 30000U : 15000U)) return true;
    // The transport can check cancellation for every byte.
    if (cancelCharging && now - lastPoll >= 20U) {
      lastPoll = now;
      cancelled = cancelCharging(context);
    }
    return cancelled;
  }
};

enum class Remote { Absent, Present, Unavailable };

// Unattended sync only moves the server forward. Equivalent positions, malformed
// values, or an unreadable remote are left to the normal interactive Sync Book flow.
inline bool mayUpload(const float local, const Remote remote, const float server) {
  constexpr float MIN_ADVANCE = 0.001f;  // Same 0.1 percentage-point tolerance as manual sync.
  if (!std::isfinite(local) || local < 0.0f || local > 1.0f) return false;
  if (remote == Remote::Absent) return true;
  return remote == Remote::Present && std::isfinite(server) && server >= 0.0f && server <= 1.0f &&
         local - server > MIN_ADVANCE;
}
}  // namespace SleepProgressPolicy
