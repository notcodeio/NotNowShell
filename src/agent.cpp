// NotNowAgent.exe: the hook program of the AI agent status (agents_model.hpp explains the scheme).
//   --hook <state>   Claude Code runs this on its events with the event as JSON on standard input. It writes the session's
//                    record into %LOCALAPPDATA%\NotNow\agents (or removes it on "end") and exits at once. It never fails
//                    the agent: whatever happens, the exit code is 0 and nothing is printed.
//   report           Direct report from CLI/scripts: `report --status <working|waiting|done|end> [--agent <id>] [--detail <msg>]`
//   add / remove     `add --agent <id> [--name <name>]`, `remove --agent <id>`
// The panel (tray_agents.hpp) installs and removes the hooks itself; this program only writes records.
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include "agents_install.hpp"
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
static void print(const std::string& text) {
    if (text.empty()) return;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD put = 0;
    if (out && out != INVALID_HANDLE_VALUE) WriteFile(out, text.data(), (DWORD)text.size(), &put, nullptr);
}
static int hook(const std::string& stateName, const agents::AgentSpec& spec) {
    print(agents::hookOutput(spec, stateName == "done" ? "Stop" : "")); // first: whatever happens below, the agent gets its answer
    std::string input = readInput();
    agents::Json event;
    if (!agents::parse(input, event) || event.type != agents::Json::Object) return 0;
    auto info = agents::eventInfo(event, spec);
    auto session = agents::fileNameOf(info.session);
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
    auto before = record.state;
    record.state = known ? agents::next(record.state, incoming, info.notificationType, info.message) : incoming;
    record.agent = spec.id;
    if (!info.folder.empty()) record.folder = info.folder;
    bool changed = !known || record.state != before;
    if (!info.detail.empty() && (record.state != agents::State::Done || changed)) record.detail = info.detail;
    if (record.state == agents::State::Done && changed) record.detail.clear(); // a finished turn shows when it finished, not the last tool
    bool prompt = info.eventName == "UserPromptSubmit" || (stateName == "working" && before != agents::State::Working);
    if (prompt || !record.window || !IsWindow((HWND)(UINT_PTR)record.window))
        if (HWND w = typingWindow()) record.window = (unsigned long long)(UINT_PTR)w;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    record.time = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    if (changed || !record.since) record.since = record.time;
    writeAtomic(file, agents::format(record));
    return 0;
}
static DWORD parentPid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{sizeof(pe)};
    DWORD myPid = GetCurrentProcessId(), ppid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == myPid) {
                ppid = pe.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return ppid;
}
static int reportDirect(const std::string& agent, const std::string& statusName, const std::string& detail,
                        const std::string& sessionArg, const std::wstring& folderArg, const std::string& nameArg) {
    if (agent.empty() || statusName.empty()) return 1;
    if (!agents::specById(agent)) {
        std::string displayName = nameArg.empty() ? agent : nameArg;
        agentfiles::addCustomAgent(agent, displayName);
    }
    std::string session = sessionArg;
    if (session.empty()) {
        DWORD ppid = parentPid();
        session = agent + "-" + std::to_string(ppid ? ppid : GetCurrentProcessId());
    }
    session = agents::fileNameOf(session);
    if (session.empty()) return 1;

    auto dir = agentfiles::recordsFolder();
    if (dir.empty()) return 1;
    auto file = dir + L"\\" + wide(session) + L".txt";

    if (statusName == "end") {
        DeleteFileW(file.c_str());
        return 0;
    }

    agents::State incoming;
    if (!agents::stateFrom(statusName, incoming)) return 1;

    agents::Record record;
    bool known = agents::parseRecord(readFile(file), record);
    if (!known) record = {};
    auto before = record.state;
    record.state = incoming;
    record.agent = agent;

    std::wstring folder = folderArg;
    if (folder.empty()) {
        wchar_t cwd[MAX_PATH]{};
        if (GetCurrentDirectoryW(MAX_PATH, cwd)) folder = cwd;
    }
    if (!folder.empty()) record.folder = agentfiles::utf8(folder);

    if (!detail.empty()) record.detail = detail;
    else if (record.state == agents::State::Done && record.state != before) record.detail.clear();

    if (HWND w = typingWindow()) record.window = (unsigned long long)(UINT_PTR)w;
    else if (!record.window) {
        HWND console = GetConsoleWindow();
        if (console) record.window = (unsigned long long)(UINT_PTR)console;
    }

    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    record.time = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    if (!known || record.state != before || !record.since) record.since = record.time;

    writeAtomic(file, agents::format(record));
    return 0;
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    auto ascii = [](const wchar_t* w) {
        std::string s;
        for (; *w; ++w) s += (char)(*w < 128 ? *w : '?');
        return s;
    };
    if (!args || argc < 2) {
        if (args) LocalFree(args);
        return 0;
    }

    // Classic hook mode: --hook <state> [--agent <id>]
    if (!wcscmp(args[1], L"--hook") && argc >= 3) {
        const agents::AgentSpec* spec = &agents::specOf(agents::Agent::Claude);
        for (int i = 3; i + 1 < argc; ++i)
            if (!wcscmp(args[i], L"--agent"))
                if (auto found = agents::specById(ascii(args[i + 1]))) spec = found;
        int res = hook(ascii(args[2]), *spec);
        LocalFree(args);
        return res;
    }

    std::string command, state, agent = "custom", detail, session, name;
    std::wstring folder;
    for (int i = 1; i < argc; ++i) {
        if (!wcscmp(args[i], L"report") || !wcscmp(args[i], L"--report")) command = "report";
        else if (!wcscmp(args[i], L"add") || !wcscmp(args[i], L"--add")) command = "add";
        else if (!wcscmp(args[i], L"remove") || !wcscmp(args[i], L"--remove")) command = "remove";
        else if (!wcscmp(args[i], L"list") || !wcscmp(args[i], L"--list")) command = "list";
        else if (!wcscmp(args[i], L"--status") && i + 1 < argc) state = ascii(args[++i]);
        else if (!wcscmp(args[i], L"--agent") && i + 1 < argc) agent = ascii(args[++i]);
        else if (!wcscmp(args[i], L"--detail") && i + 1 < argc) detail = agentfiles::utf8(args[++i]);
        else if (!wcscmp(args[i], L"--session") && i + 1 < argc) session = ascii(args[++i]);
        else if (!wcscmp(args[i], L"--folder") && i + 1 < argc) folder = args[++i];
        else if (!wcscmp(args[i], L"--name") && i + 1 < argc) name = agentfiles::utf8(args[++i]);
    }
    LocalFree(args);

    if (command == "add") {
        agentfiles::addCustomAgent(agent, name.empty() ? agent : name);
        return 0;
    }
    if (command == "remove") {
        agentfiles::removeCustomAgent(agent);
        return 0;
    }
    if (command == "list") {
        auto list = agentfiles::readCustomAgents();
        std::string out = "Custom agents:\n";
        for (auto& a : list) out += "  " + a.id + "\t" + a.name + "\n";
        print(out);
        return 0;
    }
    if (command == "report" || !state.empty()) {
        return reportDirect(agent, state, detail, session, folder, name);
    }
    return 0;
}
