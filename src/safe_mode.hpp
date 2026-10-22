#pragma once
// Safe mode: Shellarchy next to Explorer without anything that can lock the desktop up (no keyboard or mouse hooks, Explorer's
// taskbar untouched, no tray takeover, no work-area cut, no tiling, no moved desktop icons). The pure decision ("which mode
// does this start use?") and the crash history live here and are unit-tested; the core (main.cpp) and the modules apply it.
//
// Ways in: `--safe`, Shift held during the first moments of the start, the panel/preferences "restart in safe mode" entry, or
// an automatic offer after CrashLimit crashes within CrashWindowSeconds. The offer is made only for a normal start (no
// explicit `--config`, which is what developers and tests use), so test runs that kill the core never hit a prompt.
// Modules are DLLs inside the core process and read the mode from the environment variable the core sets (SHELLARCHY_SAFE=1):
// no change to the module ABI.
#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>
namespace safemode {
constexpr int CrashLimit = 3;
constexpr unsigned long long CrashWindowSeconds = 600;
constexpr int PromptSeconds = 10;
enum class Mode { Normal, Safe, Ask };
struct Request {
    bool flag = false;        // --safe
    bool forceNormal = false; // --no-safe (the "exit safe mode" restart): never safe, never ask
    bool shift = false;       // Shift was held while starting
    bool offerAllowed = false; // a normal start: the automatic offer may be made
    bool overlay = true;      // next to Explorer; the standalone shell and hot swap replace Explorer and have no safe mode
};
struct History {
    std::vector<unsigned long long> crashes; // seconds since some epoch, oldest first
};
inline int recentCrashes(const History& history, unsigned long long now) {
    int count = 0;
    for (auto when : history.crashes)
        if (when <= now && now - when <= CrashWindowSeconds) ++count;
    return count;
}
inline Mode decide(const Request& request, const History& history, unsigned long long now) {
    if (!request.overlay || request.forceNormal) return Mode::Normal;
    if (request.flag || request.shift) return Mode::Safe;
    if (request.offerAllowed && recentCrashes(history, now) >= CrashLimit) return Mode::Ask;
    return Mode::Normal;
}
// Records a crash and forgets old entries (an hour is more than the window needs; at most 8 are kept).
inline void addCrash(History& history, unsigned long long when) {
    history.crashes.push_back(when);
    std::sort(history.crashes.begin(), history.crashes.end());
    history.crashes.erase(std::remove_if(history.crashes.begin(), history.crashes.end(),
                                         [&](unsigned long long old) { return old + 3600 < when; }),
                          history.crashes.end());
    while (history.crashes.size() > 8) history.crashes.erase(history.crashes.begin());
}
// What the previous run left: its crash history and, while it runs, who it is (a start that finds a "running" entry whose process
// is gone knows the run ended without the clean exit marker, which is a crash).
struct Session {
    History history;
    DWORD pid = 0;
    unsigned long long created = 0; // creation time of that process, so a reused pid is told apart
};
inline std::string serialize(const Session& session) {
    std::string text = "Shellarchy-session 1\n";
    for (auto when : session.history.crashes) text += "crash " + std::to_string(when) + "\n";
    if (session.pid) text += "running " + std::to_string(session.pid) + " " + std::to_string(session.created) + "\n";
    return text;
}
// Lenient on purpose: this file only helps the offer along; a damaged line is skipped and never blocks a start.
inline Session parse(const std::string& text) {
    Session session;
    size_t at = 0;
    while (at < text.size()) {
        auto end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        char* stop = nullptr;
        if (line.rfind("crash ", 0) == 0) {
            auto value = strtoull(line.c_str() + 6, &stop, 10);
            if (stop != line.c_str() + 6 && *stop == 0 && session.history.crashes.size() < 64) session.history.crashes.push_back(value);
        } else if (line.rfind("running ", 0) == 0) {
            auto pid = strtoul(line.c_str() + 8, &stop, 10);
            if (stop != line.c_str() + 8 && *stop == ' ') {
                char* tail = nullptr;
                auto created = strtoull(stop + 1, &tail, 10);
                if (tail != stop + 1 && *tail == 0) {
                    session.pid = (DWORD)pid;
                    session.created = created;
                }
            }
        }
    }
    std::sort(session.history.crashes.begin(), session.history.crashes.end());
    return session;
}
// --- system side ---
inline bool active() {
    wchar_t value[8]{};
    return GetEnvironmentVariableW(L"SHELLARCHY_SAFE", value, 8) > 0 && value[0] == L'1';
}
inline unsigned long long nowSeconds() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return (((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000000ull;
}
inline unsigned long long createdOf(HANDLE process) {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    return ((unsigned long long)created.dwHighDateTime << 32) | created.dwLowDateTime;
}
inline unsigned long long createdOfSelf() {
    return createdOf(GetCurrentProcess());
}
inline bool alive(DWORD pid, unsigned long long created) {
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!process) return GetLastError() == ERROR_ACCESS_DENIED; // exists, not ours to open
    bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT && (!created || createdOf(process) == created);
    CloseHandle(process);
    return running;
}
inline Session load(const std::wstring& path) {
    auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    std::string bytes;
    char buffer[2048];
    DWORD got = 0;
    while (bytes.size() < 16384 && ReadFile(file, buffer, sizeof(buffer), &got, nullptr) && got) bytes.append(buffer, got);
    CloseHandle(file);
    return parse(bytes);
}
inline bool store(const std::wstring& path, const Session& session) {
    auto bytes = serialize(session);
    auto temporary = path + L".tmp" + std::to_wstring(GetCurrentProcessId());
    auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok) ok = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}
// Shift is checked a few times while the core starts: Steam may start it without focus, so a single sample could miss it.
inline bool shiftHeld() {
    return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
}
} // namespace safemode
