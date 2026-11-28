#include <cstring>
#include <stdexcept>

#include "meridian/core/hash.hpp"
#include "meridian/journal/replay.hpp"

namespace meridian::journal {

std::array<std::byte, KvStateMachine::kPayloadBytes> KvStateMachine::encode(Op op, std::uint64_t key,
                                                                             std::int64_t value) noexcept {
    std::array<std::byte, kPayloadBytes> b{};
    b[0] = static_cast<std::byte>(op);
    std::memcpy(b.data() + 8, &key, 8);
    std::memcpy(b.data() + 16, &value, 8);
    return b;
}

void KvStateMachine::apply(const RecordView& r) {
    if (r.type != kType || r.payload.size() != kPayloadBytes) {
        ++ignored_;
        return;
    }
    const auto op = static_cast<std::uint8_t>(r.payload[0]);
    std::uint64_t key;
    std::int64_t value;
    std::memcpy(&key, r.payload.data() + 8, 8);
    std::memcpy(&value, r.payload.data() + 16, 8);
    switch (op) {
        case Set: m_[key] = value; break;
        case Add:  // wrapping add through unsigned arithmetic (no signed overflow UB)
            m_[key] = static_cast<std::int64_t>(static_cast<std::uint64_t>(m_[key]) + static_cast<std::uint64_t>(value));
            break;
        case Erase: m_.erase(key); break;
        default: ++ignored_; return;
    }
    ++applied_;
}

void KvStateMachine::save(std::vector<std::byte>& out) const {
    const std::size_t base = out.size();
    out.resize(base + 24 + m_.size() * 16);
    std::byte* p = out.data() + base;
    const std::uint64_t n = m_.size();
    std::memcpy(p, &applied_, 8);
    std::memcpy(p + 8, &ignored_, 8);
    std::memcpy(p + 16, &n, 8);
    p += 24;
    for (const auto& [k, v] : m_) {
        std::memcpy(p, &k, 8);
        std::memcpy(p + 8, &v, 8);
        p += 16;
    }
}

void KvStateMachine::load(std::span<const std::byte> in) {
    if (in.size() < 24) throw std::invalid_argument("KvStateMachine::load: short state");
    std::uint64_t applied, ignored, n;
    std::memcpy(&applied, in.data(), 8);
    std::memcpy(&ignored, in.data() + 8, 8);
    std::memcpy(&n, in.data() + 16, 8);
    if (n > (in.size() - 24) / 16 || in.size() != 24 + n * 16) throw std::invalid_argument("KvStateMachine::load: bad length");
    std::map<std::uint64_t, std::int64_t> m;
    const std::byte* p = in.data() + 24;
    std::uint64_t prev = 0;
    for (std::uint64_t i = 0; i < n; ++i, p += 16) {
        std::uint64_t k;
        std::int64_t v;
        std::memcpy(&k, p, 8);
        std::memcpy(&v, p + 8, 8);
        if (i != 0 && k <= prev) throw std::invalid_argument("KvStateMachine::load: keys not strictly increasing");
        prev = k;
        m.emplace_hint(m.end(), k, v);
    }
    m_ = std::move(m);
    applied_ = applied;
    ignored_ = ignored;
}

std::uint64_t KvStateMachine::state_hash() const {
    core::StateHasher h;
    h.u64(applied_);
    h.u64(ignored_);
    h.u64(m_.size());
    for (const auto& [k, v] : m_) {
        h.u64(k);
        h.i64(v);
    }
    return h.digest();
}

}  // namespace meridian::journal
