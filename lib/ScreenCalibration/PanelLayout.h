#pragma once

#include <algorithm>
#include <array>

#include "ScreenInsets.h"

// CrossInk UI clearance policy, separate from user-adjustable straight edges.
struct PanelLayout {
  int headerOffsetY = 0;
  bool headerUsesCornerInsets = true;
  int statusBarOffsetY = 0;
  bool statusBarAtCalibratedEdge = false;
  int tabBarOffsetY = 0;
  int tabBarHeightPct = 100;
  int tabBarWidthPct = 100;

  std::array<int, 2> headerSideInsets(const ScreenInsets& insets, unsigned orientation) const {
    const auto edges = insets.rotated(orientation).edges;
    if (!headerUsesCornerInsets) return {edges[3], edges[1]};
    const auto corners = insets.corners(orientation);
    return {std::max<int>(edges[3], corners[0]), std::max<int>(edges[1], corners[1])};
  }

  int topStatusBarY(const ScreenInsets& insets, unsigned orientation, int legacyOrigin) const {
    return statusBarAtCalibratedEdge ? insets.rotated(orientation).edges[0]
                                     : insets.topOrigin(orientation, legacyOrigin);
  }

  // Apply the board's tab proportions without moving controls under the bezel.
  std::array<int, 4> tabs(int x, int y, int width, int height, int safeBottom) const {
    const int fittedWidth = width * std::clamp(tabBarWidthPct, 1, 100) / 100;
    const int fittedHeight = height * std::clamp(tabBarHeightPct, 1, 100) / 100;
    return {{x + (width - fittedWidth) / 2,
             std::min(y + height - fittedHeight + tabBarOffsetY, safeBottom - fittedHeight), fittedWidth,
             fittedHeight}};
  }
};
