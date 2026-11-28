// Round trip of every type with random field bytes; truncation at every prefix against a PROT_NONE guard page.
#include <qc/test.hpp>

#include <sys/mman.h>
#include <unistd.h>

#include <cstring>

#include "../apps/samples.hpp"

using namespace meridian::feed;

namespace {
#define MERIDIAN_X(Name, Type, Method)                      \
    struct Catch##Name final : Handler {                    \
        Name got;                                           \
        int calls = 0;                                      \
        void Method(const Name& m) override { got = m, ++calls; } \
    };
MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X

template <class M, class C>
bool round_trip(std::uint64_t stream, int n) {
    qc::RngStream r(2024, stream, 10);
    C c;
    for (int i = 0; i < n; ++i) {
        const M m = samples::random_message<M>(r);
        std::array<std::byte, kMaxMessageBytes> a{}, b{};
        const std::size_t len = encode(m, a);
        if (len != message_length(M::kType)) return false;
        const DecodeResult d = decode_one(std::span<const std::byte>(a.data(), len), c);
        if (d.err != DecodeError::None || d.consumed != len || !(c.got == m)) return false;
        if (encode(c.got, b) != len || std::memcmp(a.data(), b.data(), len) != 0) return false;
    }
    return c.calls == n;
}

// A buffer that ends exactly at an inaccessible page: any read past the span faults.
class Guarded {
  public:
    Guarded() : page_(static_cast<std::size_t>(sysconf(_SC_PAGESIZE))) {
        base_ = static_cast<std::byte*>(mmap(nullptr, 2 * page_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        REQUIRE(base_ != MAP_FAILED);
        REQUIRE(mprotect(base_ + page_, page_, PROT_NONE) == 0);
    }
    ~Guarded() { munmap(base_, 2 * page_); }
    std::span<const std::byte> put(std::span<const std::byte> src) {
        std::byte* at = base_ + page_ - src.size();
        if (!src.empty()) std::memcpy(at, src.data(), src.size());
        return {at, src.size()};
    }

  private:
    std::size_t page_;
    std::byte* base_ = nullptr;
};
}  // namespace

TEST_CASE("encode -> decode is the identity for 1e5 random messages of every type") {
    std::uint64_t stream = 0;
#define MERIDIAN_X(Name, Type, Method) \
    CHECK_MESSAGE((round_trip<Name, Catch##Name>(++stream, 100000)), #Name);
    MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
}

TEST_CASE("every strict prefix of every message is Truncated and nothing past it is read") {
    Guarded g;
    Handler ignore;
    for (const auto& m : samples::one_of_each(3)) {
        for (std::size_t n = 0; n < m.size(); ++n) {
            const DecodeResult r = decode_one(g.put(std::span(m).first(n)), ignore);
            REQUIRE(r.err == DecodeError::Truncated);
            REQUIRE(r.consumed == 0);
        }
        const DecodeResult full = decode_one(g.put(m), ignore);
        CHECK(full.err == DecodeError::None);
        CHECK(full.consumed == m.size());
    }
}

TEST_CASE("unknown type and bad buy/sell indicator are reported") {
    struct U final : Handler {
        char type = 0;
        std::size_t rest = 0;
        int adds = 0;
        void on_unknown(char t, std::span<const std::byte> r) override { type = t, rest = r.size(); }
        void on_add(const AddOrder&) override { ++adds; }
    } h;
    const std::array<std::byte, 3> z{std::byte{'z'}, std::byte{0}, std::byte{0}};
    const DecodeResult r = decode_one(z, h);
    CHECK(r.err == DecodeError::UnknownType);
    CHECK(r.consumed == 0);
    CHECK(h.type == 'z');
    CHECK(h.rest == 3);
    AddOrder m;
    m.side = 'X';
    const auto bytes = samples::encoded(m);
    const DecodeResult bad = decode_one(bytes, h);
    CHECK(bad.err == DecodeError::BadField);
    CHECK(bad.consumed == 36);  // the caller can skip it
    CHECK(h.adds == 0);
}
