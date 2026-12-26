#pragma once

#include <BoardConfig.h>

#include <cstdint>
#include <string>

class GfxRenderer;

// The reader page that was on screen when the device went to sleep. Waking
// paints it straight away, then opens the book behind it.
// APP_STATE.sleepPagePosition says which reading position the file belongs to.
namespace SavedPage {
// The X3 and X4 cannot load the book during the refresh, so they gain little.
constexpr bool ENABLED = !FREEINK_MCU_C3;

// Copies the framebuffer to the SD card. Call while it still holds only the page.
bool save(const GfxRenderer& renderer);
// Reads the page back into the framebuffer. False leaves the framebuffer undefined.
bool load(const GfxRenderer& renderer);
// A fingerprint of the book and its position on the SD card. It changes if the
// position does. 0 if there is no saved position.
uint32_t positionOf(const std::string& bookPath);
}  // namespace SavedPage
