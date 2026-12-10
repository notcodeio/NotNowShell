// Standalone checks for the IPC command language. No Win32.
#include "ipc_tests.hpp"
#include <cstdlib>
#include <iostream>

int main() {
    int checks = 0;
    auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) {
            std::cerr << "FAIL: " << message << '\n';
            std::exit(1);
        }
    };
    runIpcTests(check);
    std::cout << checks << " ipc checks passed\n";
    return 0;
}
