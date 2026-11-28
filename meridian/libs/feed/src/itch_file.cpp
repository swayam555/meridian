#include "meridian/feed/itch_file.hpp"

#include <stdexcept>

#include "meridian/core/bytes.hpp"

namespace meridian::feed {

ItchFileWriter::ItchFileWriter(const std::string& path) : out_(path, std::ios::binary | std::ios::trunc) {
    if (!out_) throw std::invalid_argument("feed: cannot open for writing: " + path);
}

void ItchFileWriter::write(std::span<const std::byte> msg) {
    if (msg.empty() || msg.size() > 0xFFFF) throw std::invalid_argument("feed: bad message size");
    std::array<std::byte, 2> len{};
    core::store_be16(len.data(), static_cast<std::uint16_t>(msg.size()));
    out_.write(reinterpret_cast<const char*>(len.data()), 2);
    out_.write(reinterpret_cast<const char*>(msg.data()), static_cast<std::streamsize>(msg.size()));
}

ItchFileReader::ItchFileReader(const std::string& path) : in_(path, std::ios::binary) {
    if (!in_) throw std::invalid_argument("feed: cannot open for reading: " + path);
}

bool ItchFileReader::next(std::span<const std::byte>& msg) {
    truncated_ = false;
    // After a failed read the stream is rewound to the record start (only then: seeking drops the read buffer).
    const auto fail = [&](bool partial) {
        truncated_ = partial;
        in_.clear();
        in_.seekg(pos_);
        return false;
    };
    std::array<std::byte, 2> len{};
    in_.read(reinterpret_cast<char*>(len.data()), 2);
    if (in_.gcount() != 2) return fail(in_.gcount() != 0);
    const std::size_t n = core::load_be16(len.data());
    buf_.resize(n);
    if (n != 0) in_.read(reinterpret_cast<char*>(buf_.data()), static_cast<std::streamsize>(n));
    if (n != 0 && static_cast<std::size_t>(in_.gcount()) != n) return fail(true);
    pos_ += static_cast<std::streamoff>(2 + n);
    msg = std::span<const std::byte>(buf_.data(), n);
    return true;
}

}  // namespace meridian::feed
