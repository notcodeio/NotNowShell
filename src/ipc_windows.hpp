#pragma once
// Part of windows.cpp: answers IPC queries, publishes window events, and arms [binds].
#include "ipc_protocol.hpp"
#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

static_assert(ipc::Launch == Launch && ipc::ToggleTile == ToggleTile && ipc::FocusNext == FocusNext &&
                  ipc::FocusLeft == FocusLeft && ipc::SwapLeft == SwapLeft && ipc::Workspace == Workspace &&
                  ipc::MoveWorkspace == MoveWorkspace && ipc::Quit == Quit && ipc::Scratchpad == Scratchpad &&
                  ipc::DisableTiling == DisableTiling && ipc::TogglePin == TogglePin,
              "ipc command numbers must stay equal to Command in common.hpp");

static std::string ipcWideToUtf8(std::wstring_view text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}
static std::wstring ipcUtf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), out.data(), n);
    return out;
}
static void ipcEmit(const std::string& json, unsigned bit) {
    using Fn = void (*)(const char*, unsigned);
    static Fn publish = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        publish = (Fn)GetProcAddress(GetModuleHandleW(nullptr), "IpcPublish");
    }
    if (publish) publish(json.c_str(), bit);
}
static const char* ipcLayoutName() {
    if (groupTiling) return "groups";
    if (ribbonTiling) return "ribbon";
    if (smartTiling) return "smart";
    switch (mode) {
        case layout::Mode::Grid: return "grid";
        case layout::Mode::Columns: return "columns";
        case layout::Mode::Monocle: return "monocle";
        default: return "master";
    }
}
static int ipcMonitorIndex(HMONITOR monitor) {
    if (!monitor) return 0;
    for (size_t i = 0; i < monitors.size(); ++i)
        if (monitors[i] == monitor) return (int)i + 1;
    return 0;
}

struct IpcLiveBind {
    int id = 0;
    std::string keys;
    std::string command;
    bool ipc = false;
    ipc::Request request;
};
static std::vector<IpcLiveBind> ipcLiveBinds;

struct IpcSeen {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    RECT rect{};
    int space = 0;
    int monitor = 0;
    bool floating = false, pinned = false, hidden = false, minimized = false, focused = false;
    int scratchpad = 0;
    std::string process;
};

static std::string ipcWindowObject(const IpcSeen& seen) {
    wchar_t cls[256]{};
    if (IsWindow(seen.hwnd)) GetClassNameW(seen.hwnd, cls, 256);
    std::string process = seen.process;
    if (process.empty()) process = ipcWideToUtf8(processName(seen.pid));
    std::string json = "{\"id\":";
    ipc::appendJsonString(json, std::to_string((unsigned long long)(uintptr_t)seen.hwnd));
    json += ",\"title\":";
    ipc::appendJsonString(json, IsWindow(seen.hwnd) ? ipcWideToUtf8(title(seen.hwnd)) : std::string());
    json += ",\"class\":";
    ipc::appendJsonString(json, ipcWideToUtf8(cls));
    json += ",\"process\":";
    ipc::appendJsonString(json, process);
    json += ",\"workspace\":" + std::to_string(seen.space + 1);
    json += ",\"monitor\":" + std::to_string(seen.monitor);
    json += ",\"focused\":";
    json += seen.focused ? "true" : "false";
    json += ",\"floating\":";
    json += seen.floating ? "true" : "false";
    json += ",\"pinned\":";
    json += seen.pinned ? "true" : "false";
    json += ",\"hidden\":";
    json += seen.hidden ? "true" : "false";
    json += ",\"minimized\":";
    json += seen.minimized ? "true" : "false";
    json += ",\"scratchpad\":" + std::to_string(seen.scratchpad);
    json += ",\"x\":" + std::to_string(seen.rect.left);
    json += ",\"y\":" + std::to_string(seen.rect.top);
    json += ",\"width\":" + std::to_string(seen.rect.right - seen.rect.left);
    json += ",\"height\":" + std::to_string(seen.rect.bottom - seen.rect.top);
    json += "}";
    return json;
}
static IpcSeen ipcDescribe(const Client& client, HWND front) {
    IpcSeen seen;
    seen.hwnd = client.w;
    seen.pid = client.pid;
    seen.space = client.space;
    seen.floating = client.floating;
    seen.pinned = client.pinned;
    seen.hidden = client.hidden || client.space != current;
    seen.minimized = IsIconic(client.w) != 0;
    seen.scratchpad = client.scratchpad;
    seen.focused = client.w == front && !seen.hidden;
    if (FAILED(DwmGetWindowAttribute(client.w, DWMWA_EXTENDED_FRAME_BOUNDS, &seen.rect, sizeof seen.rect)))
        GetWindowRect(client.w, &seen.rect);
    HMONITOR monitor = client.monitorOverride ? client.monitorOverride : MonitorFromWindow(client.w, MONITOR_DEFAULTTONEAREST);
    seen.monitor = ipcMonitorIndex(monitor);
    return seen;
}
static std::string ipcMonitorArray() {
    std::string json = "[";
    bool first = true;
    for (size_t i = 0; i < monitors.size(); ++i) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof info;
        if (!GetMonitorInfoW(monitors[i], &info)) continue;
        if (!first) json += ',';
        first = false;
        json += "{\"index\":" + std::to_string(i + 1);
        json += ",\"name\":";
        ipc::appendJsonString(json, ipcWideToUtf8(info.szDevice));
        json += ",\"primary\":";
        json += (info.dwFlags & MONITORINFOF_PRIMARY) ? "true" : "false";
        json += ",\"x\":" + std::to_string(info.rcMonitor.left);
        json += ",\"y\":" + std::to_string(info.rcMonitor.top);
        json += ",\"width\":" + std::to_string(info.rcMonitor.right - info.rcMonitor.left);
        json += ",\"height\":" + std::to_string(info.rcMonitor.bottom - info.rcMonitor.top);
        json += "}";
    }
    json += "]";
    return json;
}
static std::string ipcSnapshot(int kind) {
    HWND front = GetForegroundWindow();
    if (front) front = GetAncestor(front, GA_ROOT);
    std::vector<IpcSeen> windows;
    for (auto& client : clients)
        if (valid(client)) {
            auto seen = ipcDescribe(client, front);
            seen.process = ipcWideToUtf8(processName(client.pid));
            windows.push_back(std::move(seen));
        }
    std::string json = "{\"ipc\":1,\"success\":true";
    if (kind == ipc::SnapTree || kind == ipc::SnapWindows || kind == ipc::SnapWorkspaces) {
        json += ",\"focused_workspace\":" + std::to_string(current + 1);
        json += ",\"tiling\":";
        json += tiling ? "true" : "false";
        json += ",\"layout\":";
        ipc::appendJsonString(json, ipcLayoutName());
    }
    if (kind == ipc::SnapTree || kind == ipc::SnapWorkspaces) {
        json += ",\"workspaces\":[";
        for (int i = 0; i < spaces; ++i) {
            if (i) json += ',';
            int count = 0;
            for (const auto& seen : windows)
                if (seen.space == i) ++count;
            json += "{\"number\":" + std::to_string(i + 1);
            json += ",\"focused\":";
            json += i == current ? "true" : "false";
            json += ",\"windows\":" + std::to_string(count);
            json += ",\"layout\":";
            ipc::appendJsonString(json, ipcLayoutName());
            json += "}";
        }
        json += "]";
    }
    if (kind == ipc::SnapTree || kind == ipc::SnapMonitors) {
        json += ",\"monitors\":";
        json += ipcMonitorArray();
    }
    if (kind == ipc::SnapTree || kind == ipc::SnapWindows) {
        json += ",\"windows\":[";
        for (size_t i = 0; i < windows.size(); ++i) {
            if (i) json += ',';
            json += ipcWindowObject(windows[i]);
        }
        json += "]";
    }
    if (kind == ipc::SnapBinds) {
        json += ",\"binds\":[";
        for (size_t i = 0; i < ipcLiveBinds.size(); ++i) {
            if (i) json += ',';
            json += "{\"keys\":";
            ipc::appendJsonString(json, ipcLiveBinds[i].keys);
            json += ",\"command\":";
            ipc::appendJsonString(json, ipcLiveBinds[i].command);
            json += ",\"ipc\":";
            json += ipcLiveBinds[i].ipc ? "true" : "false";
            json += "}";
        }
        json += "]";
    }
    json += "}";
    return json;
}

static bool ipcRegisterChord(HWND window, int id, UINT mods, UINT vk) {
    bool win = (mods & MOD_WIN) != 0;
    bool lockChord = win && vk == 'L' && (mods & ~(UINT)MOD_NOREPEAT) == MOD_WIN;
    bool hooks = keyboardHookAllowed(host.config, host.shell);
    // Same registration as bind(): a Win chord next to Explorer is taken with the hook, otherwise RegisterHotKey.
    // A bind that cannot be had is skipped. It is not silently rewritten to Ctrl+Alt.
    if (vk && win && !host.shell && !lockChord && hooks && winkeys::add(window, id, mods, vk)) return true;
    if (vk && RegisterHotKey(window, id, mods, vk)) return true;
    if (vk && win && !lockChord && hooks && winkeys::add(window, id, mods, vk)) return true;
    return false;
}
static void ipcBindScripts(const std::vector<std::pair<UINT, UINT>>& reserved) {
    for (int i = 0; i < ipc::ScriptBindMax; ++i) unbind(sink, ipc::ScriptBindFirst + i);
    ipcLiveBinds.clear();
    std::vector<std::pair<UINT, UINT>> taken = reserved;
    wchar_t keys[8192]{};
    GetPrivateProfileSectionW(L"keys", keys, 8192, host.config);
    for (const wchar_t* line = keys; *line; line += wcslen(line) + 1) {
        std::wstring entry = line;
        auto eq = entry.find(L'=');
        if (eq == std::wstring::npos) continue;
        auto name = entry.substr(0, eq);
        if (!_wcsicmp(name.c_str(), L"blocked") || !_wcsicmp(name.c_str(), L"modifier") || !_wcsicmp(name.c_str(), L"winNumbersTasks"))
            continue;
        UINT mods = 0, vk = 0;
        if (!parseHotkey(entry.substr(eq + 1), mods, vk, modifierFor(host.config, host.shell))) continue;
        std::pair<UINT, UINT> chord{mods & ~(UINT)MOD_NOREPEAT, vk};
        if (std::find(taken.begin(), taken.end(), chord) == taken.end()) taken.push_back(chord);
    }
    wchar_t section[32768]{};
    DWORD copied = GetPrivateProfileSectionW(L"binds", section, 32768, host.config);
    if (copied >= 32766) startupLog(host, L"IPC: [binds] is too long to read in full.");
    std::string text;
    for (const wchar_t* line = section; *line; line += wcslen(line) + 1) {
        text += ipcWideToUtf8(line);
        text.push_back('\n');
    }
    for (const auto& bind : ipc::parseBindLines(text)) {
        if (ipcLiveBinds.size() >= (size_t)ipc::ScriptBindMax) break;
        auto chordText = ipcUtf8ToWide(bind.chord);
        if (bind.request.kind != ipc::Kind::Shell && bind.request.kind != ipc::Kind::Exec) {
            startupLog(host, (L"IPC: ignored bind " + chordText + L" (" + ipcUtf8ToWide(bind.request.error) + L")").c_str());
            continue;
        }
        UINT mods = 0, vk = 0;
        if (chordText.empty() || !parseHotkey(chordText, mods, vk, modifierFor(host.config, host.shell)) || !safeOptionalHotkey(mods, vk)) {
            startupLog(host, (L"IPC: bind " + chordText + L" needs Win, Ctrl or Alt (or F13-F24).").c_str());
            continue;
        }
        std::pair<UINT, UINT> chord{mods & ~(UINT)MOD_NOREPEAT, vk};
        if (std::find(taken.begin(), taken.end(), chord) != taken.end()) {
            startupLog(host, (L"IPC: bind " + chordText + L" is already used.").c_str());
            continue;
        }
        int id = ipc::ScriptBindFirst + (int)ipcLiveBinds.size();
        if (!ipcRegisterChord(sink, id, mods, vk)) {
            startupLog(host, (L"IPC: could not register bind " + chordText).c_str());
            continue;
        }
        taken.push_back(chord);
        IpcLiveBind live;
        live.id = id;
        live.keys = bind.chord;
        live.command = bind.command;
        live.ipc = bind.ipc;
        live.request = bind.request;
        ipcLiveBinds.push_back(std::move(live));
    }
}
static bool ipcScriptHotkey(int id) {
    if (id < ipc::ScriptBindFirst || id >= ipc::ScriptBindFirst + ipc::ScriptBindMax) return false;
    const IpcLiveBind* found = nullptr;
    for (const auto& bind : ipcLiveBinds)
        if (bind.id == id) found = &bind;
    if (!found) return true;
    std::string event = "{\"ipc\":1,\"event\":\"binding\",\"change\":\"run\",\"keys\":";
    ipc::appendJsonString(event, found->keys);
    event += ",\"command\":";
    ipc::appendJsonString(event, found->command);
    event += "}";
    ipcEmit(event, ipc::EvBinding);
    if (found->request.kind == ipc::Kind::Exec) {
        auto wide = ipcUtf8ToWide(found->request.exec);
        std::wstring file, arguments;
        if (!scratchpad::split(wide, file, arguments, [](const std::wstring& path) {
                return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
            })) {
            startupLog(host, L"IPC: could not read the bind's program.");
            return true;
        }
        run(sink, file, arguments.empty() ? nullptr : arguments.c_str());
        return true;
    }
    int command = found->request.command;
    if (found->request.relative) {
        bool moving = command >= ipc::MoveWorkspace;
        int index = spaces ? (current + found->request.relative) % spaces : 0;
        if (index < 0) index += spaces;
        command = (moving ? ipc::MoveWorkspace : ipc::Workspace) + index;
    }
    PostMessageW(host.window, EV_COMMAND, (WPARAM)command, 0);
    return true;
}

static std::vector<IpcSeen> ipcPrevious;
static bool ipcBaseline = false;
static int ipcLastSpace = -1;
static std::string ipcLastMonitors;
static bool ipcObserving = false;

static void ipcEmitWindow(const char* change, const IpcSeen& seen, bool full) {
    std::string json = "{\"ipc\":1,\"event\":\"window\",\"change\":";
    ipc::appendJsonString(json, change);
    json += ",\"window\":";
    if (!full) {
        json += "{\"id\":";
        ipc::appendJsonString(json, std::to_string((unsigned long long)(uintptr_t)seen.hwnd));
        json += "}";
    } else
        json += ipcWindowObject(seen);
    json += "}";
    ipcEmit(json, ipc::EvWindow);
}
static std::string ipcMonitorSignature() {
    std::string signature;
    for (auto monitor : monitors) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof info;
        if (!GetMonitorInfoW(monitor, &info)) continue;
        signature += ipcWideToUtf8(info.szDevice);
        signature += ':';
        signature += std::to_string(info.rcMonitor.left);
        signature += ',';
        signature += std::to_string(info.rcMonitor.top);
        signature += ',';
        signature += std::to_string(info.rcMonitor.right);
        signature += ',';
        signature += std::to_string(info.rcMonitor.bottom);
        signature += ';';
    }
    return signature;
}
static const IpcSeen* ipcFindSeen(const std::vector<IpcSeen>& list, HWND hwnd) {
    for (const auto& seen : list)
        if (seen.hwnd == hwnd) return &seen;
    return nullptr;
}
static void ipcObserveWindows() {
    if (ipcObserving || arranging) return;
    ipcObserving = true;
    struct Guard {
        bool& flag;
        explicit Guard(bool& value) : flag(value) {}
        ~Guard() { flag = false; }
    } guard(ipcObserving);
    HWND front = GetForegroundWindow();
    if (front) front = GetAncestor(front, GA_ROOT);
    std::vector<IpcSeen> now;
    for (auto& client : clients)
        if (valid(client)) now.push_back(ipcDescribe(client, front));
    auto monitorsNow = ipcMonitorSignature();
    if (!ipcBaseline) {
        ipcPrevious = std::move(now);
        ipcBaseline = true;
        ipcLastSpace = current;
        ipcLastMonitors = std::move(monitorsNow);
        return;
    }
    bool gliding = !tileGlide.empty();
    bool workspaceSwitch = current != ipcLastSpace;
    for (const auto& old : ipcPrevious)
        if (!ipcFindSeen(now, old.hwnd)) ipcEmitWindow("close", old, false);
    bool wasFocused = false, nowFocused = false;
    for (const auto& old : ipcPrevious)
        if (old.focused) wasFocused = true;
    for (auto& seen : now) {
        if (seen.focused) nowFocused = true;
        const IpcSeen* old = ipcFindSeen(ipcPrevious, seen.hwnd);
        auto ensureProcess = [](IpcSeen& item) {
            if (item.process.empty()) item.process = ipcWideToUtf8(processName(item.pid));
        };
        if (!old) {
            ensureProcess(seen);
            ipcEmitWindow("new", seen, true);
            if (seen.focused) ipcEmitWindow("focus", seen, true);
            continue;
        }
        seen.process = old->process;
        bool geometry = !EqualRect(&old->rect, &seen.rect);
        bool state = seen.space != old->space || seen.floating != old->floating || seen.pinned != old->pinned ||
                     seen.minimized != old->minimized || seen.scratchpad != old->scratchpad;
        bool hiddenAlone = seen.hidden != old->hidden && !workspaceSwitch && seen.space == old->space;
        bool moved = state || hiddenAlone || (geometry && !gliding);
        if (moved || (seen.focused && !old->focused)) ensureProcess(seen);
        if (moved) ipcEmitWindow("move", seen, true);
        else if (gliding && geometry) seen.rect = old->rect;
        if (seen.focused && !old->focused) ipcEmitWindow("focus", seen, true);
    }
    if (wasFocused && !nowFocused) ipcEmit("{\"ipc\":1,\"event\":\"window\",\"change\":\"focus\",\"window\":null}", ipc::EvWindow);
    if (workspaceSwitch) {
        std::string json = "{\"ipc\":1,\"event\":\"workspace\",\"change\":\"focus\",\"current\":" + std::to_string(current + 1);
        json += ",\"previous\":" + std::to_string(ipcLastSpace + 1);
        json += ",\"tiling\":";
        json += tiling ? "true" : "false";
        json += ",\"layout\":";
        ipc::appendJsonString(json, ipcLayoutName());
        json += "}";
        ipcEmit(json, ipc::EvWorkspace);
    }
    if (monitorsNow != ipcLastMonitors) ipcEmit("{\"ipc\":1,\"event\":\"monitor\",\"change\":\"changed\"}", ipc::EvMonitor);
    ipcPrevious = std::move(now);
    ipcLastSpace = current;
    ipcLastMonitors = std::move(monitorsNow);
}

extern "C" __declspec(dllexport) char* IpcSnapshot(int kind) {
    if (!sink || GetCurrentThreadId() != GetWindowThreadProcessId(sink, nullptr)) return nullptr;
    if (kind != ipc::SnapTree && kind != ipc::SnapWindows && kind != ipc::SnapWorkspaces && kind != ipc::SnapMonitors &&
        kind != ipc::SnapBinds)
        return nullptr;
    auto json = ipcSnapshot(kind);
    auto mem = (char*)LocalAlloc(LMEM_FIXED, json.size() + 1);
    if (!mem) return nullptr;
    memcpy(mem, json.data(), json.size());
    mem[json.size()] = '\0';
    return mem;
}
