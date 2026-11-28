// mer_replay: rebuild the engine from a gateway journal (read only; a torn tail is simply where the data ends).
//   --journal DIR [--twice] [--snapshots N] [--max-orders M]
// Exit 1 if the journal is empty or unreadable, or any two reconstructions differ.
#include <cstdio>
#include <exception>
#include <vector>

#include <qc/timer.hpp>

#include "args.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/journal/reader.hpp"

using namespace meridian;
using namespace meridian::gateway;

int main(int argc, char** argv) {
    const char* usage = "mer_replay --journal DIR [--twice] [--snapshots N] [--max-orders M=1048576]";
    const cli::Args args(argc, argv, {"journal", "twice", "snapshots", "max-orders"}, usage);
    const std::string dir = args.str("journal", "");
    const auto max_orders = static_cast<std::uint32_t>(args.num("max-orders", 1 << 20));
    const auto n_snap = static_cast<std::uint64_t>(args.num("snapshots", 0));
    try {
        auto reader = journal::Reader::open(dir);
        const Seq last = reader ? reader->last_seq() : 0;
        if (dir.empty() || last == 0) return std::fprintf(stderr, "no records in '%s'\n%s\n", dir.c_str(), usage), 1;

        exchange::Engine engine({max_orders});
        Sequencer sm(engine, nullptr);
        std::vector<journal::Snapshot> snaps;
        const std::uint64_t t0 = qc::now_ns();
        Seq at = 0;
        std::uint64_t records = 0;
        for (std::uint64_t k = 1; k <= n_snap + 1; ++k) {
            const Seq to = k > n_snap ? ~Seq{0} : std::max<Seq>(1, last * k / (n_snap + 1));
            if (to <= at) continue;
            const auto res = journal::replay(*reader, sm, at + 1, to);
            records += res.records;
            at = res.records ? res.last : at;
            if (k <= n_snap) snaps.push_back(journal::take_snapshot(sm, at));
        }
        const double secs = static_cast<double>(qc::now_ns() - t0) * 1e-9;
        const std::uint64_t hash = sm.state_hash();
        std::printf("records=%llu last_seq=%llu state_hash=%016llx  %.2f M records/s\n", (unsigned long long)records,
                    (unsigned long long)at, (unsigned long long)hash, static_cast<double>(records) / secs * 1e-6);
        bool ok = true;
        if (args.has("twice")) {
            exchange::Engine again({max_orders});
            Sequencer sm2(again, nullptr);
            const auto res = journal::replay(*reader, sm2, 0, at);
            std::printf("second replay state_hash=%016llx (%s)\n", (unsigned long long)res.state_hash,
                        res.state_hash == hash ? "identical" : "DIFFERENT");
            ok &= res.state_hash == hash;
        }
        for (const auto& s : snaps) {
            exchange::Engine restored({max_orders});
            Sequencer sm2(restored, nullptr);
            sm2.load(s.state);
            ok &= sm2.state_hash() == s.state_hash;
            journal::replay(*reader, sm2, s.at + 1, at);
            std::printf("snapshot at %llu + tail: %016llx (%s)\n", (unsigned long long)s.at,
                        (unsigned long long)sm2.state_hash(), sm2.state_hash() == hash ? "identical" : "DIFFERENT");
            ok &= sm2.state_hash() == hash;
        }
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
