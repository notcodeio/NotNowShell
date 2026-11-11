#pragma once
// Starting a program through Explorer instead of from our own process (review 11.11.2026).
// A program started with ShellExecuteEx is a child of the caller. NotNow Shell started from Steam is a child of
// steam.exe, so everything opened from the launcher, the panel pins or a flyout joined NotNow's process tree: Steam keeps
// an app "running" while processes of its tree live, and stopping the app may take them along. Explorer's desktop view
// offers an automation object whose ShellExecute runs inside explorer.exe: the program becomes Explorer's child, with
// Explorer's environment, exactly as if it had been started from the Start menu. This is the documented way to start a
// program "as the desktop user"; nothing is injected and no parent process is faked.
// Used only next to a running Explorer on the same desktop; the caller falls back to ShellExecuteEx otherwise.
// No import of oleaut32 or libuuid: common.hpp is compiled into programs that link neither.
#include <windows.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <string>
namespace explorerlaunch {
inline constexpr GUID ClsidShellWindows = {0x9BA05972, 0xF6A8, 0x11CF, {0xA4, 0x42, 0x00, 0xA0, 0xC9, 0x0A, 0x8F, 0x39}};
inline constexpr GUID IidShellWindows = {0x85CB6900, 0x4D95, 0x11CF, {0x96, 0x0C, 0x00, 0x80, 0xC7, 0xF4, 0xEE, 0x85}};
inline constexpr GUID IidServiceProvider = {0x6D5140C1, 0x7436, 0x11CE, {0x80, 0x34, 0x00, 0xAA, 0x00, 0x60, 0x09, 0xFA}};
inline constexpr GUID SidTopLevelBrowser = {0x4C96BE40, 0x915C, 0x11CF, {0x99, 0xD3, 0x00, 0xAA, 0x00, 0x4A, 0xE8, 0x37}};
inline constexpr GUID IidShellBrowser = {0x000214E2, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
inline constexpr GUID IidDispatch = {0x00020400, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
inline constexpr GUID IidShellFolderViewDual = {0xE7A1AF80, 0x4D96, 0x11CF, {0x96, 0x0C, 0x00, 0x80, 0xC7, 0xF4, 0xEE, 0x85}};
inline constexpr GUID IidShellDispatch2 = {0xA4C6892C, 0x3BA9, 0x11D2, {0x9D, 0xEA, 0x00, 0xC0, 0x4F, 0xB1, 0x61, 0x62}};

// ---- Which starts go through Explorer (pure, tests/unit.cpp) ----------------------------------------------------------
inline bool sameText(const std::wstring& a, const std::wstring& b) { return !_wcsicmp(a.c_str(), b.c_str()); }
// "C:\..." : a path on a drive. Network paths are left to Explorer (asking for one can take a minute).
inline bool drivePath(const std::wstring& target) {
    return target.size() >= 3 && target[1] == L':' && (target[2] == L'\\' || target[2] == L'/') &&
           ((target[0] >= L'A' && target[0] <= L'Z') || (target[0] >= L'a' && target[0] <= L'z'));
}
inline bool inside(const std::wstring& path, std::wstring folder) {
    while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
    return !folder.empty() && path.size() > folder.size() && (path[folder.size()] == L'\\' || path[folder.size()] == L'/') &&
           !_wcsnicmp(path.c_str(), folder.c_str(), folder.size());
}
// `resolved`: the target after resolveTarget(). Our own programs (helpers beside the core, the core itself) stay our
// children: they belong to NotNow and end with it. Explorer itself is started directly: it is started when it is missing.
inline bool wanted(const std::wstring& resolved, const std::wstring& ownFolder, const std::wstring& windowsFolder, const wchar_t* verb) {
    if (resolved.empty()) return false;
    if (verb && *verb && _wcsicmp(verb, L"open") && _wcsicmp(verb, L"runas")) return false;
    if (inside(resolved, ownFolder)) return false;
    if (sameText(resolved, L"explorer.exe") || (!windowsFolder.empty() && sameText(resolved, windowsFolder + L"\\explorer.exe"))) return false;
    return true;
}
// The folder a program started from a path begins in, as after a double click in Explorer ("" = no opinion).
inline std::wstring folderOf(const std::wstring& resolved) {
    if (!drivePath(resolved)) return L"";
    auto cut = resolved.find_last_of(L"\\/");
    if (cut == std::wstring::npos || cut < 2) return L"";
    return resolved.substr(0, cut == 2 ? 3 : cut);
}

// The window of Explorer's desktop on this thread's desktop, or null: no Explorer (hot swap, logon shell), a private
// desktop (tests), a hung Explorer, or Explorer running at another integrity level than this process (an elevated
// NotNow keeps starting programs itself, as before).
inline HWND desktopShell() {
    if (GetEnvironmentVariableW(L"NOTNOW_LAUNCH_DIRECT", nullptr, 0)) return nullptr; // tests and support: the old path
    HWND shell = GetShellWindow();
    if (!shell || IsHungAppWindow(shell)) return nullptr;
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(shell, &pid) || pid == GetCurrentProcessId()) return nullptr;
    auto elevated = [](HANDLE process) {
        HANDLE token = nullptr;
        TOKEN_ELEVATION state{};
        DWORD size = 0;
        bool high = false;
        if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
            high = GetTokenInformation(token, TokenElevation, &state, sizeof(state), &size) && state.TokenIsElevated;
            CloseHandle(token);
        }
        return high;
    };
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return nullptr;
    bool same = elevated(process) == elevated(GetCurrentProcess());
    CloseHandle(process);
    return same ? shell : nullptr;
}
struct Text { // a BSTR without linking oleaut32 (COM has loaded it by the time a proxy exists)
    BSTR value = nullptr;
    using Allocate = BSTR(WINAPI*)(const OLECHAR*);
    using Release = void(WINAPI*)(BSTR);
    static HMODULE library() {
        static HMODULE module = LoadLibraryExW(L"oleaut32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module;
    }
    explicit Text(const wchar_t* text) {
        auto allocate = library() ? (Allocate)(void*)GetProcAddress(library(), "SysAllocString") : nullptr;
        if (allocate && text) value = allocate(text);
    }
    ~Text() {
        auto release = library() ? (Release)(void*)GetProcAddress(library(), "SysFreeString") : nullptr;
        if (release && value) release(value);
    }
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
};
// Asks Explorer to start `file`. S_OK: Explorer took the request (a failure after that is shown by Explorer itself).
// Any failure HRESULT: nothing was started and the caller may start the program itself.
// `verb`: "open" or "runas". `directory` may be null. Needs COM on the calling thread (it is initialised here if it is not).
inline HRESULT start(const wchar_t* file, const wchar_t* arguments, const wchar_t* directory, const wchar_t* verb) {
    HWND shell = desktopShell();
    if (!shell || !file || !*file) return E_FAIL;
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    struct Leave {
        bool on;
        ~Leave() { if (on) CoUninitialize(); }
    } leave{SUCCEEDED(com)}; // RPC_E_CHANGED_MODE: the thread already has COM in another mode, which works as well
    IShellWindows* windows = nullptr;
    HRESULT hr = CoCreateInstance(ClsidShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IidShellWindows, (void**)&windows);
    if (FAILED(hr) || !windows) return FAILED(hr) ? hr : E_FAIL;
    VARIANT location{}, empty{};
    location.vt = VT_I4;
    location.lVal = CSIDL_DESKTOP;
    long handle = 0;
    IDispatch* desktop = nullptr;
    hr = windows->FindWindowSW(&location, &empty, SWC_DESKTOP, &handle, SWFO_NEEDDISPATCH, &desktop);
    windows->Release();
    if (hr != S_OK || !desktop) return FAILED(hr) ? hr : E_FAIL;
    IServiceProvider* provider = nullptr;
    hr = desktop->QueryInterface(IidServiceProvider, (void**)&provider);
    desktop->Release();
    if (FAILED(hr) || !provider) return FAILED(hr) ? hr : E_FAIL;
    IShellBrowser* browser = nullptr;
    hr = provider->QueryService(SidTopLevelBrowser, IidShellBrowser, (void**)&browser);
    provider->Release();
    if (FAILED(hr) || !browser) return FAILED(hr) ? hr : E_FAIL;
    IShellView* view = nullptr;
    hr = browser->QueryActiveShellView(&view);
    browser->Release();
    if (FAILED(hr) || !view) return FAILED(hr) ? hr : E_FAIL;
    IDispatch* background = nullptr;
    hr = view->GetItemObject(SVGIO_BACKGROUND, IidDispatch, (void**)&background);
    view->Release();
    if (FAILED(hr) || !background) return FAILED(hr) ? hr : E_FAIL;
    IShellFolderViewDual* folderView = nullptr;
    hr = background->QueryInterface(IidShellFolderViewDual, (void**)&folderView);
    background->Release();
    if (FAILED(hr) || !folderView) return FAILED(hr) ? hr : E_FAIL;
    IDispatch* application = nullptr;
    hr = folderView->get_Application(&application);
    folderView->Release();
    if (FAILED(hr) || !application) return FAILED(hr) ? hr : E_FAIL;
    IShellDispatch2* dispatch = nullptr;
    hr = application->QueryInterface(IidShellDispatch2, (void**)&dispatch);
    application->Release();
    if (FAILED(hr) || !dispatch) return FAILED(hr) ? hr : E_FAIL;
    Text fileText(file), argumentText(arguments), directoryText(directory), verbText(verb && *verb ? verb : L"open");
    hr = E_OUTOFMEMORY;
    if (fileText.value && verbText.value && (!arguments || argumentText.value) && (!directory || directoryText.value)) {
        auto variant = [](BSTR text) {
            VARIANT v{};
            if (text) {
                v.vt = VT_BSTR;
                v.bstrVal = text;
            }
            return v;
        };
        VARIANT show{};
        show.vt = VT_I4;
        show.lVal = SW_SHOWNORMAL;
        // The new program may take the foreground: the request comes from the window the user is working in.
        DWORD explorer = 0;
        GetWindowThreadProcessId(shell, &explorer);
        AllowSetForegroundWindow(explorer);
        hr = dispatch->ShellExecute(fileText.value, variant(argumentText.value), variant(directoryText.value), variant(verbText.value), show);
    }
    dispatch->Release();
    return hr;
}
} // namespace explorerlaunch
