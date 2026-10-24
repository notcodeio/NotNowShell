#include "config_regression_tests.hpp"
#include "codex_regression_tests.hpp"
#include <cstdio>

int main(int argc, char** argv) {
    int checks = 0, failures = 0;
    auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) { ++failures; printf("FAIL: %s\n", message); }
    };
    if (argc > 1 && !strcmp(argv[1], "archive")) runArchiveTests(check);
    else runCodexConfigRegressions(check);
    runCodexArchiveRegressions(check);
    printf("%d/%d regression checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
