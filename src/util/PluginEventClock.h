#pragma once

#include <TrustedTime.h>
#ifndef SIMULATOR
#include <HalClock.h>
#endif

#include <cstdint>

namespace pluginevents {

// Event timestamps describe real UTC time, not the monotonic loan-expiry floor.
// Prefer the reader's battery-backed RTC (also used by the status bar), since
// the system clock retained across sleep can be ahead of it.
inline int64_t wallEpoch() {
#ifndef SIMULATOR
  if (halClock.isAvailable()) {
    uint16_t year;
    uint8_t month, day, hour, minute, second;
    if (!halClock.getReadingDateTime(year, month, day, hour, minute, second) || year < 2025) return 0;
    // Convert the validated UTC calendar without applying the local TZ offset.
    const int y = year - (month <= 2);
    const int era = y / 400;
    const unsigned yoe = y - era * 400;
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = era * 146097LL + doe - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second;
  }
#endif
  // An RTC-less device needs a live NTP/retained wall clock. The persisted
  // expiry floor alone does not establish the date or time of an event.
  return trustedtime::wallNow();
}

}  // namespace pluginevents
