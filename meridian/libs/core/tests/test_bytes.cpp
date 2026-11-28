#include <qc/test.hpp>

#include <cstdint>
#include <cstring>

#include "meridian/core/bytes.hpp"

using namespace meridian::core;

TEST_CASE("bytes: be48 round trip of 0xFFFFFFFFFFFF and friends") {
    std::byte b[8] = {};
    store_be48(b, 0xFFFFFFFFFFFFull);
    CHECK(load_be48(b) == 0xFFFFFFFFFFFFull);
    store_be48(b, 0x0102030405FFull);
    CHECK(b[0] == std::byte{1});
    CHECK(b[5] == std::byte{0xFF});
    CHECK(load_be48(b) == 0x0102030405FFull);
    store_be48(b, 0xAB'0102030405FFull);  // only the low 48 bits are stored
    CHECK(load_be48(b) == 0x0102030405FFull);
}

TEST_CASE("bytes: layouts and round trips") {
    std::byte b[8];
    store_be16(b, 0x1234);
    CHECK(b[0] == std::byte{0x12});
    CHECK(b[1] == std::byte{0x34});
    CHECK(load_be16(b) == 0x1234);
    CHECK(load_le16(b) == 0x3412);
    store_be32(b, 0xDEADBEEFu);
    CHECK(b[0] == std::byte{0xDE});
    CHECK(load_be32(b) == 0xDEADBEEFu);
    CHECK(load_le32(b) == 0xEFBEADDEu);
    store_be64(b, 0x0123456789ABCDEFull);
    CHECK(load_be64(b) == 0x0123456789ABCDEFull);
    CHECK(load_le64(b) == 0xEFCDAB8967452301ull);
    store_le16(b, 0xABCD);
    CHECK(b[0] == std::byte{0xCD});
    CHECK(load_le16(b) == 0xABCD);
    store_le32(b, 0x01020304u);
    CHECK(b[0] == std::byte{4});
    CHECK(load_le32(b) == 0x01020304u);
    store_le48(b, 0xFFFFFFFFFFFFull);
    CHECK(load_le48(b) == 0xFFFFFFFFFFFFull);
    store_le64(b, 0x8000000000000001ull);
    CHECK(load_le64(b) == 0x8000000000000001ull);
}

TEST_CASE("bytes: loads at misaligned offsets 1..7 are ubsan clean and correct") {
    std::byte buf[32];
    for (std::size_t off = 1; off <= 7; ++off) {
        std::byte* p = buf + off;
        store_be64(p, 0x1122334455667788ull + off);
        CHECK(load_be64(p) == 0x1122334455667788ull + off);
        store_be32(p + 8, 0xA1B2C3D0u + static_cast<std::uint32_t>(off));
        CHECK(load_be32(p + 8) == 0xA1B2C3D0u + off);
        store_be16(p + 12, static_cast<std::uint16_t>(0xFE00 + off));
        CHECK(load_be16(p + 12) == 0xFE00 + off);
        store_be48(p + 14, 0xFFFFFFFFFFFFull - off);
        CHECK(load_be48(p + 14) == 0xFFFFFFFFFFFFull - off);
        store_le64(p, 0x8877665544332211ull + off);
        CHECK(load_le64(p) == 0x8877665544332211ull + off);
    }
}
