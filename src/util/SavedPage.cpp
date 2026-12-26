#include "SavedPage.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>

#include "InPlaceFileWrite.h"

namespace {
constexpr char PATH[] = "/.crosspoint/sleep_page.bin";
}

bool SavedPage::save(const GfxRenderer& renderer) {
  // Reuse the file between sleeps, so saving does not have to find free space.
  return renderer.hasFrameBuffer() &&
         writeFileInPlace("SLP", PATH, renderer.getFrameBuffer(), renderer.getBufferSize());
}

bool SavedPage::load(const GfxRenderer& renderer) {
  HalFile file;
  if (!renderer.hasFrameBuffer() || !Storage.openFileForRead("SLP", PATH, file)) return false;
  const size_t size = renderer.getBufferSize();
  const bool loaded = file.fileSize() == size && file.read(renderer.getFrameBuffer(), size) == static_cast<int>(size);
  file.close();
  if (!loaded) LOG_ERR("SLP", "Could not read the saved page");
  return loaded;
}
