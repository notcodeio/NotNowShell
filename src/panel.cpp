#include "common.hpp"
#include "render.hpp"
#include "panel_layout.hpp"
#include "snip.hpp"
#include "audio.hpp"
#include "glyphs.hpp"
#include "strings.hpp"
#include "ui_menu.hpp"
#include <map>
#include <shellapi.h>
MODULE_ABI_EXPORT
struct Panel {
    HWND w;
    HMONITOR monitor;
    Theme theme;
    int dpi, height; // `height` is the band thickness: height of a top/bottom panel, width of a left/right one
    bool appbar = false;
    UINT appbarEdge = 0; // edge the appbar is registered for; a change needs ABM_REMOVE + ABM_NEW
    std::vector<HWND> tasks;
    std::vector<RECT> taskRects;
    // Vertical panels show a window as its icon: handle (owned only when it came from SHGetFileInfo) and D2D bitmap.
    struct TaskIcon {
        HICON icon = nullptr;
        bool owned = false;
        ID2D1Bitmap* bitmap = nullptr;
        int size = 0;
        ULONGLONG fetched = 0;
    };
    std::map<HWND, TaskIcon> icons;
    ID2D1DeviceContext* iconOwner = nullptr;
    HWND tip = nullptr;
    int tipTarget = -2;
    render::Surface surface;
    bool direct = false;
    ULONGLONG uncoveredSince = 0;
    panel::Layout layout;
};
static Host host;
static std::vector<Panel*> panels;
static int current = 0, spaces = 5;
static bool tiled = true;
static UINT appbarMsg;
static HWND desktop = nullptr;
static bool windowModule = true;
// Settings cached from the INI at Start and on EV_CONFIG, never in input or paint handlers.
static int panelHeight = 42, panelMargin = 8, panelRadius = 12, panelOpacity = 88;
static WPARAM occupiedSpaces = 0;
static panel::Edge edge = panel::Edge::Top;
static bool middleClose = false, wheelSwitch = true;
static bool reserveWorkArea = false;
static std::wstring fontFace = L"Segoe UI";
static render::Device device;
static Theme desktopTheme;
static int desktopDpi = 0;
// Master volume behind the speaker button. COM is initialised lazily on the panel (UI) thread.
static audio::Endpoint endpoint;
static float volumeLevel = 0;
static BOOL volumeMuted = FALSE;
static bool volumeKnown = false, comReady = false;
static ULONGLONG volumeShownUntil = 0; // after a wheel step the button shows the percentage for a moment
constexpr UINT_PTR VolumeTimer = 3;
static bool readVolume() {
    if (!comReady) {
        auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        comReady = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    float level = 0;
    BOOL muted = FALSE;
    bool ok = comReady && endpoint.read(level, muted);
    bool changed = ok != volumeKnown || (ok && (level != volumeLevel || muted != volumeMuted));
    volumeKnown = ok;
    if (ok) {
        volumeLevel = level;
        volumeMuted = muted;
    }
    return changed;
}
static void nudgeVolume(int notches) {
    readVolume();
    if (!volumeKnown) return;
    float next = mixer::stepped(volumeLevel, notches);
    if (endpoint.setLevel(next)) {
        volumeLevel = next;
        if (next > 0.f && volumeMuted && endpoint.setMute(FALSE)) volumeMuted = FALSE;
        volumeShownUntil = GetTickCount64() + 1400;
    }
}
static void toggleVolumeMute() {
    readVolume();
    if (volumeKnown && endpoint.setMute(!volumeMuted)) volumeMuted = !volumeMuted;
}
// Length (width, or height on a left/right panel) of AetherUI's own tray when it is embedded in this panel's band.
static int trayLength(const Panel* p) {
    auto tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tray || !IsWindowVisible(tray)) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(tray, &pid);
    if (pid != GetCurrentProcessId() || MonitorFromWindow(tray, MONITOR_DEFAULTTONEAREST) != p->monitor) return 0;
    RECT r;
    GetWindowRect(tray, &r);
    return panel::isVertical(edge) ? r.bottom - r.top : r.right - r.left;
}
// Icon of a window for the vertical panel: its own (WM_GETICON, class icon), else the icon of its executable.
static HICON windowIcon(HWND w, bool& owned) {
    owned = false;
    DWORD_PTR icon = 0;
    for (WPARAM kind : {(WPARAM)ICON_BIG, (WPARAM)ICON_SMALL2, (WPARAM)ICON_SMALL})
        if (SendMessageTimeoutW(w, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 30, &icon) && icon)
            return (HICON)icon;
    if (auto h = (HICON)GetClassLongPtrW(w, GCLP_HICON)) return h;
    if (auto h = (HICON)GetClassLongPtrW(w, GCLP_HICONSM)) return h;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = MAX_PATH * 2;
        bool got = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
        CloseHandle(process);
        SHFILEINFOW info{};
        if (got && SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon) {
            owned = true;
            return info.hIcon;
        }
    }
    return nullptr;
}
static void dropIcon(Panel::TaskIcon& i) {
    render::release(i.bitmap);
    if (i.owned && i.icon) DestroyIcon(i.icon);
    i = {};
}
static void freeIcons(Panel* p) {
    for (auto& entry : p->icons) dropIcon(entry.second);
    p->icons.clear();
    p->iconOwner = nullptr;
}
// Keeps one icon per listed window (refetched every few seconds: browsers and players change theirs) and forgets the rest.
static void syncIcons(Panel* p) {
    auto now = GetTickCount64();
    for (auto it = p->icons.begin(); it != p->icons.end();)
        if (std::find(p->tasks.begin(), p->tasks.end(), it->first) == p->tasks.end()) {
            dropIcon(it->second);
            it = p->icons.erase(it);
        } else
            ++it;
    for (auto w : p->tasks) {
        auto& entry = p->icons[w];
        if (entry.fetched && now - entry.fetched < 4000) continue;
        if (entry.owned && entry.icon) { // the executable's icon never changes
            entry.fetched = now;
            continue;
        }
        bool owned = false;
        auto icon = windowIcon(w, owned);
        // A window answering with the same handle keeps its converted bitmap.
        if (icon && icon == entry.icon) {
            if (owned) DestroyIcon(icon);
        } else {
            dropIcon(entry);
            entry.icon = icon;
            entry.owned = owned;
        }
        entry.fetched = now;
    }
}
static void loadSettings() {
    spaces = number(host.config, L"windows", L"workspaces", 5, 1, 9);
    windowModule = GetPrivateProfileIntW(L"modules", L"windows", 1, host.config) != 0;
    panelHeight = number(host.config, L"appearance", L"panelHeight", 42, 28, 90);
    panelMargin = number(host.config, L"appearance", L"panelMargin", 8, 0, 24);
    panelRadius = number(host.config, L"appearance", L"panelRadius", 12, 0, 20);
    panelOpacity = number(host.config, L"appearance", L"panelOpacity", 88, 40, 100);
    fontFace = ini(host.config, L"appearance", L"font", L"Segoe UI");
    tr::setLanguage(ini(host.config, L"ui", L"language", L"auto"));
    edge = panel::parseEdge(ini(host.config, L"appearance", L"panelPosition", L"top"));
    reserveWorkArea = GetPrivateProfileIntW(L"appearance", L"reserveWorkArea", 0, host.config) != 0;
    middleClose = GetPrivateProfileIntW(L"mouse", L"taskMiddleClose", 0, host.config) != 0;
    wheelSwitch = GetPrivateProfileIntW(L"mouse", L"workspaceWheel", 1, host.config) != 0;
    desktopTheme.free();
    desktopDpi = 0;
}
static void place(Panel* p) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(p->monitor, &mi);
    RECT r = mi.rcMonitor;
    // The window is the whole band; the visible bar floats inside it by panelMargin.
    p->height = MulDiv(panelHeight + 2 * panelMargin, p->dpi, 96);
    UINT abEdge = edge == panel::Edge::Bottom ? ABE_BOTTOM
                  : edge == panel::Edge::Left ? ABE_LEFT
                  : edge == panel::Edge::Right ? ABE_RIGHT
                                               : ABE_TOP;
    APPBARDATA a{sizeof(a)};
    a.hWnd = p->w;
    a.uEdge = abEdge;
    a.rc = r;
    if (p->appbar && p->appbarEdge != abEdge) {
        SHAppBarMessage(ABM_REMOVE, &a);
        p->appbar = false;
    }
    // With our own Shell_TrayWnd on top (tray takeover) appbar messages go to nobody: registering would only leave
    // a reservation Explorer never releases. The windows module cuts the band out of the tiling area instead.
    bool ownTaskbar = !host.shell && GetPrivateProfileIntW(L"tray", L"takeover", 0, host.config) != 0 &&
                      GetPrivateProfileIntW(L"explorer", L"hideTaskbar", 0, host.config) != 0;
    if (p->appbar && ownTaskbar) {
        SHAppBarMessage(ABM_REMOVE, &a);
        p->appbar = false;
    }
    if (ownTaskbar && !EqualRect(&mi.rcWork, &mi.rcMonitor)) // drop reservations left behind by an earlier appbar
        SystemParametersInfoW(SPI_SETWORKAREA, 0, &mi.rcMonitor, SPIF_SENDCHANGE);
    if (!host.shell && !ownTaskbar && !p->appbar) {
        a.uCallbackMessage = appbarMsg;
        p->appbar = SHAppBarMessage(ABM_NEW, &a) != 0;
        p->appbarEdge = abEdge;
    }
    if (p->appbar) {
        SHAppBarMessage(ABM_QUERYPOS, &a);
        a.rc = panel::band(a.rc, p->height, edge);
        SHAppBarMessage(ABM_SETPOS, &a);
        r = a.rc;
    } else
        r = panel::band(r, p->height, edge);
    SetWindowPos(p->w, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    // Without Explorer nobody reserves the panel band: shrink the work area so maximised windows, app menus
    // and dialogs stay clear of the bar (restored in releaseWorkArea).
    if (host.shell && reserveWorkArea) {
        RECT work = panel::without(mi.rcMonitor, p->height, edge);
        SystemParametersInfoW(SPI_SETWORKAREA, 0, &work, SPIF_SENDCHANGE);
    }
}
static void releaseWorkArea(const Panel* p) {
    if (!host.shell || !reserveWorkArea) return;
    MONITORINFO mi{sizeof(mi)};
    if (GetMonitorInfoW(p->monitor, &mi)) SystemParametersInfoW(SPI_SETWORKAREA, 0, &mi.rcMonitor, SPIF_SENDCHANGE);
}
static BOOL CALLBACK collect(HWND w, LPARAM arg) {
    auto p = (Panel*)arg;
    if (appWindow(w) && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == p->monitor) p->tasks.push_back(w);
    return TRUE;
}
static void refresh(Panel* p) {
    // Step aside for fullscreen games and video like the Windows taskbar does. Hiding is immediate, coming
    // back waits until the foreground has stayed uncovered for a moment: a game that flaps between covered and
    // uncovered (overlays, launchers) would otherwise make a topmost window pop over it and flash the screen.
    bool covered = fullscreenForeground(p->monitor) != nullptr;
    bool visible = IsWindowVisible(p->w) != 0;
    if (covered) {
        p->uncoveredSince = 0;
        if (visible) {
            startupLog(host, (L"panel hide (covered) at " + stamp()).c_str());
            ShowWindow(p->w, SW_HIDE);
        }
        return;
    }
    if (!visible) {
        auto now = GetTickCount64();
        if (!p->uncoveredSince) p->uncoveredSince = now;
        if (now - p->uncoveredSince < 400) {
            SetTimer(p->w, 2, 450, nullptr);
            return;
        }
        p->uncoveredSince = 0;
        ShowWindow(p->w, SW_SHOWNOACTIVATE);
        SetWindowPos(p->w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        startupLog(host, (L"panel show at " + stamp()).c_str());
        PostMessageW(host.window, EV_REFRESH, 0, 0);
    }
    p->tasks.clear();
    EnumWindows(collect, (LPARAM)p);
    syncIcons(p);
    InvalidateRect(p->w, nullptr, FALSE);
}
static panel::Layout layoutFor(Panel* p) {
    RECT r;
    GetClientRect(p->w, &r);
    panel::Metrics m;
    m.width = r.right;
    m.height = r.bottom;
    m.dpi = p->dpi;
    m.margin = panelMargin;
    m.spaces = spaces;
    m.tasks = (int)p->tasks.size();
    m.tray = trayLength(p);
    m.vertical = panel::isVertical(edge);
    return panel::compute(m);
}
static std::wstring clockTime(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%02d:%02d", now.wHour, now.wMinute);
    return text;
}
static std::wstring clockDate(const SYSTEMTIME& now) {
    wchar_t text[64]{};
    if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, L"ddd d MMM", text, 64, nullptr))
        swprintf(text, 64, L"%02d.%02d", now.wDay, now.wMonth);
    return text;
}
static std::wstring clockDateShort(const SYSTEMTIME& now) {
    wchar_t text[16];
    swprintf(text, 16, L"%02d.%02d", now.wDay, now.wMonth);
    return text;
}
// Direct2D frame: rounded floating bar, antialiased text, transparent margins.
static bool drawDirect(Panel* p, const panel::Layout& l) {
    if (!p->direct) return false;
    if (!p->surface.ok() && !p->surface.attach(device, p->w)) return false;
    auto dc = p->surface.begin();
    if (dc && dc != p->iconOwner) { // bitmaps belong to the device context that made them
        for (auto& entry : p->icons) render::release(entry.second.bitmap);
        p->iconOwner = dc;
    }
    if (!dc) return false;
    auto& t = p->theme;
    auto write = device.write;
    float s = p->dpi / 96.f;
    auto face = fontFace.c_str();
    bool vertical = panel::isVertical(edge);
    auto bar = render::rect(l.bar);
    float radius = panelRadius * s;
    // The tray is a transparent Direct2D layer over the bar, so the bar can stay translucent.
    render::fillRound(dc, bar, radius, render::color(t.bg, panelOpacity / 100.f));
    render::strokeRound(dc, D2D1::RectF(bar.left + .5f, bar.top + .5f, bar.right - .5f, bar.bottom - .5f), radius,
                        render::color(t.fg, .08f), 1.f);
    // Logo: a diamond outline with a filled core, then the wordmark.
    ID2D1SolidColorBrush* accent = nullptr;
    dc->CreateSolidColorBrush(render::color(t.accent), &accent);
    if (accent) {
        float cx = vertical ? (l.logo.left + l.logo.right) / 2.f : l.logo.left + 16 * s, cy = (l.logo.top + l.logo.bottom) / 2.f;
        dc->SetTransform(D2D1::Matrix3x2F::Rotation(45.f, D2D1::Point2F(cx, cy)));
        float outer = 4.6f * s, inner = 2.1f * s;
        dc->DrawRectangle(D2D1::RectF(cx - outer, cy - outer, cx + outer, cy + outer), accent, 1.6f * s);
        dc->FillRectangle(D2D1::RectF(cx - inner, cy - inner, cx + inner, cy + inner), accent);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    render::release(accent);
    if (!vertical) {
        RECT word = l.logo;
        word.left += (LONG)(30 * s);
        render::text(dc, write, L"AETHER", word, face, 13 * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(t.accent));
    }
    for (size_t i = 0; i < l.spaces.size(); ++i) {
        auto cell = render::rect(l.spaces[i]);
        bool active = (int)i == current;
        if (active) {
            render::fillRound(dc, cell, 8 * s, render::color(t.accent, .18f));
            float cx = (cell.left + cell.right) / 2;
            render::fillRound(dc, D2D1::RectF(cx - 3 * s, cell.bottom - 5 * s, cx + 3 * s, cell.bottom - 3 * s), 1 * s,
                              render::color(t.accent));
        } else if (occupiedSpaces & ((WPARAM)1 << i)) {
            float cx = (cell.left + cell.right) / 2;
            render::fillRound(dc, D2D1::RectF(cx - 2 * s, cell.bottom - 6 * s, cx + 2 * s, cell.bottom - 2 * s), 2 * s,
                              render::color(t.fg, .55f));
        }
        render::text(dc, write, std::to_wstring(i + 1), l.spaces[i], face, 13 * s,
                     active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                     active ? render::color(t.accent) : render::color(t.fg, .7f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    auto foreground = GetForegroundWindow();
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i) {
        bool focused = p->tasks[i] == foreground;
        {
            // A window is its icon: a square tile centred in the row, tinted while it has focus.
            RECT row = l.tasks[i];
            int side = std::min<int>(row.bottom - row.top, l.spaces.empty() ? 0 : l.spaces[0].right - l.spaces[0].left);
            int cx = (row.left + row.right) / 2, cy = (row.top + row.bottom) / 2;
            RECT tile{cx - side / 2, cy - side / 2, cx - side / 2 + side, cy - side / 2 + side};
            if (focused) {
                render::fillRound(dc, render::rect(tile), 8 * s, render::color(t.accent, .16f));
                // Focus mark on the edge of the tile that faces the bar's inner side.
                auto mark = vertical ? D2D1::RectF((float)l.bar.left + 2 * s, (float)tile.top + side * .25f, (float)l.bar.left + 4.5f * s, (float)tile.bottom - side * .25f)
                                     : D2D1::RectF((float)tile.left + side * .25f, (float)tile.bottom + 0.f, (float)tile.right - side * .25f, (float)tile.bottom + 2.5f * s);
                render::fillRound(dc, mark, 1.2f * s, render::color(t.accent));
            }
            int size = std::max(16, (int)(20 * s + .5f));
            auto found = p->icons.find(p->tasks[i]);
            ID2D1Bitmap* bitmap = nullptr;
            if (found != p->icons.end()) {
                auto& entry = found->second;
                if (!entry.bitmap || entry.size != size) {
                    render::release(entry.bitmap);
                    entry.bitmap = render::iconBitmap(dc, entry.icon, size);
                    entry.size = entry.bitmap ? size : 0;
                }
                bitmap = entry.bitmap;
            }
            if (bitmap) {
                float half = size / 2.f;
                dc->DrawBitmap(bitmap, D2D1::RectF(cx - half, cy - half, cx + half, cy + half), focused ? 1.f : .8f,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else {
                auto name = title(p->tasks[i]);
                render::text(dc, write, name.empty() ? L"?" : name.substr(0, 1), tile, face, 14 * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                             focused ? render::color(t.fg) : render::color(t.fg, .65f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            continue;
        }
    }
    if (windowModule) {
        render::fillRound(dc, render::rect(l.mode), 6 * s, render::color(t.fg, .06f));
        render::text(dc, write, tiled ? L"TILE" : L"FLOAT", l.mode, L"Cascadia Mono", (vertical ? 9.f : 11.f) * s, DWRITE_FONT_WEIGHT_MEDIUM,
                     render::color(t.fg, .65f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    {
        // Speaker button: glyph (slashed when muted), or the percentage right after a wheel step.
        auto box = render::rect(l.volume);
        bool showPercent = volumeKnown && GetTickCount64() < volumeShownUntil;
        float fade = !volumeKnown || volumeMuted ? .45f : 1.f;
        if (showPercent) {
            render::fillRound(dc, box, 8 * s, render::color(t.accent, .14f));
            render::text(dc, write, std::to_wstring(mixer::percent(volumeLevel)), l.volume, L"Cascadia Mono", 11 * s,
                         DWRITE_FONT_WEIGHT_MEDIUM, render::color(t.accent), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else {
            glyphs::draw(dc, device.d2dFactory, glyphs::Kind::Sound, box, s * .9f, render::color(t.fg, .85f * fade));
            if (volumeKnown && volumeMuted) {
                ID2D1SolidColorBrush* brush = nullptr;
                dc->CreateSolidColorBrush(render::color(t.accent), &brush);
                if (brush) {
                    float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
                    glyphs::line(dc, device.d2dFactory, brush, D2D1::Point2F(cx - 9 * s, cy - 9 * s),
                                 D2D1::Point2F(cx + 9 * s, cy + 9 * s), 1.8f * s);
                }
                render::release(brush);
            }
        }
    }
    SYSTEMTIME now;
    GetLocalTime(&now);
    int middle = (l.clock.top + l.clock.bottom) / 2;
    RECT upper{l.clock.left, l.clock.top + (LONG)(3 * s), l.clock.right, middle + (LONG)(2 * s)};
    RECT lower{l.clock.left, middle, l.clock.right, l.clock.bottom - (LONG)(4 * s)};
    // In a column the two lines are centred and the date is short (day.month).
    auto align = vertical ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING;
    render::text(dc, write, clockTime(now), upper, face, (vertical ? 12.f : 13.f) * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                 render::color(t.fg), align);
    render::text(dc, write, vertical ? clockDateShort(now) : clockDate(now), lower, face, (vertical ? 10.f : 11.f) * s,
                 DWRITE_FONT_WEIGHT_NORMAL, render::color(t.fg, .6f), align);
    p->surface.end();
    return true;
}
// GDI fallback when Direct3D/DirectComposition is unavailable: same layout, square shapes.
static void drawGdi(Panel* p, HDC target, const RECT& r, const panel::Layout& l) {
    auto dc = CreateCompatibleDC(target);
    auto bmp = CreateCompatibleBitmap(target, std::max(1L, r.right), std::max(1L, r.bottom));
    auto old = SelectObject(dc, bmp);
    auto font = SelectObject(dc, p->theme.font);
    FillRect(dc, &r, p->theme.brush);
    bool vertical = panel::isVertical(edge);
    label(dc, l.logo, vertical ? L"A" : L"      AETHER", p->theme.accent, vertical ? DT_CENTER | DT_SINGLELINE | DT_VCENTER : DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    for (size_t i = 0; i < l.spaces.size(); ++i)
        label(dc, l.spaces[i], std::to_wstring(i + 1), (int)i == current ? p->theme.accent : p->theme.muted,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    auto foreground = GetForegroundWindow();
    for (size_t i = 0; i < l.tasks.size() && i < p->tasks.size(); ++i) {
        {
            auto found = p->icons.find(p->tasks[i]);
            const RECT& row = l.tasks[i];
            if (found != p->icons.end() && found->second.icon)
                DrawIconEx(dc, (row.left + row.right) / 2 - 10, (row.top + row.bottom) / 2 - 10, found->second.icon, 20, 20, 0,
                           nullptr, DI_NORMAL);
            else
                label(dc, row, title(p->tasks[i]).substr(0, 1), p->tasks[i] == foreground ? p->theme.accent : p->theme.fg,
                      DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            if (p->tasks[i] == foreground) {
                RECT mark = vertical ? RECT{row.left + 2, row.top + 6, row.left + 5, row.bottom - 6}
                                     : RECT{row.left + 6, row.bottom - 4, row.right - 6, row.bottom - 2};
                auto accent = CreateSolidBrush(p->theme.accent);
                FillRect(dc, &mark, accent);
                DeleteObject(accent);
            }
            continue;
        }
    }
    if (windowModule)
        label(dc, l.mode, tiled ? L"TILE" : L"FLOAT", p->theme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    label(dc, l.volume, volumeKnown && !volumeMuted ? L"VOL" : L"MUTE", p->theme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (vertical)
        label(dc, l.clock, clockTime(now) + L"\n" + clockDateShort(now), p->theme.fg, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    else
        label(dc, l.clock, clockDate(now) + L"  " + clockTime(now), p->theme.fg, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, font);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}
// ---- Region screenshot overlay (see snip.hpp) ----
struct Snip {
    HWND w = nullptr;
    render::Surface surface;
    snip::Shot shot;
    ID2D1Bitmap* image = nullptr;
    ID2D1DeviceContext* owner = nullptr;
    Theme theme;
    bool dragging = false, hasSelection = false, finished = false;
    POINT a{}, b{};
    ULONGLONG born = 0, doneAt = 0;
    std::wstring toast;
};
static Snip snipState;
static void snipClose() {
    if (!snipState.w) return;
    KillTimer(snipState.w, 1);
    ReleaseCapture();
    snipState.surface.detach();
    render::release(snipState.image);
    snipState.owner = nullptr;
    auto w = snipState.w;
    snipState.w = nullptr;
    snipState.theme.free();
    snipState.shot = {};
    DestroyWindow(w);
}
static void snipFinish() {
    auto& s = snipState;
    RECT r = snip::selection(s.a, s.b, s.shot.w, s.shot.h);
    int width = r.right - r.left, height = r.bottom - r.top;
    if (width < 6 || height < 6) {
        s.hasSelection = false;
        InvalidateRect(s.w, nullptr, FALSE);
        return;
    }
    auto pixels = snip::crop(s.shot, r);
    auto path = snip::targetPath();
    bool saved = !path.empty() && snip::savePng(path, pixels, width, height);
    bool copied = snip::toClipboard(s.w, pixels, width, height, saved ? snip::readFile(path) : std::vector<uint8_t>{});
    s.toast = copied ? (saved ? L"Скопировано и сохранено в Изображения\\Screenshots" : L"Скопировано в буфер обмена")
                     : (saved ? L"Сохранено в Изображения\\Screenshots" : L"Не удалось сохранить снимок");
    s.finished = true;
    s.dragging = false;
    ReleaseCapture();
    s.doneAt = GetTickCount64();
    InvalidateRect(s.w, nullptr, FALSE);
}
static void snipDraw() {
    auto& s = snipState;
    if (!s.w || !device.ready()) return;
    if (!s.surface.ok() && !s.surface.attach(device, s.w)) return;
    auto dc = s.surface.begin();
    if (!dc) {
        if (s.surface.ok()) s.surface.detach();
        return;
    }
    if (dc != s.owner) {
        render::release(s.image);
        s.owner = dc;
    }
    if (!s.image) {
        ID2D1Bitmap1* bitmap = nullptr;
        auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                                             D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        if (SUCCEEDED(dc->CreateBitmap(D2D1::SizeU(s.shot.w, s.shot.h), s.shot.pixels.data(), s.shot.w * 4, props, &bitmap)))
            s.image = bitmap;
    }
    float scale = GetDpiForWindow(s.w) / 96.f;
    float fade = std::min(1.f, (GetTickCount64() - s.born) / 160.f);
    auto whole = D2D1::RectF(0, 0, (float)s.shot.w, (float)s.shot.h);
    auto face = fontFace.c_str();
    if (s.image) dc->DrawBitmap(s.image, whole, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    render::fillRound(dc, whole, 0, render::color(RGB(0, 0, 0), .55f * fade));
    RECT sel = snip::selection(s.a, s.b, s.shot.w, s.shot.h);
    bool showSelection = s.hasSelection && sel.right > sel.left && sel.bottom > sel.top;
    if (showSelection) {
        auto box = render::rect(sel);
        if (s.image) {
            dc->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
            dc->DrawBitmap(s.image, whole, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            dc->PopAxisAlignedClip();
        }
        render::strokeRound(dc, D2D1::RectF(box.left - .5f, box.top - .5f, box.right + .5f, box.bottom + .5f), 0,
                            render::color(s.theme.accent), 1.5f * scale);
        for (int k = 0; k < 4; ++k) {
            float cx = (k & 1) ? box.right : box.left, cy = (k & 2) ? box.bottom : box.top;
            ID2D1SolidColorBrush* fill = nullptr;
            ID2D1SolidColorBrush* ring = nullptr;
            dc->CreateSolidColorBrush(render::color(s.theme.accent), &fill);
            dc->CreateSolidColorBrush(render::color(s.theme.bg), &ring);
            if (fill && ring) {
                dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.f * scale, 5.f * scale), ring);
                dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 3.5f * scale, 3.5f * scale), fill);
            }
            render::release(fill);
            render::release(ring);
        }
        // Size badge above the selection, below it when there is no room.
        wchar_t text[48];
        swprintf(text, 48, L"%d × %d", (int)(sel.right - sel.left), (int)(sel.bottom - sel.top));
        float badgeW = (float)(wcslen(text) * 8 + 24) * scale, badgeH = 26 * scale;
        float bx = std::min(box.left, (float)s.shot.w - badgeW - 8 * scale);
        float by = box.top - badgeH - 10 * scale < 0 ? box.bottom + 10 * scale : box.top - badgeH - 10 * scale;
        auto pill = D2D1::RectF(bx, by, bx + badgeW, by + badgeH);
        render::fillRound(dc, pill, badgeH / 2, render::color(s.theme.bg, .94f));
        render::strokeRound(dc, D2D1::RectF(pill.left + .5f, pill.top + .5f, pill.right - .5f, pill.bottom - .5f), badgeH / 2,
                            render::color(s.theme.fg, .12f), 1.f);
        render::text(dc, device.write, text, RECT{(LONG)pill.left, (LONG)pill.top, (LONG)pill.right, (LONG)pill.bottom}, face,
                     12.5f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(s.theme.fg), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    // One pill at the top centre: the hint while selecting, the result once the image is saved.
    std::wstring message = s.finished ? s.toast : L"Выделите область   ·   Esc — отмена";
    if (!s.dragging || s.finished) {
        float pillW = std::min((float)s.shot.w - 40 * scale, (float)(message.size() * 8 + 48) * scale), pillH = 36 * scale;
        float px = ((float)s.shot.w - pillW) / 2, py = 28 * scale;
        float alpha = s.finished ? std::min(1.f, (GetTickCount64() - s.doneAt) / 140.f) : fade;
        auto pill = D2D1::RectF(px, py, px + pillW, py + pillH);
        render::fillRound(dc, pill, pillH / 2, render::color(s.theme.bg, .96f * alpha));
        render::strokeRound(dc, D2D1::RectF(pill.left + .5f, pill.top + .5f, pill.right - .5f, pill.bottom - .5f), pillH / 2,
                            render::color(s.finished ? s.theme.accent : s.theme.fg, (s.finished ? .5f : .12f) * alpha), 1.f);
        render::text(dc, device.write, message, RECT{(LONG)pill.left, (LONG)pill.top, (LONG)pill.right, (LONG)pill.bottom}, face,
                     13.5f * scale, DWRITE_FONT_WEIGHT_MEDIUM, render::color(s.theme.fg, alpha), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    s.surface.end();
}
static LRESULT CALLBACK snipProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    auto& s = snipState;
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            snipDraw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return TRUE;
        case WM_TIMER:
            if (a == 1) {
                auto now = GetTickCount64();
                if (s.finished && now - s.doneAt > 1100) {
                    snipClose();
                    return 0;
                }
                if (now - s.born < 200 || s.finished) InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (s.finished) return 0;
            SetCapture(w);
            s.dragging = s.hasSelection = true;
            s.a = s.b = POINT{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (s.dragging) {
                s.b = POINT{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (s.dragging) {
                s.dragging = false;
                s.b = POINT{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                snipFinish();
            }
            return 0;
        case WM_RBUTTONUP: snipClose(); return 0;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) snipClose();
            if ((a == VK_RETURN || a == VK_SPACE) && s.hasSelection && !s.finished) snipFinish();
            return 0;
        case WM_KILLFOCUS:
            // Alt+Tab or a click on another window abandons the selection; the result toast stays until it fades.
            if (!s.finished && !s.dragging) snipClose();
            return 0;
        case WM_CLOSE: snipClose(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static void snipStart() {
    auto& s = snipState;
    if (s.w || !device.ready()) return;
    // Redrawing the panels makes DWM present a frame, which desktop duplication needs for its first image.
    bool captured = snip::capture(device, s.shot, [] {
        for (auto p : panels) {
            InvalidateRect(p->w, nullptr, FALSE);
            UpdateWindow(p->w);
        }
        Sleep(40);
    });
    startupLog(host, (L"Snip capture " + snip::report).c_str());
    if (!captured) return;
    s.theme.init(host.config);
    s.dragging = s.hasSelection = s.finished = false;
    s.born = GetTickCount64();
    s.w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, L"AetherUI.Snip", L"AetherUI Snip", WS_POPUP,
                          s.shot.x, s.shot.y, s.shot.w, s.shot.h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!s.w) {
        s.theme.free();
        s.shot = {};
        return;
    }
    ShowWindow(s.w, SW_SHOW);
    SetForegroundWindow(s.w);
    SetFocus(s.w);
    SetTimer(s.w, 1, 15, nullptr);
}
// Placement for a menu opened by a click on `w`: beside the panel bar when `w` is a panel, at the pointer otherwise.
static ui::MenuPlacement menuPlacement(HWND w) {
    ui::MenuPlacement where;
    GetCursorPos(&where.at);
    for (auto p : panels)
        if (p->w == w) {
            RECT window{};
            GetWindowRect(w, &window);
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            where.avoid = {window.left + p->layout.bar.left, window.top + p->layout.bar.top, window.left + p->layout.bar.right,
                           window.top + p->layout.bar.bottom};
            where.hasAvoid = true;
        }
    return where;
}
static ui::Style menuStyle(HWND w) {
    ui::Style style;
    style.init(host.config, (int)GetDpiForWindow(w));
    return style;
}
static void menu(HWND w) {
    using ui::MenuItem;
    auto item = [](int id, tr::Id label, glyphs::Kind glyph = glyphs::Kind::None) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        entry.glyph = glyph;
        return entry;
    };
    MenuItem layout = item(0, tr::MenuLayout);
    layout.sub = {item(LayoutMaster, tr::MenuLayoutMaster), item(LayoutGrid, tr::MenuLayoutGrid),
                  item(LayoutColumns, tr::MenuLayoutColumns), item(LayoutMonocle, tr::MenuLayoutMonocle)};
    MenuItem quit = item(Quit, tr::MenuQuit);
    quit.danger = true;
    std::vector<MenuItem> items = {item(Launch, tr::MenuLaunch),
                                   item(ToggleTile, tiled ? tr::MenuTilingPause : tr::MenuTilingEnable),
                                   layout,
                                   MenuItem::line(),
                                   item(OpenFiles, tr::MenuFiles, glyphs::Kind::Files),
                                   item(OpenSound, tr::MenuSound, glyphs::Kind::Sound),
                                   item(OpenNetwork, tr::MenuNetwork, glyphs::Kind::Network),
                                   item(OpenPower, tr::MenuPower, glyphs::Kind::Power),
                                   item(Screenshot, tr::MenuScreenshot),
                                   item(ShowSettings, tr::MenuSettings, glyphs::Kind::Settings),
                                   MenuItem::line(),
                                   item(RestoreExplorer, tr::MenuRestoreExplorer),
                                   quit};
    auto c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c) command(host, c);
}
static void taskMenu(HWND w, HWND task) {
    using ui::MenuItem;
    auto item = [](int id, tr::Id label) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        return entry;
    };
    MenuItem move = item(0, tr::TaskMoveTo);
    for (int i = 0; i < spaces; ++i) {
        MenuItem target;
        target.id = 100 + i;
        target.label = tr::format(tr::get(tr::TaskWorkspace), std::to_wstring(i + 1));
        move.sub.push_back(target);
    }
    MenuItem close = item(3, tr::TaskClose);
    close.danger = true;
    std::vector<MenuItem> items = {item(1, tr::TaskActivate), item(2, tr::TaskMinimize), MenuItem::line(), move, MenuItem::line(), close};
    int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 1) activate(task);
    if (c == 2) ShowWindowAsync(task, SW_MINIMIZE);
    if (c == 3) PostMessageW(task, WM_CLOSE, 0, 0);
    if (c >= 100) command(host, MoveWorkspace + c - 100, (LPARAM)task);
}
static LRESULT CALLBACK desktopProc(HWND w, UINT m, WPARAM a, LPARAM b);
static void paintDesktop(HWND w) {
    startupLog(host, (L"desktop paint at " + stamp()).c_str());
    PAINTSTRUCT ps;
    auto dc = BeginPaint(w, &ps);
    RECT r;
    GetClientRect(w, &r);
    int dpi = (int)GetDpiForWindow(w);
    if (desktopDpi != dpi) {
        desktopTheme.free();
        desktopTheme.init(host.config, dpi, 40);
        desktopDpi = dpi;
    }
    FillRect(dc, &r, desktopTheme.brush);
    auto old = SelectObject(dc, desktopTheme.font);
    label(dc, r, L"A E T H E R U I", desktopTheme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
    EndPaint(w, &ps);
}
// Wallpaper Engine (and similar tools) look for Progman, send it 0x052C and parent their render window to the
// WorkerW child that Explorer spawns. Without Explorer this window plays both roles.
static LRESULT CALLBACK workerProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_PAINT) {
        paintDesktop(w);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_RBUTTONUP || m == WM_LBUTTONDBLCLK) return desktopProc(GetParent(w), m, a, b);
    return DefWindowProcW(w, m, a, b);
}
static LRESULT CALLBACK desktopProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == 0x052C) {
        if (!FindWindowExW(w, nullptr, L"WorkerW", nullptr)) {
            RECT r;
            GetClientRect(w, &r);
            CreateWindowExW(0, L"WorkerW", L"", WS_CHILD | WS_VISIBLE, 0, 0, r.right, r.bottom, w, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
        }
        return 0;
    }
    if (m == WM_SIZE) {
        if (auto worker = FindWindowExW(w, nullptr, L"WorkerW", nullptr))
            SetWindowPos(worker, nullptr, 0, 0, LOWORD(b), HIWORD(b), SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    if (m == WM_PAINT) {
        paintDesktop(w);
        return 0;
    }
    if (m == WM_RBUTTONUP) {
        menu(w);
        return 0;
    }
    if (m == WM_LBUTTONDBLCLK) {
        command(host, Launch);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    auto p = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        p = (Panel*)((CREATESTRUCTW*)b)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)p);
        p->w = w;
    }
    if (!p) return DefWindowProcW(w, m, a, b);
    if (m == appbarMsg && a == ABN_POSCHANGED) {
        place(p);
        return 0;
    }
    switch (m) {
        case WM_CREATE:
            p->dpi = GetDpiForWindow(w);
            p->theme.init(host.config, p->dpi);
            SetTimer(w, 1, 1000 * (60 - (GetTickCount() / 1000) % 60), nullptr);
            SetTimer(w, VolumeTimer, 1500, nullptr);
            readVolume();
            // One tool over the whole bar: a vertical panel names the window under the cursor (see WM_MOUSEMOVE).
            p->tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, w, nullptr,
                                     GetModuleHandleW(nullptr), nullptr);
            if (p->tip) {
                TOOLINFOW tool{sizeof(tool)};
                tool.hwnd = w;
                tool.uId = 1;
                tool.rect = {0, 0, 10000, 10000};
                tool.lpszText = (LPWSTR)L"";
                SendMessageW(p->tip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
            }
            return 0;
        case WM_MOUSEMOVE: {
            if (!p->tip) return 0;
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (p->layout.volume.right == 0) p->layout = layoutFor(p);
            int target = -1;
            std::wstring text;
            for (size_t i = 0; i < p->taskRects.size() && i < p->tasks.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) {
                    target = (int)i;
                    text = title(p->tasks[i]);
                }
            if (target < 0 && PtInRect(&p->layout.volume, pt)) {
                target = 1000;
                text = L"Volume";
            }
            if (target != p->tipTarget) {
                p->tipTarget = target;
                TOOLINFOW tool{sizeof(tool)};
                tool.hwnd = w;
                tool.uId = 1;
                tool.lpszText = (LPWSTR)text.c_str();
                SendMessageW(p->tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&tool);
                SendMessageW(p->tip, TTM_POP, 0, 0); // restart the delay so the new text shows
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            MSG msg{w, m, a, b};
            SendMessageW(p->tip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
            return 0;
        }
        case WM_MOUSELEAVE: p->tipTarget = -2; return 0;
        case WM_TIMER:
            if (a == VolumeTimer) {
                if (readVolume()) InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (a == 4) { // the transient percentage on the volume button has run out
                KillTimer(w, 4);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (a == 2) {
                KillTimer(w, 2);
                refresh(p);
                return 0;
            }
            KillTimer(w, 1);
            {
                SYSTEMTIME now;
                GetLocalTime(&now);
                SetTimer(w, 1, (60 - now.wSecond) * 1000 - now.wMilliseconds, nullptr);
            }
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED:
            p->dpi = HIWORD(a);
            p->theme.free();
            p->theme.init(host.config, p->dpi);
            place(p);
            return 0;
        case WM_DISPLAYCHANGE: place(p); return 0;
        case WM_WINDOWPOSCHANGED:
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                SHAppBarMessage(ABM_WINDOWPOSCHANGED, &d);
            }
            return 0;
        case WM_ACTIVATE:
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                d.lParam = a;
                SHAppBarMessage(ABM_ACTIVATE, &d);
            }
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto target = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            p->layout = layoutFor(p);
            p->taskRects = p->layout.tasks;
            if (!drawDirect(p, p->layout)) drawGdi(p, target, r, p->layout);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_SIZE: InvalidateRect(w, nullptr, FALSE); return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (p->layout.volume.right == 0) p->layout = layoutFor(p);
            if (m != WM_RBUTTONUP && PtInRect(&p->layout.volume, pt)) {
                if (m == WM_MBUTTONUP) {
                    toggleVolumeMute();
                    InvalidateRect(w, nullptr, FALSE);
                } else {
                    // The mixer opens next to the button: tell it where the button's open side is on screen.
                    RECT window{};
                    GetWindowRect(w, &window);
                    int x = window.left + (p->layout.volume.left + p->layout.volume.right) / 2;
                    int y = edge == panel::Edge::Bottom ? window.top + p->layout.bar.top : window.top + p->layout.bar.bottom;
                    if (panel::isVertical(edge)) {
                        x = window.left + (edge == panel::Edge::Left ? p->layout.bar.right : p->layout.bar.left);
                        y = window.top + (p->layout.volume.top + p->layout.volume.bottom) / 2;
                    }
                    command(host, OpenSound, MAKELPARAM((short)x, (short)y));
                }
                return 0;
            }
            for (size_t i = 0; i < p->taskRects.size(); ++i)
                if (PtInRect(&p->taskRects[i], pt)) {
                    if (m == WM_RBUTTONUP)
                        taskMenu(w, p->tasks[i]);
                    else if (m == WM_MBUTTONUP) {
                        if (middleClose) PostMessageW(p->tasks[i], WM_CLOSE, 0, 0);
                    } else
                        activate(p->tasks[i]);
                    return 0;
                }
            if (m == WM_RBUTTONUP) {
                menu(w);
                return 0;
            }
            if (m != WM_LBUTTONUP) return 0;
            if (p->layout.spaces.empty()) p->layout = layoutFor(p);
            if (PtInRect(&p->layout.logo, pt)) command(host, Launch);
            for (size_t i = 0; i < p->layout.spaces.size(); ++i)
                if (PtInRect(&p->layout.spaces[i], pt)) command(host, Workspace + (int)i);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &at);
            if (p->layout.volume.right == 0) p->layout = layoutFor(p);
            if (PtInRect(&p->layout.volume, at)) {
                nudgeVolume(GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA);
                SetTimer(w, 4, 1450, nullptr);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (wheelSwitch)
                command(host, Workspace + (current + spaces + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1)) % spaces);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(w, 1);
            KillTimer(w, VolumeTimer);
            KillTimer(w, 4);
            p->surface.detach();
            freeIcons(p);
            if (p->appbar) {
                APPBARDATA d{sizeof(d)};
                d.hWnd = w;
                SHAppBarMessage(ABM_REMOVE, &d);
                p->appbar = false;
            }
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static BOOL CALLBACK createPanel(HMONITOR mon, HDC, LPRECT, LPARAM) {
    for (auto p : panels)
        if (p->monitor == mon) {
            place(p);
            return TRUE;
        }
    auto p = new Panel{};
    p->monitor = mon;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    auto inspect = GetPrivateProfileIntW(L"appearance", L"inspectPanel", 0, host.config);
    // Composition windows have no redirection bitmap; only use the style when Direct2D can draw.
    p->direct = device.ready();
    DWORD composition = p->direct ? WS_EX_NOREDIRECTIONBITMAP : 0;
    auto w = CreateWindowExW(WS_EX_TOPMOST | composition | (inspect ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE),
                             L"AetherUI.Panel", L"AetherUI Panel", WS_POPUP, mi.rcMonitor.left, mi.rcMonitor.top, 100,
                             42, nullptr, nullptr, GetModuleHandleW(nullptr), p);
    if (!w) {
        delete p;
        return TRUE;
    }
    startupLog(host, p->direct ? L"Panel created (Direct2D/DirectComposition)" : L"Panel created (GDI fallback)");
    panels.push_back(p);
    place(p);
    startupLog(host, L"Panel positioned");
    ShowWindow(w, SW_SHOWNOACTIVATE);
    startupLog(host, L"Panel shown");
    refresh(p);
    startupLog(host, L"Panel refreshed");
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL Start(const Host* h) {
    if (!compatibleHost()) return FALSE;
    host = *h;
    loadSettings();
    appbarMsg = RegisterWindowMessageW(L"AetherUI.Appbar");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Panel";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    wc.lpfnWndProc = snipProc;
    wc.lpszClassName = L"AetherUI.Snip";
    RegisterClassW(&wc);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Panel";
    if (h->shell) {
        wc.lpfnWndProc = desktopProc;
        wc.lpszClassName = L"Progman";
        wc.style = CS_DBLCLKS;
        RegisterClassW(&wc);
        wc.lpfnWndProc = workerProc;
        wc.lpszClassName = L"WorkerW";
        RegisterClassW(&wc);
        desktop = CreateWindowExW(WS_EX_TOOLWINDOW, L"Progman", L"Program Manager", WS_POPUP | WS_VISIBLE,
                                  GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                                  GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), nullptr,
                                  nullptr, wc.hInstance, nullptr);
        SetWindowPos(desktop, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    EnumDisplayMonitors(nullptr, nullptr, createPanel, 0);
    return !panels.empty();
}
extern "C" __declspec(dllexport) void Event(UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == EV_CONFIG) {
        loadSettings();
        for (auto p : panels) {
            p->theme.free();
            p->theme.init(host.config, p->dpi);
            place(p);
            refresh(p);
        }
        if (desktop) InvalidateRect(desktop, nullptr, TRUE);
    }
    if (m == EV_DISPLAY) {
        for (auto it = panels.begin(); it != panels.end();) {
            MONITORINFO mi{sizeof(mi)};
            if (!GetMonitorInfoW((*it)->monitor, &mi)) {
                auto p = *it;
                releaseWorkArea(p);
                DestroyWindow(p->w);
                p->theme.free();
                delete p;
                it = panels.erase(it);
            } else
                ++it;
        }
        EnumDisplayMonitors(nullptr, nullptr, createPanel, 0);
        if (desktop)
            SetWindowPos(desktop, HWND_BOTTOM, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                         GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN), SWP_NOACTIVATE);
    }
    if (m == EV_COMMAND && a == Screenshot) snipStart();
    if (m == EV_STATUS) {
        current = (int)a;
        tiled = b != 0;
    }
    if (m == EV_SPACES && occupiedSpaces != a) {
        occupiedSpaces = a;
        for (auto p : panels) InvalidateRect(p->w, nullptr, FALSE);
    }
    if (m == EV_REFRESH || m == EV_STATUS)
        for (auto p : panels) refresh(p);
}
extern "C" __declspec(dllexport) void Stop() {
    Activity active(host);
    for (auto p : panels) {
        releaseWorkArea(p);
        DestroyWindow(p->w);
        p->theme.free();
        delete p;
    }
    panels.clear();
    endpoint.close();
    volumeKnown = false;
    if (desktop) DestroyWindow(desktop);
    snipClose();
    UnregisterClassW(L"AetherUI.Snip", GetModuleHandleW(nullptr));
    UnregisterClassW(L"AetherUI.Panel", GetModuleHandleW(nullptr));
    UnregisterClassW(L"Progman", GetModuleHandleW(nullptr));
    UnregisterClassW(L"WorkerW", GetModuleHandleW(nullptr));
    desktopTheme.free();
    desktopDpi = 0;
    device.reset();
    device.failed = false;
}
