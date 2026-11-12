#pragma once
// Diagnostics (settings > More > Diagnostics, 12.11.2026). Testers get the build on very different hardware; without a plain
// report their findings are useless. This file holds everything the page needs and nothing that draws:
//   * collect(): NotNow version, Windows version and build, the monitors (resolution, scale, refresh rate, which is the main one)
//     and the names of programs that may fight with NotNow (PowerToys / FancyZones, other window-layout programs, StartAllBack,
//     ExplorerPatcher...). Names only, nothing is closed or changed.
//   * buildReport(): ONE zip on the desktop: the logs (<ini>.log and .log.1, session-start.log beside the program), the newest crash
//     dumps, the text of the page and a copy of the INI. The user name is removed from paths inside every copy. The launcher, clipboard
//     and notification histories are never read. The zip is made by Windows' own tar.exe (bsdtar, in System32 since Windows 10
//     1803): no new library.
//   * scrubPaths(): the cleaning rule, a pure function (unit test in tests/diagnostics_tests.hpp).
// Slow calls (process list, Explorer's module list, the zip) run on a thread of their own (gatherAsync / reportAsync); the page
// polls the result with a timer.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "crash_handler.hpp"
#include "strings.hpp"
#include "version.hpp"
#include "windows_version.hpp"

namespace diag {
// ---------------------------------------------------------------- cleaning
inline std::wstring lowered(std::wstring text) {
    for (auto& character : text) character = (wchar_t)towlower(character);
    return text;
}
inline bool isSeparator(wchar_t c) { return c == L'\\' || c == L'/'; }
// What ends a path segment that is not a known name (a space ends it too: a path in a log line is followed by more words).
inline bool endsSegment(wchar_t c) { return isSeparator(c) || iswspace(c) || wcschr(L"\"'<>|*?:,;()[]", c) != nullptr; }
inline bool systemFolder(const std::wstring& segment) {
    auto low = lowered(segment);
    return low == L"public" || low == L"default" || low == L"default user" || low == L"all users";
}
// Replaces the user name inside paths with "<user>": the segment after "\Users\" (any name, "Public"/"Default" stay) and every other
// segment equal to one of `names` (the account name and the profile folder name), whatever the slash and the case. JSON-style
// doubled slashes (C:\\Users\\name) and 8.3 names (CREONI~1) are handled the same way.
inline std::wstring scrubPaths(const std::wstring& text, const std::vector<std::wstring>& names = {}) {
    const std::wstring mask = L"<user>";
    auto low = lowered(text);
    std::vector<std::wstring> known;
    for (auto& name : names)
        if (name.size() >= 2) known.push_back(lowered(name));
    auto knownAt = [&](size_t at) -> size_t { // length of a known name that stands at `at` as a whole segment, else 0
        for (auto& name : known)
            if (low.compare(at, name.size(), name) == 0 && (at + name.size() == text.size() || endsSegment(text[at + name.size()]))) return name.size();
        return 0;
    };
    std::wstring out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        bool afterSeparator = i > 0 && isSeparator(text[i - 1]);
        if (afterSeparator && low.compare(i, 5, L"users") == 0 && i + 5 < text.size() && isSeparator(text[i + 5])) {
            size_t j = i + 5;
            while (j < text.size() && isSeparator(text[j])) ++j;
            size_t k = j + knownAt(j);
            if (k == j)
                while (k < text.size() && !endsSegment(text[k])) ++k;
            if (k > j && !systemFolder(text.substr(j, k - j))) {
                out.append(text, i, j - i);
                out += mask;
                i = k;
                continue;
            }
            out.append(text, i, j - i);
            i = j;
            continue;
        }
        if (afterSeparator)
            if (auto length = knownAt(i)) {
                out += mask;
                i += length;
                continue;
            }
        out += text[i++];
    }
    return out;
}
// The names to cut out: the account name and the name of the profile folder (they differ when the account was renamed).
inline std::vector<std::wstring> userNames() {
    std::vector<std::wstring> names;
    wchar_t buffer[512]{};
    if (GetEnvironmentVariableW(L"USERNAME", buffer, 512) && buffer[0]) names.push_back(buffer);
    buffer[0] = 0;
    if (GetEnvironmentVariableW(L"USERPROFILE", buffer, 512) && buffer[0]) {
        std::wstring profile = buffer;
        while (!profile.empty() && isSeparator(profile.back())) profile.pop_back();
        auto name = profile.substr(profile.find_last_of(L"\\/") + 1);
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
    return names;
}
// Binary files (crash dumps) cannot be rewritten, but a name inside them can be overwritten letter for letter ("x" in the same
// length), as ASCII/UTF-8 and as UTF-16. A short name is touched only right after "Users\" (so it cannot hit unrelated bytes).
// Returns how many places were changed.
inline int maskNamesInBytes(std::string& bytes, const std::vector<std::wstring>& names) {
    int changed = 0;
    auto convert = [](const std::wstring& name, UINT page) {
        int length = WideCharToMultiByte(page, 0, name.c_str(), (int)name.size(), nullptr, 0, nullptr, nullptr);
        std::string narrow((size_t)std::max(length, 0), '\0');
        if (length > 0) WideCharToMultiByte(page, 0, name.c_str(), (int)name.size(), narrow.data(), length, nullptr, nullptr);
        return narrow;
    };
    auto fold = [](unsigned char c) { return (unsigned char)(c < 128 ? tolower(c) : c); };
    for (auto& name : names) {
        if (name.size() < 2) continue;
        std::vector<std::string> patterns;
        for (auto page : {(UINT)CP_UTF8, (UINT)CP_ACP}) {
            auto narrow = convert(name, page);
            if (!narrow.empty() && std::find(patterns.begin(), patterns.end(), narrow) == patterns.end()) patterns.push_back(narrow);
        }
        {   // the UTF-16 form, as bytes
            std::string wide;
            for (auto c : name) { wide += (char)(c & 0xFF); wide += (char)((c >> 8) & 0xFF); }
            patterns.push_back(wide);
        }
        for (size_t p = 0; p < patterns.size(); ++p) {
            auto& pattern = patterns[p];
            bool wide = p + 1 == patterns.size();
            size_t unit = wide ? 2 : 1, prefixBytes = 6 * unit;
            for (size_t at = 0; at + pattern.size() <= bytes.size(); ++at) {
                if (fold((unsigned char)bytes[at]) != fold((unsigned char)pattern[0])) continue;
                bool same = true;
                for (size_t n = 1; n < pattern.size() && same; ++n) same = fold((unsigned char)bytes[at + n]) == fold((unsigned char)pattern[n]);
                if (!same) continue;
                bool afterUsers = false;
                if (at >= prefixBytes) {
                    static const char users[] = "users";
                    afterUsers = isSeparator((wchar_t)(unsigned char)bytes[at - unit]) && (!wide || bytes[at - 1] == 0);
                    for (size_t n = 0; n < 5 && afterUsers; ++n) afterUsers = fold((unsigned char)bytes[at - prefixBytes + n * unit]) == (unsigned char)users[n];
                }
                if (!afterUsers && name.size() < 4) continue;
                for (size_t n = 0; n < pattern.size(); n += unit) {
                    bytes[at + n] = 'x';
                    if (wide) bytes[at + n + 1] = 0;
                }
                ++changed;
                at += pattern.size() - 1;
            }
        }
    }
    return changed;
}

// ---------------------------------------------------------------- reading what is installed
struct Row {
    std::wstring id, label, value;
};
inline std::wstring windowsText() {
    auto build = winversion::build();
    auto text = std::wstring(build >= 22000 ? L"Windows 11" : L"Windows 10");
    wchar_t version[32]{};
    DWORD size = sizeof(version) - sizeof(wchar_t), revision = 0, revisionSize = sizeof(revision);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion", RRF_RT_REG_SZ, nullptr, version, &size) == ERROR_SUCCESS && version[0])
        text += std::wstring(L" ") + version;
    text += tr::pick(L", build ", L", сборка ") + std::to_wstring(build);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD, nullptr, &revision, &revisionSize) == ERROR_SUCCESS)
        text += L"." + std::to_wstring(revision);
    return text;
}
struct MonitorInfo {
    bool primary = false;
    int width = 0, height = 0, scale = 100, hertz = 0;
};
inline std::vector<MonitorInfo> monitorList() {
    std::vector<MonitorInfo> list;
    using DpiFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static DpiFn dpiOf = [] {
        auto library = LoadLibraryW(L"shcore.dll");
        return library ? (DpiFn)GetProcAddress(library, "GetDpiForMonitor") : nullptr;
    }();
    struct Context {
        std::vector<MonitorInfo>* list;
        DpiFn dpiOf;
    } context{&list, dpiOf};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
        auto& c = *(Context*)data;
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;
        MonitorInfo item;
        item.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        item.width = info.rcMonitor.right - info.rcMonitor.left;
        item.height = info.rcMonitor.bottom - info.rcMonitor.top;
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) { // the real pixels, whatever the DPI awareness of this process
            if (mode.dmPelsWidth && mode.dmPelsHeight) {
                item.width = (int)mode.dmPelsWidth;
                item.height = (int)mode.dmPelsHeight;
            }
            if (mode.dmDisplayFrequency > 1) item.hertz = (int)mode.dmDisplayFrequency;
        }
        UINT x = 96, y = 96;
        if (c.dpiOf && c.dpiOf(monitor, 0, &x, &y) == S_OK && x) item.scale = MulDiv((int)x, 100, 96);
        c.list->push_back(item);
        return TRUE;
    }, (LPARAM)&context);
    std::stable_sort(list.begin(), list.end(), [](const MonitorInfo& a, const MonitorInfo& b) { return a.primary && !b.primary; });
    return list;
}
// Names of programs that may fight with NotNow, from the lower-case names of the running programs and the module paths loaded into
// Explorer (StartAllBack and ExplorerPatcher live there as DLLs). `windowsDir`: ExplorerPatcher drops its dxgi.dll into it.
inline std::vector<std::wstring> conflictNames(const std::vector<std::wstring>& processes, const std::vector<std::wstring>& explorerModules,
                                               const std::wstring& windowsDir) {
    struct Known {
        const wchar_t* process;
        const wchar_t* name;
    };
    static const Known known[] = {
        {L"powertoys.exe", L"PowerToys"}, {L"powertoys.fancyzones.exe", L"FancyZones (PowerToys)"},
        {L"powertoys.fancyzoneseditor.exe", L"FancyZones (PowerToys)"}, {L"komorebi.exe", L"komorebi"}, {L"whkd.exe", L"whkd (komorebi)"},
        {L"glazewm.exe", L"GlazeWM"}, {L"workspacer.exe", L"workspacer"}, {L"fancywm.exe", L"FancyWM"}, {L"aquasnap.exe", L"AquaSnap"},
        {L"aquasnap.daemon.exe", L"AquaSnap"}, {L"displayfusion.exe", L"DisplayFusion"}, {L"windowgrid.exe", L"WindowGrid"},
        {L"maxto.exe", L"MaxTo"}, {L"gridmove.exe", L"GridMove"}, {L"seelen-ui.exe", L"Seelen UI"}, {L"divvy.exe", L"Divvy"},
        {L"dexpot.exe", L"Dexpot"}, {L"startallbackcfg.exe", L"StartAllBack"}, {L"startisbackcfg.exe", L"StartIsBack"},
        {L"windhawk.exe", L"Windhawk"}};
    std::vector<std::wstring> found;
    auto add = [&](const wchar_t* name) {
        if (std::find(found.begin(), found.end(), name) == found.end()) found.push_back(name);
    };
    for (auto& process : processes)
        for (auto& item : known)
            if (process == item.process) add(item.name);
    auto folder = lowered(windowsDir);
    while (!folder.empty() && isSeparator(folder.back())) folder.pop_back();
    for (auto& path : explorerModules) {
        auto low = lowered(path);
        auto cut = low.find_last_of(L"\\/");
        auto name = cut == std::wstring::npos ? low : low.substr(cut + 1);
        auto directory = cut == std::wstring::npos ? std::wstring() : low.substr(0, cut);
        if (name.find(L"startallback") != std::wstring::npos) add(L"StartAllBack");
        else if (name.find(L"startisback") != std::wstring::npos) add(L"StartIsBack");
        else if (name.rfind(L"ep_", 0) == 0 || (name == L"dxgi.dll" && !folder.empty() && directory == folder)) add(L"ExplorerPatcher");
    }
    return found;
}
inline std::vector<std::wstring> runningProcesses(std::vector<DWORD>* explorerIds = nullptr) {
    std::vector<std::wstring> names;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return names;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        auto name = lowered(entry.szExeFile);
        if (explorerIds && name == L"explorer.exe") explorerIds->push_back(entry.th32ProcessID);
        names.push_back(std::move(name));
    }
    CloseHandle(snapshot);
    return names;
}
inline std::vector<std::wstring> modulesOf(DWORD process) {
    std::vector<std::wstring> paths;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, process);
    if (snapshot == INVALID_HANDLE_VALUE) return paths;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Module32FirstW(snapshot, &entry); more; more = Module32NextW(snapshot, &entry)) paths.push_back(entry.szExePath);
    CloseHandle(snapshot);
    return paths;
}
// The rows of the page, in order. Slow (a process list and Explorer's modules): call it off the interface thread.
inline std::vector<Row> collect() {
    std::vector<Row> rows;
    rows.push_back({L"version", tr::pick(L"NotNow Shell version", L"Версия NotNow Shell"), product::Version});
    rows.push_back({L"windows", L"Windows", windowsText()});
    int number = 0;
    for (auto& monitor : monitorList()) {
        ++number;
        auto label = std::wstring(tr::pick(L"Monitor ", L"Монитор ")) + std::to_wstring(number);
        if (monitor.primary) label += tr::pick(L" (main)", L" (основной)");
        auto value = std::to_wstring(monitor.width) + L"×" + std::to_wstring(monitor.height) + L" · " + tr::pick(L"scale ", L"масштаб ") +
                     std::to_wstring(monitor.scale) + L" %";
        if (monitor.hertz) value += L" · " + std::to_wstring(monitor.hertz) + L" " + tr::pick(L"Hz", L"Гц");
        rows.push_back({L"monitor" + std::to_wstring(number), label, value});
    }
    std::vector<DWORD> explorers;
    auto processes = runningProcesses(&explorers);
    std::vector<std::wstring> modules;
    for (auto id : explorers) {
        auto list = modulesOf(id);
        modules.insert(modules.end(), list.begin(), list.end());
    }
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, MAX_PATH);
    auto names = conflictNames(processes, modules, windows);
    if (names.empty()) rows.push_back({L"conflict", tr::pick(L"Possible conflicts", L"Возможные конфликты"), tr::pick(L"None found", L"Не найдено")});
    int index = 0;
    for (auto& name : names)
        rows.push_back({L"conflict" + std::to_wstring(++index), tr::pick(L"Possible conflict", L"Возможный конфликт"),
                        name + tr::pick(L" (running)", L" (запущено)")});
    return rows;
}
// The text of the page, as it goes into the report.
inline std::wstring asText(const std::vector<Row>& rows) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t stamp[48];
    swprintf(stamp, 48, L"%04u-%02u-%02u %02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute);
    std::wstring text = L"NotNow Shell - " + std::wstring(tr::pick(L"Diagnostics", L"Диагностика")) + L" (" + stamp + L")\r\n\r\n";
    for (auto& row : rows) text += row.label + L": " + row.value + L"\r\n";
    return text;
}

// ---------------------------------------------------------------- the report
inline bool readFile(const std::wstring& path, std::string& bytes, size_t limit, bool tail) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) != FALSE;
    if (ok && (unsigned long long)size.QuadPart > limit) {
        if (!tail) ok = false;
        else {
            LARGE_INTEGER to{};
            to.QuadPart = size.QuadPart - (LONGLONG)limit;
            ok = SetFilePointerEx(file, to, nullptr, FILE_BEGIN) != FALSE;
            size.QuadPart = (LONGLONG)limit;
        }
    }
    if (ok) {
        bytes.assign((size_t)size.QuadPart, '\0');
        size_t done = 0;
        while (ok && done < bytes.size()) {
            DWORD got = 0;
            ok = ReadFile(file, bytes.data() + done, (DWORD)std::min<size_t>(bytes.size() - done, 1u << 24), &got, nullptr) && got;
            done += got;
        }
        bytes.resize(done);
    }
    CloseHandle(file);
    return ok;
}
inline bool writeFile(const std::wstring& path, const std::string& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    size_t done = 0;
    while (ok && done < bytes.size()) {
        DWORD put = 0;
        ok = WriteFile(file, bytes.data() + done, (DWORD)std::min<size_t>(bytes.size() - done, 1u << 24), &put, nullptr) && put;
        done += put;
    }
    CloseHandle(file);
    return ok;
}
// A text file (UTF-16 with BOM like the INI, or UTF-8 like the logs) with the user name cut out of its paths; written in the same encoding.
inline std::string scrubbedText(const std::string& bytes, const std::vector<std::wstring>& names) {
    bool wide = bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE;
    std::wstring text;
    if (wide) text.assign((const wchar_t*)(bytes.data() + 2), (bytes.size() - 2) / 2);
    else {
        int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)bytes.size(), nullptr, 0);
        UINT page = length > 0 ? CP_UTF8 : CP_ACP;
        if (length <= 0) length = MultiByteToWideChar(page, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
        text.assign((size_t)std::max(length, 0), L'\0');
        if (length > 0) MultiByteToWideChar(page, 0, bytes.data(), (int)bytes.size(), text.data(), length);
    }
    text = scrubPaths(text, names);
    std::string out;
    if (wide) {
        out = "\xFF\xFE";
        out.append((const char*)text.data(), text.size() * 2);
        return out;
    }
    int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    out.assign((size_t)std::max(length, 0), '\0');
    if (length > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), length, nullptr, nullptr);
    return out;
}
struct ReportResult {
    bool ok = false;
    std::wstring path, error;
};
inline std::wstring parentOf(const std::wstring& file) {
    auto cut = file.find_last_of(L"\\/");
    return cut == std::wstring::npos ? std::wstring() : file.substr(0, cut);
}
// `config`: the INI in use. `installFolder`: where the program sits (session-start.log lies beside it). `output`: the folder of the zip
// (empty = the desktop). `dumpFolder`: empty = the crash handler's folder.
inline ReportResult buildReport(const std::wstring& config, const std::wstring& installFolder, const std::wstring& output = L"",
                                const std::wstring& dumpFolder = L"") {
    namespace fs = std::filesystem;
    ReportResult result;
    auto names = userNames();
    std::wstring target = output;
    if (target.empty()) {
        wchar_t desktop[MAX_PATH]{};
        if (SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, SHGFP_TYPE_CURRENT, desktop) != S_OK) {
            result.error = tr::pick(L"The desktop folder was not found", L"Не найдена папка рабочего стола");
            return result;
        }
        target = desktop;
    }
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    std::error_code error;
    fs::path staging = fs::path(temp) / (L"NotNow-report-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    fs::create_directories(staging, error);
    if (error) {
        result.error = tr::pick(L"Cannot make a temporary folder", L"Не удалось создать временную папку");
        return result;
    }
    std::vector<std::wstring> members;
    auto put = [&](const std::wstring& name, const std::string& bytes) {
        if (writeFile((staging / name).wstring(), bytes)) members.push_back(name);
    };
    auto copyText = [&](const std::wstring& from, const std::wstring& name) {
        std::string bytes;
        if (!from.empty() && readFile(from, bytes, 4u << 20, true)) put(name, scrubbedText(bytes, names));
    };
    put(L"diagnostics.txt", scrubbedText(([&] {
        auto text = asText(collect());
        std::string utf8((size_t)std::max(WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr), 0), '\0');
        if (!utf8.empty()) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), utf8.data(), (int)utf8.size(), nullptr, nullptr);
        return utf8;
    })(), names));
    copyText(config, L"notnow.ini");
    copyText(config + L".log", L"notnow.log");
    copyText(config + L".log.1", L"notnow.log.1");
    if (!installFolder.empty()) copyText(installFolder + L"\\session-start.log", L"session-start.log");
    // the newest crash dumps (the folder keeps five; three are enough to see a pattern)
    auto dumps = dumpFolder.empty() ? crash::folder() : dumpFolder;
    struct Dump {
        std::wstring name;
        ULONGLONG time;
    };
    std::vector<Dump> found;
    WIN32_FIND_DATAW data;
    if (!dumps.empty())
        if (HANDLE find = FindFirstFileW((dumps + L"\\*.dmp").c_str(), &data); find != INVALID_HANDLE_VALUE) {
            do found.push_back({data.cFileName, ((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime});
            while (FindNextFileW(find, &data));
            FindClose(find);
        }
    std::sort(found.begin(), found.end(), [](const Dump& a, const Dump& b) { return a.time > b.time; });
    for (size_t i = 0; i < found.size() && i < 3; ++i) {
        std::string bytes;
        if (!readFile(dumps + L"\\" + found[i].name, bytes, 120u << 20, false)) continue;
        maskNamesInBytes(bytes, names);
        put(found[i].name, bytes);
    }
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t stamp[64];
    swprintf(stamp, 64, L"NotNow-report-%04u%02u%02u-%02u%02u%02u.zip", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    auto zip = target + L"\\" + stamp;
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(system) + L"\\tar.exe\" -a -c -f \"" + zip + L"\" -C \"" + staging.wstring() + L"\"";
    for (auto& member : members) command += L" \"" + member + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    bool started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE;
    DWORD exitCode = 1;
    if (started) {
        if (WaitForSingleObject(process.hProcess, 120000) == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exitCode);
        else TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    fs::remove_all(staging, error);
    if (!started || exitCode != 0 || GetFileAttributesW(zip.c_str()) == INVALID_FILE_ATTRIBUTES) {
        DeleteFileW(zip.c_str());
        result.error = tr::pick(L"Windows could not pack the files (tar.exe)", L"Windows не смог упаковать файлы (tar.exe)");
        return result;
    }
    result.ok = true;
    result.path = zip;
    return result;
}

// ---------------------------------------------------------------- threads
// Runs `work` on a thread of its own; the module stays loaded until the thread ends.
inline bool spawn(std::function<void()> work) {
    struct Job {
        std::function<void()> work;
        HMODULE self = nullptr;
    };
    auto* job = new Job{std::move(work)};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&spawn, &job->self);
    HANDLE thread = CreateThread(nullptr, 0, [](void* argument) -> DWORD {
        auto* job = (Job*)argument;
        job->work();
        HMODULE self = job->self;
        delete job;
        if (self) FreeLibraryAndExitThread(self, 0);
        return 0;
    }, job, 0, nullptr);
    if (!thread) {
        if (job->self) FreeLibrary(job->self);
        delete job;
        return false;
    }
    CloseHandle(thread);
    return true;
}
struct Gathered {
    std::atomic<bool> done{false};
    std::vector<Row> rows;
};
inline std::shared_ptr<Gathered> gatherAsync() {
    auto state = std::make_shared<Gathered>();
    if (!spawn([state] {
            state->rows = collect();
            state->done = true;
        })) {
        state->rows = collect();
        state->done = true;
    }
    return state;
}
struct Report {
    std::atomic<bool> done{false};
    ReportResult result;
};
inline std::shared_ptr<Report> reportAsync(const std::wstring& config, const std::wstring& installFolder) {
    auto state = std::make_shared<Report>();
    if (!spawn([state, config, installFolder] {
            state->result = buildReport(config, installFolder);
            state->done = true;
        })) {
        state->result.error = tr::pick(L"Cannot start the work", L"Не удалось начать работу");
        state->done = true;
    }
    return state;
}
} // namespace diag
