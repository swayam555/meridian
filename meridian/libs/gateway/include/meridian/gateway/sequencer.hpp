// Sequencer: write-ahead journal, then the matching engine, then the event callback. Replaying the journal into a
// fresh engine reproduces the state exactly.
// Journal records (ver 1): type 1 = one exchange command (exchange::encode_command); type 2 = one SymbolSpec.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "meridian/exchange/engine.hpp"
#include "meridian/journal/replay.hpp"
#include "meridian/journal/writer.hpp"

namespace meridian::gateway {

inline constexpr std::uint16_t kRecordCommand = 1;
inline constexpr std::uint16_t kRecordSymbol = 2;
inline constexpr std::uint16_t kRecordVersion = 1;

std::vector<std::byte> encode_symbol(const exchange::SymbolSpec&);  // names are truncated to 255 bytes
std::optional<exchange::SymbolSpec> decode_symbol(std::span<const std::byte>);

class Sequencer final : public journal::StateMachine {
  public:
    // wal may be null (no journal). on_command_end runs after every engine submit (feed::ItchPublisher needs it).
    Sequencer(exchange::Engine&, journal::Writer* wal, std::function<void(const exchange::Event&)> on_event = {},
              std::function<void()> on_command_end = {});

    // Adds the symbol to the engine (throws as Engine::add_symbol does), then journals it.
    void add_symbol(const exchange::SymbolSpec&);
    // Journal first, then engine. Returns the assigned OrderId (0 if none). Throws std::runtime_error, without
    // touching the engine, if the journal refuses the record.
    OrderId submit(const exchange::Command&);

    // Replay: applies the record without journaling it again; events still reach on_event. Other record types are
    // ignored. Throws std::invalid_argument on a malformed payload.
    void apply(const journal::RecordView&) override;
    void save(std::vector<std::byte>& out) const override;
    void load(std::span<const std::byte> in) override { engine_->load(in); }
    std::uint64_t state_hash() const override { return engine_->state_hash(); }

  private:
    struct Sink final : exchange::EventSink {
        std::function<void(const exchange::Event&)> fn;
        void on_event(const exchange::Event& e) override {
            if (fn) fn(e);
        }
    };
    OrderId run(const exchange::Command&);
    void journal_record(std::uint16_t type, Ts ts, std::span<const std::byte> payload);

    exchange::Engine* engine_;
    journal::Writer* wal_;
    Sink sink_;
    std::function<void()> end_;
};

}  // namespace meridian::gateway
