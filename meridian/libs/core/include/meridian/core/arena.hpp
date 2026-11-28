// Bump allocator and fixed-capacity object pool (ARCHITECTURE 6.1).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include <vector>

namespace meridian::core {

// Bump allocator over blocks of `block_bytes`. reset() keeps every block, so a steady-state workload allocates
// nothing after the first cycle. Objects made with make<T> are never destroyed: T must be trivially destructible.
class Arena {
  public:
    explicit Arena(std::size_t block_bytes = 1 << 20);
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    Arena(Arena&&) noexcept = default;
    Arena& operator=(Arena&&) noexcept = default;

    // `align` must be a power of two. A request larger than a block gets a dedicated block. Never returns null.
    void* allocate(std::size_t bytes, std::size_t align);

    template <class T, class... A>
    T* make(A&&... a) {
        static_assert(std::is_trivially_destructible_v<T>, "Arena never runs destructors");
        return ::new (allocate(sizeof(T), alignof(T))) T(static_cast<A&&>(a)...);
    }

    void reset() noexcept;
    [[nodiscard]] std::size_t bytes_reserved() const noexcept { return reserved_; }
    [[nodiscard]] std::size_t bytes_used() const noexcept { return used_; }

  private:
    struct Block {
        std::unique_ptr<std::byte[]> mem;
        std::size_t size;
        std::size_t off;
    };
    std::size_t block_bytes_;
    std::vector<Block> blocks_;
    std::size_t cur_ = 0;  // index of the block currently being bumped
    std::size_t reserved_ = 0;
    std::size_t used_ = 0;  // bytes handed out since the last reset (excludes alignment padding)
};

// Fixed-capacity pool with 32-bit indices and a LIFO free list. Slots are value-initialised once at construction
// and are NOT re-initialised on acquire: the caller overwrites them.
template <class T>
class Pool {
  public:
    using Index = std::uint32_t;
    static constexpr Index kNull = 0xFFFFFFFFu;

    explicit Pool(Index capacity) : slots_(capacity), free_(capacity) {
        // Stack top is the back; fill so the first acquire returns index 0.
        for (Index i = 0; i < capacity; ++i) free_[i] = capacity - 1 - i;
        top_ = capacity;
    }
    Index acquire() noexcept {
        if (top_ == 0) return kNull;
        return free_[--top_];
    }
    void release(Index i) noexcept { free_[top_++] = i; }
    T& operator[](Index i) noexcept { return slots_[i]; }
    const T& operator[](Index i) const noexcept { return slots_[i]; }
    [[nodiscard]] Index in_use() const noexcept { return static_cast<Index>(slots_.size()) - top_; }
    [[nodiscard]] Index capacity() const noexcept { return static_cast<Index>(slots_.size()); }

  private:
    std::vector<T> slots_;
    std::vector<Index> free_;
    Index top_ = 0;
};

}  // namespace meridian::core
