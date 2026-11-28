// Process crash simulation: a forked child appends in a loop and is SIGKILLed at a random time.
// This is NOT power-loss durability (LIMITS.md): the page cache survives a process kill.
#include <qc/test.hpp>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstring>

#include "jtest.hpp"

using namespace jt;
using meridian::core::make_stream;
using meridian::core::RngPurpose;

namespace {
Options opts(const std::string& dir) {
    Options o;
    o.dir = dir;
    o.segment_bytes = 1 << 20;  // rolls every few thousand records
    o.index_every = 256;
    return o;
}
std::size_t size_for(Seq s) { return static_cast<std::size_t>((s * 37) % 300); }

[[noreturn]] void child_main(const std::string& dir) {
    ::alarm(30);  // never outlive a crashed parent
    auto w = Writer::open(opts(dir));
    if (!w) ::_exit(3);
    for (Seq s = w->next_seq();; ++s) {  // resume where the previous kill left the journal
        const Bytes pl = payload_for_seq(s, size_for(s));
        if (w->append(static_cast<std::uint16_t>(s % 5 + 1), 1, static_cast<Ts>(s) * 3, sp(pl)) != s) ::_exit(4);
    }
}
}  // namespace

TEST_CASE("SIGKILL during appends: recovery yields a gapless prefix whose CRCs all verify (20 kills)") {
    TmpDir d("crash");
    std::uint64_t total = 0, torn = 0, crc_err = 0;
    Seq prev_last = 0;
    for (int k = 0; k < 20; ++k) {
        const pid_t pid = ::fork();
        REQUIRE(pid >= 0);
        if (pid == 0) child_main(d.path);
        auto rs = make_stream(6, static_cast<std::uint64_t>(k), RngPurpose::TestData);
        ::usleep(static_cast<useconds_t>(rs.uniform_int(1500, 40000)));
        ::kill(pid, SIGKILL);
        int st = 0;
        REQUIRE(::waitpid(pid, &st, 0) == pid);
        REQUIRE(WIFSIGNALED(st));
        CHECK(WTERMSIG(st) == SIGKILL);

        const RecoveryReport dry = verify(d.path);
        const RecoveryReport rep = recover(d.path);
        CHECK(dry.records == rep.records);
        CHECK(dry.last_seq == rep.last_seq);
        CHECK(rep.last_seq == rep.records);       // gapless: seq 1..n
        CHECK(rep.last_seq >= prev_last);         // the journal only grows across runs (the child resumes it)
        CHECK_FALSE(rep.had_crc_error);           // a process kill cannot corrupt committed bytes
        torn += rep.had_torn_tail;
        crc_err += rep.had_crc_error;
        prev_last = rep.last_seq;
        total = rep.records;

        // every recovered record: raw scan with CRC checks, and content equals the deterministic payload
        std::uint64_t seen = 0;
        for (const auto& sf : list_segments(d.path)) {
            detail::Mapping m;
            REQUIRE(m.open(sf.path, false));
            std::uint64_t off = kSegmentHeaderBytes;
            Seq expect = sf.first_seq;
            for (;;) {
                const RecordProbe p = probe_record(m.data(), m.size(), off, expect);
                if (p.status != RecordStatus::Ok) {
                    CHECK(p.status == RecordStatus::Empty);
                    break;
                }
                const std::byte* r = m.data() + off;
                std::uint32_t stored;
                std::memcpy(&stored, r + 4, 4);
                CHECK(stored == crc_ref(r + 8, 24 + p.payload_len));  // independent bitwise CRC
                const bool same = p.payload_len == size_for(expect) &&
                                  (p.payload_len == 0 ||  // memcmp must not get the empty vector's null pointer
                                   std::memcmp(r + 32, payload_for_seq(expect, size_for(expect)).data(), p.payload_len) == 0);
                CHECK(same);
                ++seen;
                ++expect;
                off += record_bytes(p.payload_len);
            }
        }
        CHECK(seen == rep.records);
        // the Reader agrees
        const auto all = read_all(d.path);
        CHECK(all.size() == rep.records);
        // after recovery nothing is left to repair, and the next append continues the sequence
        const RecoveryReport again = recover(d.path);
        CHECK(again.truncated_bytes == 0);
        CHECK(again.records == rep.records);
    }
    MESSAGE("records after 20 kills: " << total << ", runs with a torn tail: " << torn << ", crc errors: " << crc_err);
    CHECK(total > 0);
}

TEST_CASE("the Writer resumes at last+1 after a kill, without gaps") {
    TmpDir d("crash_resume");
    const pid_t pid = ::fork();
    REQUIRE(pid >= 0);
    if (pid == 0) child_main(d.path);
    ::usleep(20000);
    ::kill(pid, SIGKILL);
    int st = 0;
    ::waitpid(pid, &st, 0);
    RecoveryReport rep;
    auto w = Writer::open(opts(d.path), &rep);
    REQUIRE(w.has_value());
    CHECK(w->next_seq() == rep.last_seq + 1);
    const Seq s = w->append(1, 1, 0, sp(payload_for_seq(rep.last_seq + 1, 5)));
    CHECK(s == rep.last_seq + 1);
    w.reset();
    CHECK(read_all(d.path).size() == rep.last_seq + 1);
}
