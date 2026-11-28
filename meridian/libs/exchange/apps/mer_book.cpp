// mer_book [--seed=1] [--n=20000] [--levels=8] [--trades=8] [--check=1] [--flow=basic|full]
// mer_book --scenario auction|stops|iceberg
// Runs a seeded random order stream (3 symbols) into the Engine, prints the books and the last trades, and with
// --check=1 runs the same stream through the ReferenceEngine and compares every event (exit 1 on a mismatch).
// --flow=full uses every order type and random phase schedules. --scenario prints a scripted demonstration.
#include <cstdio>
#include <deque>
#include <exception>

#include <qc/cli.hpp>

#include "full_flow.hpp"
#include "scenarios.hpp"

using namespace meridian;
using namespace meridian::exchange;

namespace {
class Tape final : public EventSink {
  public:
    explicit Tape(std::size_t keep) : keep_(keep) {}
    void on_event(const Event& e) override {
        events.push_back(e);
        ++count;
        if (e.kind == Event::Kind::Trade) {
            ++trades;
            volume += e.trade.qty;
            last.push_back(e.trade);
            if (last.size() > keep_) last.pop_front();
        }
        if (e.kind == Event::Kind::Rejected) ++rejects;
    }
    std::vector<Event> events;  // of the current command
    std::deque<Trade> last;
    std::uint64_t count = 0, trades = 0, rejects = 0;
    Qty volume = 0;

  private:
    std::size_t keep_;
};

void print_book(const Engine& e, const SymbolSpec& s, int levels) {
    const BookView b = e.book(s.id);
    std::vector<Level> bid(static_cast<std::size_t>(levels)), ask(static_cast<std::size_t>(levels));
    const int nb = b.depth(Side::Buy, bid), na = b.depth(Side::Sell, ask);
    std::printf("\n%s (sym %u)  last=%lld\n      bid qty (orders)   price  |  price   ask qty (orders)\n", s.name.c_str(),
                static_cast<unsigned>(s.id), b.last_trade_px() == kNoPx ? -1LL : static_cast<long long>(b.last_trade_px()));
    for (int i = 0; i < levels && (i < nb || i < na); ++i) {
        const auto k = static_cast<std::size_t>(i);
        if (i < nb) std::printf("  %11lld (%4d)  %9lld  |", (long long)bid[k].qty, bid[k].orders, (long long)bid[k].px);
        else std::printf("  %11s %6s  %9s  |", "", "", "");
        if (i < na) std::printf("  %-9lld %7lld (%d)", (long long)ask[k].px, (long long)ask[k].qty, ask[k].orders);
        std::printf("\n");
    }
}
}  // namespace

namespace {
template <class Gen>
int run_stream(const qc::Args& args, Gen f, const std::vector<SymbolSpec>& symbols) {
        const auto seed = args.get_u64("seed", 1);
        const auto n = args.get_int("n", 20000);
        const auto levels = static_cast<int>(args.get_int("levels", 8));
        const auto keep = args.get_int("trades", 8);
        const bool check = args.get_int("check", 1) != 0;
        if (n < 0 || levels < 0 || levels > 1000 || keep < 0) throw std::invalid_argument("n, levels, trades must be >= 0");

        Engine eng({1u << 16});
        ReferenceEngine ref({1u << 16});
        for (const auto& s : symbols) eng.add_symbol(s), ref.add_symbol(s);
        Tape tape(static_cast<std::size_t>(keep));
        for (std::int64_t i = 0; i < n; ++i) {
            const Command c = f.next(1000 + i);
            tape.events.clear();
            const OrderId id = eng.submit(c, tape);
            f.observe(c, id);
            if (!check) continue;
            VectorSink r;
            if (ref.submit(c, r) != id || r.events != tape.events || (i % 256 == 0 && ref.state_hash() != eng.state_hash())) {
                std::fprintf(stderr, "DIFFERENTIAL MISMATCH at command %lld (seed %llu)\n", (long long)i, (unsigned long long)seed);
                return 1;
            }
        }
        for (const auto& s : symbols) print_book(eng, s, levels);
        std::printf("\nlast %zu trades (seq sym taker>maker qty@px side):\n", tape.last.size());
        for (const Trade& t : tape.last)
            std::printf("  #%llu s%u %llu>%llu %lld@%lld %s\n", (unsigned long long)t.match_seq, (unsigned)t.sym,
                        (unsigned long long)t.taker, (unsigned long long)t.maker, (long long)t.qty, (long long)t.px,
                        t.taker_side == Side::Buy ? "buy" : "sell");
        std::printf("\ncommands=%lld events=%llu trades=%llu volume=%lld rejects=%llu state_hash=%016llx\n", (long long)n,
                    (unsigned long long)tape.count, (unsigned long long)tape.trades, (long long)tape.volume,
                    (unsigned long long)tape.rejects, (unsigned long long)eng.state_hash());
        for (const auto& s : symbols) {
            const InvariantReport rep = check_invariants(eng, s.id);
            if (!rep.ok) {
                std::fprintf(stderr, "INVARIANT FAILED sym %u: %s\n", (unsigned)s.id, rep.what.c_str());
                return 1;
            }
        }
        if (check) {
            if (ref.state_hash() != eng.state_hash()) return std::fprintf(stderr, "final hash mismatch\n"), 1;
            std::printf("differential check vs ReferenceEngine: identical (%lld commands)\n", (long long)n);
        }
        return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        // "--scenario x" is accepted as well as "--scenario=x" (the form WORKPLAN uses).
        std::vector<std::string> joined(argv, argv + argc);
        for (std::size_t i = 1; i + 1 < joined.size(); ++i)
            if (joined[i] == "--scenario") joined[i] += "=" + joined[i + 1], joined.erase(joined.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        std::vector<char*> av;
        for (std::string& a : joined) av.push_back(a.data());
        const qc::Args args(static_cast<int>(av.size()), av.data(), {"seed", "n", "levels", "trades", "check", "flow", "scenario"});
        const std::string scenario = args.get_str("scenario", "");
        if (!scenario.empty()) return demo::run_scenario(scenario);
        const std::string kind = args.get_str("flow", "basic");
        const auto seed = args.get_u64("seed", 1);
        if (kind == "full") return run_stream(args, flow::FullFlow(seed), flow::full_specs());
        if (kind != "basic") throw std::invalid_argument("--flow must be basic or full");
        return run_stream(args, flow::Flow(seed), flow::specs());
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_book: %s\nusage: mer_book [--seed=1] [--n=20000] [--levels=8] [--trades=8] [--check=1]"
                     " [--flow=basic|full] | --scenario auction|stops|iceberg\n", e.what());
        return 2;
    }
}
