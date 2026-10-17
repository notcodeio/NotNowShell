#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include <commctrl.h>
#include <iphlpapi.h>
#include <powrprof.h>
// Network and power windows. Drawn with the UI kit (Direct2D cards, owner-drawn buttons); the native children stay
// as the input layer: the hidden STATIC with id 10 carries the state text, buttons keep their ids.
static HWND window, description, hot;
static Theme theme;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static WNDPROC baseButton = nullptr;
static std::wstring configPath, status, notice;
static int dpi = 96, mode = 1; // 1 network, 2 power; --sound hands over to the mixer
static int pending = 0;        // power action waiting for confirmation
static int headlessAction = 0; // --power-action: perform it without showing the window (the launcher's power menu)
static int batteryPercent = -1;
enum { Refresh = 102, WindowsSettings = 103, Lock = 110, SleepAction, Restart, Shutdown, SignOut, Confirm = 120, Cancel };
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static RECT scaled(RECT r) {
    return {px(r.left), px(r.top), px(r.right), px(r.bottom)};
}
static LRESULT CALLBACK buttonProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_MOUSEMOVE && hot != w) {
        auto old = hot;
        hot = w;
        if (old) InvalidateRect(old, nullptr, FALSE);
        InvalidateRect(w, nullptr, FALSE);
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
        TrackMouseEvent(&track);
    }
    if (m == WM_MOUSELEAVE && hot == w) {
        hot = nullptr;
        InvalidateRect(w, nullptr, FALSE);
    }
    return CallWindowProcW(baseButton, w, m, a, b);
}
static HWND widget(const wchar_t* cls, const wchar_t* text, int id, int x, int y, int width, int height, DWORD styles = 0) {
    auto w = CreateWindowExW(0, cls, text, WS_CHILD | styles, px(x), px(y), px(width), px(height), window,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(w, WM_SETFONT, (WPARAM)theme.font, TRUE);
    if (!wcscmp(cls, L"BUTTON")) {
        auto previous = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)buttonProc);
        if (!baseButton) baseButton = previous;
    }
    return w;
}
static HWND button(const wchar_t* text, int id, int x, int y, int width, bool visible = true) {
    return widget(L"BUTTON", text, id, x, y, width, 32, BS_OWNERDRAW | WS_TABSTOP | (visible ? WS_VISIBLE : 0));
}
static std::wstring networkState() {
    ULONG size = 16384;
    std::vector<BYTE> data(size);
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        data.resize(size);
        result =
            GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                 nullptr, (IP_ADAPTER_ADDRESSES*)data.data(), &size);
    }
    if (result != NO_ERROR) return tr::get(tr::NetUnreadable);
    std::wstring text;
    for (auto a = (IP_ADAPTER_ADDRESSES*)data.data(); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        text += a->FriendlyName ? a->FriendlyName : tr::get(tr::NetAdapter);
        text += L" — ";
        text += tr::get(a->OperStatus == IfOperStatusUp ? tr::NetUp : tr::NetDown);
        text += L"\r\n";
    }
    return text.empty() ? tr::get(tr::NetNone) : text;
}
static std::wstring powerState() {
    batteryPercent = -1;
    SYSTEM_POWER_STATUS power{};
    if (!GetSystemPowerStatus(&power)) return tr::get(tr::PowerUnavailable);
    std::wstring text = tr::get(power.ACLineStatus == 1   ? tr::PowerAc
                                : power.ACLineStatus == 0 ? tr::PowerBattery
                                                          : tr::PowerUnknown);
    if (!(power.BatteryFlag & 128) && power.BatteryLifePercent <= 100) {
        batteryPercent = power.BatteryLifePercent;
        text += L"\r\n" + tr::format(tr::get(tr::PowerCharge), std::to_wstring(power.BatteryLifePercent));
    }
    return text;
}
static void refresh() {
    status = mode == 1 ? networkState() : powerState();
    SetWindowTextW(description, status.c_str());
    InvalidateRect(window, nullptr, FALSE);
}
static bool shutdownOperation(int command) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    TOKEN_PRIVILEGES privileges{}, previous{};
    DWORD previousSize = sizeof(previous);
    privileges.PrivilegeCount = 1;
    bool success = LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid) != 0;
    if (success) {
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        success = AdjustTokenPrivileges(token, FALSE, &privileges, sizeof(previous), &previous, &previousSize) &&
                  GetLastError() == ERROR_SUCCESS;
    }
    if (success)
        success = command == SleepAction
                      ? SetSuspendState(FALSE, FALSE, FALSE) != 0
                      : ExitWindowsEx(command == Restart ? EWX_REBOOT : EWX_POWEROFF,
                                      SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER) != 0;
    if (previous.PrivilegeCount) AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr);
    CloseHandle(token);
    return success;
}
static const wchar_t* question(int command) {
    return tr::get(command == SleepAction ? tr::AskSleep
                   : command == Restart   ? tr::AskRestart
                   : command == Shutdown  ? tr::AskShutdown
                   : command == SignOut   ? tr::AskSignOut
                                          : tr::AskLock);
}
static bool dangerous(int command) {
    return command == Restart || command == Shutdown || command == SignOut;
}
// Shows either the five actions or the confirmation of the chosen one.
static void showActions() {
    for (int id = Lock; id <= SignOut; ++id) ShowWindow(GetDlgItem(window, id), pending ? SW_HIDE : SW_SHOW);
    ShowWindow(GetDlgItem(window, Confirm), pending ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window, Cancel), pending ? SW_SHOW : SW_HIDE);
    InvalidateRect(window, nullptr, FALSE);
}
static void performAction(int command) {
    // Signing out needs no shutdown privilege; without Explorer this is the only sign-out entry point.
    bool success = command == Lock      ? LockWorkStation() != 0
                   : command == SignOut ? ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_APPLICATION) != 0
                                        : shutdownOperation(command);
    notice = success ? L"" : tr::get(tr::PowerDenied);
}
static void powerChosen(int command) {
    pending = command;
    notice.clear();
    showActions();
}
static void drawWindow() {
    auto rt = target.begin(device, window);
    if (!rt) {
        ShowWindow(description, SW_SHOW); // no Direct2D: the plain state text is all there is
        return;
    }
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.chrome));
    float s = style.s;
    auto box = [&](int l, int t, int r, int b) { return render::rect(scaled({l, t, r, b})); };
    auto area = [&](int l, int t, int r, int b) { return scaled({l, t, r, b}); };
    if (mode == 1) {
        ui::card(c, box(16, 16, 524, 262), tr::get(tr::CtlNetworkCard));
        c.paragraph(status, area(32, 46, 508, 250), ui::font::Text, c.fg(.9f));
    } else {
        ui::card(c, box(16, 16, 524, 128), tr::get(tr::CtlPowerCard));
        auto lineEnd = status.find(L"\r\n");
        c.text(status.substr(0, lineEnd), area(32, 44, 508, 72), 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        if (lineEnd != std::wstring::npos)
            c.text(status.substr(lineEnd + 2), area(32, 74, 508, 98), ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL,
                   c.fg(ui::alpha::TextDim));
        if (batteryPercent >= 0) {
            auto track = box(32, 104, 508, 110);
            c.fill(track, 3, render::color(style.field));
            auto fill = track;
            fill.right = track.left + (track.right - track.left) * batteryPercent / 100.f;
            c.fill(fill, 3, batteryPercent <= 15 ? render::color(style.danger) : c.accent());
        }
        ui::card(c, box(16, 140, 524, 262), tr::get(tr::CtlActionsCard));
        if (pending) {
            c.paragraph(question(pending), area(32, 172, 508, 206), ui::font::Text, c.fg(.9f));
        }
        if (!notice.empty()) c.text(notice, area(32, 240, 508, 258), ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, render::color(style.danger));
    }
    (void)s;
    target.end();
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            drawWindow();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            auto d = (const DRAWITEMSTRUCT*)b;
            auto kind = ui::Kind::Normal;
            if (d->CtlID == Confirm) kind = dangerous(pending) ? ui::Kind::Destructive : ui::Kind::Primary;
            if (d->CtlID == Restart || d->CtlID == Shutdown) kind = ui::Kind::Danger;
            if (!ui::drawOwnerButton(device, style, d, kind, d->hwndItem == hot, style.chrome)) {
                wchar_t caption[128];
                GetWindowTextW(d->hwndItem, caption, 128);
                DrawFrameControl(d->hDC, (RECT*)&d->rcItem, DFC_BUTTON, DFCS_BUTTONPUSH);
                label(d->hDC, d->rcItem, caption, theme.fg, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            }
            return TRUE;
        }
        case WM_COMMAND: {
            int id = LOWORD(a);
            if (id == Refresh) {
                pending = 0;
                notice.clear();
                refresh();
                if (mode == 2) showActions();
            }
            if (id == WindowsSettings) run(w, mode == 1 ? L"ms-settings:network-status" : L"ms-settings:powersleep");
            if (id >= Lock && id <= SignOut) powerChosen(id);
            if (id == Cancel) {
                pending = 0;
                showActions();
            }
            if (id == Confirm) {
                int command = pending;
                pending = 0;
                showActions();
                performAction(command);
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            SetTextColor((HDC)a, theme.fg);
            SetBkColor((HDC)a, style.chrome);
            return (LRESULT)theme.brush;
        case WM_ERASEBKGND: return 1;
        case WM_DESTROY:
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\aetherui.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc)
                configPath = args[++i];
            else if (!wcscmp(args[i], L"--sound"))
                mode = 0;
            else if (!wcscmp(args[i], L"--network"))
                mode = 1;
            else if (!wcscmp(args[i], L"--power-action") && i + 1 < argc) {
                mode = 2;
                auto name = std::wstring(args[++i]);
                headlessAction = name == L"lock" ? Lock : name == L"sleep" ? SleepAction : name == L"restart" ? Restart : name == L"shutdown" ? Shutdown : name == L"signout" ? SignOut : 0;
            } else if (!wcscmp(args[i], L"--power"))
                mode = 2;
        }
        LocalFree(args);
    }
    if (mode == 0) { // the volume mixer is its own Direct2D window
        auto mixerArguments = L"--config \"" + configPath + L"\"";
        run(nullptr, L"AetherUIMixer.exe", mixerArguments.c_str());
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    if (headlessAction) {
        performAction(headlessAction);
        if (notice.empty()) { // done; a refusal falls through to the power window, which shows it
            if (SUCCEEDED(com)) CoUninitialize();
            return 0;
        }
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    dpi = GetDpiForSystem();
    theme.init(configPath.c_str(), dpi);
    style.init(configPath.c_str(), dpi);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Control";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    RECT r{0, 0, px(540), px(330)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE, 0, dpi);
    window = CreateWindowExW(0, wc.lpszClassName, tr::get(mode == 1 ? tr::CtlNetworkTitle : tr::CtlPowerTitle),
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, instance, nullptr);
    if (!window) {
        theme.free();
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    description = widget(L"STATIC", L"", 10, 32, 44, 476, 200); // hidden unless Direct2D is unavailable
    refresh();
    if (mode == 2) {
        button(tr::get(tr::PowerLock), Lock, 32, 176, 148);
        button(tr::get(tr::PowerSleep), SleepAction, 196, 176, 148);
        button(tr::get(tr::PowerSignOut), SignOut, 360, 176, 148);
        button(tr::get(tr::PowerRestart), Restart, 32, 216, 148);
        button(tr::get(tr::PowerShutdown), Shutdown, 196, 216, 148);
        button(tr::get(tr::Confirm), Confirm, 32, 216, 148, false);
        button(tr::get(tr::Cancel), Cancel, 196, 216, 148, false);
    }
    button(tr::get(tr::Refresh), Refresh, 16, 282, 120);
    button(tr::get(tr::OpenWindowsSettings), WindowsSettings, 294, 282, 230);
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindowAsync(window, SW_SHOW);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
            DestroyWindow(window);
            continue;
        }
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    theme.free();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
