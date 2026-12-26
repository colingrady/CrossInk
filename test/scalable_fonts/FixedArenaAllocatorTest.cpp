#include <array>
#include <cassert>
#include <cstdio>
#include <iterator>
#include <map>
#include <random>
#include <vector>

#include "../../lib/ScalableFont/FixedArenaAllocator.h"

namespace {

constexpr size_t Alignment = alignof(std::max_align_t);
constexpr size_t ArenaBytes = 256 * 1024;
alignas(std::max_align_t) std::array<uint8_t, ArenaBytes> storage;

constexpr size_t roundUp(const size_t bytes) {
  return (std::max(bytes, 2 * sizeof(void*)) + Alignment - 1) & ~(Alignment - 1);
}

// The plain definition of first fit: search every block from the bottom, and
// merge neighbouring free blocks. The allocator must place blocks identically,
// so it needs no more arena than a full search would.
class ReferenceArena {
 public:
  explicit ReferenceArena(const size_t header) : header_(header) { blocks_[0] = {ArenaBytes - header, true}; }

  size_t allocate(const size_t requested) {
    for (auto it = blocks_.begin(); it != blocks_.end(); ++it) {
      if (!it->second.free || it->second.bytes < roundUp(requested)) continue;
      it->second.free = false;
      shorten(it, roundUp(requested));
      return it->first;
    }
    return SIZE_MAX;
  }
  void release(const size_t offset) {
    blocks_.at(offset).free = true;
    merge();
  }
  size_t resize(const size_t offset, const size_t requested) {
    const auto it = blocks_.find(offset);
    const auto next = std::next(it);
    const size_t wanted = roundUp(requested);
    if (wanted > it->second.bytes && next != blocks_.end() && next->second.free &&
        it->second.bytes + header_ + next->second.bytes >= wanted) {
      it->second.bytes += header_ + next->second.bytes;
      blocks_.erase(next);
    }
    if (wanted <= it->second.bytes) {
      shorten(it, wanted);
      return offset;
    }
    const size_t moved = allocate(requested);
    if (moved != SIZE_MAX) release(offset);
    return moved;
  }
  size_t freeBytes() const {
    size_t result = 0;
    for (const auto& [offset, block] : blocks_) result += block.free ? block.bytes : 0;
    return result;
  }
  size_t largestFreeBlock() const {
    size_t result = 0;
    for (const auto& [offset, block] : blocks_) result = std::max(result, block.free ? block.bytes : 0);
    return result;
  }

 private:
  struct Block {
    size_t bytes;
    bool free;
  };
  using Blocks = std::map<size_t, Block>;

  void shorten(const Blocks::iterator it, const size_t bytes) {
    const size_t rest = it->second.bytes - bytes;
    if (rest < header_ + roundUp(1)) return;
    it->second.bytes = bytes;
    blocks_[it->first + header_ + bytes] = {rest - header_, true};
    merge();
  }
  void merge() {
    for (auto it = blocks_.begin(); std::next(it) != blocks_.end();) {
      const auto next = std::next(it);
      if (it->second.free && next->second.free) {
        it->second.bytes += header_ + next->second.bytes;
        blocks_.erase(next);
      } else {
        it = next;
      }
    }
  }

  size_t header_;
  Blocks blocks_;
};

struct Allocation {
  uint8_t* bytes;
  size_t size;
  uint8_t fill;
};

void checkContents(const Allocation& allocation, const size_t count) {
  for (size_t i = 0; i < count; ++i) assert(allocation.bytes[i] == allocation.fill);
}

void matchesFullFirstFitSearch(const uint32_t seed, const size_t largest) {
  FixedArenaAllocator arena;
  assert(arena.initialize(storage.data(), storage.size()));
  auto* first = static_cast<uint8_t*>(FixedArenaAllocator::allocate(&arena, 1));
  const size_t header = first - storage.data();
  FixedArenaAllocator::deallocate(&arena, first);
  ReferenceArena reference(header);
  const auto offsetOf = [&](const void* ptr) {
    return ptr ? size_t(static_cast<const uint8_t*>(ptr) - storage.data()) - header : SIZE_MAX;
  };

  std::mt19937 random(seed);
  std::vector<Allocation> live;
  size_t refused = 0;
  for (unsigned step = 0; step < 20000; ++step) {
    // Alternate between filling the arena and emptying it, as loading and
    // unloading font families does.
    const bool filling = step / 2500 % 2 == 0;
    const unsigned action = random() % 10;
    const size_t size = 1 + random() % largest;
    if (live.empty() || action < (filling ? 6u : 2u)) {
      auto* bytes = static_cast<uint8_t*>(FixedArenaAllocator::allocate(&arena, size));
      assert(offsetOf(bytes) == reference.allocate(size));
      if (!bytes) {
        ++refused;
        assert(arena.lastFailedRequest() == size);
        arena.clearFailure();
        continue;
      }
      assert(reinterpret_cast<uintptr_t>(bytes) % Alignment == 0);
      live.push_back({bytes, size, uint8_t(random())});
      std::memset(bytes, live.back().fill, size);
      continue;
    }
    const size_t index = random() % live.size();
    auto& chosen = live[index];
    checkContents(chosen, chosen.size);
    if (action < 8) {
      FixedArenaAllocator::deallocate(&arena, chosen.bytes);
      reference.release(offsetOf(chosen.bytes));
      chosen = live.back();
      live.pop_back();
    } else {
      const size_t expected = reference.resize(offsetOf(chosen.bytes), size);
      auto* bytes = static_cast<uint8_t*>(FixedArenaAllocator::reallocate(&arena, chosen.bytes, chosen.size, size));
      assert(offsetOf(bytes) == expected);
      if (!bytes) {
        ++refused;
        checkContents(chosen, chosen.size);
        continue;
      }
      chosen.bytes = bytes;
      checkContents(chosen, std::min(chosen.size, size));
      chosen.size = size;
      std::memset(bytes, chosen.fill, size);
    }
    if (step % 64 == 0) {
      assert(arena.freeBytes() == reference.freeBytes());
      assert(arena.largestFreeBlock() == reference.largestFreeBlock());
    }
  }
  if (largest > 1024) assert(refused);  // The full arena was exercised too.

  for (const auto& allocation : live) {
    checkContents(allocation, allocation.size);
    FixedArenaAllocator::deallocate(&arena, allocation.bytes);
  }
  assert(arena.freeBytes() == ArenaBytes - header);
  assert(arena.largestFreeBlock() == ArenaBytes - header);
}

}  // namespace

int main() {
  for (uint32_t seed = 1; seed <= 4; ++seed) {
    matchesFullFirstFitSearch(seed, 24);    // Auto-hinter character nodes.
    matchesFullFirstFitSearch(seed, 4096);  // Glyph outlines and bitmaps.
  }

  FixedArenaAllocator arena;
  assert(!arena.initialize(nullptr, ArenaBytes));
  assert(!arena.initialize(storage.data(), 8));
  assert(!arena.initialize(storage.data() + 1, ArenaBytes - 1));
  assert(FixedArenaAllocator::allocate(&arena, 8) == nullptr);
  std::puts("Fixed arena allocator checks passed");
}
