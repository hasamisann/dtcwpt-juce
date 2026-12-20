#include "util/TestRunnerMain.h"

int main(int argc, char* argv[]) {
    dtcwpt_test::TestRunnerOptions options;
    options.passesAreLogged = false;
    options.categoryFilter = "Benchmark";
    options.matchNameBySubstring = true;
    return dtcwpt_test::runRegisteredUnitTests(argc, argv, options);
}
