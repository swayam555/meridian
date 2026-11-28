// Explicit name -> factory registry (no static-initialiser magic).
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace meridian::core {

template <class Base, class Cfg>
class Registry {
  public:
    using Factory = std::function<std::unique_ptr<Base>(const Cfg&)>;

    // Throws std::invalid_argument on a duplicate name.
    void add(std::string name, Factory f) {
        if (!f) throw std::invalid_argument("Registry: empty factory for '" + name + "'");
        const auto [it, ok] = map_.emplace(std::move(name), std::move(f));
        if (!ok) throw std::invalid_argument("Registry: duplicate name '" + it->first + "'");
    }
    // Throws std::invalid_argument on an unknown name.
    [[nodiscard]] std::unique_ptr<Base> create(std::string_view name, const Cfg& cfg) const {
        const auto it = map_.find(name);
        if (it == map_.end()) throw std::invalid_argument("Registry: unknown name '" + std::string(name) + "'");
        return it->second(cfg);
    }
    [[nodiscard]] bool has(std::string_view name) const { return map_.find(name) != map_.end(); }
    [[nodiscard]] std::vector<std::string> names() const {  // sorted
        std::vector<std::string> v;
        v.reserve(map_.size());
        for (const auto& kv : map_) v.push_back(kv.first);
        return v;
    }

  private:
    std::map<std::string, Factory, std::less<>> map_;
};

}  // namespace meridian::core
