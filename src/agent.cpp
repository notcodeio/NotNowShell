// NotNowAgent.exe: the hook program of the AI agent status (agents_model.hpp explains the scheme).
//   --hook <state>   Claude Code runs this on its events with the event as JSON on standard input. It writes the session's
//                    record into %LOCALAPPDATA%\NotNow\agents (or removes it on "end") and exits at once. It never fails
//                    the agent: whatever happens, the exit code is 0 and nothing is printed. Every event also renews the
//                    agent's "last signal" (agents\seen\<agent>: a file time only); the card's test event (session
//                    `notnow-test`) only leaves a probe file next to it.
//   report           Direct report from CLI/scripts: `report --status <working|waiting|done|end> [--agent <id>] [--pid <n>]`
//   add / remove     `add --agent <id> [--name <name>]`, `remove --agent <id>`; `list` prints the custom agents; `--help` the usage
// Only the state and the name of the tool are recorded: never the text of a prompt, a command or a file name (agents_model.hpp).
// In a console the output and the error messages go to that console (the program is a GUI program: a hook has no console).
// The card (agents_card.cpp) installs and removes the hooks itself; this program only writes records.
#include <windows.h>
#include <shellapi.h>
#include "agents_install.hpp"
#include <tlhelp32.h>
#include <string>
#include <vector>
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
// The top-level window that has the keyboard now: the last resort for the window of a session.
static HWND typingWindow() {
    HWND w = GetForegroundWindow();
    return w ? GetAncestor(w, GA_ROOTOWNER) : nullptr;
}
static std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}
struct Ancestor {
    DWORD pid;
    std::wstring exe;
};
// The parents of this process, nearest first (stops where a pid was reused: a parent must be older than its child).
static std::vector<Ancestor> ancestors() {
    std::vector<Ancestor> chain;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return chain;
    std::vector<PROCESSENTRY32W> all;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) all.push_back(e);
    CloseHandle(snap);
    auto find = [&](DWORD pid) -> const PROCESSENTRY32W* {
        for (auto& p : all)
            if (p.th32ProcessID == pid) return &p;
        return nullptr;
    };
    DWORD child = GetCurrentProcessId();
    auto childStart = agentfiles::processStartOf(child);
    for (int depth = 0; depth < 12; ++depth) {
        auto self = find(child);
        if (!self || !self->th32ParentProcessID) break;
        auto parent = find(self->th32ParentProcessID);
        if (!parent) break;
        auto parentStart = agentfiles::processStartOf(parent->th32ProcessID);
        if (parentStart && childStart && parentStart > childStart) break;
        chain.push_back({parent->th32ProcessID, lower(parent->szExeFile)});
        child = parent->th32ProcessID;
        childStart = parentStart;
    }
    return chain;
}
static bool isShell(const std::wstring& exe) {
    for (auto name : {L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"bash.exe", L"sh.exe", L"zsh.exe", L"wsl.exe", L"env.exe", L"nu.exe", L"fish.exe"})
        if (exe == name) return true;
    return false;
}
static bool isHost(const std::wstring& exe) {
    for (auto name : {L"explorer.exe", L"windowsterminal.exe", L"conhost.exe", L"openconsole.exe", L"wt.exe", L"services.exe", L"svchost.exe", L"notnow.exe", L"code.exe"})
        if (exe == name) return true;
    return false;
}
// The agent's own process: the nearest parent that is not a shell (a hook runs in a shell started by the agent). 0 = not known.
static DWORD agentProcess() {
    for (auto& a : ancestors()) {
        if (isShell(a.exe)) continue;
        return isHost(a.exe) ? 0 : a.pid;
    }
    return 0;
}
struct WindowSearch {
    DWORD pid;
    HWND found;
};
static BOOL CALLBACK findWindowOf(HWND w, LPARAM param) {
    auto* search = (WindowSearch*)param;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != search->pid || !IsWindowVisible(w) || GetWindow(w, GW_OWNER) || (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    if (GetWindowTextLengthW(w) == 0) return TRUE;
    search->found = w;
    return FALSE;
}
// The window of the terminal the agent runs in: the first parent process that has a window (the terminal; explorer is not one).
// Nothing is guessed from what is in front: a script in the background must not take the browser the user looks at.
static HWND ancestorWindow() {
    for (auto& a : ancestors()) {
        if (a.exe == L"explorer.exe") continue;
        WindowSearch search{a.pid, nullptr};
        EnumWindows(findWindowOf, (LPARAM)&search);
        if (search.found) return search.found;
    }
    return nullptr;
}
static bool consoleOut = false;
static void print(const std::string& text) {
    if (text.empty()) return;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD put = 0;
    if (out && out != INVALID_HANDLE_VALUE) WriteFile(out, text.data(), (DWORD)text.size(), &put, nullptr);
}
// A GUI program has no console of its own: a command typed in cmd/PowerShell gets the console of that shell for its messages.
static void attachConsole() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    consoleOut = true;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) { // not redirected to a file or a pipe: write to the console itself
        HANDLE con = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (con != INVALID_HANDLE_VALUE) SetStdHandle(STD_OUTPUT_HANDLE, con);
    }
}
static int fail(const std::string& text) {
    print(text + "\nTry: notnow-agent.exe --help\n");
    return 1;
}
static const char* usage =
    "NotNow agent helper\n"
    "  notnow-agent.exe report --agent <id> --status <working|waiting|done|idle|end> [--folder <dir>] [--session <id>] [--pid <n>]\n"
    "  notnow-agent.exe add --agent <id> [--name <name>]   put an agent of your own on the card\n"
    "  notnow-agent.exe remove --agent <id>\n"
    "  notnow-agent.exe list                               the agents of your own\n"
    "Only the state is recorded (and, from the hooks, the name of the tool): never prompts, commands or file names.\n"
    "--pid: the process of the agent; the session ends when it exits. An id has letters a-z, digits, '-' and '_'.\n"
    "Exit code 0 = done, 1 = wrong arguments (a shell does not wait for this program: Start-Process -Wait shows the code).\n";
static int hook(const std::string& stateName, const agents::AgentSpec& spec) {
    print(agents::hookOutput(spec, stateName == "done" ? "Stop" : "")); // first: whatever happens below, the agent gets its answer
    std::string input = readInput();
    agents::Json event;
    if (!agents::parse(input, event) || event.type != agents::Json::Object) return 0;
    auto info = agents::eventInfo(event, spec);
    if (agents::isTestSession(info.session)) { // "Test connection" of the card: answer with a probe, no record, no signal
        agentfiles::touch(agentfiles::probeFile(spec.id));
        return 0;
    }
    auto session = agents::fileNameOf(info.session);
    if (session.empty()) return 0;
    auto dir = agentfiles::recordsFolder();
    if (dir.empty()) return 0;
    agentfiles::markSeen(spec.id); // the agent's "last signal": a file time, nothing else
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
    record.dismissed = agents::stillDismissed(record.dismissed, changed);
    if (!info.detail.empty() && (record.state != agents::State::Done || changed)) record.detail = info.detail;
    if (record.state == agents::State::Done && changed) record.detail.clear(); // a finished turn shows when it finished, not the last tool
    if (!known || !record.pid || !agentfiles::processAlive(record.pid, record.pidStarted)) {
        if (DWORD pid = agentProcess()) {
            record.pid = pid;
            record.pidStarted = agentfiles::processStartOf(pid);
        }
    }
    // The window is the terminal the agent runs in (a parent process). Only without one, the window that has the keyboard at the
    // prompt (or when the record has none) is used.
    if (HWND w = ancestorWindow()) record.window = (unsigned long long)(UINT_PTR)w;
    else if (info.eventName == "UserPromptSubmit" || !record.window || !IsWindow((HWND)(UINT_PTR)record.window))
        if (HWND w = typingWindow()) record.window = (unsigned long long)(UINT_PTR)w;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    record.time = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    if (changed || !record.since) record.since = record.time;
    writeAtomic(file, agents::format(record));
    return 0;
}
static bool validId(const std::string& id) {
    if (id.empty() || id.size() > 40) return false;
    for (unsigned char c : id)
        if (!((isalnum(c) && c < 128) || c == '-' || c == '_')) return false;
    return true;
}
static int reportDirect(const std::string& agent, const std::string& statusName, unsigned long long pidArg,
                        const std::string& sessionArg, const std::wstring& folderArg) {
    if (!validId(agent)) return fail("Wrong --agent: use letters a-z, digits, '-' and '_'.");
    agents::State incoming = agents::State::Idle;
    if (statusName.empty()) return fail("Missing --status.");
    if (statusName != "end" && !agents::stateFrom(statusName, incoming)) return fail("Wrong --status '" + statusName + "': use working, waiting, done, idle or end.");
    // A report never makes an agent of your own: only `add` does, so a typo in --agent leaves nothing in the card's list.
    // Without --session the key is the agent and the folder: the parent process is a new short-lived shell on every call, so
    // keying by it made one file (one card row) per call for the same session.
    std::wstring keyFolder = folderArg;
    if (keyFolder.empty()) {
        wchar_t cwd[MAX_PATH]{};
        if (GetCurrentDirectoryW(MAX_PATH, cwd)) keyFolder = cwd;
    }
    std::string session = sessionArg.empty() ? agents::reportSessionId(agent, agentfiles::utf8(keyFolder)) : sessionArg;
    session = agents::fileNameOf(session);
    if (session.empty()) return fail("Wrong --session.");

    auto dir = agentfiles::recordsFolder();
    if (dir.empty()) return fail("The folder %LOCALAPPDATA%\\NotNow\\agents is not available.");
    auto file = dir + L"\\" + wide(session) + L".txt";

    if (statusName == "end") {
        DeleteFileW(file.c_str());
        return 0;
    }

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

    record.detail.clear(); // only a hook knows the tool; a report says nothing but the state

    if (pidArg) {
        record.pid = pidArg;
        record.pidStarted = agentfiles::processStartOf((unsigned long)pidArg);
    }
    // The window of an existing session stays; a new one gets the terminal the script runs in, and only then what is in front.
    if (!record.window || !IsWindow((HWND)(UINT_PTR)record.window)) {
        if (HWND w = ancestorWindow()) record.window = (unsigned long long)(UINT_PTR)w;
        else if (HWND w = typingWindow()) record.window = (unsigned long long)(UINT_PTR)w;
    }

    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    record.time = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    if (!known || record.state != before || !record.since) record.since = record.time;
    record.dismissed = agents::stillDismissed(record.dismissed, !known || record.state != before);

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

    attachConsole();
    std::string command, state, agent = "custom", session, name;
    std::wstring folder;
    unsigned long long pidArg = 0;
    for (int i = 1; i < argc; ++i) {
        if (!wcscmp(args[i], L"report") || !wcscmp(args[i], L"--report")) command = "report";
        else if (!wcscmp(args[i], L"add") || !wcscmp(args[i], L"--add")) command = "add";
        else if (!wcscmp(args[i], L"remove") || !wcscmp(args[i], L"--remove")) command = "remove";
        else if (!wcscmp(args[i], L"list") || !wcscmp(args[i], L"--list")) command = "list";
        else if (!wcscmp(args[i], L"--status") && i + 1 < argc) state = ascii(args[++i]);
        else if (!wcscmp(args[i], L"--agent") && i + 1 < argc) agent = ascii(args[++i]);
        else if (!wcscmp(args[i], L"--detail") && i + 1 < argc) ++i; // accepted and ignored: no text of a prompt or command is stored
        else if (!wcscmp(args[i], L"--pid") && i + 1 < argc) pidArg = _wcstoui64(args[++i], nullptr, 10);
        else if (!wcscmp(args[i], L"--help") || !wcscmp(args[i], L"-h") || !wcscmp(args[i], L"/?")) command = "help";
        else if (!wcscmp(args[i], L"--session") && i + 1 < argc) session = ascii(args[++i]);
        else if (!wcscmp(args[i], L"--folder") && i + 1 < argc) folder = args[++i];
        else if (!wcscmp(args[i], L"--name") && i + 1 < argc) name = agentfiles::utf8(args[++i]);
    }
    LocalFree(args);

    if (command == "help") {
        print(usage);
        return 0;
    }
    if (command == "add") {
        if (!validId(agent)) return fail("Wrong --agent: use letters a-z, digits, '-' and '_'.");
        agentfiles::addCustomAgent(agent, name.empty() ? agent : name);
        print("Added: " + agent + "\n");
        return 0;
    }
    if (command == "remove") {
        if (!validId(agent)) return fail("Wrong --agent: use letters a-z, digits, '-' and '_'.");
        print(agentfiles::removeCustomAgent(agent) ? "Removed: " + agent + "\n" : "No such agent: " + agent + "\n");
        return 0;
    }
    if (command == "list") {
        auto list = agentfiles::readCustomAgents();
        std::string out = list.empty() ? "No agents of your own.\n" : "Agents of your own:\n";
        for (auto& a : list) out += "  " + a.id + "\t" + a.name + "\n";
        print(out);
        return 0;
    }
    if (command == "report" || !state.empty()) {
        auto code = reportDirect(agent, state, pidArg, session, folder);
        if (consoleOut && !code) print("Reported: " + agent + " " + state + "\n");
        return code;
    }
    return fail("Nothing to do.");
}
