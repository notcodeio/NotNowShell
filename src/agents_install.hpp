#pragma once
// File side of the AI agent status, shared by the tray (tray_agents.hpp) and the card (NotNowAgents.exe, agents_card.cpp):
// where each agent keeps its hooks, whether it is installed on this PC, connecting it (agents_model.hpp has the JSON part)
// and reading the session records that NotNowAgent.exe writes into %LOCALAPPDATA%\NotNow\agents.
#include <windows.h>
#include "agents_model.hpp"
#include "store_package.hpp"
#include <string>
#include <vector>
namespace agentfiles {
inline std::wstring env(const wchar_t* name) {
    wchar_t value[MAX_PATH]{};
    return GetEnvironmentVariableW(name, value, MAX_PATH) ? std::wstring(value) : std::wstring();
}
// NOTNOW_AGENTS_HOME (tests and live checks): a fake user folder, so connecting never touches the real agents' settings; it
// also ignores CLAUDE_CONFIG_DIR and CODEX_HOME.
inline std::wstring testHome() { return env(L"NOTNOW_AGENTS_HOME"); }
inline std::wstring home() {
    auto fake = testHome();
    return fake.empty() ? env(L"USERPROFILE") : fake;
}
// The folder that tells an agent is installed for this user.
inline std::wstring agentHome(agents::Agent a) {
    switch (a) {
        case agents::Agent::Claude: {
            auto dir = testHome().empty() ? env(L"CLAUDE_CONFIG_DIR") : L"";
            return dir.empty() ? home() + L"\\.claude" : dir;
        }
        case agents::Agent::Codex: {
            auto dir = testHome().empty() ? env(L"CODEX_HOME") : L"";
            return dir.empty() ? home() + L"\\.codex" : dir;
        }
        default: return home() + L"\\.gemini\\antigravity";
    }
}
inline std::wstring hooksFile(agents::Agent a) {
    switch (a) {
        case agents::Agent::Claude: return agentHome(a) + L"\\settings.json";
        case agents::Agent::Codex: return agentHome(a) + L"\\hooks.json";
        default: return home() + L"\\.gemini\\config\\hooks.json";
    }
}
inline bool present(agents::Agent a) {
    auto dir = agentHome(a);
    DWORD attr = dir.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(dir.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}
inline std::string readBytes(const std::wstring& path, size_t limit = 4u << 20) {
    std::string bytes;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    char buffer[4096];
    DWORD got = 0;
    while (bytes.size() < limit && ReadFile(f, buffer, sizeof(buffer), &got, nullptr) && got) bytes.append(buffer, got);
    CloseHandle(f);
    return bytes;
}
inline std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
inline std::string utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
// %LOCALAPPDATA%\NotNow, or NOTNOW_AGENTS_DATA (tests and live checks: fake session records and markers).
inline std::wstring dataFolder() {
    auto fake = env(L"NOTNOW_AGENTS_DATA");
    if (!fake.empty()) {
        CreateDirectoryW(fake.c_str(), nullptr);
        return fake;
    }
    auto base = env(L"LOCALAPPDATA");
    if (base.empty()) return L"";
    std::wstring dir = base + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
inline std::wstring recordsFolder() {
    auto dir = dataFolder();
    if (dir.empty()) return L"";
    dir += L"\\agents";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
// "Last signal" of an agent: an empty file `agents\seen\<agent id>` whose write time the hook program renews on every event (a
// time and nothing else). Deleted when the agent is connected anew, so "connected, no signal yet" is honest.
inline std::wstring seenFolder() {
    auto dir = recordsFolder();
    if (dir.empty()) return L"";
    dir += L"\\seen";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
inline std::wstring seenFile(const std::string& agent) {
    auto dir = seenFolder();
    return dir.empty() || agent.empty() ? L"" : dir + L"\\" + wide(agents::fileNameOf(agent));
}
inline std::wstring probeFile(const std::string& agent) {
    auto file = seenFile(agent);
    return file.empty() ? L"" : file + L".probe";
}
inline void touch(const std::wstring& path) {
    if (path.empty()) return;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    SetFileTime(f, nullptr, nullptr, &now);
    CloseHandle(f);
}
inline void markSeen(const std::string& agent) { touch(seenFile(agent)); }
inline void forgetSeen(const std::string& agent) {
    auto file = seenFile(agent);
    if (!file.empty()) DeleteFileW(file.c_str());
}
// The file time of the agent's last signal, 0 when none came since it was connected.
inline unsigned long long lastSignal(const std::string& agent) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    auto file = seenFile(agent);
    if (file.empty() || !GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)) return 0;
    return ((unsigned long long)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime;
}
inline bool connected(agents::Agent a) {
    agents::Json root;
    auto text = readBytes(hooksFile(a));
    return !text.empty() && agents::parse(text, root) && agents::installed(root, agents::specOf(a));
}
// NotNowAgent.exe in the folder of the module that holds `anchor` (the tray DLL or the card exe).
inline std::wstring hookProgram(const void* anchor) {
    if (storepkg::packaged()) { // the versioned WindowsApps folder changes with every update: the execution alias does not
        auto alias = storepkg::aliasPath(L"notnow-agent.exe");
        if (GetFileAttributesW(alias.c_str()) != INVALID_FILE_ATTRIBUTES) return alias;
    }
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)anchor, &self);
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring dir = path;
    dir.resize(dir.find_last_of(L"\\/") + 1);
    return dir + L"NotNowAgent.exe";
}
// Adds (on) or removes our hooks for one agent. The file is kept as it was first (a copy `<file>.notnow-backup`); a file
// that does not read as JSON is never written. False, with everything left as it was, on any problem.
inline bool connect(agents::Agent a, bool on, const std::wstring& exe) {
    auto path = hooksFile(a);
    if (path.empty()) return false;
    auto text = readBytes(path);
    agents::Json root;
    if (!text.empty() && !agents::parse(text, root)) return false;
    auto& spec = agents::specOf(a);
    bool was = !text.empty() && agents::installed(root, spec);
    if (on) {
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES || !agents::install(root, utf8(exe), spec)) return false;
        if (!was) forgetSeen(spec.id); // a fresh connection waits for its own first signal
    } else {
        if (text.empty()) return true;
        agents::uninstall(root, spec);
    }
    auto dir = path.substr(0, path.find_last_of(L"\\/"));
    CreateDirectoryW(dir.c_str(), nullptr);
    if (!text.empty()) CopyFileW(path.c_str(), (path + L".notnow-backup").c_str(), FALSE);
    auto out = agents::dump(root);
    auto temp = path + L".notnow-tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(f, out.data(), (DWORD)out.size(), &put, nullptr) && put == out.size();
    CloseHandle(f);
    if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return connected(a) == on;
}
inline unsigned long long fileTimeNow() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
// Runs our command exactly as the agent's settings file has it, with a test event on its standard input, and waits up to
// `waitMs` for the probe the hook program answers with. True when NotNow's side works (the program exists and writes); whether
// the agent itself runs the hooks shows later as its "last signal". Blocking: the card calls it on a thread of its own.
inline bool testHook(agents::Agent a, DWORD waitMs = 3000) {
    agents::Json root;
    auto text = readBytes(hooksFile(a));
    if (text.empty() || !agents::parse(text, root)) return false;
    auto& spec = agents::specOf(a);
    auto command = agents::ourCommand(root, spec);
    auto probe = probeFile(spec.id);
    if (command.empty() || probe.empty()) return false;
    DeleteFileW(probe.c_str());
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) return false;
    SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0);
    HANDLE none = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = readEnd;
    si.hStdOutput = none;
    si.hStdError = none;
    PROCESS_INFORMATION pi{};
    auto line = wide(command);
    bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(readEnd);
    if (none != INVALID_HANDLE_VALUE) CloseHandle(none);
    if (!started) {
        CloseHandle(writeEnd);
        return false;
    }
    auto event = agents::testEvent();
    DWORD put = 0;
    WriteFile(writeEnd, event.data(), (DWORD)event.size(), &put, nullptr);
    CloseHandle(writeEnd);
    WaitForSingleObject(pi.hProcess, waitMs);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    bool answered = false;
    for (int k = 0; k < 10 && !answered; ++k) { // the program has exited (or is late): its probe may land a moment later
        answered = GetFileAttributesW(probe.c_str()) != INVALID_FILE_ATTRIBUTES;
        if (!answered) Sleep(50);
    }
    DeleteFileW(probe.c_str());
    return answered;
}
inline unsigned long long processStart(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    return ((unsigned long long)created.dwHighDateTime << 32) | created.dwLowDateTime;
}
// The start time of a process, 0 when it cannot be read.
inline unsigned long long processStartOf(unsigned long pid) {
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return 0;
    auto start = processStart(p);
    CloseHandle(p);
    return start;
}
// False only when we are sure the agent process is gone (or its pid now belongs to another process).
inline bool processAlive(unsigned long long pid, unsigned long long started) {
    if (!pid) return true;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
    if (!p) return GetLastError() == ERROR_ACCESS_DENIED;
    bool alive = WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
    if (alive && started) {
        auto now = processStart(p);
        if (now && now != started) alive = false;
    }
    CloseHandle(p);
    return alive;
}
// The live sessions. Sessions that ended without a word (their window or agent process is gone, or nothing for 12 hours) are
// deleted; a "working" one that has been silent for half an hour is marked quiet.
inline std::vector<agents::Record> readRecords() {
    std::vector<agents::Record> records;
    auto dir = recordsFolder();
    if (dir.empty()) return records;
    auto now = fileTimeNow();
    WIN32_FIND_DATAW found{};
    HANDLE find = FindFirstFileW((dir + L"\\*.txt").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return records;
    do {
        auto path = dir + L"\\" + found.cFileName;
        agents::Record r;
        if (!agents::parseRecord(readBytes(path, 65536), r)) continue;
        if (agents::stale(r, now) || (r.window && !IsWindow((HWND)(UINT_PTR)r.window)) || !processAlive(r.pid, r.pidStarted)) {
            DeleteFileW(path.c_str());
            continue;
        }
        if (r.dismissed) continue; // removed from the card by the user: the file stays until the session does something new
        r.files.push_back(utf8(found.cFileName));
        if (agents::quiet(r, now)) {
            r.quiet = true;
            r.state = agents::State::Idle;
            r.detail.clear();
        }
        records.push_back(r);
    } while (FindNextFileW(find, &found));
    FindClose(find);
    agents::dedupe(records);
    agents::sortForCard(records);
    return records;
}
// Removes a session from the card (and the panel icon): its record files are marked, not deleted, so a late reminder of the
// same turn cannot bring it back as a new session; the agent's next real event shows it again (agents::stillDismissed).
inline void dismiss(const agents::Record& row) {
    auto dir = recordsFolder();
    if (dir.empty()) return;
    for (auto& name : row.files) {
        auto path = dir + L"\\" + wide(name);
        agents::Record r;
        if (!agents::parseRecord(readBytes(path, 65536), r)) continue;
        r.dismissed = true;
        // a long-silent row is "working" in its file: kept as that, the agent's next "working" would not count as news
        if (r.state == agents::State::Working) r.state = agents::State::Idle;
        auto out = agents::format(r);
        auto temp = path + L".tmp";
        HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;
        DWORD put = 0;
        bool ok = WriteFile(f, out.data(), (DWORD)out.size(), &put, nullptr) && put == out.size();
        CloseHandle(f);
        if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(temp.c_str());
    }
}
// Custom user-defined agents stored in %LOCALAPPDATA%\NotNow\custom_agents.tsv
inline std::wstring customAgentsFile() {
    auto dir = dataFolder();
    return dir.empty() ? L"" : dir + L"\\custom_agents.tsv";
}
inline std::vector<agents::CustomAgent> readCustomAgents() {
    auto file = customAgentsFile();
    if (file.empty()) return {};
    auto text = readBytes(file, 65536);
    return agents::parseCustomAgents(text);
}
inline bool saveCustomAgents(const std::vector<agents::CustomAgent>& list) {
    auto file = customAgentsFile();
    if (file.empty()) return false;
    auto text = agents::formatCustomAgents(list);
    auto temp = file + L".notnow-tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(f, text.data(), (DWORD)text.size(), &put, nullptr) && put == text.size();
    CloseHandle(f);
    if (!ok || !MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}
inline bool addCustomAgent(const std::string& id, const std::string& name) {
    if (id.empty()) return false;
    auto list = readCustomAgents();
    for (auto& a : list) {
        if (a.id == id) {
            a.name = name.empty() ? id : name;
            return saveCustomAgents(list);
        }
    }
    list.push_back({id, name.empty() ? id : name});
    return saveCustomAgents(list);
}
inline bool removeCustomAgent(const std::string& id) {
    auto list = readCustomAgents();
    auto it = std::remove_if(list.begin(), list.end(), [&](const agents::CustomAgent& a) { return a.id == id; });
    if (it == list.end()) return false;
    list.erase(it, list.end());
    return saveCustomAgents(list);
}
inline std::wstring agentDisplayName(const std::string& id) {
    auto spec = agents::specById(id);
    if (spec) return wide(spec->name);
    for (auto& a : readCustomAgents())
        if (a.id == id) return wide(a.name);
    return wide(id);
}
inline std::wstring nameOf(const agents::Record& r) {
    auto name = wide(agents::folderName(r.folder));
    return name.empty() ? agentDisplayName(r.agent) : name;
}
} // namespace agentfiles
