// Helpers shared by the demo acts.
#include "demo_acts.hpp"

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <thread>

namespace meridian::demo {

std::string out_path(const Ctx& c, const std::string& name) {
    std::filesystem::create_directories(c.out);
    return c.out + "/" + name;
}

std::string machine_tag() {
    std::string model = "unknown cpu";
    std::ifstream f("/proc/cpuinfo");
    for (std::string line; std::getline(f, line);) {
        if (line.rfind("model name", 0) != 0) continue;
        const auto at = line.find(':');
        if (at != std::string::npos && at + 2 <= line.size()) model = line.substr(at + 2);
        break;
    }
    for (char& ch : model)
        if (ch == ',') ch = ' ';
    char date[16] = "";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* tm = std::localtime(&now)) std::strftime(date, sizeof date, "%Y-%m-%d", tm);
    return model + "; " + std::to_string(std::thread::hardware_concurrency()) + " hardware threads; " + date;
}

void banner(const char* title) {
    std::printf("\n=== %s ===\n", title);
    std::fflush(stdout);
}

}  // namespace meridian::demo
