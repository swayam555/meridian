#include <qc/test.hpp>

#include <cstdio>
#include <fstream>
#include <memory>
#include <string>

#include "meridian/core/config.hpp"
#include "meridian/core/registry.hpp"

using namespace meridian::core;

TEST_CASE("config: parse, dump sorted, defaults") {
    const Config c = Config::from_text("a=1\n# c\nb = x y\n");
    CHECK(c.i64("a", 9) == 1);
    CHECK(c.str("b", "?") == "x y");
    CHECK(c.i64("missing", 42) == 42);
    CHECK(c.f64("missing", 2.5) == 2.5);
    CHECK(c.str("missing", "dflt") == "dflt");
    CHECK(c.has("a"));
    CHECK_FALSE(c.has("c"));
    CHECK(c.dump() == "a=1\nb=x y\n");  // exact
}

TEST_CASE("config: dump is sorted regardless of insertion order; set overrides") {
    Config c;
    c.set("zeta", "1");
    c.set("alpha", "2");
    c.set("mid", "3");
    c.set("alpha", "4");
    CHECK(c.dump() == "alpha=4\nmid=3\nzeta=1\n");
    CHECK(c.keys().front() == "alpha");
}

TEST_CASE("config: numbers, errors, args, file") {
    const Config c = Config::from_text("n=-12\nx=1.5e3\nbad=12z\n\n   sp  =  v  \n");
    CHECK(c.i64("n", 0) == -12);
    CHECK(c.f64("x", 0) == 1500.0);
    CHECK_THROWS_AS((void)c.i64("bad", 0), std::invalid_argument);
    CHECK_THROWS_AS((void)c.f64("bad", 0), std::invalid_argument);
    CHECK(c.str("sp", "") == "v");
    CHECK_THROWS_AS(Config::from_text("novalue\n"), std::invalid_argument);

    char a0[] = "prog", a1[] = "--seed=7", a2[] = "--fast", a3[] = "name=zed";
    char* argv[] = {a0, a1, a2, a3};
    const Config a = Config::from_args(4, argv);
    CHECK(a.i64("seed", 0) == 7);
    CHECK(a.i64("fast", 0) == 1);
    CHECK(a.str("name", "") == "zed");
    char b1[] = "stray";
    char* bad[] = {a0, b1};
    CHECK_THROWS_AS(Config::from_args(2, bad), std::invalid_argument);

    const std::string path = "test_core_config.tmp";
    {
        std::ofstream(path) << "q = 5\n";
    }
    CHECK(Config::from_file(path).i64("q", 0) == 5);
    std::remove(path.c_str());
    CHECK_THROWS_AS(Config::from_file("/nonexistent/dir/cfg"), std::invalid_argument);
}

namespace {
struct Animal {
    virtual ~Animal() = default;
    virtual int legs() const = 0;
};
struct Dog final : Animal { int legs() const override { return 4; } };
struct Bird final : Animal {
    explicit Bird(int n) : n_(n) {}
    int legs() const override { return n_; }
    int n_;
};
}  // namespace

TEST_CASE("registry: duplicate throws, names sorted, create") {
    Registry<Animal, int> r;
    r.add("dog", [](const int&) { return std::make_unique<Dog>(); });
    r.add("bird", [](const int& n) { return std::make_unique<Bird>(n); });
    r.add("ant", [](const int&) { return std::make_unique<Bird>(6); });
    CHECK_THROWS_AS(r.add("dog", [](const int&) { return std::make_unique<Dog>(); }), std::invalid_argument);
    const auto names = r.names();
    REQUIRE(names.size() == 3);
    CHECK(names[0] == "ant");
    CHECK(names[1] == "bird");
    CHECK(names[2] == "dog");
    CHECK(r.create("bird", 2)->legs() == 2);
    CHECK(r.create("dog", 0)->legs() == 4);
    CHECK(r.has("ant"));
    CHECK_THROWS_AS((void)r.create("cat", 0), std::invalid_argument);
}
