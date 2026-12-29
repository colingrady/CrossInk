#pragma once

#include <array>
#include <cstdint>

#include "DeviceUiScale.h"

// Only the old square, pre-rotated bitmaps lack SVG sources. Expand their
// packed rows at compile time, keeping the original bit order and polarity.
template <int Side, const auto& Source>
inline const uint8_t* legacyUiIcon() {
  static_assert(sizeof(Source) == Side * ((Side + 7) / 8));
  if constexpr (!device_ui::scaled) {
    return Source;
  } else {
    static constexpr auto scaled = [] {
      constexpr int size = device_ui::pixels(Side);
      constexpr int stride = (size + 7) / 8;
      std::array<uint8_t, size * stride> bits{};
      bits.fill(0xff);
      for (int y = 0; y < size; ++y) {
        const int row = y * Side / size * ((Side + 7) / 8);
        for (int x = 0; x < size; ++x) {
          const int col = x * Side / size;
          if (!(Source[row + col / 8] & (0x80 >> (col % 8)))) bits[y * stride + x / 8] &= ~(0x80 >> (x % 8));
        }
      }
      return bits;
    }();
    return scaled.data();
  }
}
