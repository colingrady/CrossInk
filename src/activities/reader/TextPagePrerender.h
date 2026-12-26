#pragma once
#include <Epub/Page.h>

#include "DeferredGrayscale.h"

namespace ReaderUtils {
#if defined(BOARD_HAS_PSRAM) || (defined(FREEINK_FB_PSRAM) && FREEINK_FB_PSRAM) || defined(CROSSINK_MEMORY_TEST)
// The live status bar and ruling are drawn after the cached text is restored.
struct PrerenderKey {
  int spine, page, pageCount, fontId, top, left;
  uint32_t layout, ttfRendering;
  uint8_t orientation, darkness, twoTone;
  bool operator==(const PrerenderKey&) const = default;
};

// Only the caller publishes a completed page. A cancelled pass must leave
// the live framebuffer and renderer ready for a normal foreground redraw.
inline bool prerenderText(GfxRenderer& renderer, const Page& page, int fontId, int left, int top, uint8_t* bw,
                          DeferredGrayscalePlanes& planes, bool (*stop)(void*), void* context) {
  const auto draw = [&] { return page.renderText(renderer, fontId, left, top, true, stop, context); };
  renderer.beginStripTarget(bw, 0, renderer.getDisplayHeight());
  renderer.clearScreen(0xFF);
  bool ok;
  {
    const GfxRenderer::ScaledGlyphAntialiasScope antialias(renderer, true);
    ok = draw();
  }
  renderer.endStripTarget();
  if (!ok) return false;
  renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
  renderer.beginGrayPairTarget(planes.lsb.get(), planes.msb.get());
  renderer.clearScreen(0x00);
  ok = draw();
  renderer.endStripTarget();
  renderer.setRenderMode(GfxRenderer::BW);
  return ok;
}
#endif

}  // namespace ReaderUtils
