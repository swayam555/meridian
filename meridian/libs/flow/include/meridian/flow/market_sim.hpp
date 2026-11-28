// Discrete-event market simulator: agents trade on a real exchange::Engine. Single threaded and deterministic.
// Events are ordered by (ts, agent id, schedule sequence); injected commands sort after agents at the same ts.
// Each agent draws from its own stream make_stream(seed, id, Agent); the fundamental from (seed, 0, Crowd) on a
// fixed time grid, so its path does not depend on which agents are present (only on its volatility).
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <queue>
#include <vector>

#include "meridian/core/hash.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/flow/agent.hpp"

namespace meridian::flow {

struct SimConfig {
    std::uint64_t seed = 1;
    Ts horizon = 3'600'000'000'000;  // ns
    exchange::SymbolSpec sym;        // added to the engine by the constructor; the fundamental starts at ref_px
    Ts fundamental_dt = 1'000'000;
    double fundamental_vol_ticks_per_sqrt_s = -1.0;  // < 0: the largest Agent::fundamental_vol()
};

// A symbol with ticks 1..2*mid-1 around `mid`, convenient for simulations.
exchange::SymbolSpec sim_symbol(SymbolId id = 1, Px mid = 10'000);

class MarketSim {
  public:
    static constexpr std::uint32_t kInjectedSource = 0xFFFFFFFFu;

    // The engine must outlive the simulator and must not already have cfg.sym.id.
    MarketSim(SimConfig, exchange::Engine&);
    MarketSim(const MarketSim&) = delete;
    MarketSim& operator=(const MarketSim&) = delete;

    void add_agent(std::unique_ptr<Agent>);  // throws std::invalid_argument on null or a duplicate / reserved id
    void add_sink(exchange::EventSink*);     // sees every event; CommandBoundarySinks also get on_command_end
    void inject(const exchange::Command&);   // an external order, enters at max(cmd.ts, now()); owner is kept
    bool step();                             // processes the next scheduled item; false if none up to the horizon
    void run_until(Ts t);                    // processes everything with ts <= min(t, horizon), then sets now()

    [[nodiscard]] Ts now() const noexcept { return now_; }
    [[nodiscard]] Px fundamental() const noexcept;
    [[nodiscard]] double fundamental_exact() const noexcept { return fund_; }
    [[nodiscard]] std::uint64_t state_hash() const;  // event stream, engine book, clock and fundamental
    [[nodiscard]] std::uint64_t events() const noexcept { return events_; }
    [[nodiscard]] std::uint64_t commands() const noexcept { return commands_; }
    [[nodiscard]] const exchange::Engine& engine() const noexcept { return engine_; }
    [[nodiscard]] const SimConfig& config() const noexcept { return cfg_; }

  private:
    struct Slot {
        std::unique_ptr<Agent> agent;
        qc::RngStream rng;
    };
    struct Item {
        Ts ts;
        std::uint32_t source;
        std::uint64_t seq;
        bool operator>(const Item& o) const noexcept {
            if (ts != o.ts) return ts > o.ts;
            if (source != o.source) return source > o.source;
            return seq > o.seq;
        }
    };
    struct Fan final : exchange::EventSink {
        MarketSim* sim = nullptr;
        void on_event(const exchange::Event& e) override { sim->dispatch(e); }
    };

    void schedule(std::uint32_t source, Ts ts);
    void advance_to(Ts t);
    void submit(const exchange::Command&);
    void dispatch(const exchange::Event&);

    SimConfig cfg_;
    exchange::Engine& engine_;
    Fan fan_;
    std::map<std::uint32_t, Slot> agents_;
    std::vector<exchange::EventSink*> sinks_;
    std::vector<CommandBoundarySink*> boundary_;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue_;
    std::map<std::uint64_t, exchange::Command> injected_;
    std::vector<exchange::Command> batch_;
    qc::RngStream fund_rng_;
    double fund_, vol_, step_sd_ = 0.0;
    Ts fund_ts_ = 0, now_ = 0;
    std::uint64_t seq_ = 0, events_ = 0, commands_ = 0;
    core::StateHasher trace_;
};

}  // namespace meridian::flow
