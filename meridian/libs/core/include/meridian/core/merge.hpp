// Deterministic k-way merge of per-producer streams (ARCHITECTURE 6.1).
// The output order is the lexicographic (ts, source_id, seq) order and does not depend on how pushes from different
// sources are interleaved in real time, because an item is released only when every unsealed source has a pending
// item (the watermark rule). Each source must push keys that are strictly increasing in (ts, seq).
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <vector>

#include "meridian/core/types.hpp"

namespace meridian::core {

struct MergeKey {
    Ts ts;
    std::uint32_t source_id;
    Seq seq;
};
constexpr bool operator<(const MergeKey& a, const MergeKey& b) noexcept {
    if (a.ts != b.ts) return a.ts < b.ts;
    if (a.source_id != b.source_id) return a.source_id < b.source_id;
    return a.seq < b.seq;
}
constexpr bool operator==(const MergeKey& a, const MergeKey& b) noexcept {
    return a.ts == b.ts && a.source_id == b.source_id && a.seq == b.seq;
}

template <class T>
class DeterministicMerger {
  public:
    explicit DeterministicMerger(std::size_t n_sources) : src_(n_sources) {}

    // k.source_id is overridden by `source_id`. Throws std::invalid_argument on a bad source, a sealed source, or a
    // key that does not increase within its source (programmer errors).
    void push(std::uint32_t source_id, const MergeKey& k, const T& v) {
        if (source_id >= src_.size()) throw std::invalid_argument("merger: bad source");
        Source& s = src_[source_id];
        if (s.sealed) throw std::invalid_argument("merger: push after seal");
        MergeKey key{k.ts, source_id, k.seq};
        if (s.has_last && !(s.last < key)) throw std::invalid_argument("merger: keys must increase per source");
        s.has_last = true;
        s.last = key;
        s.q.push_back(Item{key, v});
    }

    void seal(std::uint32_t source_id) {
        if (source_id >= src_.size()) throw std::invalid_argument("merger: bad source");
        src_[source_id].sealed = true;
    }

    // Emits the smallest pending item if every unsealed source has one pending (or all sources are sealed and
    // something is left). Returns false when nothing may be released yet.
    bool pop_ready(T& out) { return pop_ready(out, scratch_key_); }
    bool pop_ready(T& out, MergeKey& key_out) {
        std::size_t best = src_.size();
        for (std::size_t i = 0; i < src_.size(); ++i) {
            const Source& s = src_[i];
            if (s.q.empty()) {
                if (!s.sealed) return false;  // watermark: an unsealed empty source blocks everything
                continue;
            }
            if (best == src_.size() || s.q.front().key < src_[best].q.front().key) best = i;
        }
        if (best == src_.size()) return false;
        Item& it = src_[best].q.front();
        out = it.value;
        key_out = it.key;
        src_[best].q.pop_front();
        return true;
    }

    [[nodiscard]] std::size_t pending() const noexcept {
        std::size_t n = 0;
        for (const Source& s : src_) n += s.q.size();
        return n;
    }

  private:
    struct Item {
        MergeKey key;
        T value;
    };
    struct Source {
        std::deque<Item> q;
        bool sealed = false;
        bool has_last = false;
        MergeKey last{0, 0, 0};
    };
    std::vector<Source> src_;
    MergeKey scratch_key_{0, 0, 0};
};

}  // namespace meridian::core
