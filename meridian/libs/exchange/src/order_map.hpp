// Private: OrderId -> pool index. Open addressing, linear probing, power-of-two size, tombstones, grows by
// rehashing. Never iterated for output.
#pragma once
#include <cstdint>
#include <vector>

#include "meridian/exchange/types.hpp"

namespace meridian::exchange::detail {

class OrderMap {
  public:
    static constexpr std::uint32_t kAbsent = 0xFFFFFFFFu;
    explicit OrderMap(std::size_t initial_pow2 = 1024);
    void insert(OrderId id, std::uint32_t idx);  // id must not be present, id != 0
    std::uint32_t find(OrderId id) const noexcept;  // kAbsent if missing
    bool erase(OrderId id) noexcept;
    std::size_t size() const noexcept { return live_; }
    void clear();

  private:
    struct Slot {
        OrderId key = 0;  // 0 = empty, kTomb = deleted
        std::uint32_t val = 0;
    };
    static constexpr OrderId kTomb = ~0ULL;
    static std::size_t hash(OrderId id) noexcept { return static_cast<std::size_t>((id * 0x9E3779B97F4A7C15ULL) >> 20); }
    void rehash(std::size_t new_size);
    std::vector<Slot> t_;
    std::size_t live_ = 0, used_ = 0;  // used_ = live + tombstones
};

}  // namespace meridian::exchange::detail
