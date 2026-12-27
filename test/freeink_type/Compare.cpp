// Standalone prototype. No generated outline data enters a shipping build.
#include <cstdint>
#include <cstdio>
#include <cstring>

#if OUTLINE
#include "InterProbe.h"
namespace ink = freeink::inktype;
static ink::Workspace work;
static ink::Outline outline;
static uint8_t mask[512];
#endif
#if !OUTLINE || !defined(OBJECT_ONLY)
#include "BuiltinFontsShared.generated.h"
#endif

constexpr int width = 520, height = 36;

// Both paths paint the same monochrome sample. Return advance in sixteenths.
int paint(uint8_t* pixels, int pen, unsigned cp, int pt) {
#if OUTLINE
  const auto& face = inter_probe::regular;
  ink::Metrics box{};
  const int index = ink::lookup(face, cp);
  const int ppem = (pt * 150 + 36) / 72;
  if (index < 0 || ink::drawHinted(work, outline, face, index, ppem, box, mask, sizeof(mask)) < 0) return -1;
  const auto black = [&](int x, int y) { return ink::pixelAt(mask, box.width, x, y) >= 2; };
  const int advance = box.advance16;
#else
  const auto& font = pt == 8 ? inter_8_regular : inter_10_regular;
  unsigned lo = 0, hi = font.intervalCount;
  while (lo < hi) {
    const unsigned mid = (lo + hi) / 2;
    if (font.intervals[mid].last < cp)
      lo = mid + 1;
    else
      hi = mid;
  }
  if (lo == font.intervalCount || cp < font.intervals[lo].first) return -1;
  const auto& range = font.intervals[lo];
  EpdGlyph decoded{};
  const auto& box = font.glyphAt(range.offset + cp - range.first, decoded);
  const auto black = [&](int x, int y) {
    const unsigned bit = y * box.width + x;
    return font.bitmap[box.dataOffset + bit / 8] & (128 >> (bit % 8));
  };
  const int advance = box.advanceX;
#endif
  for (int y = 0; y < box.height; ++y) {
    for (int x = 0; x < box.width; ++x) {
      const int dx = pen + box.left + x, dy = 26 - box.top + y;
      if (dx >= 0 && dx < width && dy >= 0 && dy < height && black(x, y)) pixels[dy * width + dx] = 0;
    }
  }
  return advance;
}

#ifndef OBJECT_ONLY
#include <chrono>
int main() {
  constexpr auto name = OUTLINE ? "outline" : "bitmap";
  static uint8_t pixels[width * height];
#if OUTLINE
  printf("Reused outline workspace, hints and mask: %zu bytes\n", sizeof(work) + sizeof(outline) + sizeof(mask));
#endif
  for (int pt : {8, 10}) {
    const auto& font = pt == 8 ? inter_8_regular : inter_10_regular;
    unsigned total = 0, missing = 0;
    for (unsigned r = 0; r < font.intervalCount; ++r) {
      const auto& range = font.intervals[r];
      for (unsigned cp = range.first; cp <= range.last; ++cp) {
        EpdGlyph decoded{};
        if (!font.glyphAt(range.offset + cp - range.first, decoded).width) continue;
        ++total;
        if (paint(pixels, 0, cp, pt) < 0) ++missing;
      }
    }
    constexpr auto line = U"Reading 123  Menu Navigation  Café  Ångström";
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (int n = 0; n < 1000; ++n) {
      memset(pixels, 255, sizeof(pixels));
      int pen = 0;
      for (auto cp = line; *cp; ++cp) {
        const int advance = paint(pixels, (pen + 8) / 16, *cp, pt);
        if (advance < 0) return 1;
        pen += advance;
      }
      if (pen > width * 16) return 2;
    }
    const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
    printf("%s %d pt: %u/%u visible glyphs missing, %.2f us/line\n", name, pt, missing, total, elapsed.count());
    char path[64];
    snprintf(path, sizeof(path), "%s-%d.pgm", name, pt);
    auto* image = fopen(path, "wb");
    if (!image) return 3;
    fprintf(image, "P5\n%d %d\n255\n", width, height);
    const bool written = fwrite(pixels, 1, sizeof(pixels), image) == sizeof(pixels);
    if (fclose(image) || !written) return 4;
  }
}
#endif
