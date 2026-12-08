#include "suite_lock.hpp"
#include "../src/ui_tiling_feedback.hpp"
#include "../src/ui_settings_page.hpp"
#include "../src/ui_tiling_frame.hpp"
#include "../src/accessibility_provider.hpp"
#include <iostream>
#include <functional>

static int checks = 0;
static int lastCommand = 0;
static int commandCount = 0;
static HWND lastTarget = nullptr;
static bool demonstration = false;
static bool frameDemonstration = false;
static bool undoDemonstration = false;
static preferences::Page* accessibilityPage = nullptr;
static std::function<void()> accessibilityMenuCheck;

static void check(bool condition, const char* message) {
    ++checks;
    if (!condition) { std::cerr << "FAIL: tiling feedback: " << message << std::endl; std::exit(1); }
}

static LRESULT CALLBACK fixture(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_GETOBJECT && accessibilityPage)
        if (auto object = accessibilityPage->accessibilityObject(first, second)) return object;
    if (message == a11y::ActionMessage && accessibilityPage) return accessibilityPage->accessibilityAction(first, second);
    if (message == WM_APP + 81 && accessibilityMenuCheck) { accessibilityMenuCheck(); return 0; }
    if (message == EV_COMMAND) {
        ++commandCount;
        lastCommand = (int)first;
        lastTarget = (HWND)second;
        if (demonstration) PostQuitMessage(0);
        return 0;
    }
    if (demonstration && (message == WM_CLOSE || (message == WM_TIMER && first == 3))) {
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT painting{};
        auto context = BeginPaint(window, &painting);
        RECT bounds{};
        GetClientRect(window, &bounds);
        auto brush = CreateSolidBrush(RGB(24, 27, 36));
        FillRect(context, &bounds, brush);
        DeleteObject(brush);
        if (demonstration) {
            InflateRect(&bounds, -24, -24);
            SetBkMode(context, TRANSPARENT);
            SetTextColor(context, RGB(198, 208, 245));
            DrawTextW(context, frameDemonstration ?
                       L"Рамка активного окна NotNow\n\nНастоящий прозрачный слой: не меняет приложение,\nне перехватывает клики и не получает фокус.\n\nОкна пользователя и его INI не изменяются." :
                       L"Тестовый стенд обратной связи NotNow\n\nПодсветка и уведомление — настоящие компоненты.\nОкна пользователя и его INI не изменяются.",
                       -1, &bounds, DT_LEFT | DT_TOP | DT_WORDBREAK);
        }
        EndPaint(window, &painting);
        return 0;
    }
    return DefWindowProcW(window, message, first, second);
}

static void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}
static bool noticeClosed(HWND window) {
    auto deadline = GetTickCount64() + 1000;
    while (IsWindowVisible(window) && GetTickCount64() < deadline) {
        pump();
        Sleep(5);
    }
    return !IsWindowVisible(window);
}

static std::wstring text(HWND window) {
    std::wstring result(GetWindowTextLengthW(window) + 1, L'\0');
    result.resize(GetWindowTextW(window, result.data(), (int)result.size()));
    return result;
}
#include "settings_accessibility.hpp"

static void settingsChecks(const Host& host, HWND window, render::Device& device) {
    WritePrivateProfileStringW(L"keys", L"modifier", L"ctrlalt", host.config);
    WritePrivateProfileStringW(L"windows", L"unknown", L"preserve", host.config);
    preferences::Page page;
    page.init(host, window, device, nullptr);
    page.enter();
    page.group = 1;
    page.key(VK_END);
    check(page.selected == page.count() - 1, "End reaches final advanced setting");
    page.key(VK_HOME);
    check(page.selected == 0, "Home returns to first setting");
    page.key(VK_NEXT);
    check(page.selected == std::min(page.visibleRows, page.count() - 1), "Page Down advances visible page");
    page.key(VK_PRIOR);
    check(page.selected == 0, "Page Up returns without changing values");
    auto select = [&](const wchar_t* key) {
        auto rows = page.entries();
        auto found = std::find_if(rows.begin(), rows.end(), [&](auto field) { return field->key == key; });
        check(found != rows.end(), "settings field exists");
        page.selected = (int)(found - rows.begin());
    };
    { // the ready-made sets switch to the smart layout: off the page since the four simple layouts (owner, R7, 11.11.2026)
        auto rows = page.entries();
        check(std::none_of(rows.begin(), rows.end(), [](auto field) { return field->key == L"preset"; }), "the preset row is not on the Windows page");
    }
    for (auto& field : preferences::fields())
        if (field.key == L"smartInsertion")
            check(preferences::choiceLabel(field, L"auto") == tr::get(tr::SmartAdaptive),
                  "adaptive split is not mislabeled as following Windows");
    WritePrivateProfileStringW(L"windows", L"preset", L"spacious", host.config); // a preset set before (or by hand in the INI)
    select(L"gap");
    page.adjust(1);
    check(page.flush() && ini(host.config, L"windows", L"preset") == L"manual",
          "custom geometry leaves named preset");
    check(page.resetSection() && page.flush(), "windows reset commits");
    check(ini(host.config, L"windows", L"layout") == L"master" &&
              ini(host.config, L"windows", L"unknown") == L"preserve" &&
              ini(host.config, L"appearance", L"background") == L"181B24" &&
              ini(host.config, L"keys", L"modifier") == L"ctrlalt",
          "section reset preserves unknown keys and unrelated sections");
    page.enter(preferences::AdvancedGroup); // directional focus keys live on the Advanced page (5.11.2026), under its "More settings": opened for them
    select(L"focusLeft");
    page.adjust(0, true);
    page.key(VK_LEFT, MOD_CONTROL | MOD_ALT);
    check(page.flush() && ini(host.config, L"keys", L"focusLeft") == L"Ctrl+Alt+Left",
          "optional directional binding captures arrow");
    page.adjust(0, true);
    page.key('A', 0);
    check(page.flush() && ini(host.config, L"keys", L"focusLeft") == L"Ctrl+Alt+Left" &&
              GetPropW(window, L"NotNow.SettingsInvalid"), "ordinary typing key rejected without overwriting binding");
    page.adjust(0, true);
    page.key(VK_BACK, 0);
    check(page.flush() && ini(host.config, L"keys", L"focusLeft").empty(), "optional shortcut can be cleared");
    page.adjust(0, true);
    page.key(VK_SPACE, MOD_CONTROL | MOD_ALT);
    check(page.flush() && ini(host.config, L"keys", L"focusLeft").empty() &&
              GetPropW(window, L"NotNow.SettingsInvalid"), "duplicate launcher chord rejected");
    check(page.resetSection() && page.flush(), "key reset clears invalid drafts and optional bindings");
    page.group = 4;
    WritePrivateProfileStringW(L"tray", L"indicators", L"sound", host.config);
    check(page.resetSection() && page.flush() &&
              ini(host.config, L"tray", L"indicators") == L"layout,network,sound,battery",
          "tray reset restores aggregate indicator order");
    page.visibleRows = 11;
    for (int g = 0; g < preferences::GroupCount; ++g) {
        if (g == preferences::ThemesGroup || g == preferences::FilesGroup || g == 12) continue; // not pages any more: the gallery is the top of Appearance, files rows live in the Laboratory; 12 is a free id since the screenshots were removed (8.12.2026)
        page.enter(g);
        check(page.group == g, "entered settings group");
        check(page.count() > 0, "settings group has rows");
        page.key(VK_ESCAPE);
        if (preferences::underMore(g)) { // a page behind "More" steps back to that list first, on its own row
            check(page.group == preferences::MoreGroup, "back from a page behind More returns to More");
            page.key(VK_ESCAPE);
        }
        check(page.group == -1, "back returns to root menu");
        check(page.selected == preferences::rootRow(g), "selected preserves exited group index");
        for (int i = 0; i < page.count(); ++i) {
            check(!preferences::groupName(i).empty(), "group name is populated");
        }
    }
    for (auto mode : {L"master", L"grid", L"columns", L"monocle", L"smart", L"ribbon",L"groups"}) {
        auto rectangles = ui::tilingThumbnail({0, 0, 96, 48}, mode);
        check(rectangles.size() == (mode == std::wstring(L"groups")?3:mode == std::wstring(L"ribbon") ? 2 : 4), "thumbnail uses actual selected layout viewport solver");
        for (auto rectangle : rectangles)
            check(rectangle.w > 0 && rectangle.h > 0 && rectangle.x >= 0 && rectangle.y >= 0 &&
                      rectangle.x + rectangle.w <= 96 && rectangle.y + rectangle.h <= 48,
                  "thumbnail remains inside preview bounds");
    }
    page.stop();
    check(DeleteFileW((std::wstring(host.config) + L".before-settings.bak").c_str()) != 0,
          "private settings backup removed");
    pump();
}

static WNDPROC frameProcedure = nullptr;
static int frameRepositions = 0;
static LRESULT CALLBACK countFramePositions(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_WINDOWPOSCHANGED) ++frameRepositions;
    return CallWindowProcW(frameProcedure, window, message, first, second);
}
static void frameChecks(const Host& host, HWND source, HWND controller) {
    WritePrivateProfileStringW(L"windows", L"motion", L"off", host.config);
    WritePrivateProfileStringW(L"windows", L"activeBorder", L"1", host.config); // the frame is off by default
    ui::TilingFrame frame;
    frame.configure(host);
    RECT original{};
    GetWindowRect(source, &original);
    auto originalStyle = GetWindowLongPtrW(source, GWL_STYLE);
    auto foreground = GetForegroundWindow();
    frame.update(true, source);
    auto border = FindWindowW(L"NotNow.TilingFrame", nullptr);
    check(border && IsWindowVisible(border), "active frame appears for managed lifetime");
    check(GetForegroundWindow() == foreground &&
              (HWND)GetPropW(border, L"NotNow.Frame.Target") == source, "frame identifies target without stealing focus");
    check(GetWindowLongPtrW(border, GWL_EXSTYLE) & WS_EX_NOACTIVATE &&
              GetWindowLongPtrW(border, GWL_EXSTYLE) & WS_EX_TRANSPARENT &&
              SendMessageW(border, WM_NCHITTEST, 0, 0) == HTTRANSPARENT, "frame is nonactivating and click through");
    RECT bounds{}, expected{};
    GetWindowRect(border, &bounds);
    if (FAILED(DwmGetWindowAttribute(source, DWMWA_EXTENDED_FRAME_BOUNDS, &expected, sizeof(expected)))) expected = original;
    check(EqualRect(&bounds, &expected), "frame follows actual visible DWM bounds");
    auto region = CreateRectRgn(0, 0, 0, 0);
    check(GetWindowRgn(border, region) == COMPLEXREGION &&
              !PtInRegion(region, (bounds.right - bounds.left) / 2, (bounds.bottom - bounds.top) / 2) &&
              PtInRegion(region, 0, (bounds.bottom - bounds.top) / 2), "frame region has transparent center and visible edge");
    DeleteObject(region);
    BYTE opacity = 0;
    DWORD flags = 0;
    GetLayeredWindowAttributes(border, nullptr, &opacity, &flags);
    check(opacity == 255 && !GetPropW(border, L"NotNow.Frame.Animating"), "motion off presents immediately without animation timer");
    auto resources = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    frameProcedure = (WNDPROC)SetWindowLongPtrW(border, GWLP_WNDPROC, (LONG_PTR)countFramePositions);
    frameRepositions = 0;
    for (int repeat = 0; repeat < 100; ++repeat) frame.update(true, source);
    check(frameRepositions == 0, "unchanged focus and geometry cause no redundant native reposition");
    SetWindowLongPtrW(border, GWLP_WNDPROC, (LONG_PTR)frameProcedure);
    check(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= resources + 2, "repeated frame updates do not leak GDI regions");
    for (int width = 1; width <= 4; ++width) {
        auto configured = std::to_wstring(width);
        WritePrivateProfileStringW(L"windows", L"borderWidth", configured.c_str(), host.config);
        frame.configure(host);
        frame.update(true, source);
        check((UINT_PTR)GetPropW(border, L"NotNow.Frame.Width") == (UINT)MulDiv(width, GetDpiForWindow(border), 96),
              "configured border width scales in overlay DPI, not target application DPI");
    }
    SetPropW(source, L"NotNow.Floating", (HANDLE)1);
    frame.update(true, source);
    check(!IsWindowVisible(border), "floating window has no tiled frame");
    RemovePropW(source, L"NotNow.Floating");
    frame.update(true, source);
    SetPropW(source, L"NotNow.Generation", (HANDLE)124);
    frame.tick(GetTickCount64() + 1000);
    check(!IsWindowVisible(border), "fade tick cannot follow a replacement lifetime");
    SetPropW(source, L"NotNow.Generation", (HANDLE)123);
    WritePrivateProfileStringW(L"windows", L"motion", L"system", host.config);
    frame.configure(host);
    frame.update(true, source);
    frame.tick(GetTickCount64() + 1000);
    GetLayeredWindowAttributes(border, nullptr, &opacity, &flags);
    check(opacity == 255 && !GetPropW(border, L"NotNow.Frame.Animating"), "system fade finishes and releases timer");
    frame.update(true, controller);
    check(!IsWindowVisible(border), "unmanaged dialog or foreground hides old frame");
    frame.update(true, source);
    frame.update(false, source);
    check(!IsWindowVisible(border), "leaving Smart or disabling tiling hides frame");
    ShowWindow(source, SW_MINIMIZE);
    frame.update(true, source);
    check(!IsWindowVisible(border), "minimized target has no frame");
    ShowWindow(source, SW_RESTORE);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(source, MONITOR_DEFAULTTONEAREST), &monitor);
    SetWindowLongPtrW(source, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(source, nullptr, monitor.rcMonitor.left, monitor.rcMonitor.top,
                 monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    frame.update(true, source);
    check(!IsWindowVisible(border), "fullscreen is never covered by focus frame");
    SetWindowLongPtrW(source, GWL_STYLE, originalStyle);
    SetWindowPos(source, nullptr, original.left, original.top, original.right - original.left, original.bottom - original.top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    WritePrivateProfileStringW(L"windows", L"activeBorder", L"0", host.config);
    frame.configure(host);
    frame.update(true, source);
    check(!IsWindowVisible(border), "live border preference disables layer");
    frame.destroy();
    GetWindowRect(source, &bounds);
    check(!FindWindowW(L"NotNow.TilingFrame", nullptr) && EqualRect(&bounds, &original) &&
              GetWindowLongPtrW(source, GWL_STYLE) == originalStyle, "frame release leaves application geometry and style unchanged");
    WritePrivateProfileStringW(L"windows", L"activeBorder", nullptr, host.config);
    WritePrivateProfileStringW(L"windows", L"motion", nullptr, host.config);
    WritePrivateProfileStringW(L"windows", L"borderWidth", nullptr, host.config);
}

int main(int argc, char** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    frameDemonstration = argc > 1 && std::string(argv[1]) == "--frame-demo";
    undoDemonstration = argc > 1 && std::string(argv[1]) == "--undo-demo";
    demonstration = frameDemonstration || undoDemonstration || (argc > 1 && std::string(argv[1]) == "--demo");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto originalDesktop = GetThreadDesktop(GetCurrentThreadId());
    HDESK desktop = nullptr;
    if (!demonstration) {
        auto name = L"NotNow.TilingFeedback." + std::to_wstring(GetCurrentProcessId());
        desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        check(desktop && SetThreadDesktop(desktop), "UI tests isolated from interactive desktop");
    }
    auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t executable[MAX_PATH]{}, config[MAX_PATH]{};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    auto root = std::wstring(executable);
    root.resize(root.find_last_of(L"\\/"));
    check(GetTempFileNameW(root.c_str(), L"aui", 0, config) != 0, "private feedback configuration created beside test binary");
    WritePrivateProfileStringW(L"appearance", L"background", L"181B24", config);
    if (demonstration) {
        auto working = root + L"\\notnow.ini";
        for (auto key : {L"background", L"foreground", L"accent", L"muted", L"font"}) {
            auto value = ini(working.c_str(), L"appearance", key);
            if (!value.empty()) WritePrivateProfileStringW(L"appearance", key, value.c_str(), config);
        }
    }
    WNDCLASSW definition{};
    definition.hInstance = GetModuleHandleW(nullptr);
    definition.lpfnWndProc = fixture;
    definition.lpszClassName = L"NotNow.TilingFeedbackFixture";
    definition.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    check(RegisterClassW(&definition) != 0, "feedback fixture class registered");
    auto controller = CreateWindowExW(WS_EX_TOOLWINDOW, definition.lpszClassName, L"Feedback controller", WS_POPUP,
                                      0, 0, 1, 1, nullptr, nullptr, definition.hInstance, nullptr);
    auto source = CreateWindowExW(demonstration ? WS_EX_APPWINDOW | WS_EX_NOACTIVATE : WS_EX_TOOLWINDOW,
                                  definition.lpszClassName, L"NotNow Shell · Стенд обратной связи",
                                  WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                  120, 180, 820, 500, nullptr, nullptr, definition.hInstance, nullptr);
    check(controller && source, "native feedback fixtures created");
    Host host{controller, config, FALSE};
    SetPropW(source, L"NotNow.Generation", (HANDLE)123);
    render::Device device;
    ui::TilingNotice notice;
    ui::TilingOverlay overlay;
    ui::TilingFrame demoFrame;

    if (demonstration) {
        tr::forced() = 2;
        notice.show(device, host, undoDemonstration ? 5 : (123 << 8) | 1, undoDemonstration ? nullptr : source);
        auto noticeWindow = FindWindowW(L"NotNow.TilingNotice", nullptr);
        SetWindowLongPtrW(noticeWindow, GWL_EXSTYLE,
                          (GetWindowLongPtrW(noticeWindow, GWL_EXSTYLE) & ~WS_EX_TOOLWINDOW) | WS_EX_APPWINDOW);
        KillTimer(noticeWindow, 1);
        overlay.start(device, host, source);
        auto overlayWindow = FindWindowW(L"NotNow.TilingDrop", nullptr);
        SetWindowLongPtrW(overlayWindow, GWL_EXSTYLE,
                          (GetWindowLongPtrW(overlayWindow, GWL_EXSTYLE) & ~WS_EX_TOOLWINDOW) | WS_EX_APPWINDOW);
        KillTimer(overlayWindow, 1);
        RECT area{};
        GetWindowRect(source, &area);
        TilingPreview preview;
        preview.allowed = TRUE;
        preview.zone = tiletree::DropZone::Right;
        preview.targetBounds = {area.left + 20, area.top + 160, area.right - 20, area.bottom - 20};
        preview.bounds = {area.left + (area.right - area.left) / 2, area.top + 160, area.right - 20, area.bottom - 20};
        overlay.present(preview);
        if (undoDemonstration) overlay.destroy();
        ShowWindow(source, SW_SHOWNOACTIVATE);
        ShowWindow(source, SW_SHOWNA);
        if (frameDemonstration) {
            notice.destroy();
            overlay.destroy();
            demoFrame.configure(host);
            demoFrame.update(true, source);
            auto frameWindow = FindWindowW(L"NotNow.TilingFrame", nullptr);
            SetWindowLongPtrW(frameWindow, GWLP_HWNDPARENT, (LONG_PTR)source);
            SetWindowLongPtrW(frameWindow, GWL_EXSTYLE,
                              GetWindowLongPtrW(frameWindow, GWL_EXSTYLE) | WS_EX_APPWINDOW);
        }
        SetTimer(controller, 3, 600000, nullptr);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (notice.filter(&message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    } else {
        settingsChecks(host, source, device);
        settingsAccessibilityChecks(host, source, device);
        frameChecks(host, source, controller);
        for (bool fallback : {false, true}) {
            render::Device alternative;
            alternative.failed = fallback;
            auto& renderer = fallback ? alternative : device;
            for (int language : {1, 2}) {
                tr::forced() = language;
                for (int reason : {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}) {
                    auto foreground = GetForegroundWindow();
                    notice.show(renderer, host, reason >= 3 ? reason : (123 << 8) | reason, reason >= 3 ? nullptr : source);
                    auto card = FindWindowW(L"NotNow.TilingNotice", nullptr);
                    check(IsWindowVisible(card), "notification visible without modal loop");
                    check(GetForegroundWindow() == foreground, "notification does not steal application focus");
                    check(!(GetWindowLongPtrW(card, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP),
                          "native accessible controls retain redirected GDI content");
                    check((UINT_PTR)GetPropW(card, L"NotNow.TilingNoticeReason") == (UINT)reason,
                          "notification exposes correct failure reason");
                    check(!text(card).empty() && !text(GetDlgItem(card, 11)).empty(), "notification body exposed through native accessibility");
                    auto body = GetDlgItem(card, 11);
                    RECT bodyBounds{};
                    GetClientRect(body, &bodyBounds);
                    auto measured = bodyBounds;
                    auto context = GetDC(body);
                    auto previousFont = SelectObject(context, (HFONT)SendMessageW(body, WM_GETFONT, 0, 0));
                    auto bodyText = text(body);
                    DrawTextW(context, bodyText.c_str(), -1, &measured, DT_WORDBREAK | DT_CALCRECT);
                    SelectObject(context, previousFont);
                    ReleaseDC(body, context);
                    check(measured.bottom - measured.top <= bodyBounds.bottom - bodyBounds.top,
                          "localized notification explanation fits native accessible text area");
                    for (int action : {1, 2, 3}) {
                        auto button = GetDlgItem(card, action);
                        RECT bounds{}, parent{};
                        GetWindowRect(button, &bounds);
                        GetWindowRect(card, &parent);
                        check(IsWindowVisible(button) && !text(button).empty() &&
                                  bounds.left >= parent.left && bounds.right <= parent.right &&
                                  bounds.top >= parent.top && bounds.bottom <= parent.bottom,
                              "native accessible action fits within notification");
                    }
                    UpdateWindow(card);
                    check(text(GetDlgItem(card, 1)) == tr::get(reason >= 3 ? tr::SmartAcknowledge : tr::SmartRetry),
                          "informational action acknowledges instead of implying forced confirmation");
                    lastCommand = 0;
                    SendMessageW(GetDlgItem(card, 1), BM_CLICK, 0, 0);
                    pump();
                    check(noticeClosed(card), "primary action dismisses notification after its close animation");
                    check(reason >= 3 ? !lastCommand : lastCommand == RetryTiling && lastTarget == source,
                          "retry has dedicated idempotent command, rejected move only acknowledges");
                }
                notice.show(renderer, host, (123 << 8) | 1, source);
                auto card = FindWindowW(L"NotNow.TilingNotice", nullptr);
                lastCommand = 0;
                SendMessageW(GetDlgItem(card, 2), BM_CLICK, 0, 0);
                pump();
                auto acceptedCommands = commandCount;
                SendMessageW(GetDlgItem(card, 2), BM_CLICK, 0, 0);
                pump();
                check(commandCount == acceptedCommands, "closing notification ignores repeated action");
                check(lastCommand == ShowSettings && noticeClosed(card), "settings action requests launcher preferences");
                notice.show(renderer, host, (123 << 8) | 1, source);
                card = FindWindowW(L"NotNow.TilingNotice", nullptr);
                MSG escape{};
                escape.message = WM_KEYDOWN;
                escape.wParam = VK_ESCAPE;
                escape.hwnd = source;
                check(!notice.filter(&escape) && IsWindowVisible(card), "notification ignores keys addressed to other windows");
                escape.hwnd = GetDlgItem(card, 1);
                check(notice.filter(&escape) && noticeClosed(card), "targeted Escape dismisses notification only after its close animation");
                notice.show(renderer, host, (123 << 8) | 1, source);
                card = FindWindowW(L"NotNow.TilingNotice", nullptr);
                lastCommand = 0;
                SetPropW(source, L"NotNow.Generation", (HANDLE)124);
                SendMessageW(GetDlgItem(card, 1), BM_CLICK, 0, 0);
                pump();
                check(!lastCommand, "stale retry cannot operate on a replacement lifetime");
                notice.show(renderer, host, (123 << 8) | 1, source);
                check(!FindWindowW(L"NotNow.TilingNotice", nullptr), "stale notification packet cannot reopen on replacement");
                SetPropW(source, L"NotNow.Generation", (HANDLE)123);
            }
            notice.destroy();
            overlay.start(renderer, host, source);
            auto drop = FindWindowW(L"NotNow.TilingDrop", nullptr);
            check(drop != nullptr, "drop surface created");
            KillTimer(drop, 1);
            for (int dpi : {96, 120, 144, 192}) {
                SendMessageW(drop, WM_DPICHANGED, MAKELONG(dpi, dpi), 0);
                for (auto zone : {tiletree::DropZone::Left, tiletree::DropZone::Right, tiletree::DropZone::Top,
                                  tiletree::DropZone::Bottom, tiletree::DropZone::Swap, tiletree::DropZone::Fill,
                                  tiletree::DropZone::Tab}) {
                    TilingPreview preview;
                    preview.allowed = TRUE;
                    preview.zone = zone;
                    preview.bounds = {-600, -200, -600 + MulDiv(360, dpi, 96), -200 + MulDiv(240, dpi, 96)};
                    preview.targetBounds = {-700, -220, preview.bounds.right, preview.bounds.bottom + 10};
                    overlay.present(preview);
                    UpdateWindow(drop);
                    RECT actual{};
                    GetWindowRect(drop, &actual);
                    RECT expected{};
                    UnionRect(&expected, &preview.bounds, &preview.targetBounds);
                    check(IsWindowVisible(drop) && EqualRect(&actual, &expected), "drop canvas includes exact solver geometry and insertion guides at synthetic DPI");
                    check(SendMessageW(drop, WM_NCHITTEST, 0, 0) == HTTRANSPARENT &&
                              GetWindowLongPtrW(drop, GWL_EXSTYLE) & WS_EX_NOACTIVATE,
                          "drop surface neither intercepts drag nor activates");
                    check((UINT_PTR)GetPropW(drop, L"NotNow.Drop.Zone") == (UINT)zone && !text(drop).empty(),
                          "drop zone and label available for inspection");
                }
            }
            TilingPreview rejected;
            rejected.bounds = {100, 100, 500, 400};
            overlay.present(rejected);
            check(text(drop) == tr::get(tr::SmartCannotFit) &&
                      (UINT_PTR)GetPropW(drop, L"NotNow.Drop.Allowed") == 2,
                  "infeasible drop has a visible explanatory state");
            overlay.end();
            check(!IsWindowVisible(drop), "drop disappears at drag end");
            overlay.start(renderer, host, source);
            SetPropW(source, L"NotNow.Generation", (HANDLE)124);
            overlay.tick();
            check(!IsWindowVisible(drop), "drop stops when dragged lifetime is replaced");
            SetPropW(source, L"NotNow.Generation", (HANDLE)123);
            overlay.destroy();
            alternative.reset();
        }
    }
    notice.destroy();
    overlay.destroy();
    demoFrame.destroy();
    device.reset();
    DestroyWindow(source);
    DestroyWindow(controller);
    UnregisterClassW(definition.lpszClassName, definition.hInstance);
    check(DeleteFileW(config) != 0, "private feedback configuration removed");
    if (SUCCEEDED(initialized)) CoUninitialize();
    if (desktop) { SetThreadDesktop(originalDesktop); CloseDesktop(desktop); }
    std::cout << checks << " tiling feedback UI checks passed" << (demonstration ? " (visual stand only)" : " on isolated desktop") << "\n";
}
