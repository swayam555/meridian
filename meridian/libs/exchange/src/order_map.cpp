#include "order_map.hpp"

namespace meridian::exchange::detail {

OrderMap::OrderMap(std::size_t n) : t_(n) {}

void OrderMap::clear() {
    t_.assign(1024, Slot{});
    live_ = used_ = 0;
}

std::uint32_t OrderMap::find(OrderId id) const noexcept {
    if (id == 0 || id == kTomb) return kAbsent;  // reserved key values must never match a slot
    const std::size_t mask = t_.size() - 1;
    for (std::size_t i = hash(id) & mask;; i = (i + 1) & mask) {
        const Slot& s = t_[i];
        if (s.key == id) return s.val;
        if (s.key == 0) return kAbsent;
    }
}

void OrderMap::insert(OrderId id, std::uint32_t idx) {
    if ((used_ + 1) * 2 > t_.size()) rehash(live_ * 4 > t_.size() ? t_.size() * 2 : t_.size());
    const std::size_t mask = t_.size() - 1;
    std::size_t i = hash(id) & mask;
    while (t_[i].key != 0 && t_[i].key != kTomb) i = (i + 1) & mask;
    if (t_[i].key == 0) ++used_;
    t_[i] = Slot{id, idx};
    ++live_;
}

bool OrderMap::erase(OrderId id) noexcept {
    if (id == 0 || id == kTomb) return false;
    const std::size_t mask = t_.size() - 1;
    for (std::size_t i = hash(id) & mask;; i = (i + 1) & mask) {
        if (t_[i].key == id) {
            t_[i].key = kTomb;
            --live_;
            return true;
        }
        if (t_[i].key == 0) return false;
    }
}

void OrderMap::rehash(std::size_t new_size) {
    std::vector<Slot> old(new_size);
    old.swap(t_);
    live_ = used_ = 0;
    const std::size_t mask = t_.size() - 1;
    for (const Slot& s : old) {
        if (s.key == 0 || s.key == kTomb) continue;
        std::size_t i = hash(s.key) & mask;
        while (t_[i].key != 0) i = (i + 1) & mask;
        t_[i] = s;
        ++live_;
        ++used_;
    }
}

}  // namespace meridian::exchange::detail
