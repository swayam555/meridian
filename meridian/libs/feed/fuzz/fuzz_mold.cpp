// mer_fuzz_mold --iters N --seed S [--corpus DIR]
#include "fuzz_target.hpp"

int main(int argc, char** argv) {
    return feedfuzz::run_main(argc, argv, std::string(FEED_CORPUS_DIR) + "/mold", feedfuzz::mold_target);
}
