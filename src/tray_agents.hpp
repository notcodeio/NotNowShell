#pragma once
// Part of tray.cpp: the AI agent status (`[tray] agents=1`, switched in the panel editor, Widgets tab). Data side only: the
// session records that NotNowAgent.exe writes (agents_model.hpp), connecting Claude Code (its hooks in
// %USERPROFILE%\.claude\settings.json) and bringing a session's window forward. The icon is drawn in tray_indicator_ui.hpp,
// its menu is in tray_window.hpp.
// The folder is watched with a change notification that the 1 s indicator poll only peeks at (no thread, no file reads
// while nothing changes).
#include "agents_model.hpp"
namespace agentstatus {
static std::vector<agents::Record> records; // the live sessions, newest first
static bool connected = false;             // our hooks are in the Claude Code settings
static int phase = 0;                      // animation step of the icon while a session works or waits
static HANDLE change = INVALID_HANDLE_VALUE;
static bool loaded = false;
static std::wstring folder() {
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return L"";
    std::wstring dir = std::wstring(base) + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\agents";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
// The Claude Code user settings: CLAUDE_CONFIG_DIR when it is set, else %USERPROFILE%\.claude.
static std::wstring settingsFile() {
    wchar_t dir[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", dir, MAX_PATH)) return std::wstring(dir) + L"\\settings.json";
    if (!GetEnvironmentVariableW(L"USERPROFILE", dir, MAX_PATH)) return L"";
    return std::wstring(dir) + L"\\.claude\\settings.json";
}
static std::string readBytes(const std::wstring& path, size_t limit = 4u << 20) {
    std::string bytes;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    char buffer[4096];
    DWORD got = 0;
    while (bytes.size() < limit && ReadFile(f, buffer, sizeof(buffer), &got, nullptr) && got) bytes.append(buffer, got);
    CloseHandle(f);
    return bytes;
}
static std::wstring wideOf(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string utf8Of(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
// NotNowAgent.exe next to this module.
static std::wstring hookProgram() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&folder, &self);
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring dir = path;
    dir.resize(dir.find_last_of(L"\\/") + 1);
    return dir + L"NotNowAgent.exe";
}
static void readConnected() {
    agents::Json root;
    auto text = readBytes(settingsFile());
    connected = !text.empty() && agents::parse(text, root) && agents::installed(root);
}
// Adds (on = true) or removes our hooks. The settings file is kept as it was (a copy `settings.json.notnow-backup` first);
// a file we cannot read as JSON is never written. Returns false and leaves everything as it was on any problem.
static bool connect(bool on) {
    auto path = settingsFile();
    if (path.empty()) return false;
    auto text = readBytes(path);
    agents::Json root;
    if (!text.empty() && !agents::parse(text, root)) return false;
    if (on) {
        auto exe = hookProgram();
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES || !agents::install(root, utf8Of(exe))) return false;
    } else {
        if (text.empty()) return true;
        agents::uninstall(root);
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
    readConnected();
    return connected == on;
}
static unsigned long long fileTimeNow() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
// Reads the records again. Sessions that ended without a word (their window is gone, or nothing for 12 hours) are deleted.
static void readRecords() {
    records.clear();
    auto dir = folder();
    if (dir.empty()) return;
    auto now = fileTimeNow();
    WIN32_FIND_DATAW found{};
    HANDLE find = FindFirstFileW((dir + L"\\*.txt").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        auto path = dir + L"\\" + found.cFileName;
        agents::Record r;
        if (!agents::parseRecord(readBytes(path, 65536), r)) continue;
        if (agents::stale(r, now) || (r.window && !IsWindow((HWND)(UINT_PTR)r.window))) {
            DeleteFileW(path.c_str());
            continue;
        }
        records.push_back(r);
    } while (FindNextFileW(find, &found));
    FindClose(find);
    std::sort(records.begin(), records.end(), [](const auto& a, const auto& b) { return a.time > b.time; });
}
static void stop() {
    if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
    change = INVALID_HANDLE_VALUE;
    records.clear();
    loaded = false;
}
// Called by every indicator refresh while the icon is on: true when the records were read again.
static bool poll() {
    if (change == INVALID_HANDLE_VALUE) {
        auto dir = folder();
        if (!dir.empty())
            change = FindFirstChangeNotificationW(dir.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    }
    bool changed = !loaded || (change != INVALID_HANDLE_VALUE && WaitForSingleObject(change, 0) == WAIT_OBJECT_0);
    static ULONGLONG checkedAt = 0;
    auto tick = GetTickCount64();
    if (!changed && tick - checkedAt < 15000) return false; // closed windows are noticed within 15 s
    if (changed && change != INVALID_HANDLE_VALUE) FindNextChangeNotification(change);
    checkedAt = tick;
    if (!loaded) readConnected();
    loaded = true;
    readRecords();
    return true;
}
// Brings the window of a session forward (restored if minimized).
static void show(const agents::Record& r) {
    HWND w = (HWND)(UINT_PTR)r.window;
    if (!w || !IsWindow(w)) return;
    if (IsIconic(w)) ShowWindowAsync(w, SW_RESTORE);
    SetForegroundWindow(w);
}
static std::wstring stateText(agents::State s) {
    switch (s) {
        case agents::State::Working: return tr::pick(L"Working", L"Работает");
        case agents::State::Waiting: return tr::pick(L"Waiting for you", L"Ждёт ответа");
        case agents::State::Done: return tr::pick(L"Done", L"Готово");
        default: return tr::pick(L"Ready", L"Готов");
    }
}
static std::wstring nameOf(const agents::Record& r) {
    auto name = wideOf(agents::folderName(r.folder));
    return name.empty() ? std::wstring(L"Claude Code") : name;
}
// The tooltip: one line per session, or how to connect.
static std::wstring tip() {
    if (!connected) return tr::pick(L"AI agents: click to connect Claude Code", L"ИИ-агенты: щёлкните, чтобы подключить Claude Code");
    if (records.empty()) return tr::pick(L"AI agents: no sessions", L"ИИ-агенты: сессий нет");
    std::wstring text;
    for (auto& r : records) text += (text.empty() ? L"" : L"\n") + nameOf(r) + L" — " + stateText(r.state);
    return text;
}
} // namespace agentstatus
