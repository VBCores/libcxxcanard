#pragma once

#include "o1heap/o1heap.h"

#include "../allocator.h"

/// Use a fixed-size pool for CAN allocations. Select this allocator as the second factory template
/// argument.
class O1Allocator : public AbstractAllocator {
private:
    O1HeapInstance* o1heap = nullptr;
    void* memory_arena;
    size_t arena_size = 0;
    void align_self(size_t size);
    bool is_self_allocated = false;

public:
    /// Use a caller-owned memory arena of the given size in bytes. Keep it alive while the node is
    /// active.
    O1Allocator(size_t size, void* memory, const UtilityConfig& utilities);
    /// Allocate a private pool of the given size in bytes.
    explicit O1Allocator(size_t size, const UtilityConfig& utilities);
    ~O1Allocator() override;
    void reset() override;

    void* allocate(CanardInstance* ins, size_t amount) override;
    void free(CanardInstance* ins, void* pointer) override;

    [[nodiscard]] const O1HeapInstance* get_heap() const { return o1heap; }
};
