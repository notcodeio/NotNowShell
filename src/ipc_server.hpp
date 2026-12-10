#pragma once
// Local IPC: a named pipe for `NotNow.exe msg ...` and for subscribers.
// Included from main.cpp. The tiler fills queries (IpcSnapshot in ipc_windows.hpp).
#include "common.hpp"
#include "ipc_protocol.hpp"
#include "scratchpad.hpp"
#include "version.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string_view>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <sddl.h>
#include <thread>
#include <vector>

namespace ipc {
constexpr UINT Message = WM_APP + 94; // main.cpp window proc

static_assert(Launch == ::Launch && ToggleTile == ::ToggleTile && ToggleFloat == ::ToggleFloat && FocusNext == ::FocusNext &&
                  FocusPrevious == ::FocusPrevious && NextLayout == ::NextLayout && GrowMaster == ::GrowMaster &&
                  ShrinkMaster == ::ShrinkMaster && ShowSettings == ::ShowSettings && ReloadConfig == ::ReloadConfig &&
                  OpenFiles == ::OpenFiles && OpenSound == ::OpenSound && OpenNetwork == ::OpenNetwork && OpenPower == ::OpenPower &&
                  LayoutMaster == ::LayoutMaster && LayoutGrid == ::LayoutGrid && LayoutColumns == ::LayoutColumns &&
                  LayoutMonocle == ::LayoutMonocle && LayoutSmart == ::LayoutSmart && LayoutRibbon == ::LayoutRibbon &&
                  LayoutGroups == ::LayoutGroups && FocusLeft == ::FocusLeft && SwapLeft == ::SwapLeft && SwapDown == ::SwapDown &&
                  UndoTiling == ::UndoTiling && MinimizeManaged == ::MinimizeManaged && Scratchpad == ::Scratchpad &&
                  Scratchpad3 == ::Scratchpad3 && TogglePin == ::TogglePin && DisableTiling == ::DisableTiling &&
                  Workspace == ::Workspace && MoveWorkspace == ::MoveWorkspace && Quit == ::Quit,
              "ipc command numbers must stay equal to Command in common.hpp");
} // namespace ipc

namespace {
constexpr wchar_t IpcPipeName[] = L"\\\\.\\pipe\\NotNow.IPC";
constexpr int IpcSlots = 8;

struct IpcSub {
    HANDLE wake = nullptr;
    unsigned mask = 0;
    std::deque<std::string> queue;
    bool dead = false;
};

struct IpcSlot {
    bool occupied = false;
    uint32_t generation = 0;
    bool done = false;
    std::string request;
    std::string response;
    std::condition_variable cv;
};

struct IpcState {
    HWND window = nullptr;
    std::wstring config;
    bool started = false;
    std::atomic<bool> stopping{false};
    std::atomic<uintptr_t> listening{0};
    PSECURITY_DESCRIPTOR sd = nullptr;
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
    std::vector<unsigned char> sid;
    std::mutex mu;
    IpcSlot slots[IpcSlots];
    std::mutex subsMu;
    std::vector<std::shared_ptr<IpcSub>> subs;
    std::mutex threadsMu;
    std::thread listener;
    std::vector<std::thread> workers;
};

IpcState& ipcState() {
    static IpcState state;
    return state;
}

std::wstring ipcUtf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), out.data(), n);
    return out;
}

std::string ipcWideToUtf8(std::wstring_view text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}

bool ipcBuildSecurity() {
    auto& state = ipcState();
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD len = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &len);
    std::vector<unsigned char> buf(len ? len : 1);
    bool ok = len && GetTokenInformation(token, TokenUser, buf.data(), len, &len);
    CloseHandle(token);
    if (!ok) return false;
    auto* user = (TOKEN_USER*)buf.data();
    DWORD sidLen = GetLengthSid(user->User.Sid);
    state.sid.resize(sidLen);
    if (!CopySid(sidLen, state.sid.data(), user->User.Sid)) return false;
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(state.sid.data(), &text)) return false;
    // GA, not only read/write: a client also has to set message mode on the pipe. Still this user alone.
    std::wstring sddl = std::wstring(L"D:(A;;GA;;;") + text + L")S:(ML;;NW;;;ME)";
    LocalFree(text);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    state.sd = sd;
    state.security = {sizeof(SECURITY_ATTRIBUTES), sd, FALSE};
    return true;
}

bool ipcSameUser(HANDLE pipe) {
    if (!ImpersonateNamedPipeClient(pipe)) return false;
    HANDLE token = nullptr;
    bool opened = OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, FALSE, &token) != 0;
    RevertToSelf();
    if (!opened) return false;
    DWORD len = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &len);
    std::vector<unsigned char> buf(len ? len : 1);
    bool ok = len && GetTokenInformation(token, TokenUser, buf.data(), len, &len);
    if (!ok) {
        CloseHandle(token);
        return false;
    }
    auto* user = (TOKEN_USER*)buf.data();
    bool same = EqualSid(user->User.Sid, ipcState().sid.data()) != 0;
    CloseHandle(token);
    return same;
}

HANDLE ipcCreatePipe() {
    return CreateNamedPipeW(IpcPipeName, PIPE_ACCESS_DUPLEX,
                            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 16,
                            256 * 1024, (DWORD)ipc::MaxMessage, 0, &ipcState().security);
}

bool ipcReadMessage(HANDLE pipe, std::string& out) {
    out.clear();
    char buf[8192];
    for (;;) {
        DWORD read = 0;
        BOOL ok = ReadFile(pipe, buf, sizeof buf, &read, nullptr);
        if (read) {
            if (out.size() + read > ipc::MaxMessage) return false;
            out.append(buf, buf + read);
        }
        if (ok) return !out.empty();
        if (GetLastError() != ERROR_MORE_DATA) return false;
    }
}

bool ipcWriteMessage(HANDLE pipe, const std::string& message) {
    if (message.empty() || message.size() > 1024 * 1024) return false;
    DWORD wrote = 0;
    return WriteFile(pipe, message.data(), (DWORD)message.size(), &wrote, nullptr) && wrote == message.size();
}

int ipcResolve(const ipc::Request& request, std::string& error) {
    int command = request.command;
    bool moving = command >= ipc::MoveWorkspace && command < ipc::MoveWorkspace + 9;
    bool workspace = moving || (command >= ipc::Workspace && command < ipc::Workspace + 9);
    int count = std::clamp((int)GetPrivateProfileIntW(L"windows", L"workspaces", 5, ipcState().config.c_str()), 1, 9);
    if (request.relative) {
        moving = command >= ipc::MoveWorkspace;
        int current = (int)(UINT_PTR)GetPropW(ipcState().window, L"NotNow.CurrentSpace");
        if (current < 1 || current > count) current = 1;
        int index = (current - 1 + request.relative) % count;
        if (index < 0) index += count;
        return (moving ? ipc::MoveWorkspace : ipc::Workspace) + index;
    }
    if (workspace) {
        int index = moving ? command - ipc::MoveWorkspace : command - ipc::Workspace;
        if (index < 0 || index >= count) {
            error = "that workspace is not open";
            return 0;
        }
    }
    return command;
}

std::string ipcPerform(const std::string& message) {
    auto request = ipc::parseJson(message);
    if (request.kind == ipc::Kind::Error) return ipc::errorJson(request.error);
    if (request.kind == ipc::Kind::Help) return ipc::errorJson("ask NotNow.exe msg help");
    if (request.kind == ipc::Kind::Subscribe) return ipc::errorJson("subscribe stays on its own connection");
    if (request.kind == ipc::Kind::Query) {
        if (request.query == "ping") return ipc::okJson();
        if (request.query == "version") {
            std::string json = "{\"ipc\":1,\"success\":true,\"version\":";
            ipc::appendJsonString(json, ipcWideToUtf8(product::Version));
            json += "}";
            return json;
        }
        int kind = request.query == "tree"        ? ipc::SnapTree
                   : request.query == "windows"   ? ipc::SnapWindows
                   : request.query == "workspaces" ? ipc::SnapWorkspaces
                   : request.query == "monitors"  ? ipc::SnapMonitors
                   : request.query == "binds"     ? ipc::SnapBinds
                                                  : 0;
        if (!kind) return ipc::errorJson("unknown query");
        auto module = GetModuleHandleW(L"windows.dll");
        auto snapshot = module ? (char* (*)(int))GetProcAddress(module, "IpcSnapshot") : nullptr;
        if (!snapshot) return ipc::errorJson("windows are not available");
        char* text = snapshot(kind);
        if (!text) return ipc::errorJson("could not read the windows");
        std::string json = text;
        LocalFree(text);
        return json;
    }
    if (request.kind == ipc::Kind::Exec) {
        auto wide = ipcUtf8ToWide(request.exec);
        std::wstring file, args;
        if (wide.empty() || !scratchpad::split(wide, file, args, [](const std::wstring& path) {
                return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
            }))
            return ipc::errorJson("could not read the program");
        if (!run(ipcState().window, file, args.empty() ? nullptr : args.c_str()))
            return ipc::errorJson("could not start the program");
        return ipc::okJson();
    }
    std::string error;
    int command = ipcResolve(request, error);
    if (!error.empty()) return ipc::errorJson(error);
    if (ipc::windowsCommand(command) && GetPropW(ipcState().window, GameProperty))
        return ipc::errorJson("a fullscreen game is in front");
    if (!PostMessageW(ipcState().window, EV_COMMAND, (WPARAM)command, 0)) return ipc::errorJson("could not reach the shell");
    return ipc::okJson();
}

std::string ipcCall(const std::string& message) {
    auto& state = ipcState();
    std::unique_lock lock(state.mu);
    if (state.stopping) return ipc::errorJson("shutting down");
    int index = -1;
    for (int i = 0; i < IpcSlots; ++i)
        if (!state.slots[i].occupied) {
            index = i;
            break;
        }
    if (index < 0) return ipc::errorJson("too many ipc clients");
    auto& slot = state.slots[index];
    slot.occupied = true;
    uint32_t generation = ++slot.generation;
    slot.done = false;
    slot.request = message;
    slot.response.clear();
    lock.unlock();
    if (!PostMessageW(state.window, ipc::Message, (WPARAM)index, (LPARAM)generation)) {
        std::lock_guard guard(state.mu);
        if (slot.generation == generation) slot.occupied = false;
        return ipc::errorJson("could not reach the shell");
    }
    lock.lock();
    slot.cv.wait_for(lock, std::chrono::seconds(3), [&] { return slot.generation != generation || slot.done; });
    std::string response = slot.generation == generation && slot.done ? slot.response
                                                                      : ipc::errorJson(state.stopping ? "shutting down" : "timed out");
    if (slot.generation == generation) ++slot.generation;
    slot.occupied = false;
    return response;
}

void ipcSubscribe(HANDLE pipe, unsigned mask) {
    auto sub = std::make_shared<IpcSub>();
    sub->wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    sub->mask = mask ? mask : ipc::EvAll;
    if (!sub->wake) return;
    {
        std::lock_guard lock(ipcState().subsMu);
        ipcState().subs.push_back(sub);
    }
    while (!ipcState().stopping) {
        WaitForSingleObject(sub->wake, 500);
        std::vector<std::string> batch;
        {
            std::lock_guard lock(ipcState().subsMu);
            if (sub->dead || ipcState().stopping) break;
            while (!sub->queue.empty()) {
                batch.push_back(std::move(sub->queue.front()));
                sub->queue.pop_front();
            }
        }
        bool broken = false;
        for (const auto& event : batch)
            if (!ipcWriteMessage(pipe, event)) broken = true;
        if (broken) break;
    }
    {
        std::lock_guard lock(ipcState().subsMu);
        sub->dead = true;
        auto& list = ipcState().subs;
        list.erase(std::remove(list.begin(), list.end(), sub), list.end());
    }
    CloseHandle(sub->wake);
}

void ipcServe(HANDLE pipe) {
    std::string message;
    while (!ipcState().stopping && ipcReadMessage(pipe, message)) {
        auto request = ipc::parseJson(message);
        if (request.kind == ipc::Kind::Error) {
            ipcWriteMessage(pipe, ipc::errorJson(request.error));
            break;
        }
        if (request.kind == ipc::Kind::Subscribe) {
            if (!ipcWriteMessage(pipe, ipc::okJson())) break;
            ipcSubscribe(pipe, request.events);
            break;
        }
        std::string reply;
        if (request.kind == ipc::Kind::Query && (request.query == "ping" || request.query == "version")) reply = ipcPerform(message);
        else reply = ipcCall(message);
        if (!ipcWriteMessage(pipe, reply)) break;
    }
    CloseHandle(pipe);
}

void ipcListen() {
    auto& state = ipcState();
    while (!state.stopping) {
        HANDLE pipe = ipcCreatePipe();
        if (pipe == INVALID_HANDLE_VALUE) {
            if (state.stopping) break;
            OutputDebugStringW(L"NotNow Shell: IPC pipe was not created.\n");
            Sleep(200);
            continue;
        }
        state.listening.store((uintptr_t)pipe);
        if (state.stopping) {
            uintptr_t owned = (uintptr_t)pipe;
            if (state.listening.compare_exchange_strong(owned, 0)) CloseHandle(pipe);
            break;
        }
        BOOL connected = ConnectNamedPipe(pipe, nullptr);
        DWORD error = GetLastError();
        uintptr_t owned = (uintptr_t)pipe;
        if (!state.listening.compare_exchange_strong(owned, 0)) {
            // stop() closed this instance to unblock ConnectNamedPipe.
            if (state.stopping) break;
            continue;
        }
        if (state.stopping) {
            CloseHandle(pipe);
            break;
        }
        if ((!connected && error != ERROR_PIPE_CONNECTED) || !ipcSameUser(pipe)) {
            CloseHandle(pipe);
            continue;
        }
        std::lock_guard lock(state.threadsMu);
        state.workers.emplace_back([pipe] {
            try {
                ipcServe(pipe);
            } catch (...) {
                CloseHandle(pipe);
            }
        });
    }
}

bool ipcOutputHandle(HANDLE& out) {
    auto usable = [](HANDLE handle) {
        if (!handle || handle == INVALID_HANDLE_VALUE) return false;
        DWORD type = GetFileType(handle);
        return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE || type == FILE_TYPE_CHAR;
    };
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (usable(out)) return true;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return false;
    SetConsoleOutputCP(CP_UTF8);
    out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    return usable(out);
}

void ipcWriteOut(const std::string& text) {
    std::string line = text;
    if (line.empty() || line.back() != '\n') line.push_back('\n');
    HANDLE out = nullptr;
    if (ipcOutputHandle(out)) {
        DWORD wrote = 0;
        WriteFile(out, line.data(), (DWORD)line.size(), &wrote, nullptr);
        if (out != GetStdHandle(STD_OUTPUT_HANDLE)) CloseHandle(out);
        return;
    }
    auto wide = ipcUtf8ToWide(line);
    if (wide.size() > 1800) wide.resize(1800);
    if (!wide.empty()) MessageBoxW(nullptr, wide.c_str(), L"NotNow", MB_OK);
}

bool ipcReplyOk(const std::string& json) {
    auto key = json.find("\"success\"");
    if (key == std::string::npos) return false;
    auto yes = json.find("true", key);
    auto no = json.find("false", key);
    return yes != std::string::npos && (no == std::string::npos || yes < no);
}

HANDLE ipcOpenClient() {
    for (int attempt = 0; attempt < 40; ++attempt) {
        HANDLE pipe = CreateFileW(IpcPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) return pipe;
        if (GetLastError() != ERROR_PIPE_BUSY) return INVALID_HANDLE_VALUE;
        if (!WaitNamedPipeW(IpcPipeName, 200)) return INVALID_HANDLE_VALUE;
    }
    return INVALID_HANDLE_VALUE;
}
} // namespace

namespace ipc {
inline void publish(const std::string& json, unsigned bit) {
    if (!bit || json.empty()) return;
    std::lock_guard lock(ipcState().subsMu);
    for (auto& sub : ipcState().subs) {
        if (!sub || sub->dead || !(sub->mask & bit)) continue;
        if (sub->queue.size() >= 256) sub->queue.pop_front();
        sub->queue.push_back(json);
        if (sub->wake) SetEvent(sub->wake);
    }
}

inline void noteConfigReloaded() { publish("{\"ipc\":1,\"event\":\"config\",\"change\":\"reloaded\"}", EvConfig); }

inline void handleUi(int index, unsigned generation) {
    if (index < 0 || index >= IpcSlots) return;
    std::string request;
    {
        std::lock_guard lock(ipcState().mu);
        auto& slot = ipcState().slots[index];
        if (slot.generation != generation) return;
        request = slot.request;
    }
    std::string response;
    try {
        response = ipcPerform(request);
    } catch (...) {
        response = errorJson("internal error");
    }
    {
        std::lock_guard lock(ipcState().mu);
        auto& slot = ipcState().slots[index];
        if (slot.generation != generation) return;
        slot.response = std::move(response);
        slot.done = true;
        slot.cv.notify_one();
    }
}

inline bool start(HWND window, const wchar_t* config) {
    auto& state = ipcState();
    if (state.started) return true;
    state.window = window;
    state.config = config ? config : L"";
    state.stopping = false;
    if (!ipcBuildSecurity()) return false;
    try {
        state.listener = std::thread(ipcListen);
    } catch (...) {
        if (state.sd) LocalFree(state.sd);
        state.sd = nullptr;
        state.security.lpSecurityDescriptor = nullptr;
        return false;
    }
    state.started = true;
    return true;
}

inline void stop() {
    auto& state = ipcState();
    if (!state.started) return;
    state.stopping = true;
    {
        std::lock_guard lock(state.mu);
        for (auto& slot : state.slots) {
            ++slot.generation;
            slot.done = true;
            slot.cv.notify_all();
        }
    }
    {
        std::lock_guard lock(state.subsMu);
        for (auto& sub : state.subs) {
            if (!sub) continue;
            sub->dead = true;
            if (sub->wake) SetEvent(sub->wake);
        }
    }
    // The listener can create the next pipe after this thread has already looked. Closing that
    // pipe, and also connecting to it, both wake ConnectNamedPipe, so quit does not wait forever.
    if (state.listener.joinable()) {
        HANDLE thread = (HANDLE)state.listener.native_handle();
        for (int attempt = 0; attempt < 40; ++attempt) {
            uintptr_t listening = state.listening.exchange(0);
            if (listening) CloseHandle((HANDLE)listening);
            CancelSynchronousIo(thread);
            HANDLE poke = CreateFileW(IpcPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (poke != INVALID_HANDLE_VALUE) CloseHandle(poke);
            if (WaitForSingleObject(thread, 50) == WAIT_OBJECT_0) break;
        }
        state.listener.join();
    }
    std::vector<std::thread> workers;
    {
        std::lock_guard lock(state.threadsMu);
        workers.swap(state.workers);
    }
    for (auto& worker : workers) {
        if (!worker.joinable()) continue;
        CancelSynchronousIo((HANDLE)worker.native_handle());
        worker.join();
    }
    if (state.sd) LocalFree(state.sd);
    state.sd = nullptr;
    state.security.lpSecurityDescriptor = nullptr;
    state.started = false;
}

inline int clientMain(const std::vector<std::wstring>& arguments) {
    std::vector<std::string> args;
    for (size_t i = 1; i < arguments.size(); ++i) args.push_back(ipcWideToUtf8(arguments[i]));
    if (args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
        ipcWriteOut(helpText());
        return args.empty() ? 3 : 0;
    }
    std::string payload;
    bool subscribe = false;
    if (args[0] == "--json") {
        if (args.size() != 2) {
            ipcWriteOut(errorJson("msg --json takes one json object"));
            return 3;
        }
        payload = args[1];
        auto request = parseJson(payload);
        if (request.kind == Kind::Error) {
            ipcWriteOut(errorJson(request.error));
            return 3;
        }
        subscribe = request.kind == Kind::Subscribe;
    } else {
        auto request = parseCommandLine(args);
        if (request.kind == Kind::Help) {
            ipcWriteOut(helpText());
            return 0;
        }
        if (request.kind == Kind::Error) {
            ipcWriteOut(errorJson(request.error));
            return 3;
        }
        subscribe = request.kind == Kind::Subscribe;
        payload = encodeRequest(request);
    }
    HANDLE pipe = ipcOpenClient();
    if (pipe == INVALID_HANDLE_VALUE) {
        ipcWriteOut(errorJson("NotNow is not running"));
        return 2;
    }
    DWORD mode = PIPE_READMODE_MESSAGE;
    std::string reply;
    bool wrote = SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) && ipcWriteMessage(pipe, payload) && ipcReadMessage(pipe, reply);
    if (!wrote) {
        CloseHandle(pipe);
        ipcWriteOut(errorJson("could not talk to NotNow"));
        return 2;
    }
    ipcWriteOut(reply);
    if (!ipcReplyOk(reply)) {
        CloseHandle(pipe);
        return 1;
    }
    if (subscribe)
        while (ipcReadMessage(pipe, reply)) ipcWriteOut(reply);
    CloseHandle(pipe);
    return 0;
}
} // namespace ipc

extern "C" __declspec(dllexport) void IpcPublish(const char* json, unsigned bit) {
    if (!json || !bit) return;
    try {
        ipc::publish(json, bit);
    } catch (...) {
    }
}
