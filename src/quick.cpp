#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "config_transaction.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "ui_slider.hpp"
#include "ui_menu.hpp"
#include "vsync.hpp"
#include "audio.hpp"
#include "quick_model.hpp"
#include "notify_history.hpp"
#include "notice_app.hpp"
#include "night_light.hpp"
#include "windows_mode.hpp"
#include "radios.hpp"
#include "flyout_frame.hpp"
#include "accessibility_provider.hpp"
#include "device_battery.hpp"
#include "bluetooth_devices.hpp"
#include <wbemcli.h>
#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>
#include <powrprof.h>
#include <wlanapi.h>
#include <winioctl.h>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include "media.hpp"
// Quick settings (--quick) and the notification centre with a calendar (--center): two borderless Direct2D flyouts that open
// under the panel button (or beside a left/right panel). Quick settings slide in; the calendar grows out of the clock.
// Both close on Esc or when they lose focus, and share one gliding highlight for mouse and keyboard. A second launch of the same flyout closes it (the panel button and the hotkey
// both toggle). No native child controls.
//   quick  : volume and brightness sliders, tiles for Wi-Fi, Bluetooth, airplane mode, night light, do not disturb and the
//            Windows power mode.
//   centre : month calendar and the history of balloon notifications the tray received (`<ini>.notifications.log`).
#include "quick_common.hpp"
#include "quick_system.hpp"
#include "quick_layout.hpp"
#include "quick_phone.hpp"
#include "quick_settings.hpp"
#include "quick_focus.hpp"
#include "quick_center.hpp"
#include "quick_actions.hpp"
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    if (message == WM_GETOBJECT)
        if (auto object = accessible.object(a, b)) return object;
    if (message == a11y::ActionMessage) {
        a11y::Request request;
        if (!accessible.request(a, b, request) || request.child < 1 || request.child > (LONG)items.size()) return FALSE;
        int index = request.child - 1, id = items[index].id;
        selected = index;
        keyed = true;
        if (request.action == a11y::Activate) onActivate(id);
        else if (request.action == a11y::SetValue && request.value && mode == 1) {
            int percent = std::clamp(_wtoi(request.value), 0, 100);
            if (id == VolumeSlider) requestVolume(percent / 100.f);
            else if (id == BrightnessSlider) setBrightness(percent);
        }
        wake();
        return TRUE;
    }
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case DevicesReady:
            if (mode == 1) relayout();
            return 0;
        case WM_APP + 9: // automation: activate an item by id (the tests and scripts drive the flyouts without a pointer)
            onActivate((int)a);
            return 0;
        case WM_APP + 14: // automation: pick `b` from the list of the monitor row `a` (as chooseScreenOption would), no menu
            if (mode == 1 && page == PageDisplay && isScreenOption((int)a)) applyScreenChoice((int)a, (int)b);
            return 0;
        case MediaReady: {
            noteMedia(mediaService.snapshot());
            if (mode == 3 && !closing) InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case VolumeReady:
            takeVolume((unsigned)a);
            InvalidateRect(w, nullptr, FALSE); // the slider and the mute glyph only
            return 0;
        case WifiSettings:
            launchNow(w, L"ms-settings:network-wifi");
            [[fallthrough]];
        case WifiReady:
        case RadiosReady:
        case BrightnessReady:
            if (message == RadiosReady && a) btService.refresh(); // the tile switched the radio: the page reads the devices again
            if (mode == 1) relayout();
            return 0;
        case BtReady:
            btNow = btService.snapshot();
            if (mode == 1 && page == PageBluetooth) relayout();
            return 0;
        case ScreensReady:
            if (mode == 1 && page == PageDisplay) relayout();
            return 0;
        case WM_DISPLAYCHANGE: // a monitor came or went, or a new resolution: the page lists the screens again, the flyout finds its place
            if (mode == 1 && page == PageDisplay) refreshScreens();
            place();
            applyGeometry();
            return 0;
        case WM_SETTINGCHANGE: // Windows switched dark/light (the Theme tile, or Settings): themes that follow it recolour at once
            if (b && !wcscmp((const wchar_t*)b, L"ImmersiveColorSet")) {
                style.init(configPath.c_str(), dpi);
                COLORREF edge = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
                DwmSetWindowAttribute(w, 34, &edge, sizeof(edge));
                if (mode == 1 && nowMs() - themeSwitchedAt > 3000) windowsLight = skin::appsUseLight();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: // the scale of this monitor changed (the Display page can do that): draw at the new size
            adoptDpi(LOWORD(a));
            return 0;
        case ModeApplied:
            pendingMode.busy = false;
            if (a == 1) { // the new mode is up: ask whether to keep it
                pendingMode.active = true;
                pendingMode.deadline = nowMs() + ConfirmMs;
                SetTimer(w, ConfirmTimer, 250, nullptr);
            }
            screenSettle = true;
            if (mode == 1 && page == PageDisplay) refreshScreens();
            relayout();
            return 0;
        case NightProbed: // the worker knows which monitors warm themselves: the whole-desktop light follows the rest
            syncNightFallback();
            if (mode == 1 && page == PageDisplay) relayout();
            return 0;
        case HdrApplied: // HDR changes the screen's mode: the monitor resyncs before its brightness is asked again
            if (!a) {
                launchNow(w, L"ms-settings:display-hdr");
                startClose();
                return 0;
            }
            screenSettle = true;
            if (mode == 1 && page == PageDisplay) refreshScreens();
            return 0;
        case ScaleApplied:
            if (!a) { // Windows refused the request it does not document: its own page
                launchNow(w, L"ms-settings:display");
                startClose();
            } else {
                if (mode == 1 && page == PageDisplay) refreshScreens();
                SetTimer(w, DpiTimer, 700, nullptr); // a new scale of our own monitor does not always reach us as WM_DPICHANGED
            }
            return 0;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == DpiTimer) {
                static int looks = 0;
                adoptDpi(monitorDpi());
                if (++looks >= 4) { // a few looks over ~3 s, then the timer stops
                    looks = 0;
                    KillTimer(w, DpiTimer);
                }
            } else if (a == ConfirmTimer) {
                if (pendingMode.active && nowMs() >= pendingMode.deadline) { // no answer: the old mode comes back
                    revertMode();
                    relayout();
                } else
                    InvalidateRect(w, nullptr, FALSE); // the seconds count down
            } else if (a == OutsideTimer) {
                closeOnOutsidePress();
            } else if (a == DataTimer && !closing && dragging == 0) {
                onData();
            } else if (a == PhoneTimer) {
                if (page == PagePhone && quickphone::refresh()) relayout();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            if (keyed) { keyed = false; InvalidateRect(w, nullptr, FALSE); }
            if (seekDragging) {
                seekFromX(x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging == VolumeSlider) {
                setVolumeFromX(x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging == BrightnessSlider) {
                setBrightnessFromX(x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging && isFocusWheel(dragging)) {
                quickfocus::drag(y);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging && pageSlider(dragging)) {
                setPageSliderFromX(dragging, x);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (pressId >= TileWifi && pressId < TileWifi + TileCount) {
                if (!tileDragging && (abs(x - pressAt.x) > px(6) || abs(y - pressAt.y) > px(6))) {
                    int at = indexOfId(pressId);
                    if (at >= 0) {
                        tileDragging = pressId;
                        pressAt = POINT{pressAt.x - items[at].box.left, pressAt.y - items[at].box.top};
                    }
                }
                if (tileDragging) {
                    dragAt = POINT{x, y};
                    moveDraggedTile(x, y);
                    wake();
                    InvalidateRect(w, nullptr, FALSE);
                    return 0;
                }
            }
            int index = itemAt(x, y);
            if (index != selected) {
                selected = index;
                wake();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_CAPTURECHANGED:
            seekDragging = false;
            if (press.held) {
                press.up();
                wake();
            }
            return 0;
        case WM_MOUSELEAVE:
            if (press.held && !pressId && !dragging) { press.up(); wake(); }
            if (!dragging) {
                selected = -1;
                wake();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            if (mode == 2 && !centerShowsContent()) { // still growing out of the clock: a second press there closes, the rest waits
                if (hasClock) {
                    POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                    ClientToScreen(w, &at);
                    if (PtInRect(&clockFrom, at)) startClose();
                }
                return 0;
            }
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b), index = itemAt(x, y);
            if (index < 0) return 0;
            int id = items[index].id;
            press.down(id);
            wake();
            if (mode == 3 && id == MediaSeek) { // seek: the knob follows the pointer, the player moves on release
                if (mediaNow.duration > 0) {
                    seekDragging = true;
                    SetCapture(w);
                    seekFromX(x);
                    InvalidateRect(w, nullptr, FALSE);
                }
            } else if (mode == 1 && (id == VolumeSlider || id == BrightnessSlider)) {
                dragging = id;
                SetCapture(w);
                if (id == VolumeSlider) setVolumeFromX(x);
                else setBrightnessFromX(x);
                InvalidateRect(w, nullptr, FALSE);
            } else if (mode == 1 && isFocusWheel(id)) { // a wheel of the Focus page follows the pointer
                dragging = id;
                SetCapture(w);
                quickfocus::press(id - FocusWheelHours, y, (items[index].box.top + items[index].box.bottom) / 2);
                InvalidateRect(w, nullptr, FALSE);
            } else if (mode == 1 && pageSlider(id)) {
                dragging = id;
                SetCapture(w);
                setPageSliderFromX(id, x);
                InvalidateRect(w, nullptr, FALSE);
            } else if (mode == 1 && isScreenSlider(id)) { // no brightness to change: the row does nothing
            } else if (mode == 1 && (isScreenOption(id) || (id >= TileWifi && id < TileWifi + TileCount))) {
                // A tile acts on release, unless it was dragged. A row that opens a list does too: opened on the press, the list
                // stood under the pointer (the flyout sits at the screen's edge) and the release closed it at once (owner, 12.11.2026).
                pressId = id;
                pressAt = POINT{x, y};
                SetCapture(w);
            } else
                onActivate(id);
            return 0;
        }
        case WM_RBUTTONUP:
            if (mode == 1 && page == PageQuick && !dragging) {
                POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                ClientToScreen(w, &at);
                showCustomize(at);
            }
            return 0;
        case WM_LBUTTONUP:
            if (press.held) {
                press.up();
                wake();
            }
            if (seekDragging) {
                seekDragging = false;
                ReleaseCapture();
                seekFromX(GET_X_LPARAM(b));
                double target = seekFraction * mediaNow.duration;
                mediaService.seek(target);
                mediaNow.position = target; // show it at once; the next reading confirms
                mediaNow.stamp = nowStamp();
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (pressId) {
                int id = pressId;
                bool moved = tileDragging != 0;
                pressId = tileDragging = 0;
                ReleaseCapture();
                if (moved) {
                    writeTileOrder();
                    relayout();
                } else if (itemAt(GET_X_LPARAM(b), GET_Y_LPARAM(b)) == indexOfId(id)) onActivate(id);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (dragging) {
                if (isFocusWheel(dragging)) quickfocus::release();
                dragging = 0;
                ReleaseCapture();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL: {
            if (mode == 2 && !centerShowsContent()) return 0;
            int delta = GET_WHEEL_DELTA_WPARAM(a) > 0 ? 1 : -1;
            if (mode == 2) {
                int most = std::max(0, (int)notices.size() - visibleNotices);
                int next = std::clamp(scrollFirst - delta, 0, most);
                if (next != scrollFirst) {
                    scrollFirst = next;
                    relayout();
                }
            } else if (mode == 1 && page == PageFocus) { // the wheel under the pointer (the minutes by default) moves a row
                int wheel = selected >= 0 && selected < (int)items.size() && isFocusWheel(items[selected].id) ? items[selected].id - FocusWheelHours : 1;
                quickfocus::stepBy(wheel, -delta);
                wake();
            } else if (mode == 1 && pageScrollMax > 0) {
                int next = std::clamp(pageScroll - delta * px(48), 0, pageScrollMax);
                if (next != pageScroll) {
                    pageScroll = next;
                    relayout();
                }
            } else if (selected >= 0 && selected < (int)items.size())
                adjust(items[selected].id, delta * 5), InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN:
            if (mode == 2 && a != VK_ESCAPE && !centerShowsContent()) return 0;
            if (a == VK_ESCAPE && pendingMode.active) { // Esc answers "Keep these display settings?" with no
                revertMode();
                relayout();
            } else if (a == VK_ESCAPE && mode == 1 && page == PagePhoneApps && !quickphone::appFilter.empty()) { // Esc empties the search first
                quickphone::appFilter.clear();
                pageScroll = 0;
                relayout();
            } else if (a == VK_ESCAPE && mode == 1 && page != PageQuick) openPage(PageQuick); // Esc on a page goes back first
            else if (a == VK_ESCAPE) startClose();
            else if ((a == VK_DOWN || a == VK_UP) && mode == 1 && page == PageFocus && selected >= 0 && selected < (int)items.size() && isFocusWheel(items[selected].id)) {
                quickfocus::stepBy(items[selected].id - FocusWheelHours, a == VK_DOWN ? 1 : -1); // Up / Down turn the wheel the keyboard is on
                keyed = true;
                wake();
            } else if ((a == VK_DOWN || a == VK_UP || a == VK_TAB) && !items.empty()) {
                int count = (int)items.size(), step = a == VK_UP || (a == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? count - 1 : 1;
                selected = selected < 0 ? (step == 1 ? 0 : count - 1) : (selected + step) % count;
                for (int guard = 0; guard < count && (inert(items[selected].id) || (isScreenSlider(items[selected].id) && !pageSlider(items[selected].id))); ++guard)
                    selected = (selected + step) % count; // the keyboard visits only what can be changed
                keyed = true;
                if (mode == 1 && pageScrollMax > 0 && selected >= 0 && items[selected].id != PageBack) { // bring the chosen row into view
                    int top = items[selected].box.top, bottom = items[selected].box.bottom, shift = 0;
                    if (top < px(52)) shift = top - px(52);
                    else if (bottom > contentHeight) shift = bottom - contentHeight;
                    if (shift) {
                        pageScroll = std::clamp(pageScroll + shift, 0, pageScrollMax);
                        relayout();
                    }
                }
                wake();
            } else if ((a == VK_LEFT || a == VK_RIGHT) && mode == 1 && selected >= 0)
                adjust(items[selected].id, a == VK_RIGHT ? 5 : -5), InvalidateRect(w, nullptr, FALSE);
            else if ((a == VK_LEFT || a == VK_RIGHT) && mode == 2)
                activateCenter(a == VK_RIGHT ? Next : Prev);
            else if ((a == VK_RETURN || (a == VK_SPACE && page != PagePhoneApps)) && selected >= 0 && selected < (int)items.size())
                onActivate(items[selected].id);
            return 0;
        case WM_CHAR: // the programs page: typing searches the list (the space belongs to the text there)
            if (mode == 1 && page == PagePhoneApps) {
                auto& filter = quickphone::appFilter;
                if (a == 8 && !filter.empty()) filter.pop_back();
                else if (a >= 32 && a != 127 && filter.size() < 40) filter.push_back((wchar_t)a);
                else return 0;
                pageScroll = 0;
                selected = -1;
                relayout();
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !menuOpen && !pendingMode.active && !pendingMode.busy) startClose(); // a new mode waits for its answer
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case EV_GAME: // a game came to the front: the previous cover is a device bitmap and goes at once
            if (a) releaseMediaCovers();
            return 0;
        case WM_DESTROY:
            releaseMediaCovers(); // before the render target: the cover bitmaps are built on it
            accessible.detach();
            revertMode(true); // closed while "Keep these display settings?" was up: the old mode comes back
            btService.stop();  // the Bluetooth worker lets go; an attempt still in the driver is not waited for
            frames.stop();
            KillTimer(w, DataTimer);
            KillTimer(w, OutsideTimer);
            mediaService.stop();
            render::release(target.target);
            if (wlan::handle) wlan::api().close(wlan::handle, nullptr);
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
    configPath += L"\\notnow.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool nightOnly = false, nightHold = false, pairOnStart = false;
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            } else if (!wcscmp(args[i], L"--quick")) mode = 1;
            else if (!wcscmp(args[i], L"--phone")) mode = 1, page = PagePhone; // the quick settings, on the Phone page
            else if (!wcscmp(args[i], L"--focus")) mode = 1, page = PageFocus; // the quick settings, on the Focus page
            else if (!wcscmp(args[i], L"--pair")) pairOnStart = true;
            else if (!wcscmp(args[i], L"--center")) mode = 2;
            else if (!wcscmp(args[i], L"--origin") && i + 4 < argc) {
                clockFrom.left = _wtoi(args[++i]);
                clockFrom.top = _wtoi(args[++i]);
                clockFrom.right = _wtoi(args[++i]);
                clockFrom.bottom = _wtoi(args[++i]);
                hasClock = clockFrom.right > clockFrom.left && clockFrom.bottom > clockFrom.top;
            }
            else if (!wcscmp(args[i], L"--media")) mode = 3;
            else if (!wcscmp(args[i], L"--apply-night")) nightOnly = true; // headless: starts or stops the helper below
            else if (!wcscmp(args[i], L"--night-hold")) nightHold = true;  // the helper that keeps the colour effect alive
        }
        LocalFree(args);
    }
    { // the monitor of the anchor, else the one under the pointer (what flyouts::placeNow chooses)
        POINT where{anchorX, anchorY};
        if (!anchored) GetCursorPos(&where);
        flyMonitor = MonitorFromPoint(where, MONITOR_DEFAULTTOPRIMARY);
    }
    if (nightHold) {
        int held = nightlight::runHold(configPath.c_str());
        if (SUCCEEDED(com)) CoUninitialize();
        return held;
    }
    if (nightOnly) {
        nightlight::apply(configPath.c_str(), nightlight::wanted(configPath.c_str()).any()); // the night light or a colour filter
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    const wchar_t* className = mode == 1 ? L"NotNow.Quick" : mode == 2 ? L"NotNow.Center" : L"NotNow.Player";
    // A second launch of the same flyout closes it; the other flyout is replaced.
    if (auto open = FindWindowW(className, nullptr)) {
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    for (const wchar_t* other : {L"NotNow.Quick", L"NotNow.Center", L"NotNow.Player"})
        if (wcscmp(other, className) && FindWindowW(other, nullptr)) PostMessageW(FindWindowW(other, nullptr), WM_CLOSE, 0, 0);
    if (mode == 2 && !hasClock) hasClock = flyoutOrigin(FlyoutClock, clockFrom, false);
    if (mode == 2) { // a fullscreen game on the clock's monitor: do not open over it (a second launch already closed it above)
        HMONITOR home = hasClock ? MonitorFromRect(&clockFrom, MONITOR_DEFAULTTONEAREST) : flyMonitor;
        if (fullscreenForeground(home)) {
            if (SUCCEEDED(com)) CoUninitialize();
            return 0;
        }
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    MONITORINFO flyHome{sizeof(flyHome)}; // made on the monitor it will stand on: its scale is that monitor's, not the primary one's
    GetMonitorInfoW(flyMonitor, &flyHome);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, className,
                             mode == 1 ? tr::pick(L"NotNow Shell — quick settings", L"NotNow Shell — быстрые настройки")
                             : mode == 3 ? tr::pick(L"NotNow Shell — now playing", L"NotNow Shell — сейчас играет")
                                       : tr::pick(L"NotNow Shell — notifications", L"NotNow Shell — уведомления"),
                             WS_POPUP, flyHome.rcMonitor.left, flyHome.rcMonitor.top, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    accessible.attach(window);
    panelWidth = mode == 1 ? px(360) : mode == 3 ? px(400) : px(380);
    if (mode == 1 && ui::font::Percent > 100) {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(flyMonitor, &monitor);
        panelWidth = std::min(px((int)std::ceil(360 * ui::font::Percent / 100)),
                              std::max(px(240), (int)(monitor.rcWork.right - monitor.rcWork.left) - px(24)));
    }
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    SYSTEMTIME now;
    GetLocalTime(&now);
    calendarYear = now.wYear;
    calendarMonth = now.wMonth;
    if (mode == 1) {
        brightnessSignal = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        brightnessMonitor = flyMonitor;
        std::thread(brightnessWorker, window).detach();
        startRadios(0);
        startVolume();
        startWifi();
        readPowerMode();
    }
    readSettings();
    if (mode == 1 && devicesOn) { // the remembered charge is on the card at once; the live read follows and corrects it
        auto file = deviceMemoryFile();
        if (!file.empty()) deviceList = battery::readMemory(file);
    }
    if (mode == 2) readNotices();
    if (mode == 1 && page == PageFocus) quickfocus::open(); // opened straight on the Focus page (--focus)
    if (mode == 1 && page == PagePhone) { // opened straight on the Phone page (--phone): the state is read, and kept fresh while it is up
        quickphone::refresh();
        if (pairOnStart && quickphone::now.serving && quickphone::now.phones.empty() && quickphone::now.pairNumber.empty()) phoneclient::command(window, phoneclient::CmdPairOpen);
        quickphone::refresh();
        SetTimer(window, PhoneTimer, 700, nullptr);
    }
    if (mode == 2) openedAt = nowMs(); // so the first placement is the clock, not a fully open card
    relayout();
    // Quick settings open at full height (fade and shift only). The player still grows from its header.
    // The calendar grows from the clock, so its height is the final one while that rectangle expands.
    heightShown = ui::reducedMotion() || mode == 1 || (mode == 2 && hasClock) ? (float)contentHeight : (float)std::min(contentHeight, px(72 + 34));
    place();
    if (!openedAt) openedAt = nowMs();
    applyGeometry();
    startDeviceRead();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, mode == 1 ? 2000 : 1000, nullptr);
    SetTimer(window, OutsideTimer, 60, nullptr);
    if (mode == 3) mediaService.start(window, MediaReady, 128);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // A program asked for from this window (a click on a notification) is still being started: the process waits, so the start is not cut off
    // and its error is not lost (launch_watch.hpp; at most a minute).
    for (int waited = 0; launchwatch::workers() > 0 && waited < 600; ++waited) Sleep(100);
    // A monitor half way through its colour change (night light: preset, then gains) must not be left like that.
    for (int waited = 0; nightApplying && waited < 100; ++waited) Sleep(100);
    stopQuickWorkers();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
