#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "EpubRenderMode.h"

// The size layout gives most of the prose, where 256 is the reader's own size.
// Dividing by it makes the main text match that size.
// Balanced mode ignores some CSS rules, so each lookup has its own answer.
struct EpubBodyTextSize {
  static constexpr size_t LOOKUPS = 2;
  // Added when html is smaller than the reader's size, usually to make rem units
  // convenient. Such books need sizes resolved before the smallest size is applied.
  static constexpr uint16_t SMALL_ROOT = 0x8000;
  static constexpr uint16_t size(const uint16_t scale) { return scale & ~SMALL_ROOT; }
  static constexpr size_t lookup(const EpubRenderMode mode) { return mode == EpubRenderMode::CrossInkDefault ? 0 : 1; }

  std::array<uint16_t, LOOKUPS> scales{256, 256};
  uint32_t bytes = 0;  // Prose bytes measured; zero means there was nothing to judge.
};
