// mer_fuzz_codec --iters N --seed S [--corpus DIR]. Without --corpus the checked-in seed corpus is used.
#include <cstring>
#include <string>
#include <vector>

#include "fuzz_target.hpp"

int main(int argc, char** argv) {
    std::vector<char*> args(argv, argv + argc);
    bool has_corpus = false;
    for (int i = 1; i < argc; ++i) has_corpus |= std::strcmp(argv[i], "--corpus") == 0 || std::strcmp(argv[i], "--replay") == 0;
    std::string flag = "--corpus", dir = EXCHANGE_CORPUS_DIR;
    if (!has_corpus) {
        args.push_back(flag.data());
        args.push_back(dir.data());
    }
    return meridian::core::fuzz_main(static_cast<int>(args.size()), args.data(), exfuzz::target);
}
