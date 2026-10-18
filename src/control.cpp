#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include <iphlpapi.h>
#include <powrprof.h>
// Network and power flyouts. Like the mixer: a borderless Direct2D popup that slides in from the panel edge, closes when
// it loses focus or on Esc, with one gliding highlight shared by mouse and keyboard. No native child controls.
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static std::wstring configPath, notice;
static int dpi = 96, mode = 1; // 1 network, 2 power; --sound hands over to the mixer
static int pending = 0;        // power action waiting for confirmation
static int headlessAction = 0; // --power-action: perform it without showing the window (the launcher's power menu)
static int batteryPercent = -1;
enum { WindowsSettings = 103, Lock = 110, SleepAction, Restart, Shutdown, SignOut, Confirm = 120, Cancel, AdapterRow = 200 };
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2 };
struct Adapter {
    std::wstring name;
    bool up = false;
};
struct Item {
    RECT box;
    int id;
};
static std::vector<Adapter> adapters;
static std::wstring netError, powerHeadline, powerDetail;
static std::vector<Item> items;
static std::vector<float> hot;
static int selected = -1, contentHeight = 0;
static bool closing = false, activated = false, anchored = false, anchoredTop = true;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static int baseX = 0, baseY = 0, shownX = INT_MIN, shownY = INT_MIN, shownH = -1, shownAlpha = -1;
static int anchorX = 0, anchorY = 0;
constexpr double OpenMs = 190, CloseMs = 120;
static float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static double nowMs() {
    return (double)GetTickCount64();
}
static void readNetwork() {
    adapters.clear();
    netError.clear();
    ULONG size = 16384;
    std::vector<BYTE> data(size);
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        data.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                      nullptr, (IP_ADAPTER_ADDRESSES*)data.data(), &size);
    }
    if (result != NO_ERROR) {
        netError = tr::get(tr::NetUnreadable);
        return;
    }
    for (auto a = (IP_ADAPTER_ADDRESSES*)data.data(); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        adapters.push_back({a->FriendlyName ? a->FriendlyName : tr::get(tr::NetAdapter), a->OperStatus == IfOperStatusUp});
    }
    std::stable_sort(adapters.begin(), adapters.end(), [](const Adapter& x, const Adapter& y) { return x.up && !y.up; });
    if (adapters.empty()) netError = tr::get(tr::NetNone);
}
static void readPower() {
    batteryPercent = -1;
    powerDetail.clear();
    SYSTEM_POWER_STATUS power{};
    if (!GetSystemPowerStatus(&power)) {
        powerHeadline = tr::get(tr::PowerUnavailable);
        return;
    }
    powerHeadline = tr::get(power.ACLineStatus == 1 ? tr::PowerAc : power.ACLineStatus == 0 ? tr::PowerBattery : tr::PowerUnknown);
    if (!(power.BatteryFlag & 128) && power.BatteryLifePercent <= 100) {
        batteryPercent = power.BatteryLifePercent;
        powerDetail = tr::format(tr::get(tr::PowerCharge), std::to_wstring(power.BatteryLifePercent));
    }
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
static void performAction(int command) {
    // Signing out needs no shutdown privilege; without Explorer this is the only sign-out entry point.
    bool success = command == Lock      ? LockWorkStation() != 0
                   : command == SignOut ? ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_APPLICATION) != 0
                                        : shutdownOperation(command);
    notice = success ? L"" : tr::get(tr::PowerDenied);
}
static void refreshData() {
    if (mode == 1) readNetwork();
    else readPower();
}
// Rebuilds the clickable items and the content height for the current mode and state.
static void layout(int width) {
    items.clear();
    int y = px(52); // header
    auto row = [&](int id, int height = 44) {
        items.push_back({RECT{px(8), y, width - px(8), y + px(height)}, id});
        y += px(height);
    };
    if (mode == 1) {
        if (adapters.empty()) y += px(56);
        for (size_t i = 0; i < adapters.size() && i < 8; ++i) row(AdapterRow + (int)i);
    } else {
        y += px(batteryPercent >= 0 ? 84 : 40); // state block
        y += px(8);
        if (pending) {
            y += px(56); // question
            int half = (width - px(16) - px(8)) / 2;
            items.push_back({RECT{px(16), y, px(16) + half, y + px(36)}, Cancel});
            items.push_back({RECT{px(16) + half + px(8), y, width - px(16), y + px(36)}, Confirm});
            y += px(44);
        } else {
            for (int id : {Lock, SleepAction, SignOut, Restart, Shutdown}) row(id);
        }
        if (!notice.empty()) y += px(24);
    }
    y += px(8);
    contentHeight = y + px(40); // footer link
    items.push_back({RECT{0, y, width, y + px(40)}, WindowsSettings});
    hot.resize(items.size(), 0.f);
    if (selected >= (int)items.size()) selected = -1;
    // Test hooks: the flyout has no native children, so its state is exposed as window properties.
    SetPropW(window, L"AetherUI.Control.Mode", (HANDLE)(INT_PTR)mode);
    SetPropW(window, L"AetherUI.Control.Items", (HANDLE)(INT_PTR)items.size());
    SetPropW(window, L"AetherUI.Control.Status", (HANDLE)(INT_PTR)(mode == 1 ? adapters.size() + (netError.empty() ? 0 : 1) : 1));
}
static float openVisibility() {
    double now = nowMs();
    if (closing) {
        float p = (float)std::clamp((now - closingAt) / CloseMs, 0.0, 1.0);
        return 1.f - p * p;
    }
    float p = (float)std::clamp((now - openedAt) / OpenMs, 0.0, 1.0);
    return 1.f - (1.f - p) * (1.f - p) * (1.f - p);
}
static void applyGeometry() {
    float visible = openVisibility();
    int width = px(340), height = contentHeight;
    int slide = (int)lroundf((1.f - visible) * px(10)) * (anchoredTop ? -1 : 1);
    int y = (anchoredTop ? baseY : baseY - height) + slide;
    int alpha = (int)lroundf(std::clamp(visible, 0.f, 1.f) * 255.f);
    if (baseX != shownX || y != shownY || height != shownH) {
        SetWindowPos(window, nullptr, baseX, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        shownX = baseX;
        shownY = y;
        shownH = height;
    }
    if (alpha != shownAlpha) {
        SetLayeredWindowAttributes(window, 0, (BYTE)alpha, LWA_ALPHA);
        shownAlpha = alpha;
    }
}
// Same placement rules as the mixer: under the panel button, or beside a left/right panel.
static void place() {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    int width = px(340), margin = px(12);
    auto edge = ini(configPath.c_str(), L"appearance", L"panelPosition", L"top");
    bool leftPanel = !_wcsicmp(edge.c_str(), L"left"), rightPanel = !_wcsicmp(edge.c_str(), L"right");
    anchoredTop = !_wcsicmp(edge.c_str(), L"top");
    baseX = mi.rcWork.right - width - margin;
    baseY = anchoredTop ? mi.rcWork.top + margin : mi.rcWork.bottom - margin;
    if (!anchored) return;
    POINT anchor{anchorX, anchorY};
    GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi);
    baseX = std::clamp(anchorX - width / 2, (int)mi.rcMonitor.left + margin, (int)mi.rcMonitor.right - width - margin);
    baseY = anchoredTop ? anchorY + px(6) : anchorY - px(6);
    if (leftPanel || rightPanel) {
        baseX = leftPanel ? anchorX + px(6) : anchorX - width - px(6);
        baseX = std::clamp(baseX, (int)mi.rcMonitor.left + margin, (int)mi.rcMonitor.right - width - margin);
        baseY = mi.rcMonitor.bottom - margin;
    }
}
static void wake() {
    SetTimer(window, AnimTimer, 16, nullptr);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
static void relayout() {
    RECT r{};
    GetClientRect(window, &r);
    layout(px(340));
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
}
static int itemAt(int x, int y) {
    for (size_t i = 0; i < items.size(); ++i)
        if (x >= items[i].box.left && x < items[i].box.right && y >= items[i].box.top && y < items[i].box.bottom) return (int)i;
    return -1;
}
static void activate(int id) {
    if (id == WindowsSettings || id >= AdapterRow) {
        launchNow(window, mode == 1 ? L"ms-settings:network-status" : L"ms-settings:powersleep");
        startClose();
    } else if (id == Lock || id == SleepAction) {
        performAction(id);
        if (notice.empty()) startClose();
        else relayout();
    } else if (dangerous(id)) {
        pending = id;
        notice.clear();
        selected = -1;
        relayout();
    } else if (id == Cancel) {
        pending = 0;
        selected = -1;
        relayout();
    } else if (id == Confirm) {
        int command = pending;
        pending = 0;
        performAction(command);
        if (notice.empty()) startClose();
        else relayout();
    }
}
static void draw() {
    auto rt = target.begin(device, window);
    if (!rt) return;
    RECT r;
    GetClientRect(window, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    float s = style.s;
    RECT title{px(16), 0, r.right - px(16), px(52)};
    c.text(tr::get(mode == 1 ? tr::CtlNetworkCard : tr::CtlPowerCard), title, ui::font::Title, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    ui::divider(c, 0, (float)r.right, (float)px(52));
    int y = px(52);
    if (mode == 1) {
        if (adapters.empty()) {
            RECT line{px(16), y, r.right - px(16), y + px(56)};
            c.text(netError, line, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        }
    } else {
        RECT head{px(16), y + px(10), r.right - px(16), y + px(34)};
        c.text(powerHeadline, head, 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        if (batteryPercent >= 0) {
            RECT detail{px(16), y + px(34), r.right - px(16), y + px(56)};
            c.text(powerDetail, detail, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            auto track = D2D1::RectF((float)px(16), (float)(y + px(64)), (float)(r.right - px(16)), (float)(y + px(70)));
            c.fill(track, 3, render::color(style.field));
            auto fill = track;
            fill.right = track.left + (track.right - track.left) * batteryPercent / 100.f;
            c.fill(fill, 3, batteryPercent <= 15 ? render::color(style.danger) : c.accent());
        }
        if (pending) {
            int top = px(batteryPercent >= 0 ? 84 : 40) + px(8) + y;
            RECT ask{px(16), top, r.right - px(16), top + px(56)};
            c.paragraph(question(pending), ask, ui::font::Text, c.fg(.9f));
        }
    }
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        auto box = render::rect(item.box);
        ui::State state;
        state.hot = hot[i];
        if (item.id == WindowsSettings) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            c.text(tr::get(tr::OpenWindowsSettings), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM,
                   c.accent(lerp(ui::alpha::TextDim, 1.f, hot[i])), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == Confirm || item.id == Cancel) {
            ui::button(c, box, tr::get(item.id == Confirm ? tr::Confirm : tr::Cancel),
                       item.id == Confirm ? (dangerous(pending) ? ui::Kind::Destructive : ui::Kind::Primary) : ui::Kind::Normal, state);
        } else if (item.id >= AdapterRow) {
            const auto& adapter = adapters[item.id - AdapterRow];
            ui::row(c, box, adapter.name, tr::get(adapter.up ? tr::NetUp : tr::NetDown), nullptr, false, state, false, 16.f * s);
            float cy = (box.top + box.bottom) / 2, cx = box.left + px(12) + 4 * s;
            c.fill(D2D1::RectF(cx - 4 * s, cy - 4 * s, cx + 4 * s, cy + 4 * s), 4, adapter.up ? c.accent() : c.fg(.3f));
        } else {
            const wchar_t* label = item.id == Lock ? tr::get(tr::PowerLock) : item.id == SleepAction ? tr::get(tr::PowerSleep)
                                   : item.id == SignOut ? tr::get(tr::PowerSignOut) : item.id == Restart ? tr::get(tr::PowerRestart)
                                                                                    : tr::get(tr::PowerShutdown);
            ui::row(c, box, label, L"", nullptr, false, state, item.id == Restart || item.id == Shutdown); // sign out is calm: red only where data can be lost
        }
    }
    if (!notice.empty()) {
        int top = items.empty() ? 0 : items.back().box.top - px(28);
        RECT line{px(16), top, r.right - px(16), top + px(20)};
        c.text(notice, line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, render::color(style.danger));
    }
    target.end();
}
// Eases the highlight and the open/close slide; the timer stops once everything has settled.
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = closing || now - openedAt < OpenMs;
    for (size_t i = 0; i < hot.size(); ++i) busy |= ui::approach(hot[i], (int)i == selected ? 1.f : 0.f, dt, ui::time::Hover);
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (closing && now - closingAt >= CloseMs) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        KillTimer(window, AnimTimer);
        lastTick = 0;
    }
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (a == AnimTimer) step();
            else if (a == DataTimer && !pending) {
                refreshData();
                relayout();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int index = itemAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index != selected) {
                selected = index;
                wake();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            selected = -1;
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            int index = itemAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (index >= 0) activate(items[index].id);
            return 0;
        }
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) startClose();
            else if ((a == VK_DOWN || a == VK_UP || a == VK_TAB) && !items.empty()) {
                int count = (int)items.size(), step = a == VK_UP || (a == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? count - 1 : 1;
                selected = selected < 0 ? (step == 1 ? 0 : count - 1) : (selected + step) % count;
                wake();
            } else if ((a == VK_RETURN || a == VK_SPACE) && selected >= 0) activate(items[selected].id);
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            KillTimer(w, AnimTimer);
            KillTimer(w, DataTimer);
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
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            } else if (!wcscmp(args[i], L"--sound"))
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
        launchNow(nullptr, L"AetherUIMixer.exe", mixerArguments.c_str());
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
    target.software = true; // small flyout: skip the ~190 ms GPU driver load of a fresh process
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Control";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, wc.lpszClassName,
                             tr::get(mode == 1 ? tr::CtlNetworkTitle : tr::CtlPowerTitle), WS_POPUP, 0, 0, 100, 100, nullptr,
                             nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    refreshData();
    layout(px(340));
    place();
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, 2000, nullptr);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
