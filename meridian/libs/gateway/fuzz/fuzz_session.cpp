// mer_fuzz_session --iters N --seed S [--corpus DIR]. Without --corpus the checked-in seed corpus is used.
#include "fuzz_target.hpp"

int main(int argc, char** argv) {
    return gwfuzz::run_main(argc, argv, GATEWAY_CORPUS_DIR "/session", gwfuzz::session_target);
}
