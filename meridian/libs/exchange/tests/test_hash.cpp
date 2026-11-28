// state_hash: sensitive to every hashed field, independent of how an equal book was reached.
#include <set>

#include "scenario_util.hpp"

using namespace scn;

namespace {
std::uint64_t hash_of(std::initializer_list<const char*> cmds) {
    Rig r;
    for (const char* c : cmds) r.run(c);
    return r.eng.state_hash();
}
}  // namespace

TEST_CASE("changing one order's qty, price, owner, side or presence changes the hash") {
    const auto base = hash_of({"B 5@100 o1", "S 5@105 o2"});
    std::set<std::uint64_t> all{base};
    all.insert(hash_of({"B 6@100 o1", "S 5@105 o2"}));
    all.insert(hash_of({"B 5@99 o1", "S 5@105 o2"}));
    all.insert(hash_of({"B 5@100 o3", "S 5@105 o2"}));
    all.insert(hash_of({"B 5@100 o1", "B 5@50 o2"}));
    all.insert(hash_of({"B 5@100 o1"}));
    all.insert(hash_of({}));
    CHECK(all.size() == 7);
}

TEST_CASE("different histories with the same ids and queue_seqs give the same hash") {
    const auto direct = hash_of({"B 5@100 o1", "S 5@105 o2"});
    CHECK(hash_of({"B 8@100 o1", "M o1 #1 5@100", "S 5@105 o2"}) == direct);  // shrink in place keeps queue_seq
    CHECK(hash_of({"B 5@100 o1", "X o9 #1", "B 0@100 o1", "PH 3", "S 5@105 o2"}) == direct);  // rejects change nothing
    CHECK(hash_of({"B 5@100 o1", "S 7@105 o2", "M o2 #2 5@105"}) == direct);
}

TEST_CASE("queue position is part of the hash: a re-queued order differs from an untouched one") {
    CHECK(hash_of({"B 5@100 o1"}) != hash_of({"B 5@100 o1", "M o1 #1 5@100"}));
    CHECK(hash_of({"B 5@100 o1", "B 5@100 o1"}) != hash_of({"B 5@100 o1", "B 5@100 o1", "M o1 #1 6@100", "M o1 #1 5@100"}));
}

TEST_CASE("the same orders on a different symbol hash differently") {
    Rig a({spec(1), spec(2)}), b({spec(1), spec(2)});
    a.run("B 5@100 o1 s1");
    b.run("B 5@100 o1 s2");
    CHECK(a.eng.state_hash() != b.eng.state_hash());
}

TEST_CASE("check_invariants on an unknown symbol reports not ok") {
    Engine e({16});
    e.add_symbol(spec(1));
    CHECK(check_invariants(e, 1).ok);
    CHECK(!check_invariants(e, 2).ok);
}
