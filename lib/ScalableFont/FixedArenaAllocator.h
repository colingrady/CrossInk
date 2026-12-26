#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

// Small first-fit allocator for libraries that require malloc-style callbacks
// but must stay inside a caller-owned, fixed-size arena.
//
// FreeType's auto-hinter keeps several hundred small blocks for every face it
// has drawn with, so the arena holds thousands of blocks. Free blocks are also
// linked to each other, lowest address first, so that allocating and freeing
// never walk the blocks in use.
class FixedArenaAllocator {
 public:
  bool initialize(void* storage, const size_t bytes) {
    if (!storage || bytes < sizeof(Block) + sizeof(FreeLinks) || reinterpret_cast<uintptr_t>(storage) % Alignment != 0)
      return false;
    blocks_ = new (storage) Block{bytes - sizeof(Block), nullptr, nullptr, false};
    firstFree_ = nullptr;
    release(blocks_);
    lastFailedRequest_ = 0;
    return true;
  }

  void clearFailure() { lastFailedRequest_ = 0; }
  size_t lastFailedRequest() const { return lastFailedRequest_; }
  size_t freeBytes() const {
    size_t result = 0;
    for (Block* block = firstFree_; block; block = links(block)->next) result += block->bytes;
    return result;
  }
  size_t largestFreeBlock() const {
    size_t result = 0;
    for (Block* block = firstFree_; block; block = links(block)->next) result = std::max(result, block->bytes);
    return result;
  }

  static void* allocate(void* context, const size_t requested) {
    auto& self = *static_cast<FixedArenaAllocator*>(context);
    if (!self.blocks_ || !requested || requested > SIZE_MAX - Alignment) return nullptr;
    const size_t bytes = aligned(requested);
    for (Block* block = self.firstFree_; block; block = links(block)->next) {
      if (block->bytes < bytes) continue;
      self.unlinkFree(block);
      block->free = false;
      self.split(block, bytes);
      return block + 1;
    }
    self.lastFailedRequest_ = requested;
    return nullptr;
  }

  static void deallocate(void* context, void* ptr) {
    if (!ptr) return;
    static_cast<FixedArenaAllocator*>(context)->release(static_cast<Block*>(ptr) - 1);
  }

  static void* reallocate(void* context, void* ptr, const size_t oldSize, const size_t newSize) {
    if (!ptr) return allocate(context, newSize);
    if (!newSize) {
      deallocate(context, ptr);
      return nullptr;
    }

    auto& self = *static_cast<FixedArenaAllocator*>(context);
    auto* block = static_cast<Block*>(ptr) - 1;
    const size_t wanted = aligned(newSize);
    if (wanted <= block->bytes) {
      self.split(block, wanted);
      return ptr;
    }
    if (block->next && block->next->free && block->bytes + sizeof(Block) + block->next->bytes >= wanted) {
      self.unlinkFree(block->next);
      absorbNext(block);
      self.split(block, wanted);
      return ptr;
    }

    void* result = allocate(context, newSize);
    if (!result) return nullptr;
    std::memcpy(result, ptr, std::min({block->bytes, oldSize, newSize}));
    deallocate(context, ptr);
    return result;
  }

 private:
  struct alignas(std::max_align_t) Block {
    size_t bytes;
    Block* next;
    Block* previous;  // Uses the header's alignment padding on ESP32.
    bool free;
  };
  // Stored in the unused bytes of a free block, so it takes no extra memory.
  struct FreeLinks {
    Block* next;
    Block* previous;
  };

  static constexpr size_t Alignment = alignof(std::max_align_t);
  static_assert(sizeof(void*) != 4 || (sizeof(Block) == 16 && sizeof(FreeLinks) <= Alignment));

  static constexpr size_t aligned(const size_t bytes) {
    return (std::max(bytes, sizeof(FreeLinks)) + Alignment - 1) & ~(Alignment - 1);
  }

  static FreeLinks* links(Block* block) { return reinterpret_cast<FreeLinks*>(block + 1); }

  void linkFree(Block* block) {
    Block* previous = nullptr;
    Block* next = firstFree_;
    for (; next && next < block; next = links(next)->next) previous = next;
    new (block + 1) FreeLinks{next, previous};
    if (next) links(next)->previous = block;
    (previous ? links(previous)->next : firstFree_) = block;
  }

  void unlinkFree(Block* block) {
    const FreeLinks removed = *links(block);
    if (removed.next) links(removed.next)->previous = removed.previous;
    (removed.previous ? links(removed.previous)->next : firstFree_) = removed.next;
  }

  static void absorbNext(Block* block) {
    Block* next = block->next;
    block->bytes += sizeof(Block) + next->bytes;
    block->next = next->next;
    if (block->next) block->next->previous = block;
  }

  // Free blocks never touch, so only the two neighbours can need merging.
  void release(Block* block) {
    if (block->next && block->next->free) {
      unlinkFree(block->next);
      absorbNext(block);
    }
    if (block->previous && block->previous->free) {
      absorbNext(block->previous);  // Already linked, and still at the same address.
      return;
    }
    block->free = true;
    linkFree(block);
  }

  // Shortens a block in use and frees what is left over.
  void split(Block* block, const size_t bytes) {
    if (block->bytes - bytes < sizeof(Block) + aligned(1)) return;
    auto* tail = new (reinterpret_cast<uint8_t*>(block + 1) + bytes)
        Block{block->bytes - bytes - sizeof(Block), block->next, block, false};
    if (tail->next) tail->next->previous = tail;
    block->next = tail;
    block->bytes = bytes;
    release(tail);
  }

  Block* blocks_ = nullptr;
  Block* firstFree_ = nullptr;
  size_t lastFailedRequest_ = 0;
};
