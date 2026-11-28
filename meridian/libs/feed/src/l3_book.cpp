#include "meridian/feed/l3_book.hpp"

#include <iterator>

#include "meridian/core/hash.hpp"

namespace meridian::feed {

const L3BookBuilder::Book* L3BookBuilder::book(std::uint16_t locate) const {
    const auto it = books_.find(locate);
    return it == books_.end() ? nullptr : &it->second;
}

void L3BookBuilder::add(std::uint64_t ref, std::uint16_t locate, std::uint8_t side, std::uint32_t shares,
                        std::uint32_t px4) {
    if (shares == 0 || orders_.count(ref) != 0) {
        ++anomalies_;
        return;
    }
    PriceLevel& l = books_[locate].side[side][px4];
    l.qty += shares;
    l.queue.push_back(ref);
    orders_.emplace(ref, Order{locate, side, px4, shares, std::prev(l.queue.end())});
}

void L3BookBuilder::remove(std::unordered_map<std::uint64_t, Order>::iterator it) {
    const Order& o = it->second;
    auto& levels = books_[o.locate].side[o.side];
    const auto l = levels.find(o.px4);
    l->second.qty -= o.shares;
    l->second.queue.erase(o.at);
    if (l->second.queue.empty()) levels.erase(l);
    orders_.erase(it);
}

void L3BookBuilder::reduce(std::uint64_t ref, std::uint32_t shares) {
    const auto it = orders_.find(ref);
    if (it == orders_.end()) {
        ++unknown_;
        return;
    }
    Order& o = it->second;
    if (shares > o.shares) ++anomalies_;
    if (shares >= o.shares) return remove(it);
    o.shares -= shares;
    books_[o.locate].side[o.side][o.px4].qty -= shares;
}

void L3BookBuilder::on_add(const AddOrder& m) {
    if (m.side != 'B' && m.side != 'S') {
        ++anomalies_;
        return;
    }
    add(m.ref, m.h.locate, m.side == 'B' ? 0 : 1, m.shares, m.px4);
}
void L3BookBuilder::on_add_mpid(const AddOrderMpid& m) {
    if (m.side != 'B' && m.side != 'S') {
        ++anomalies_;
        return;
    }
    add(m.ref, m.h.locate, m.side == 'B' ? 0 : 1, m.shares, m.px4);
}
void L3BookBuilder::on_executed(const OrderExecuted& m) { reduce(m.ref, m.shares); }
void L3BookBuilder::on_executed_price(const OrderExecutedPrice& m) { reduce(m.ref, m.shares); }
void L3BookBuilder::on_cancel(const OrderCancel& m) { reduce(m.ref, m.shares); }

void L3BookBuilder::on_delete(const OrderDelete& m) {
    const auto it = orders_.find(m.ref);
    if (it == orders_.end()) {
        ++unknown_;
        return;
    }
    remove(it);
}

void L3BookBuilder::on_replace(const OrderReplace& m) {
    const auto it = orders_.find(m.orig_ref);
    if (it == orders_.end()) {
        ++unknown_;
        return;
    }
    if (m.shares == 0 || (m.new_ref != m.orig_ref && orders_.count(m.new_ref) != 0)) {
        ++anomalies_;  // not applied at all
        return;
    }
    const std::uint16_t locate = it->second.locate;  // side and instrument are inherited
    const std::uint8_t side = it->second.side;
    remove(it);
    add(m.new_ref, locate, side, m.shares, m.px4);
}

Px L3BookBuilder::best_bid(std::uint16_t locate) const {
    const Book* b = book(locate);
    return b && !b->side[0].empty() ? static_cast<Px>(b->side[0].rbegin()->first) : kNoPx;
}
Px L3BookBuilder::best_ask(std::uint16_t locate) const {
    const Book* b = book(locate);
    return b && !b->side[1].empty() ? static_cast<Px>(b->side[1].begin()->first) : kNoPx;
}
bool L3BookBuilder::crossed(std::uint16_t locate) const {
    const Px b = best_bid(locate), a = best_ask(locate);
    return b != kNoPx && a != kNoPx && b >= a;
}

int L3BookBuilder::depth(std::uint16_t locate, Side side, std::span<exchange::Level> out) const {
    const Book* b = book(locate);
    if (!b) return 0;
    std::size_t n = 0;
    const auto put = [&](std::uint32_t px4, const PriceLevel& l) {
        out[n++] = {static_cast<Px>(px4), static_cast<Qty>(l.qty), static_cast<std::int32_t>(l.queue.size())};
    };
    const auto& levels = b->side[static_cast<int>(side)];
    if (side == Side::Buy)
        for (auto it = levels.rbegin(); it != levels.rend() && n < out.size(); ++it) put(it->first, it->second);
    else
        for (auto it = levels.begin(); it != levels.end() && n < out.size(); ++it) put(it->first, it->second);
    return static_cast<int>(n);
}

std::int64_t L3BookBuilder::queue_ahead(std::uint64_t ref) const {
    const auto it = orders_.find(ref);
    if (it == orders_.end()) return -1;
    const Order& o = it->second;
    const PriceLevel& l = book(o.locate)->side[o.side].at(o.px4);
    std::int64_t ahead = 0;
    for (const std::uint64_t r : l.queue) {
        if (r == ref) break;
        ahead += orders_.at(r).shares;
    }
    return ahead;
}

std::uint32_t L3BookBuilder::shares(std::uint64_t ref) const {
    const auto it = orders_.find(ref);
    return it == orders_.end() ? 0 : it->second.shares;
}

std::uint64_t L3BookBuilder::state_hash() const {
    core::StateHasher h;
    for (const auto& [locate, b] : books_) {
        const auto level = [&](std::uint32_t px4, const PriceLevel& l) {
            for (const std::uint64_t ref : l.queue) {
                h.u32(locate);
                h.u64(ref);
                h.u32(orders_.at(ref).shares);
                h.u32(px4);
            }
        };
        h.u32(0x80000000u);
        for (auto it = b.side[0].rbegin(); it != b.side[0].rend(); ++it) level(it->first, it->second);
        h.u32(0x80000001u);
        for (const auto& [px4, l] : b.side[1]) level(px4, l);
    }
    return h.digest();
}

std::string L3BookBuilder::check() const {
    std::size_t seen = 0;
    for (const auto& [locate, b] : books_) {
        for (int side = 0; side < 2; ++side) {
            for (const auto& [px4, l] : b.side[side]) {
                if (l.queue.empty()) return "empty level kept";
                std::uint64_t sum = 0;
                for (const std::uint64_t ref : l.queue) {
                    const auto it = orders_.find(ref);
                    if (it == orders_.end()) return "queued ref missing from the index";
                    const Order& o = it->second;
                    if (o.locate != locate || o.side != side || o.px4 != px4 || *o.at != ref) return "order/level mismatch";
                    if (o.shares == 0) return "zero-share order";
                    sum += o.shares;
                    ++seen;
                }
                if (sum != l.qty) return "level quantity differs from the sum of its orders";
            }
        }
    }
    return seen == orders_.size() ? "" : "index size differs from queued orders";
}

}  // namespace meridian::feed
