// Single-producer / single-consumer ring (Rigtorp cached-index design). ARCHITECTURE 6.1.
// Exactly one thread may call try_push and exactly one (other) thread may call try_pop. The full capacity is usable.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace meridian::core {

template <class T>
class SpscRing {
    static_assert(std::is_trivially_copyable_v<T>, "SpscRing<T>: T must be trivially copyable");
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

  public:
    explicit SpscRing(std::size_t capacity_pow2) : mask_(capacity_pow2 - 1), slots_(capacity_pow2) {
        if (capacity_pow2 == 0 || (capacity_pow2 & (capacity_pow2 - 1)) != 0)
            throw std::invalid_argument("SpscRing: capacity must be a power of two");
    }
    SpscRing(const SpscRing&) = delete;
    SpscRing& operator=(const SpscRing&) = delete;

    // Producer side.
    bool try_push(const T& v) noexcept {
        const std::uint64_t h = head_.load(std::memory_order_relaxed);
        if (h - cached_tail_ == slots_.size()) {
            cached_tail_ = tail_.load(std::memory_order_acquire);
            if (h - cached_tail_ == slots_.size()) return false;
        }
        slots_[h & mask_] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

    // Consumer side.
    bool try_pop(T& out) noexcept {
        const std::uint64_t t = tail_.load(std::memory_order_relaxed);
        if (t == cached_head_) {
            cached_head_ = head_.load(std::memory_order_acquire);
            if (t == cached_head_) return false;
        }
        out = slots_[t & mask_];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }

    // Racy by nature: a snapshot, exact only when both sides are quiescent.
    [[nodiscard]] std::size_t size_approx() const noexcept {
        const std::uint64_t t = tail_.load(std::memory_order_acquire);
        const std::uint64_t h = head_.load(std::memory_order_acquire);
        return static_cast<std::size_t>(h - t);
    }
    [[nodiscard]] std::size_t capacity() const noexcept { return slots_.size(); }

  private:
    alignas(64) std::atomic<std::uint64_t> head_{0};  // next slot to write (producer)
    alignas(64) std::uint64_t cached_tail_ = 0;       // producer's copy of tail_
    alignas(64) std::atomic<std::uint64_t> tail_{0};  // next slot to read (consumer)
    alignas(64) std::uint64_t cached_head_ = 0;       // consumer's copy of head_
    alignas(64) std::size_t mask_;
    std::vector<T> slots_;
};

}  // namespace meridian::core
