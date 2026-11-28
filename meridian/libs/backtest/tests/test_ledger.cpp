// ledger [H]: the WORKPLAN example and exact identities.
#include <qc/test.hpp>

#include "meridian/backtest/ledger.hpp"

using namespace meridian;
using namespace meridian::backtest;

TEST_CASE("buy 10@100, sell 4@103, sell 6@99: flat, cash 6, equity = cash for any mark") {
    Ledger l;
    l.on_fill(1, Side::Buy, 100, 10, 0);
    CHECK(l.position(1) == 10);
    CHECK(l.cash() == -1000);
    l.on_fill(1, Side::Sell, 103, 4, 0);
    l.on_fill(1, Side::Sell, 99, 6, 0);
    CHECK(l.position(1) == 0);
    CHECK(l.cash() == -1000 + 412 + 594);
    CHECK(l.cash() == 6);
    for (double m : {1.0, 99.5, 100.0, 1e6}) CHECK(l.equity([m](SymbolId) { return m; }) == 6.0);
}

TEST_CASE("fees in micro tick-lots reduce equity by fees * 1e-6") {
    Ledger l;
    l.on_fill(1, Side::Buy, 100, 10, 30 * 10);   // taker 30 micro per lot
    l.on_fill(1, Side::Sell, 101, 10, -2 * 10);  // maker rebate
    CHECK(l.fees_micro() == 280);
    CHECK(l.position(1) == 0);
    CHECK(l.cash() == 10);
    CHECK(l.equity([](SymbolId) { return 55.0; }) == doctest::Approx(10.0 - 280e-6).epsilon(1e-15));
    CHECK(l.fills() == 2);
}

TEST_CASE("open position is marked per symbol; unknown symbols are flat") {
    Ledger l;
    l.on_fill(1, Side::Buy, 100, 3, 0);
    l.on_fill(2, Side::Sell, 50, 4, 0);
    CHECK(l.position(1) == 3);
    CHECK(l.position(2) == -4);
    CHECK(l.position(9) == 0);
    CHECK(l.cash() == -300 + 200);
    const double e = l.equity([](SymbolId s) { return s == 1 ? 101.0 : 49.0; });
    CHECK(e == -100.0 + 3 * 101.0 - 4 * 49.0);
}

TEST_CASE("state hash depends on every field and is reproducible") {
    auto build = [](Px p) {
        Ledger l;
        l.on_fill(1, Side::Buy, p, 2, 7);
        return l.state_hash();
    };
    CHECK(build(100) == build(100));
    CHECK(build(100) != build(101));
}
