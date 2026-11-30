// mer_demo <act|all> [--quick] [--reduced] [--threads N] [--out DIR]
// Acts: price book wire gateway sim mm exec alpha risk american. Each prints what DEMO.md describes, writes CSVs to --out and
// ends with its determinism digest. Exit 1 if a hard property failed.
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>

#include <qc/parallel.hpp>
#include <qc/timer.hpp>

#include "demo_acts.hpp"

using namespace meridian::demo;

namespace {
struct Act {
    const char* name;
    ActResult (*fn)(const Ctx&);
};
constexpr Act kActs[] = {{"price", act_price}, {"book", act_book}, {"wire", act_wire},   {"gateway", act_gateway},
                         {"sim", act_sim},     {"mm", act_mm},     {"exec", act_exec},   {"alpha", act_alpha},
                         {"risk", act_risk}, {"american", act_american}};
int usage() {
    std::fprintf(stderr, "usage: mer_demo <price|book|wire|gateway|sim|mm|exec|alpha|risk|american|all> [--quick] [--reduced] "
                         "[--threads N] [--out DIR]\n");
    return 2;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const std::string which = argv[1];
    Ctx c;
    c.threads = std::min(12u, qc::default_threads());
    try {
        for (int i = 2; i < argc; ++i) {
            if (!std::strcmp(argv[i], "--quick")) c.quick = true;
            else if (!std::strcmp(argv[i], "--reduced")) c.reduced = true;
            else if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) c.threads = static_cast<unsigned>(std::stoul(argv[++i]));
            else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) c.out = argv[++i];
            else return usage();
        }
        if (c.threads < 1) return usage();
        bool found = false, ok = true;
        for (const Act& a : kActs) {
            if (which != "all" && which != a.name) continue;
            found = true;
            const std::uint64_t t0 = qc::now_ns();
            const ActResult r = a.fn(c);
            std::printf("[%s] %s  digest %016llx  %.1f s\n", a.name, r.ok ? "ok" : "FAILED",
                        static_cast<unsigned long long>(r.digest), static_cast<double>(qc::now_ns() - t0) * 1e-9);
            ok &= r.ok;
        }
        if (!found) return usage();
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_demo: %s\n", e.what());
        return 1;
    }
}
