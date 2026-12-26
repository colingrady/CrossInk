#pragma once
#include <EpdFontFamily.h>

#include <cstddef>
#include <cstdint>

// The reopen test loads outline fonts only; bitmap fonts just have to compile.
inline struct {
  uint32_t getFreeHeap() const { return 1024 * 1024; }
  uint32_t getMaxAllocHeap() const { return 1024 * 1024; }
} ESP;
class SdCardFont {
 public:
  size_t contentBitmapBytes_ = 0;
  bool load(const char*, size_t, size_t, size_t) { return false; }
  uint32_t contentHash() const { return 0; }
  uint8_t styleCount() const { return 0; }
  EpdFont* getEpdFont(uint8_t) { return nullptr; }
  void shareContentScratchWith(SdCardFont&) {}
};
