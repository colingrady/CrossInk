#pragma once

#include <Memory.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

// The metadata supplies preorder nesting levels. Keep only levels, expansion
// bits and visible row indexes; titles and destinations remain on the SD card.
class ChapterOutline {
  HeapByteBuffer data;
  int total = 0;
  int visible = 0;

  uint8_t* levels() const { return data.get(); }
  uint8_t* expandedBits() const {
    // Use a typed local: Cppcheck 2.11 misreads arithmetic on unique_ptr::get().
    uint8_t* const bytes = data.get();
    return bytes + total;
  }
  uint8_t* rows() const { return expandedBits() + (total + 7) / 8; }

  void setExpanded(int index, bool expanded) {
    const auto mask = static_cast<uint8_t>(1U << (index % 8));
    uint8_t* const bits = expandedBits();
    if (expanded)
      bits[index / 8] |= mask;
    else
      bits[index / 8] &= static_cast<uint8_t>(~mask);
  }

  void rebuild() {
    visible = 0;
    for (int index = 0; index < total;) {
      const auto stored = static_cast<uint16_t>(index);
      memcpy(rows() + visible * sizeof(stored), &stored, sizeof(stored));
      ++visible;
      const int parent = index++;
      if (!expanded(parent)) {
        while (index < total && levels()[index] > levels()[parent]) ++index;
      }
    }
  }

 public:
  static size_t bytesFor(int count) {
    return count > 0 && count <= UINT16_MAX ? static_cast<size_t>(count) * 3 + (count + 7) / 8 : 0;
  }

  // The caller chooses the memory pool, then reads levels into this buffer.
  uint8_t* begin(int count, HeapByteBuffer buffer) {
    clear();
    if (!buffer || !bytesFor(count)) return nullptr;
    data = std::move(buffer);
    total = count;
    memset(expandedBits(), 0, (total + 7) / 8);
    return levels();
  }

  bool finish(int current) {
    if (!data) return false;
    bool nested = false;
    for (int i = 0; i < total - 1; ++i) {
      if (hasChildren(i)) {
        nested = true;
        break;
      }
    }
    if (!nested) {
      clear();
      return false;
    }
    // Automatically expand only the ancestors of the current chapter, so it
    // remains highlighted without exposing unrelated branches.
    if (current >= 0 && current < total) {
      uint8_t depth = levels()[current];
      for (int i = current - 1; i >= 0 && depth > 0; --i) {
        if (levels()[i] < depth) {
          setExpanded(i, true);
          depth = levels()[i];
        }
      }
    }
    rebuild();
    return true;
  }

  void clear() {
    data.reset();
    total = visible = 0;
  }

  bool active() const { return visible > 0; }
  int count() const { return visible; }

  bool hasChildren(int index) const {
    return data && index >= 0 && index + 1 < total && levels()[index + 1] > levels()[index];
  }

  uint8_t level(int index) const { return data && index >= 0 && index < total ? levels()[index] : 0; }

  bool expanded(int index) const {
    return data && index >= 0 && index < total && (expandedBits()[index / 8] & (1U << (index % 8))) != 0;
  }

  int tocIndex(int row) const {
    if (!data || row < 0 || row >= visible) return -1;
    uint16_t result = 0;
    memcpy(&result, rows() + row * sizeof(result), sizeof(result));
    return result;
  }

  int rowFor(int index) const {
    int first = 0;
    int last = visible;
    while (first < last) {
      const int middle = first + (last - first) / 2;
      if (tocIndex(middle) < index)
        first = middle + 1;
      else
        last = middle;
    }
    return first < visible && tocIndex(first) == index ? first : -1;
  }

  bool toggle(int index) {
    if (!hasChildren(index) || rowFor(index) < 0) return false;
    setExpanded(index, !expanded(index));
    rebuild();
    return true;
  }
};

// Only Confirm's own down edge can turn its release into a branch toggle.
// The input manager's aggregate held time can belong to another key.
class ChapterConfirmPress {
  uint32_t started = 0;
  bool pending = false;

 public:
  void press(uint32_t now) {
    if (pending) return;
    started = now;
    pending = true;
  }

  bool release(uint32_t now, uint32_t threshold) {
    const bool held = pending && now - started >= threshold;
    pending = false;
    return held;
  }

  void cancel() { pending = false; }
};
