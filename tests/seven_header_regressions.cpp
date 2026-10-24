#include "archive_tests.hpp"
#include <cstdio>

// Run with libc++ extensive hardening: the pre-fix one-byte header traps at
// vector::operator[] instead of silently reading allocator padding.
int main() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    std::vector<uint8_t> bytes(32, 0);
    const uint8_t signature[] = {'7', 'z', 0xbc, 0xaf, 0x27, 0x1c};
    memcpy(bytes.data(), signature, sizeof(signature));
    bytes[20] = 1; // one-byte NextHeader at offset 32
    bytes.push_back(1); // Header marker, but no following property
    std::vector<archive::Item> items;
    bool refused = !archive::listSevenZip(archive_test::sourceOf(bytes), items) && items.empty();
    printf("%d/1 truncated 7z header checks passed\n", refused ? 1 : 0);
    return refused ? 0 : 1;
}
