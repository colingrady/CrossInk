#pragma once
#include <cstdint>
struct TestClock {
  bool available = true;
  bool valid = true;
  uint16_t year = 2026;
  uint8_t month = 12, day = 28, hour = 23, minute = 50, second = 0;
  bool isAvailable() const { return available; }
  bool getReadingDateTime(uint16_t& y, uint8_t& m, uint8_t& d, uint8_t& h, uint8_t& min, uint8_t& s) const {
    y = year;
    m = month;
    d = day;
    h = hour;
    min = minute;
    s = second;
    return valid;
  }
};
inline TestClock halClock;
