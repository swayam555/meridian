// Our file framing: repeated [u16 BE length][message]. [UNVERIFIED] as identical to NASDAQ sample files.
#pragma once
#include <array>
#include <cstddef>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace meridian::feed {

class ItchFileWriter {
  public:
    explicit ItchFileWriter(const std::string& path);  // truncates; std::invalid_argument if it cannot be opened
    // Messages of 0 or more than 65535 bytes are programmer errors (std::invalid_argument).
    void write(std::span<const std::byte> msg);
    void flush() { out_.flush(); }
    bool ok() const { return out_.good(); }

  private:
    std::ofstream out_;
};

class ItchFileReader {
  public:
    explicit ItchFileReader(const std::string& path);  // std::invalid_argument if it cannot be opened
    // The span is valid until the next call. Returns false at end of file or on an incomplete record; a later call
    // retries from the start of that record, so a file that is still being written can be followed.
    bool next(std::span<const std::byte>& msg);
    bool truncated() const { return truncated_; }  // the last false was an incomplete record

  private:
    std::ifstream in_;
    std::vector<std::byte> buf_;
    std::streamoff pos_ = 0;
    bool truncated_ = false;
};

}  // namespace meridian::feed
