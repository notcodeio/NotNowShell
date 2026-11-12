#pragma once
// Unit checks for diagnostics.hpp: the user name is cut out of paths (text and binary), the conflict names, and a whole report built
// in a temporary folder (needs Windows' tar.exe, it is skipped without it).
#include "../src/diagnostics.hpp"
#include <fstream>

template <class Check> void runDiagnosticsTests(Check check) {
    namespace fs = std::filesystem;
    auto scrub = [](const wchar_t* text, std::vector<std::wstring> names = {}) { return diag::scrubPaths(text, names); };
    check(scrub(L"C:\\Users\\creon\\AppData\\Local\\NotNow\\crashes\\a.dmp") == L"C:\\Users\\<user>\\AppData\\Local\\NotNow\\crashes\\a.dmp",
          "diagnostics: the name after Users is cut out of a Windows path");
    check(scrub(L"file:///c:/users/Creon/Pictures/one.jpg and D:/USERS/creon/x") == L"file:///c:/users/<user>/Pictures/one.jpg and D:/USERS/<user>/x",
          "diagnostics: slashes and letter case do not matter");
    check(scrub(L"{\"path\":\"C:\\\\Users\\\\creon\\\\notnow.ini\"}") == L"{\"path\":\"C:\\\\Users\\\\<user>\\\\notnow.ini\"}",
          "diagnostics: doubled slashes (JSON) are handled, the quote ends the name");
    check(scrub(L"C:\\Users\\CREONI~1\\x") == L"C:\\Users\\<user>\\x", "diagnostics: a short 8.3 name is cut out too");
    check(scrub(L"C:\\Users\\Public\\Desktop and C:\\Users\\Default\\NTUSER.DAT") == L"C:\\Users\\Public\\Desktop and C:\\Users\\Default\\NTUSER.DAT",
          "diagnostics: Public and Default are not people");
    check(scrub(L"started C:\\Users\\Ann Lee\\a.exe (pid 4)", {L"Ann Lee"}) == L"started C:\\Users\\<user>\\a.exe (pid 4)",
          "diagnostics: a known name with a space is cut out whole");
    check(scrub(L"D:\\Backup\\creon\\notes and \\\\PC\\creon\\share, creon says hi", {L"creon"}) == L"D:\\Backup\\<user>\\notes and \\\\PC\\<user>\\share, creon says hi",
          "diagnostics: the known name is cut out as a path segment anywhere, not as a word in a sentence");
    check(scrub(L"no paths here, Users are people, C:\\Program Files\\NotNow\\NotNow.exe") == L"no paths here, Users are people, C:\\Program Files\\NotNow\\NotNow.exe" &&
              scrub(L"") == L"" && scrub(L"C:\\Users\\") == L"C:\\Users\\" && scrub(L"C:\\Users\\<user>\\x") == L"C:\\Users\\<user>\\x",
          "diagnostics: text without a user path stays as it is (also the edge cases)");

    // binary files: the name is overwritten letter for letter, as ASCII and as UTF-16
    std::string dump = std::string("MDMP\0\1", 6) + "C:\\Users\\creon\\x.exe";
    for (wchar_t c : std::wstring(L"C:\\Users\\creon\\y.dll")) { dump += (char)(c & 255); dump += (char)(c >> 8); }
    dump += std::string("ab\0cd", 5);
    auto before = dump.size();
    int changed = diag::maskNamesInBytes(dump, {L"creon"});
    check(changed == 2 && dump.size() == before && dump.find("creon") == std::string::npos && dump.find("Users\\xxxxx\\x.exe") != std::string::npos &&
              dump.rfind("MDMP", 0) == 0 && dump.find("c\0r\0e\0o\0n\0", 0, 10) == std::string::npos,
          "diagnostics: a crash dump keeps its size while the name is overwritten (ASCII and UTF-16)");
    std::string shortName = "..\\Users\\al\\ and al in a word: tall";
    check(diag::maskNamesInBytes(shortName, {L"al"}) == 1 && shortName.find("tall") != std::string::npos, "diagnostics: a two-letter name is touched only right after Users\\");

    // who may fight with NotNow
    auto names = diag::conflictNames({L"explorer.exe", L"powertoys.exe", L"powertoys.fancyzones.exe", L"komorebi.exe", L"powertoys.exe"},
                                     {L"C:\\Windows\\System32\\kernel32.dll", L"C:\\Program Files\\StartAllBack\\StartAllBackX64.dll", L"C:\\Windows\\ep_taskbar.5.dll",
                                      L"C:\\Windows\\dxgi.dll"},
                                     L"C:\\Windows");
    check(names == std::vector<std::wstring>({L"PowerToys", L"FancyZones (PowerToys)", L"komorebi", L"StartAllBack", L"ExplorerPatcher"}),
          "diagnostics: PowerToys, FancyZones, other layout programs, StartAllBack and ExplorerPatcher are named once each");
    check(diag::conflictNames({L"explorer.exe", L"chrome.exe"}, {L"C:\\Windows\\System32\\dxgi.dll", L"C:\\Windows\\System32\\kernel32.dll"}, L"C:\\Windows").empty(),
          "diagnostics: a normal system names nothing (the real dxgi.dll lives in System32)");

    // the whole report, in a temporary folder, with another user name than the real one
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    if (GetFileAttributesW((std::wstring(system) + L"\\tar.exe").c_str()) == INVALID_FILE_ATTRIBUTES) return;
    wchar_t oldName[256]{}, oldProfile[512]{};
    bool hadName = GetEnvironmentVariableW(L"USERNAME", oldName, 256) != 0, hadProfile = GetEnvironmentVariableW(L"USERPROFILE", oldProfile, 512) != 0;
    SetEnvironmentVariableW(L"USERNAME", L"zeta-tester");
    SetEnvironmentVariableW(L"USERPROFILE", L"C:\\Users\\zeta-tester");
    auto root = fs::temp_directory_path() / (L"notnow-diagnostics-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root / L"install", error);
    fs::create_directories(root / L"crashes", error);
    fs::create_directories(root / L"out", error);
    auto write = [](const fs::path& file, const std::string& bytes) {
        std::ofstream out(file, std::ios::binary);
        out.write(bytes.data(), (std::streamsize)bytes.size());
    };
    std::string ini = "\xFF\xFE";
    for (wchar_t c : std::wstring(L"[wallpapers]\r\ndefault=C:\\Users\\zeta-tester\\Pictures\\a.jpg\r\n")) { ini += (char)(c & 255); ini += (char)(c >> 8); }
    auto config = (root / L"notnow.ini").wstring();
    write(config, ini);
    write(config + L".log", "1 start C:\\Users\\zeta-tester\\AppData\\Roaming\\NotNow\\notnow.ini\n");
    write(root / L"install" / L"session-start.log", "entry C:\\Users\\Zeta-Tester\\x\n");
    write(root / L"crashes" / L"NotNow-1.dmp", std::string("MDMP\0", 5) + "C:\\Users\\zeta-tester\\a");
    write(config + L".history.ini", "launcher history that must never travel");
    auto result = diag::buildReport(config, (root / L"install").wstring(), (root / L"out").wstring(), (root / L"crashes").wstring());
    check(result.ok && GetFileAttributesW(result.path.c_str()) != INVALID_FILE_ATTRIBUTES, "diagnostics: the report is one zip in the chosen folder");
    if (result.ok) {
        auto unpacked = root / L"unpacked";
        fs::create_directories(unpacked, error);
        std::wstring command = L"\"" + std::wstring(system) + L"\\tar.exe\" -x -f \"" + result.path + L"\" -C \"" + unpacked.wstring() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        DWORD code = 1;
        if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
            WaitForSingleObject(process.hProcess, 60000);
            GetExitCodeProcess(process.hProcess, &code);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
        bool clean = code == 0, complete = true;
        for (auto name : {L"diagnostics.txt", L"notnow.ini", L"notnow.log", L"session-start.log", L"NotNow-1.dmp"}) {
            std::ifstream in(unpacked / name, std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            complete = complete && !bytes.empty();
            std::string wide;
            for (char c : std::string("zeta-tester")) { wide += c; wide += '\0'; }
            auto lower = bytes;
            for (auto& c : lower) c = (char)tolower((unsigned char)c);
            clean = clean && lower.find("zeta-tester") == std::string::npos && bytes.find(wide) == std::string::npos;
        }
        check(complete && clean, "diagnostics: logs, ini, page text and dump are in the zip and none of them holds the user name");
        check(!fs::exists(unpacked / L"notnow.ini.history.ini") && !fs::exists(unpacked / L"notnow.ini.clipboard"), "diagnostics: launcher, clipboard and notification histories are not packed");
    }
    fs::remove_all(root, error);
    SetEnvironmentVariableW(L"USERNAME", hadName ? oldName : nullptr);
    SetEnvironmentVariableW(L"USERPROFILE", hadProfile ? oldProfile : nullptr);
}
