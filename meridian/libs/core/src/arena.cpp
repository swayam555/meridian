#include "meridian/core/arena.hpp"

#include <algorithm>
#include <stdexcept>

namespace meridian::core {

Arena::Arena(std::size_t block_bytes) : block_bytes_(block_bytes) {
    if (block_bytes == 0) throw std::invalid_argument("Arena: block_bytes must be > 0");
}

void* Arena::allocate(std::size_t bytes, std::size_t align) {
    if (align == 0 || (align & (align - 1)) != 0) throw std::invalid_argument("Arena: align must be a power of two");
    for (;; ++cur_) {
        if (cur_ == blocks_.size()) {
            // Worst case needs `align - 1` padding because operator new[] only guarantees default alignment.
            const std::size_t need = bytes + align;
            const std::size_t sz = std::max(block_bytes_, need);
            blocks_.push_back(Block{std::make_unique<std::byte[]>(sz), sz, 0});
            reserved_ += sz;
        }
        Block& b = blocks_[cur_];
        const auto base = reinterpret_cast<std::uintptr_t>(b.mem.get());
        const std::uintptr_t p = (base + b.off + (align - 1)) & ~static_cast<std::uintptr_t>(align - 1);
        const std::size_t end = static_cast<std::size_t>(p - base) + bytes;
        if (end <= b.size) {
            b.off = end;
            used_ += bytes;
            return b.mem.get() + (p - base);
        }
    }
}

void Arena::reset() noexcept {
    for (Block& b : blocks_) b.off = 0;
    cur_ = 0;
    used_ = 0;
}

}  // namespace meridian::core
