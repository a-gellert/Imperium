// simulator — batch campaign runner. The P0-P9 campaign loop arrives with stage 4
// (small campaign). Stage 1-2 ships the tactical reference scenario via battle_lab.

#include <cstdio>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf(
                "simulator [--scenario <id>] [--seed N] [--runs N] [--turns N]\n"
                "Batch campaign runner (architecture §12). Campaign scenarios are not\n"
                "implemented in the stage 1-2 foundation; use battle_lab for the\n"
                "reference tactical battle (Two Fords).\n");
            return 0;
        }
    }
    std::fprintf(stderr,
                 "simulator: campaign loop is not implemented in this stage; "
                 "run battle_lab --case two_fords instead (see docs/IMPLEMENTATION_STATUS.md)\n");
    return 2;
}
