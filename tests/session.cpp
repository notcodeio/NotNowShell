// Logon entry point (ShellarchySession.exe) and the sign-in programs of the standalone shell. Nothing here touches the real
// sign-in: the Run/RunOnce keys are a throw-away HKCU key, LOCALAPPDATA is a private folder, the fake "core" is a copy of
// whoami.exe (fails at once) and Explorer, which is running, is never started a second time.
//   session-tests.exe <folder with ShellarchySession.exe>
#include "suite_lock.hpp"
#include "../src/startup_apps.hpp"
#include <iostream>
static int count = 0;
static void check(bool ok, const char* name) {
    ++count;
    if (!ok) {
        std::cout << "FAIL " << name << std::endl;
        ExitProcess(1);
    }
}
static bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::string text(const std::wstring& path) {
    std::string result;
    if (auto file = _wfopen(path.c_str(), L"rb")) {
        char buffer[4096];
        size_t n;
        while ((n = fread(buffer, 1, sizeof buffer, file)) > 0) result.append(buffer, n);
        fclose(file);
    }
    return result;
}
static bool has(const std::string& where, const char* what, size_t from = 0) { return where.find(what, from) != std::string::npos; }
static void setValue(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY handle;
    RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr);
    RegSetValueExW(handle, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * 2));
    RegCloseKey(handle);
}
static void runSession(const std::wstring& exe) {
    auto line = L"\"" + exe + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process), "session starts");
    check(WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0, "session ends");
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
}
int wmain(int argc, wchar_t** argv) {
    SuiteLock lock;
    if (argc < 2) return 2;
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    auto base = std::wstring(temp) + L"session-test-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(base.c_str(), nullptr);
    // ---- sign-in programs
    std::wstring key = L"Software\\Shellarchy.Tests\\Session";
    RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    auto marker = [&](const wchar_t* n) { return L"cmd /c echo x> \"" + base + L"\\" + n + L".txt\""; };
    setValue(key + L"\\Run", L"a", marker(L"a"));
    setValue(key + L"\\Run", L"b", marker(L"b"));
    setValue(key + L"\\Run", L"Shellarchy", marker(L"own"));
    setValue(key + L"\\RunOnce", L"o", marker(L"o"));
    {
        HKEY handle;
        RegCreateKeyExW(HKEY_CURRENT_USER, (key + L"\\Explorer\\StartupApproved\\Run").c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr);
        BYTE disabled[12] = {3};
        RegSetValueExW(handle, L"b", 0, REG_BINARY, disabled, sizeof disabled);
        RegCloseKey(handle);
    }
    check(startupapps::approved({}) && startupapps::approved({2, 0}) && !startupapps::approved({3, 0}) && !startupapps::approved({7}), "approved bit");
    check(startupapps::runAll(L"Shellarchy", key.c_str(), false) == 2, "two programs started");
    for (int i = 0; i < 50 && !(exists(base + L"\\a.txt") && exists(base + L"\\o.txt")); ++i) Sleep(100);
    check(exists(base + L"\\a.txt") && exists(base + L"\\o.txt"), "Run and RunOnce entries ran");
    check(!exists(base + L"\\b.txt") && !exists(base + L"\\own.txt"), "disabled and own entries skipped");
    check(startupapps::values(HKEY_CURRENT_USER, (key + L"\\RunOnce").c_str()).empty(), "RunOnce value removed");
    RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    // ---- logon safety net
    if (!FindWindowW(L"Shell_TrayWnd", nullptr)) {
        std::cout << "no running taskbar: the safety-net checks would start Explorer, skipped\n";
    } else {
        auto root = base + L"\\root", local = base + L"\\local";
        CreateDirectoryW(root.c_str(), nullptr);
        CreateDirectoryW(local.c_str(), nullptr);
        SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
        auto session = root + L"\\ShellarchySession.exe", logFile = root + L"\\session-start.log";
        check(CopyFileW((std::wstring(argv[1]) + L"\\ShellarchySession.exe").c_str(), session.c_str(), FALSE), "copy session");
        std::wstring state = local + L"\\Shellarchy";
        runSession(session); // no core in the folder
        check(has(text(logFile), "explorerInstead"), "missing core goes to Explorer");
        check(!exists(state + L"\\session-failures.txt"), "missing core is not a counted failure");
        wchar_t windows[MAX_PATH];
        GetWindowsDirectoryW(windows, MAX_PATH);
        CopyFileW((std::wstring(windows) + L"\\System32\\whoami.exe").c_str(), (root + L"\\Shellarchy.exe").c_str(), FALSE);
        for (int i = 0; i < 3; ++i) runSession(session);
        check(text(state + L"\\session-failures.txt").size() >= 3 * 2, "three failures counted");
        check(!exists(state + L"\\session-tripped.txt"), "not tripped yet");
        runSession(session);
        check(exists(state + L"\\session-tripped.txt"), "fourth start trips the breaker");
        check(has(text(logFile), "tripped="), "tripped is logged");
        auto before = text(logFile).size();
        runSession(session);
        check(!has(text(logFile), "corePID", before), "tripped session starts no core");
    }
    std::wstring cleanup = base;
    cleanup.push_back(L'\0');
    SHFILEOPSTRUCTW remove{};
    remove.wFunc = FO_DELETE;
    remove.pFrom = cleanup.c_str();
    remove.fFlags = FOF_NO_UI;
    SHFileOperationW(&remove);
    std::cout << count << " checks passed\n";
    return 0;
}
