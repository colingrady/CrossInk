#include "SavedPage.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>

#include "BookCacheUtils.h"
#include "InPlaceFileWrite.h"

namespace {
constexpr char PATH[] = "/.crosspoint/sleep_page.bin";

uint32_t hash(uint32_t value, const void* data, const size_t size) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) value = (value ^ bytes[i]) * 16777619u;  // FNV-1a
  return value;
}
}  // namespace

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

uint32_t SavedPage::positionOf(const std::string& bookPath) {
  const std::string cache = getBookCachePath(bookPath);
  if (cache.empty()) return 0;
  uint32_t value = hash(2166136261u, bookPath.data(), bookPath.size());
  bool found = false;
  // Every book type keeps its position in these two files, 20 bytes at most.
  for (const char* name : {"/progress.bin", "/progress.bin.bak"}) {
    uint8_t bytes[32];
    HalFile file;
    const std::string path = cache + name;
    int size = 0;
    if (Storage.exists(path.c_str()) && Storage.openFileForRead("SLP", path, file)) {
      size = file.read(bytes, sizeof(bytes));
      file.close();
    }
    if (size <= 0) size = 0;
    found |= size > 0;
    value = hash(hash(value, &size, sizeof(size)), bytes, size);
  }
  return found && value ? value : 0;
}
