#include "meridian/core/config.hpp"

#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace meridian::core {
namespace {

std::string trim(std::string_view s) {
    const char* ws = " \t\r\n";
    const std::size_t a = s.find_first_not_of(ws);
    if (a == std::string_view::npos) return {};
    const std::size_t b = s.find_last_not_of(ws);
    return std::string(s.substr(a, b - a + 1));
}

}  // namespace

Config Config::from_text(std::string_view text) {
    Config c;
    std::size_t pos = 0, lineno = 0;
    while (pos <= text.size()) {
        std::size_t e = text.find('\n', pos);
        if (e == std::string_view::npos) e = text.size();
        const std::string line = trim(text.substr(pos, e - pos));
        pos = e + 1;
        ++lineno;
        if (line.empty() || line[0] == '#') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
            throw std::invalid_argument("Config: line " + std::to_string(lineno) + " has no '=': " + line);
        std::string k = trim(std::string_view(line).substr(0, eq));
        if (k.empty()) throw std::invalid_argument("Config: line " + std::to_string(lineno) + " has an empty key");
        c.kv_[std::move(k)] = trim(std::string_view(line).substr(eq + 1));
    }
    return c;
}

Config Config::from_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::invalid_argument("Config: cannot read '" + path + "'");
    std::ostringstream ss;
    ss << in.rdbuf();
    return from_text(ss.str());
}

Config Config::from_args(int argc, char** argv) {
    Config c;
    for (int i = 1; i < argc; ++i) {
        std::string_view a = argv[i];
        if (a.substr(0, 2) == "--") a.remove_prefix(2);
        const std::size_t eq = a.find('=');
        if (eq == std::string_view::npos) {
            if (a.empty() || std::string_view(argv[i]).substr(0, 2) != "--")
                throw std::invalid_argument("Config: bad argument '" + std::string(argv[i]) + "'");
            c.kv_[std::string(a)] = "1";
            continue;
        }
        if (eq == 0) throw std::invalid_argument("Config: empty key in '" + std::string(argv[i]) + "'");
        c.kv_[trim(a.substr(0, eq))] = trim(a.substr(eq + 1));
    }
    return c;
}

std::int64_t Config::i64(std::string_view k, std::int64_t def) const {
    const auto it = kv_.find(k);
    if (it == kv_.end()) return def;
    const std::string& s = it->second;
    std::int64_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size())
        throw std::invalid_argument("Config: '" + std::string(k) + "' is not an integer: '" + s + "'");
    return v;
}

double Config::f64(std::string_view k, double def) const {
    const auto it = kv_.find(k);
    if (it == kv_.end()) return def;
    const std::string& s = it->second;
    char* end = nullptr;
    errno = 0;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || end != s.c_str() + s.size() || errno == ERANGE)
        throw std::invalid_argument("Config: '" + std::string(k) + "' is not a number: '" + s + "'");
    return v;
}

std::string Config::str(std::string_view k, std::string def) const {
    const auto it = kv_.find(k);
    return it == kv_.end() ? std::move(def) : it->second;
}

bool Config::has(std::string_view k) const { return kv_.find(k) != kv_.end(); }

void Config::set(std::string k, std::string v) { kv_[std::move(k)] = std::move(v); }

std::vector<std::string> Config::keys() const {
    std::vector<std::string> v;
    v.reserve(kv_.size());
    for (const auto& kv : kv_) v.push_back(kv.first);
    return v;
}

std::string Config::dump() const {
    std::string out;
    for (const auto& kv : kv_) {
        out += kv.first;
        out += '=';
        out += kv.second;
        out += '\n';
    }
    return out;
}

}  // namespace meridian::core
