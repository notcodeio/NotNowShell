#include "config_regression_tests.hpp"
#include <cstdio>

int main() {
    int checks = 0, failures = 0;
    auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) { ++failures; printf("FAIL: %s\n", message); }
    };
    runCodexConfigRegressions(check);
    printf("%d/%d regression checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
