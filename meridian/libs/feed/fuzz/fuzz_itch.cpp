// mer_fuzz_itch --iters N --seed S [--corpus DIR]
#include "fuzz_target.hpp"

int main(int argc, char** argv) {
    return feedfuzz::run_main(argc, argv, std::string(FEED_CORPUS_DIR) + "/itch", feedfuzz::itch_target);
}
