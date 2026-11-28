#include "meridian/gateway/sequencer.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

#include "meridian/core/bytes.hpp"
#include "meridian/exchange/codec.hpp"

namespace meridian::gateway {
namespace {
constexpr std::size_t kSymbolFixed = 2 + 1 + 6 * 8 + 2 * 4;  // id, name length, six i64, two i32
}

std::vector<std::byte> encode_symbol(const exchange::SymbolSpec& s) {
    const std::size_t n = std::min<std::size_t>(s.name.size(), 255);
    std::vector<std::byte> out(kSymbolFixed + n);
    std::byte* p = out.data();
    core::store_le16(p, s.id);
    p[2] = static_cast<std::byte>(n);
    p += 3;
    for (std::size_t i = 0; i < n; ++i) *p++ = static_cast<std::byte>(s.name[i]);
    for (const std::int64_t v : {s.tick_px4, s.min_px, s.max_px, s.ref_px, s.lot, s.max_order_qty}) {
        core::store_le64(p, static_cast<std::uint64_t>(v));
        p += 8;
    }
    core::store_le32(p, static_cast<std::uint32_t>(s.max_sweep_levels));
    core::store_le32(p + 4, static_cast<std::uint32_t>(s.max_stop_cascade));
    return out;
}

std::optional<exchange::SymbolSpec> decode_symbol(std::span<const std::byte> in) {
    if (in.size() < kSymbolFixed) return std::nullopt;
    const std::size_t n = static_cast<std::size_t>(in[2]);
    if (in.size() != kSymbolFixed + n) return std::nullopt;
    exchange::SymbolSpec s;
    const std::byte* p = in.data();
    s.id = core::load_le16(p);
    p += 3;
    for (std::size_t i = 0; i < n; ++i) s.name.push_back(static_cast<char>(*p++));
    for (std::int64_t* v : {&s.tick_px4, &s.min_px, &s.max_px, &s.ref_px, &s.lot, &s.max_order_qty}) {
        *v = static_cast<std::int64_t>(core::load_le64(p));
        p += 8;
    }
    s.max_sweep_levels = static_cast<std::int32_t>(core::load_le32(p));
    s.max_stop_cascade = static_cast<std::int32_t>(core::load_le32(p + 4));
    return s;
}

Sequencer::Sequencer(exchange::Engine& engine, journal::Writer* wal,
                     std::function<void(const exchange::Event&)> on_event, std::function<void()> on_command_end)
    : engine_(&engine), wal_(wal), end_(std::move(on_command_end)) {
    sink_.fn = std::move(on_event);
}

void Sequencer::journal_record(std::uint16_t type, Ts ts, std::span<const std::byte> payload) {
    if (wal_ && wal_->append(type, kRecordVersion, ts, payload) == 0)
        throw std::runtime_error("gateway: record does not fit in a journal segment");
}

void Sequencer::add_symbol(const exchange::SymbolSpec& s) {
    engine_->add_symbol(s);
    journal_record(kRecordSymbol, 0, encode_symbol(s));
}

OrderId Sequencer::run(const exchange::Command& c) {
    const OrderId id = engine_->submit(c, sink_);
    if (end_) end_();
    return id;
}

OrderId Sequencer::submit(const exchange::Command& c) {
    if (wal_) {
        std::array<std::byte, exchange::kCommandBytes> buf{};
        exchange::encode_command(c, buf);
        journal_record(kRecordCommand, c.ts, buf);
    }
    return run(c);
}

void Sequencer::apply(const journal::RecordView& r) {
    if (r.type == kRecordCommand) {
        const auto c = exchange::decode_command(r.payload);
        if (!c || r.ver != kRecordVersion) throw std::invalid_argument("gateway: bad command record");
        run(*c);
    } else if (r.type == kRecordSymbol) {
        const auto s = decode_symbol(r.payload);
        if (!s || r.ver != kRecordVersion) throw std::invalid_argument("gateway: bad symbol record");
        engine_->add_symbol(*s);
    }
}

void Sequencer::save(std::vector<std::byte>& out) const {
    std::vector<std::byte> state;
    engine_->save(state);  // StateMachine::save appends
    out.insert(out.end(), state.begin(), state.end());
}

}  // namespace meridian::gateway
