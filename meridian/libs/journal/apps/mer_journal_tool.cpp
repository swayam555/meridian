// mer_journal_tool: write | replay | verify | recover | truncate on a KV journal directory.
//   write    --dir D [--n N=100000] [--seed S=1] [--segment-bytes B=1048576]   append N seeded KV commands
//   replay   --dir D [--from A] [--to B] [--snapshot-out FILE] [--snapshot-at SEQ]
//   verify   --dir D                 read-only scan (exit 1 if recovery would have to repair anything)
//   recover  --dir D                 repair: truncate at the first bad record, orphan later segments, rebuild indexes
//   truncate --dir D --bytes K       simulate a torn write: zero the last K bytes of committed data
// Typical demo: write, truncate --bytes 20, verify (exit 1), recover, replay: the hash equals that of the first
// N-1 commands.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/journal/format.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/recovery.hpp"
#include "meridian/journal/replay.hpp"
#include "meridian/journal/writer.hpp"

using namespace meridian;
using namespace meridian::journal;

namespace {
using Args = std::map<std::string, std::string>;

bool parse(int argc, char** argv, Args& a) {
    for (int i = 2; i < argc; i += 2) {  // every option takes a value
        if (std::strncmp(argv[i], "--", 2) != 0 || i + 1 >= argc) return false;
        a[argv[i] + 2] = argv[i + 1];
    }
    return true;
}
std::uint64_t num(const Args& a, const char* k, std::uint64_t def) {
    const auto it = a.find(k);
    return it == a.end() ? def : std::strtoull(it->second.c_str(), nullptr, 10);
}
void print_report(const RecoveryReport& r) {
    std::printf("segments=%llu records=%llu last_seq=%llu truncated_bytes=%llu torn_tail=%d crc_error=%d index_rebuilt=%d orphaned=%llu\n",
                static_cast<unsigned long long>(r.segments), static_cast<unsigned long long>(r.records),
                static_cast<unsigned long long>(r.last_seq), static_cast<unsigned long long>(r.truncated_bytes),
                r.had_torn_tail, r.had_crc_error, r.index_rebuilt, static_cast<unsigned long long>(r.orphaned));
}
int usage() {
    std::fprintf(stderr,
                 "usage: mer_journal_tool write|replay|verify|recover|truncate --dir D [options]\n"
                 "  write --n N --seed S --segment-bytes B | replay --from A --to B --snapshot-at SEQ --snapshot-out F\n"
                 "  truncate --bytes K\n");
    return 2;
}

int cmd_write(const Args& a, const std::string& dir) {
    Options o;
    o.dir = dir;
    o.segment_bytes = num(a, "segment-bytes", 1 << 20);
    auto w = Writer::open(o);
    if (!w) {
        std::fprintf(stderr, "another writer holds %s\n", dir.c_str());
        return 1;
    }
    auto rs = core::make_stream(num(a, "seed", 1), 0, core::RngPurpose::TestData);
    const std::uint64_t n = num(a, "n", 100000);
    KvStateMachine live;
    for (std::uint64_t i = 0; i < n; ++i) {
        const auto r = rs.uniform_int(0, 9);
        const auto op = r < 5 ? KvStateMachine::Set : r < 8 ? KvStateMachine::Add : KvStateMachine::Erase;
        const auto p = KvStateMachine::encode(op, static_cast<std::uint64_t>(rs.uniform_int(0, 9999)), rs.uniform_int(-1000000, 1000000));
        const std::span<const std::byte> sp(p.data(), p.size());
        const Seq s = w->append(KvStateMachine::kType, KvStateMachine::kVer, static_cast<Ts>(i), sp);
        live.apply(RecordView{KvStateMachine::kType, KvStateMachine::kVer, s, static_cast<Ts>(i), sp});
    }
    w->flush();
    std::printf("wrote %llu records, last_seq=%llu, segments=%llu, live state_hash=%016llx (only meaningful for a fresh journal)\n",
                static_cast<unsigned long long>(n), static_cast<unsigned long long>(w->next_seq() - 1),
                static_cast<unsigned long long>(w->segment_count()), static_cast<unsigned long long>(live.state_hash()));
    return 0;
}

int cmd_replay(const Args& a, const std::string& dir) {
    auto r = Reader::open(dir);
    if (!r) {
        std::fprintf(stderr, "no such directory: %s\n", dir.c_str());
        return 1;
    }
    KvStateMachine sm;
    const Seq from = num(a, "from", 0), to = num(a, "to", ~0ull);
    const std::uint64_t at = num(a, "snapshot-at", 0);
    if (a.count("snapshot-out") != 0 && at != 0) {
        KvStateMachine head;
        replay(*r, head, 0, at);
        write_snapshot(a.at("snapshot-out"), take_snapshot(head, at));
        std::printf("snapshot at seq %llu written to %s\n", static_cast<unsigned long long>(at), a.at("snapshot-out").c_str());
    }
    const ReplayResult res = replay(*r, sm, from, to);
    std::printf("replayed %llu records (seq %llu..%llu), keys=%zu, state_hash=%016llx\n",
                static_cast<unsigned long long>(res.records), static_cast<unsigned long long>(res.first),
                static_cast<unsigned long long>(res.last), sm.data().size(), static_cast<unsigned long long>(res.state_hash));
    return 0;
}

int cmd_truncate(const Args& a, const std::string& dir) {
    const std::uint64_t k = num(a, "bytes", 16);
    const auto segs = list_segments(dir);
    if (segs.empty()) {
        std::fprintf(stderr, "no segments in %s\n", dir.c_str());
        return 1;
    }
    detail::Mapping m;
    SegmentHeader h;
    if (!m.open(segs.back().path, true) || !decode_segment_header(m.data(), h)) return 1;
    std::uint64_t off = kSegmentHeaderBytes;
    Seq seq = h.first_seq;
    for (;;) {
        const RecordProbe p = probe_record(m.data(), m.size(), off, seq);
        if (p.status != RecordStatus::Ok) break;
        off += record_bytes(p.payload_len);
        ++seq;
    }
    const std::uint64_t from = off - kSegmentHeaderBytes >= k ? off - k : kSegmentHeaderBytes;
    std::memset(m.mut() + from, 0, off - from);
    std::printf("zeroed bytes [%llu, %llu) of %s\n", static_cast<unsigned long long>(from), static_cast<unsigned long long>(off),
                segs.back().path.c_str());
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    Args a;
    if (!parse(argc, argv, a) || a.count("dir") == 0) return usage();
    const std::string cmd = argv[1], dir = a["dir"];
    try {
        if (cmd == "write") return cmd_write(a, dir);
        if (cmd == "replay") return cmd_replay(a, dir);
        if (cmd == "truncate") return cmd_truncate(a, dir);
        if (cmd == "verify" || cmd == "recover") {
            const RecoveryReport r = cmd == "verify" ? verify(dir) : recover(dir);
            print_report(r);
            const bool dirty = r.truncated_bytes != 0 || r.had_torn_tail || r.had_crc_error || r.orphaned != 0 || r.index_rebuilt;
            return cmd == "verify" && dirty ? 1 : 0;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_journal_tool: %s\n", e.what());
        return 1;
    }
    return usage();
}
