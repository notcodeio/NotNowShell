#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "ui_osd.hpp"
#include "ui_notice.hpp"
#include "crash_handler.hpp"
#include "config_transaction.hpp"
#include "phone_actions.hpp"
#include <shellapi.h>
#include <shlobj.h>
// Phone link (NotNowPhone.exe), docs/PHONE.md.
//  --serve   the background part: listens for the paired Android phone (phone_server.hpp), shares the clipboard, passes keys, the
//            pointer, links, programs and files from the phone to Windows. Started by the launcher while `[phone] enabled=1`; ends with the core.
//  --show    the "Phone" window: paired phones, pairing (the number both screens show), what to share. Without options the same as --show.
// Everything is private to the Windows user: the secret of a phone is kept with DPAPI (phone_server.hpp), the port answers only phones that
// were paired, and pairing is open for two minutes after "Connect a phone" on the PC.
static std::wstring configPath;
static DWORD parentPid = 0;
using namespace phone;
static constexpr wchar_t ServeClass[] = L"NotNow.PhoneServe";

// ---------------------------------------------------------------------------------------------------------------------------------
// The background part
// ---------------------------------------------------------------------------------------------------------------------------------
namespace serve {
static HWND hwnd = nullptr;
static Server* server = nullptr;
static Store* store = nullptr;
static RealActions* actions = nullptr;
static render::Device device;
static ui::Osd osd;
static std::string pcName;
enum : UINT_PTR { ClipTimer = 1, ParentTimer = 2 };
// The Phone page is a page of the quick settings flyout (NotNowQuick.exe --quick --phone); a second launch of a flyout closes it, so one is only
// started when none is up.
static void openQuickPage(bool pair) {
    if (FindWindowW(L"NotNow.Quick", nullptr)) return;
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    auto exe = directory + L"\\NotNowQuick.exe";
    auto line = L"\"" + exe + L"\" --quick --phone" + (pair ? L" --pair" : L"") + L" --config \"" + configPath + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
// The state the Phone page draws, in a block of shared memory (u32 sequence, odd while writing; u32 length; UTF-16 text): the page reads it
// every moment it is up (quick_phone.hpp). Also the count the Phone tile shows, as a property of the serving window.
static void publishState() {
    static HANDLE map = nullptr;
    static volatile uint32_t* view = nullptr;
    if (!view) {
        map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 16384, L"Local\\NotNow.Phone.State");
        if (map) view = (volatile uint32_t*)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 16384);
    }
    if (hwnd && server) SetPropW(hwnd, L"NotNow.Phone.Online", (HANDLE)(INT_PTR)(server->connections() + 1));
    if (!view || !actions || !store || !server) return;
    auto text = actions->stateText(*store, pcName, server->pairingOpen());
    uint32_t length = (uint32_t)std::min<size_t>(text.size(), (16384 - 8) / 2 - 1);
    view[0] = view[0] + 1; // odd: writing
    MemoryBarrier();
    memcpy((void*)(view + 2), text.data(), length * sizeof(wchar_t));
    view[1] = length;
    MemoryBarrier();
    view[0] = view[0] + 1;
}
// The clipboard changed: when a phone is connected and the user shares the clipboard, the text goes to it. Never text a password manager
// asked to keep out of clipboard tools (the same formats the clipboard history respects), never an echo of what the phone just set.
static void sendClipboard() {
    if (!actions->setting(L"clipboard") || server->connections() == 0) return;
    static UINT excludeMonitor = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), viewerIgnore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore"),
                canInclude = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    std::wstring text;
    for (int i = 0; i < 10; ++i) {
        if (OpenClipboard(hwnd)) {
            bool hidden = IsClipboardFormatAvailable(excludeMonitor) || IsClipboardFormatAvailable(viewerIgnore);
            if (!hidden && IsClipboardFormatAvailable(canInclude)) {
                if (HANDLE h = GetClipboardData(canInclude)) {
                    if (auto p = (const DWORD*)GlobalLock(h)) {
                        hidden = GlobalSize(h) >= sizeof(DWORD) && *p == 0;
                        GlobalUnlock(h);
                    }
                }
            }
            if (!hidden && IsClipboardFormatAvailable(CF_UNICODETEXT)) {
                if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                    if (auto p = (const wchar_t*)GlobalLock(h)) {
                        size_t room = GlobalSize(h) / sizeof(wchar_t);
                        size_t n = wcsnlen(p, room);
                        if (n <= MaxText) text.assign(p, n);
                        GlobalUnlock(h);
                    }
                }
            }
            CloseClipboard();
            break;
        }
        Sleep(30);
    }
    if (text.empty()) return;
    auto utf8 = utf8Of(text);
    if (utf8 == actions->lastClipboard()) return;
    actions->rememberClipboard(utf8);
    server->broadcast(ClipText, Writer().bytes(utf8).out);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_CLIPBOARDUPDATE: SetTimer(w, ClipTimer, 150, nullptr); return 0;
        case WM_TIMER:
            if (a == ClipTimer) {
                KillTimer(w, ClipTimer);
                sendClipboard();
            } else if (a == ParentTimer) {
                static int missing = 0;
                bool alive = parentPid ? [] {
                    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
                    if (!h) return false;
                    bool running = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
                    CloseHandle(h);
                    return running;
                }() : FindWindowW(L"NotNow.Controller", nullptr) != nullptr;
                missing = alive ? 0 : missing + 1;
                if (missing >= (parentPid ? 1 : 3)) PostQuitMessage(0);
            }
            return 0;
        case RealActions::StateMessage:
            if (a == 1) openQuickPage(false); // a phone asks to pair: the page with the number comes up
            publishState();
            return 0;
        case RealActions::CardMessage: {
            std::unique_ptr<std::wstring> text((std::wstring*)b);
            if (!text) return 0;
            bool file = a == 1;
            device.factories();
            osd.show(device, configPath.c_str(), file ? 0xE8E5 : 0xE8BD, file ? tr::pick(L"File received: ", L"Получен файл: ") + *text : *text, false);
            return 0;
        }
        case WM_COPYDATA: {
            auto data = (COPYDATASTRUCT*)b;
            if (!data) return FALSE;
            std::string body = data->lpData && data->cbData <= 256 ? std::string((const char*)data->lpData, data->cbData) : std::string();
            while (!body.empty() && body.back() == '\0') body.pop_back();
            switch (data->dwData) {
                case CmdState: publishState(); return TRUE;
                case CmdPairOpen: server->openPairing(); return TRUE;
                case CmdPairClose: server->closePairing(); return TRUE;
                case CmdPairAnswer: server->answerPairing(body == "1"); return TRUE;
                case CmdForget: {
                    auto id = unhex(body);
                    if (id.size() == IdSize) {
                        store->remove(id);
                        server->disconnect(id);
                        publishState();
                    }
                    return TRUE;
                }
            }
            return FALSE;
        }
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static std::string computerName() {
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    return GetComputerNameW(name, &size) ? utf8Of(name) : std::string("PC");
}
static int run(HINSTANCE instance) {
    if (FindWindowExW(HWND_MESSAGE, nullptr, ServeClass, nullptr)) return 0; // one per user
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = ServeClass;
    RegisterClassW(&wc);
    hwnd = CreateWindowExW(0, ServeClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (!hwnd) return 1;
    ChangeWindowMessageFilterEx(hwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    pcName = computerName();
    Store phones(configPath + L".phone");
    RealActions real(configPath, hwnd);
    uint16_t port = (uint16_t)GetPrivateProfileIntW(L"phone", L"port", TcpPort, configPath.c_str());
    Server link(phones, real, pcName, port ? port : TcpPort);
    real.server = &link;
    store = &phones;
    actions = &real;
    server = &link;
    if (!link.start()) {
        FILE* f = _wfopen((configPath + L".log").c_str(), L"ab");
        if (f) {
            fputs("Phone: cannot listen on the phone port\n", f);
            fclose(f);
        }
        DestroyWindow(hwnd);
        return 1;
    }
    publishState();
    AddClipboardFormatListener(hwnd);
    SetTimer(hwnd, ParentTimer, 2000, nullptr);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    RemoveClipboardFormatListener(hwnd);
    link.stop();
    osd.destroy();
    device.reset();
    return 0;
}
} // namespace serve

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowPhone", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    bool doServe = false, pairNow = false;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--parent") && i + 1 < argc) parentPid = (DWORD)_wtoi(args[++i]);
            else if (!wcscmp(args[i], L"--serve")) doServe = true;
            else if (!wcscmp(args[i], L"--pair")) pairNow = true;
        }
        LocalFree(args);
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    if (OleInitialize(nullptr) != S_OK) return 1;
    int result = 0;
    if (doServe) result = serve::run(instance);
    else serve::openQuickPage(pairNow); // --show: the Phone page of the quick settings
    OleUninitialize();
    return result;
}
