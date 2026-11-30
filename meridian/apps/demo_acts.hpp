// The nine showcase acts of DEMO.md, shared by mer_demo and the I-9 determinism matrix. Every act is seeded, writes
// its CSV files to Ctx::out and returns a digest of its deterministic outputs (timings are never part of a digest).
#pragma once
#include <cstdint>
#include <string>

#include "meridian/core/hash.hpp"

namespace meridian::demo {

struct Ctx {
    bool quick = false;           // about a one-minute smoke run of all acts
    bool mini = false;            // smaller still: the determinism matrix (I-9)
    bool reduced = false;         // about 60% sizes, the documented fallback when the time budget is missed
    unsigned threads = 4;
    std::string out = "results";  // directory for CSV files and scratch data
    // Picks the size for the current mode.
    [[nodiscard]] std::int64_t size(std::int64_t full, std::int64_t q, std::int64_t m) const {
        return mini ? m : quick ? q : reduced ? (full * 3 + 4) / 5 : full;
    }
};

struct ActResult {
    std::uint64_t digest = 0;
    bool ok = true;  // false: a hard property failed (mismatch, invariant); the process exits non-zero
};

ActResult act_price(const Ctx&);    // 1: Fourier pricing, surface, local vol
ActResult act_book(const Ctx&);     // 2: matching engine
ActResult act_wire(const Ctx&);     // 3: ITCH / MoldUDP64 / L3 book
ActResult act_gateway(const Ctx&);  // 4: gateway, journal, replay, kill -9
ActResult act_sim(const Ctx&);      // 5: market simulator stylised facts
ActResult act_mm(const Ctx&);       // 6: market making
ActResult act_exec(const Ctx&);     // 7: execution and the impact experiment
ActResult act_alpha(const Ctx&);    // 8: pairs and ML signal with overfitting statistics
ActResult act_risk(const Ctx&);     // 9: risk and portfolio
ActResult act_american(const Ctx&); // 9b: American / Bermudan / rough Heston (pricing-III, runs last)

// Helpers.
[[nodiscard]] std::string out_path(const Ctx&, const std::string& name);  // creates the directory
// "cpu model; N hardware threads; date" for CSVs that carry timings. No host or user names.
[[nodiscard]] std::string machine_tag();
void banner(const char* title);

}  // namespace meridian::demo
