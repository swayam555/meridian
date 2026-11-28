// "--key value" and "--key=value" parsing for the gateway CLIs; a key without a value is a flag.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <string>

namespace meridian::gateway::cli {

class Args {
  public:
    Args(int argc, char** argv, std::initializer_list<const char*> allowed, const char* usage) {
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a.rfind("--", 0) != 0) fail(usage, a);
            a.erase(0, 2);
            std::string value = "1";
            if (const auto eq = a.find('='); eq != std::string::npos) value = a.substr(eq + 1), a.resize(eq);
            else if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) value = argv[++i];
            bool known = false;
            for (const char* k : allowed) known |= a == k;
            if (!known) fail(usage, a);
            kv_[a] = value;
        }
    }
    bool has(const std::string& k) const { return kv_.contains(k); }
    std::string str(const std::string& k, const std::string& def) const { return has(k) ? kv_.at(k) : def; }
    std::int64_t num(const std::string& k, std::int64_t def) const {
        if (!has(k)) return def;
        char* end = nullptr;
        const std::string& s = kv_.at(k);
        const long long v = std::strtoll(s.c_str(), &end, 10);
        if (s.empty() || *end != '\0' || v < 0) fail("expected a non-negative number for", k);
        return v;
    }

  private:
    [[noreturn]] static void fail(const char* usage, const std::string& what) {
        std::fprintf(stderr, "bad argument '%s'\n%s\n", what.c_str(), usage);
        std::exit(2);
    }
    std::map<std::string, std::string> kv_;
};

}  // namespace meridian::gateway::cli
