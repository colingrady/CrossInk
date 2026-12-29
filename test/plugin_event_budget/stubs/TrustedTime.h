#pragma once
#include <cstdint>
namespace trustedtime {
inline int64_t testWall = 1798501800;
inline int64_t trustedNow() { return testWall + 4920; }
inline int64_t wallNow() { return testWall; }
inline void startSync() {}
}  // namespace trustedtime
