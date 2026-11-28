// Flat key=value configuration (file and/or command line), ordered so dumps are reproducible.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace meridian::core {

class Config {
  public:
    // File format: one `key = value` per line; blank lines and lines starting with '#' are skipped; keys and values
    // are trimmed, inner spaces kept. Throws std::invalid_argument on an unreadable file or a line without '='.
    static Config from_file(const std::string& path);
    static Config from_text(std::string_view text);
    // argv[1..]: `--key=value`, `key=value`, or `--flag` (value "1"). Anything else throws std::invalid_argument.
    static Config from_args(int argc, char** argv);

    // Missing key returns the default. A present but malformed number throws std::invalid_argument.
    [[nodiscard]] std::int64_t i64(std::string_view k, std::int64_t def) const;
    [[nodiscard]] double f64(std::string_view k, double def) const;
    [[nodiscard]] std::string str(std::string_view k, std::string def) const;
    [[nodiscard]] bool has(std::string_view k) const;
    void set(std::string k, std::string v);
    [[nodiscard]] std::vector<std::string> keys() const;  // sorted
    [[nodiscard]] std::string dump() const;               // "k=v\n" lines, sorted by key

  private:
    std::map<std::string, std::string, std::less<>> kv_;
};

}  // namespace meridian::core
