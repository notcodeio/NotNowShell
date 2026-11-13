// NotNowAgent.exe: the hook program of the AI agent status (agents_model.hpp explains the scheme).
//   --hook <state>   Claude Code runs this on its events with the event as JSON on standard input. It writes the session's
//                    record into %LOCALAPPDATA%\NotNow\agents (or removes it on "end") and exits at once. It never fails
//                    the agent: whatever happens, the exit code is 0 and nothing is printed.
// The panel (tray_agents.hpp) installs and removes the hooks itself; this program only writes records.
#include <windows.h>
#include <shellapi.h>
#include "agents_model.hpp"
#include <string>
static std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string readInput() {
    std::string data;
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE) return data;
    char buffer[4096];
    DWORD got = 0;
    while (data.size() < (4u << 20) && ReadFile(in, buffer, sizeof(buffer), &got, nullptr) && got) data.append(buffer, got);
    return data;
}
static std::string readFile(const std::wstring& path) {
    std::string bytes;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    char buffer[1024];
    DWORD got = 0;
    while (bytes.size() < 65536 && ReadFile(f, buffer, sizeof(buffer), &got, nullptr) && got) bytes.append(buffer, got);
    CloseHandle(f);
    return bytes;
}
static void writeAtomic(const std::wstring& path, const std::string& data) {
    auto temp = path + L".tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    bool ok = WriteFile(f, data.data(), (DWORD)data.size(), &put, nullptr) && put == data.size();
    CloseHandle(f);
    if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(temp.c_str());
}
// The top-level window that has the keyboard now: on a prompt it is the window the prompt was typed in.
static HWND typingWindow() {
    HWND w = GetForegroundWindow();
    return w ? GetAncestor(w, GA_ROOTOWNER) : nullptr;
}
static int hook(const std::string& stateName) {
    std::string input = readInput();
    agents::Json event;
    if (!agents::parse(input, event) || event.type != agents::Json::Object) return 0;
    auto session = agents::fileNameOf(agents::text(event, "session_id"));
    if (session.empty()) return 0;
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return 0;
    std::wstring dir = std::wstring(base) + L"\\NotNow";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\agents";
    CreateDirectoryW(dir.c_str(), nullptr);
    auto file = dir + L"\\" + wide(session) + L".txt";
    if (stateName == "end") {
        DeleteFileW(file.c_str());
        return 0;
    }
    agents::State incoming;
    if (!agents::stateFrom(stateName, incoming)) return 0;
    agents::Record record;
    bool known = agents::parseRecord(readFile(file), record);
    if (!known) record = {};
    record.state = known ? agents::next(record.state, incoming, agents::text(event, "notification_type"), agents::text(event, "message")) : incoming;
    auto folder = agents::text(event, "cwd");
    if (!folder.empty()) record.folder = folder;
    bool prompt = agents::text(event, "hook_event_name") == "UserPromptSubmit";
    if (prompt || !record.window || !IsWindow((HWND)(UINT_PTR)record.window))
        if (HWND w = typingWindow()) record.window = (unsigned long long)(UINT_PTR)w;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    record.time = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    writeAtomic(file, agents::format(record));
    return 0;
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args && argc >= 3 && !wcscmp(args[1], L"--hook")) {
        std::wstring state = args[2];
        std::string name;
        for (wchar_t c : state) name += (char)(c < 128 ? c : '?');
        hook(name);
    }
    if (args) LocalFree(args);
    return 0;
}
