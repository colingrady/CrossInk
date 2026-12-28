#pragma once

#include <string>

namespace SleepBookSync {
using Cancel = bool (*)(void*);
using Connect = bool (*)(Cancel, void*);
// Before charging preparation, also check for wake or unplug during sync.
// The caller supplies Wi-Fi setup so progress can be mapped before Wi-Fi uses heap.
void run(const std::string& path, bool progressSafe, Connect ensureConnected, Cancel cancelCharging = nullptr,
         void* context = nullptr);
}  // namespace SleepBookSync
