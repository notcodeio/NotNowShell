#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
static bool lowSpace = false;
static BOOL WINAPI fixtureSpace(LPCWSTR path, PULARGE_INTEGER freeBytes, PULARGE_INTEGER total, PULARGE_INTEGER freeTotal) {
    if (lowSpace) { if (freeBytes) freeBytes->QuadPart = 1; return TRUE; }
    return GetDiskFreeSpaceExW(path, freeBytes, total, freeTotal);
}
#define GetDiskFreeSpaceExW fixtureSpace
#include "../src/actions_tar.hpp"
#undef GetDiskFreeSpaceExW
#include "archive_tests.hpp"
#include "batch2_deadline.hpp"
static bool writeBytes(const std::wstring& path, const std::vector<uint8_t>& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(file, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr) && wrote == bytes.size();
    CloseHandle(file);
    return ok;
}
static bool sameBytes(const std::wstring& path, const std::vector<uint8_t>& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    std::vector<uint8_t> actual(bytes.size() + 1);
    DWORD got = 0;
    bool ok = ReadFile(file, actual.data(), (DWORD)actual.size(), &got, nullptr);
    CloseHandle(file);
    actual.resize(got);
    return ok && actual == bytes;
}
int wmain(int argc, wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc == 1) {
        bool all = true;
        for (auto mode : {L"deep", L"normal"
#ifdef SHELLARCHY_TAR_BUDGETS
                         , L"count", L"time", L"depth", L"names", L"bytes", L"disk"
#endif
                         }) {
            auto result = batch2Child(mode);
            printf("TAR %ls: exited=%d code=%lu elapsed=%llu ms peak=%zu bytes\n", mode,
                   result.exited, result.code, result.elapsed, result.peakBytes);
            all = all && result.exited && result.code == 0 && result.peakBytes <= (256u << 20);
        }
        return all ? 0 : 1;
    }
    wchar_t temp[MAX_PATH]{}, root[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    GetTempFileNameW(temp, L"ST2", 0, root);
    DeleteFileW(root);
    if (!CreateDirectoryW(root, nullptr)) return 2;
    // Only this newly created absolute child of TEMP may be recursively removed.
    wchar_t resolved[MAX_PATH * 2]{};
    GetFullPathNameW(root, MAX_PATH * 2, resolved, nullptr);
    if (_wcsnicmp(resolved, temp, wcslen(temp)) || wcslen(resolved) <= wcslen(temp) ||
        (GetFileAttributesW(resolved) & FILE_ATTRIBUTE_REPARSE_POINT)) return 2;
    std::wstring base = resolved, source = base + L"\\input.tar", output = base + L"\\out";
    CreateDirectoryW(output.c_str(), nullptr);
    bool deep = !wcscmp(argv[1], L"deep"), normal = !wcscmp(argv[1], L"normal");
    std::vector<uint8_t> bytes;
    std::string prefix;
    if (deep) for (int i = 0; i < 70; ++i) prefix += "d/";
    if (!wcscmp(argv[1], L"depth")) prefix = "a/b";
    archive_test::tarHeader(bytes, "one.txt", 1, '0', prefix);
    archive_test::tarData(bytes, "1");
    archive_test::tarHeader(bytes, "two.txt", 1, '0');
    archive_test::tarData(bytes, "2");
    bytes.resize(bytes.size() + 1024, 0);
    if (!writeBytes(source, bytes)) return 2;
    std::atomic<bool> cancel{false};
#ifdef SHELLARCHY_TAR_BUDGETS
    actionstar::Limits limits;
    if (!wcscmp(argv[1], L"count")) limits.entries = 1;
    if (!wcscmp(argv[1], L"time")) limits.timeoutMs = 1;
    if (!wcscmp(argv[1], L"depth")) limits.depth = 1;
    if (!wcscmp(argv[1], L"names")) limits.nameBytes = 2;
    if (!wcscmp(argv[1], L"bytes")) limits.bytes = 1;
    if (!wcscmp(argv[1], L"disk")) lowSpace = true;
    auto result = actionstar::extract(source, cancel, output, limits);
#else
    auto result = actionstar::extract(source, cancel, output);
#endif
    bool accepted = normal ? result.ok : !result.ok;
    if (!accepted) printf("FAIL %ls archive does not obey extraction limits\n", argv[1]);
    bool intact = sameBytes(source, bytes);
    if (!intact) printf("FAIL original archive was modified\n");
    bool clean = true;
    if (!normal) {
        WIN32_FIND_DATAW f{};
        HANDLE find = FindFirstFileW((output + L"\\*").c_str(), &f);
        if (find != INVALID_HANDLE_VALUE) {
            do { if (wcscmp(f.cFileName, L".") && wcscmp(f.cFileName, L"..")) clean = false; } while (FindNextFileW(find, &f));
            FindClose(find);
        }
    }
    if (!clean) printf("FAIL refused archive left output behind\n");
    actionstar::removeTree(base);
    printf("%d/3 TAR %ls checks passed\n", (int)accepted + (int)intact + (int)clean, argv[1]);
    return accepted && intact && clean ? 0 : 1;
}
