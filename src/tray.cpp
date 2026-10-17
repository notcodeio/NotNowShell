#include "common.hpp"
#include "panel_layout.hpp"
#include <commctrl.h>
#include <cstring>
MODULE_ABI_EXPORT
// Shell32 transports NOTIFYICONDATA as fixed-width 32-bit handles, including on x64.
// This Explorer-compatible WM_COPYDATA protocol is undocumented: keep it isolated.
#pragma pack(push, 4)
struct WireIcon {
    DWORD size, window, id, flags, callback, icon;
    wchar_t tip[128];
    DWORD state, stateMask;
    wchar_t info[256];
    DWORD version;
    wchar_t infoTitle[64];
    DWORD infoFlags;
    GUID guid;
    DWORD balloon;
};
struct WirePacket {
    DWORD signature, message;
    WireIcon icon;
};
struct WireIdentifier {
    DWORD signature, message, size, padding, window, id;
    GUID guid;
};
#pragma pack(pop)
static_assert(sizeof(WireIcon) == 956, "tray wire ABI");
static_assert(sizeof(WireIdentifier) == 40, "tray rect ABI");
struct Icon {
    HWND owner;
    UINT id, callback, version = 0;
    GUID guid{};
    bool byGuid = false, hidden = false;
    HICON image = nullptr;
    std::wstring tip;
};
static Host host;
static HWND tray = nullptr, notify = nullptr, tooltip = nullptr;
static Theme theme;
static std::vector<Icon> icons;
static int cell = 30;
// The tray sits inside the panel band on the primary monitor, left of the clock,
// so tiled windows never end up underneath it.
static bool panelEnabled = true, panelBottom = false;
static int panelHeight = 42, panelMargin = 8;
static RECT lastTray{};
static bool lastVisible = false;
static void loadLayout() {
    panelEnabled = GetPrivateProfileIntW(L"modules", L"panel", 1, host.config) != 0;
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(host.config, L"appearance", L"panelMargin", 8, 0, 24);
    panelBottom = ini(host.config, L"appearance", L"panelPosition", L"top") == L"bottom";
}
struct Notice {
    Icon source;
    std::wstring title, text;
};
static HWND balloon = nullptr;
static std::vector<Notice> notices;
static bool noticeVisible = false;
static void callback(Icon& i, UINT event);
static void showNotice();
static void dismissNotice(UINT reason) {
    if (notices.empty()) return;
    auto source = notices.front().source;
    bool shown = noticeVisible;
    noticeVisible = false;
    KillTimer(balloon, 1);
    ShowWindow(balloon, SW_HIDE);
    notices.erase(notices.begin());
    if (shown) callback(source, reason);
    showNotice();
}
static void showNotice() {
    if (noticeVisible || !balloon) return;
    while (!notices.empty() && !IsWindow(notices.front().source.owner)) notices.erase(notices.begin());
    if (notices.empty()) return;
    // Keep notifications queued while a fullscreen game or video is in front.
    if (fullscreenForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY))) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
    int width = std::min(380, (int)(mi.rcWork.right - mi.rcWork.left) - 24), height = 180;
    int y = mi.rcWork.bottom - height - cell - 24;
    if (panelEnabled) {
        int band = MulDiv(panelHeight + 2 * panelMargin, GetDpiForWindow(tray), 96);
        y = panelBottom ? mi.rcMonitor.bottom - band - height - 12 : mi.rcMonitor.top + band + 12;
    }
    SetWindowPos(balloon, HWND_TOPMOST, mi.rcWork.right - width - 12, y, width, height, SWP_NOACTIVATE);
    SetWindowTextW(balloon, notices.front().title.c_str());
    noticeVisible = true;
    ShowWindow(balloon, SW_SHOWNOACTIVATE);
    InvalidateRect(balloon, nullptr, TRUE);
    UINT seconds = 10;
    SystemParametersInfoW(SPI_GETMESSAGEDURATION, 0, &seconds, 0);
    SetTimer(balloon, 1, std::max(10u, std::min(60u, seconds)) * 1000, nullptr);
    callback(notices.front().source, NIN_BALLOONSHOW);
}
static void cancelNotices(const Icon& icon) {
    auto matches = [&](const Notice& n) {
        return icon.byGuid ? n.source.byGuid && IsEqualGUID(icon.guid, n.source.guid)
                           : icon.owner == n.source.owner && icon.id == n.source.id;
    };
    bool active = noticeVisible && !notices.empty() && matches(notices.front());
    Icon source{};
    if (active) source = notices.front().source;
    notices.erase(std::remove_if(notices.begin(), notices.end(), matches), notices.end());
    if (active) {
        noticeVisible = false;
        KillTimer(balloon, 1);
        ShowWindow(balloon, SW_HIDE);
        callback(source, NIN_BALLOONHIDE);
    }
    showNotice();
}
static void receiveNotice(const Icon& icon, const WireIcon& n) {
    if (!n.info[0]) {
        cancelNotices(icon);
        return;
    }
    if (n.infoFlags & NIIF_RESPECT_QUIET_TIME) {
        QUERY_USER_NOTIFICATION_STATE state{};
        if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state != QUNS_ACCEPTS_NOTIFICATIONS) {
            auto copy = icon;
            callback(copy, NIN_BALLOONHIDE);
            return;
        }
    }
    if ((n.flags & NIF_REALTIME) && noticeVisible) return;
    if (notices.size() >= 32) return;
    notices.push_back(
        {icon, std::wstring(n.infoTitle, wcsnlen(n.infoTitle, 64)), std::wstring(n.info, wcsnlen(n.info, 256))});
    showNotice();
}
static LRESULT CALLBACK balloonProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, theme.fg);
            auto old = SelectObject(dc, theme.font);
            if (!notices.empty()) {
                RECT title{16, 12, r.right - 42, 42}, body{16, 48, r.right - 16, r.bottom - 12};
                DrawTextW(dc, notices.front().title.c_str(), -1, &title, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                DrawTextW(dc, notices.front().text.c_str(), -1, &body, DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            RECT close{r.right - 36, 8, r.right - 8, 36};
            DrawTextW(dc, L"×", 1, &close, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, old);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONUP: {
            RECT r;
            GetClientRect(w, &r);
            dismissNotice(GET_X_LPARAM(b) >= r.right - 40 && GET_Y_LPARAM(b) < 40 ? NIN_BALLOONHIDE
                                                                                  : NIN_BALLOONUSERCLICK);
            return 0;
        }
        case WM_TIMER:
            if (a == 1) {
                dismissNotice(NIN_BALLOONTIMEOUT);
                return 0;
            }
            break;
        case WM_CLOSE: dismissNotice(NIN_BALLOONHIDE); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(w, m, a, b);
}
static bool same(const Icon& a, const WireIcon& b) {
    return (b.flags & NIF_GUID) ? a.byGuid && IsEqualGUID(a.guid, b.guid)
                                : a.owner == (HWND)(UINT_PTR)b.window && a.id == b.id;
}
static void position() {
    if (!tray) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    int count = 0;
    for (auto& i : icons)
        if (!i.hidden) ++count;
    int width = std::max(cell, cell * count);
    RECT target{mi.rcWork.right - width - 12, mi.rcWork.bottom - cell - 12, 0, 0};
    target.right = target.left + width;
    target.bottom = target.top + cell;
    if (panelEnabled) {
        UINT dpi = GetDpiForWindow(tray);
        // Inside the floating bar, left of the clock (see panel_layout.hpp).
        int bar = MulDiv(panelHeight, dpi, 96), margin = MulDiv(panelMargin, dpi, 96);
        int band = bar + 2 * margin;
        target = {mi.rcMonitor.right - panel::trayInset(panelMargin, (int)dpi) - width,
                  (panelBottom ? mi.rcMonitor.bottom - band : mi.rcMonitor.top) + margin, 0, 0};
        target.right = target.left + width;
        target.bottom = target.top + bar;
    }
    SetWindowPos(tray, HWND_TOPMOST, target.left, target.top, target.right - target.left, target.bottom - target.top,
                 SWP_NOACTIVATE);
    bool covered = fullscreenForeground(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)) != nullptr;
    ShowWindow(tray, count && !covered ? SW_SHOWNOACTIVATE : SW_HIDE);
    InvalidateRect(tray, nullptr, FALSE);
    // Let the panel shrink its task area when the tray footprint changes.
    if (!EqualRect(&target, &lastTray) || lastVisible != (count != 0)) {
        lastTray = target;
        lastVisible = count != 0;
        PostMessageW(host.window, EV_REFRESH, 0, 0);
    }
}
static bool receive(DWORD message, const WireIcon& n) {
    if (n.size < 24) return false;
    auto it = std::find_if(icons.begin(), icons.end(), [&](auto& i) { return same(i, n); });
    if (message == NIM_DELETE) {
        if (it != icons.end()) {
            cancelNotices(*it);
            if (it->image) DestroyIcon(it->image);
            icons.erase(it);
        }
        position();
        return true;
    }
    if (message == NIM_ADD && it == icons.end()) {
        if (!IsWindow((HWND)(UINT_PTR)n.window) || icons.size() >= 256) return false;
        Icon i{};
        i.owner = (HWND)(UINT_PTR)n.window;
        i.id = n.id;
        i.byGuid = (n.flags & NIF_GUID) != 0;
        i.guid = n.guid;
        icons.push_back(i);
        it = icons.end() - 1;
    }
    if (it == icons.end()) return false;
    if (message == NIM_SETVERSION) {
        it->version = n.version;
        return true;
    }
    if (message == NIM_SETFOCUS) {
        SetForegroundWindow(tray);
        return true;
    }
    if (message != NIM_ADD && message != NIM_MODIFY) return false;
    if (n.flags & NIF_MESSAGE) it->callback = n.callback;
    if (n.flags & NIF_ICON) {
        if (it->image) DestroyIcon(it->image);
        it->image = CopyIcon((HICON)(UINT_PTR)n.icon);
    }
    if (n.flags & NIF_TIP) it->tip = std::wstring(n.tip, wcsnlen(n.tip, 128));
    if (n.flags & NIF_STATE)
        it->hidden = (((it->hidden ? NIS_HIDDEN : 0) & ~n.stateMask) | (n.state & n.stateMask)) & NIS_HIDDEN;
    position();
    if (n.flags & NIF_INFO) receiveNotice(*it, n);
    return true;
}
static Icon* at(int x) {
    int j = 0;
    for (auto& i : icons)
        if (!i.hidden) {
            if (x >= j * cell && x < (j + 1) * cell) return &i;
            ++j;
        }
    return nullptr;
}
static void callback(Icon& i, UINT event) {
    if (!IsWindow(i.owner) || !i.callback) return;
    POINT pt;
    GetCursorPos(&pt);
    AllowSetForegroundWindow(ASFW_ANY);
    if (i.version >= NOTIFYICON_VERSION_4)
        PostMessageW(i.owner, i.callback, MAKEWPARAM(pt.x, pt.y), MAKELPARAM(event, i.id));
    else
        PostMessageW(i.owner, i.callback, i.id, event);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_COPYDATA) {
        auto data = (COPYDATASTRUCT*)b;
        if (!data || !data->lpData || data->cbData > 65536) return FALSE;
        if (data->dwData == 3) {
            if (data->cbData < sizeof(WireIdentifier)) return FALSE;
            WireIdentifier id{};
            memcpy(&id, data->lpData, sizeof(id));
            if (id.message != 1 && id.message != 2) return FALSE;
            RECT r;
            GetWindowRect(tray, &r);
            int index = 0;
            GUID empty{};
            for (auto& icon : icons) {
                bool match = (!IsEqualGUID(id.guid, empty) && icon.byGuid && IsEqualGUID(icon.guid, id.guid)) ||
                             (icon.owner == (HWND)(UINT_PTR)id.window && icon.id == id.id);
                if (match) {
                    if (icon.hidden) return FALSE;
                    int left = r.left + index * cell;
                    return id.message == 1 ? MAKELPARAM(left, r.top) : MAKELPARAM(left + cell, r.top + cell);
                }
                if (!icon.hidden) ++index;
            }
            return FALSE;
        }
        if (data->dwData != 1 || data->cbData < 8 + 24) return FALSE;
        WirePacket p{};
        memcpy(&p, data->lpData, std::min((size_t)data->cbData, sizeof(p)));
        if (p.icon.size > sizeof(WireIcon) || data->cbData < 8 + std::min(p.icon.size, (DWORD)sizeof(WireIcon)))
            return FALSE;
        return receive(p.message, p.icon);
    }
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            int j = 0;
            for (auto& i : icons)
                if (!i.hidden) {
                    if (i.image)
                        DrawIconEx(dc, j * cell + (cell - 20) / 2, (r.bottom - 20) / 2, i.image, 20, 20, 0, nullptr,
                                   DI_NORMAL);
                    ++j;
                }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEMOVE: {
            if (auto i = at(GET_X_LPARAM(b))) {
                callback(*i, WM_MOUSEMOVE);
                TOOLINFOW tool{sizeof(tool)};
                tool.hwnd = w;
                tool.uId = 1;
                tool.lpszText = (LPWSTR)i->tip.c_str();
                SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&tool);
            }
            MSG msg{w, m, a, b};
            SendMessageW(tooltip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            if (auto i = at(GET_X_LPARAM(b))) {
                if (i->version >= NOTIFYICON_VERSION_4) {
                    if (m == WM_LBUTTONUP)
                        callback(*i, NIN_SELECT);
                    else if (m == WM_RBUTTONUP)
                        callback(*i, WM_CONTEXTMENU);
                    else if (m == WM_LBUTTONDBLCLK)
                        callback(*i, m);
                } else
                    callback(*i, m);
            }
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE: position(); return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    // Never impersonate or hijack Explorer's notification area during preview.
    if (!h->shell || FindWindowW(L"Shell_TrayWnd", nullptr)) return TRUE;
    theme.init(h->config);
    loadLayout();
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"Shell_TrayWnd";
    wc.style = CS_DBLCLKS;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc)) return FALSE;
    tray = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, wc.lpszClassName, L"AetherUI Tray",
                           WS_POPUP, 0, 0, 30, 30, nullptr, nullptr, wc.hInstance, nullptr);
    if (!tray) return FALSE;
    wc.lpszClassName = L"TrayNotifyWnd";
    RegisterClassW(&wc);
    notify = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 1, 1, tray, nullptr, wc.hInstance, nullptr);
    tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, tray,
                              nullptr, wc.hInstance, nullptr);
    wc.lpszClassName = L"AetherUI.Notification";
    wc.lpfnWndProc = balloonProc;
    RegisterClassW(&wc);
    balloon = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, wc.lpszClassName, L"",
                              WS_POPUP | WS_BORDER, 0, 0, 380, 180, nullptr, nullptr, wc.hInstance, nullptr);
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = tray;
    tool.uId = 1;
    tool.rect = {0, 0, 10000, 100};
    tool.lpszText = (LPWSTR)L"";
    SendMessageW(tooltip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
    ChangeWindowMessageFilterEx(tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    DWORD_PTR result;
    SendMessageTimeoutW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0, SMTO_ABORTIFHUNG, 1000,
                        &result);
    return TRUE;
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM, LPARAM) {
    Activity active(host);
    if (m == EV_CONFIG && tray) {
        loadLayout();
        theme.free();
        theme.init(host.config);
        position();
        if (balloon) InvalidateRect(balloon, nullptr, TRUE);
    }
    if (m == EV_REFRESH && tray) {
        if (noticeVisible && !notices.empty() && !IsWindow(notices.front().source.owner))
            dismissNotice(NIN_BALLOONHIDE);
        icons.erase(std::remove_if(icons.begin(), icons.end(),
                                   [](auto& i) {
                                       if (IsWindow(i.owner)) return false;
                                       if (i.image) DestroyIcon(i.image);
                                       return true;
                                   }),
                    icons.end());
        position();
        showNotice();
    }
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    if (noticeVisible && !notices.empty()) callback(notices.front().source, NIN_BALLOONHIDE);
    notices.clear();
    noticeVisible = false;
    for (auto& i : icons)
        if (i.image) DestroyIcon(i.image);
    icons.clear();
    if (tray) {
        if (balloon) DestroyWindow(balloon);
        balloon = nullptr;
        DestroyWindow(tooltip);
        DestroyWindow(notify);
        DestroyWindow(tray);
        tray = notify = tooltip = nullptr;
        UnregisterClassW(L"Shell_TrayWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"TrayNotifyWnd", GetModuleHandleW(nullptr));
        UnregisterClassW(L"AetherUI.Notification", GetModuleHandleW(nullptr));
    }
    theme.free();
}
