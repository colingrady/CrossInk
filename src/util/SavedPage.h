#pragma once

class GfxRenderer;

// The reader page that was on screen when the device went to sleep. Waking
// paints it straight away, then opens the book behind it.
// APP_STATE.sleepPageSaved says whether the file belongs to the current sleep.
namespace SavedPage {
// Copies the framebuffer to the SD card. Call while it still holds only the page.
bool save(const GfxRenderer& renderer);
// Reads the page back into the framebuffer. False leaves the framebuffer undefined.
bool load(const GfxRenderer& renderer);
}  // namespace SavedPage
