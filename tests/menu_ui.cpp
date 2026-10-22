// Popup menu (ui_menu.hpp) on an isolated desktop: submenu hover, return to the parent, diagonal moves, keyboard.
// The pointer is simulated by WM_MOUSEMOVE sent to the window that holds the capture, as the system would.
#include "suite_lock.hpp"
#include "../src/ui_menu.hpp"
#include <functional>
#include <iostream>
#include <stdexcept>

static unsigned menuChecks = 0;
static void check(bool condition, const char* message) {
    ++menuChecks;
    if (!condition) throw std::runtime_error(message);
}
using MenuState = ui::menu_detail::Menu;
static std::vector<HWND> menus() { // open menu windows of this thread, parent first
    std::vector<HWND> found;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM list) {
        wchar_t name[64]{};
        GetClassNameW(window, name, 64);
        if (!wcscmp(name, L"Shellarchy.Menu") && GetWindowLongPtrW(window, GWLP_USERDATA))
            ((std::vector<HWND>*)list)->push_back(window);
        return TRUE;
    }, (LPARAM)&found);
    std::vector<HWND> ordered;
    for (auto window : found)
        if (!((MenuState*)GetWindowLongPtrW(window, GWLP_USERDATA))->parent) ordered.insert(ordered.begin(), window);
        else ordered.push_back(window);
    return ordered;
}
static MenuState* state(HWND window) { return (MenuState*)GetWindowLongPtrW(window, GWLP_USERDATA); }
static POINT rowCentre(HWND menu, int row, int dx = 0) {
    auto& r = state(menu)->rows[row];
    POINT p{(r.left + r.right) / 2 + dx, (r.top + r.bottom) / 2};
    ClientToScreen(menu, &p);
    return p;
}
// The pointer at `screen` while `holder` has the capture.
static void move(HWND holder, POINT screen) {
    ScreenToClient(holder, &screen);
    SendMessageW(holder, WM_MOUSEMOVE, 0, MAKELPARAM((short)screen.x, (short)screen.y));
}
// A script runs inside the menu's own message loop, one step per thread-timer tick; a step returns true when it is done.
static std::vector<std::function<bool()>> script;
static size_t scriptStep = 0;
static ULONGLONG stepDeadline = 0;
static std::string scriptFailure;
static void CALLBACK tick(HWND, UINT, UINT_PTR, DWORD) {
    if (scriptStep >= script.size() || !scriptFailure.empty()) return;
    try {
        if (script[scriptStep]()) {
            ++scriptStep;
            stepDeadline = GetTickCount64() + 3000;
        } else if (GetTickCount64() > stepDeadline) {
            scriptFailure = "menu script step " + std::to_string(scriptStep) + " timed out";
        }
    } catch (const std::exception& error) { scriptFailure = error.what(); }
    if (!scriptFailure.empty())
        for (auto window : menus()) PostMessageW(window, WM_CLOSE, 0, 0);
}
static int runScript(render::Device& device, const ui::Style& style, HWND owner, const std::vector<ui::MenuItem>& items,
                     std::vector<std::function<bool()>> steps) {
    script = std::move(steps);
    scriptStep = 0;
    scriptFailure.clear();
    stepDeadline = GetTickCount64() + 3000;
    auto timer = SetTimer(nullptr, 0, 15, tick);
    ui::MenuPlacement where;
    where.at = {200, 200};
    int id = ui::menu_detail::run(device, style, owner, items, where, nullptr);
    KillTimer(nullptr, timer);
    if (!scriptFailure.empty()) throw std::runtime_error(scriptFailure);
    check(scriptStep == script.size(), "menu closed before its script finished");
    return id;
}
static std::vector<ui::MenuItem> layoutMenu() {
    auto item = [](int id, const wchar_t* label) { ui::MenuItem i; i.id = id; i.label = label; return i; };
    std::vector<ui::MenuItem> items{item(1, L"Launch"), item(2, L"Pause tiling"), item(0, L"Layout"), item(4, L"Undo layout"),
                                    item(5, L"Save layout"), item(6, L"Restore layout")};
    items[2].sub = {item(31, L"Master and stack"), item(32, L"Grid"), item(33, L"Columns"), item(34, L"Monocle")};
    return items;
}
constexpr int LayoutRow = 2;
static void run() {
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"Shellarchy.MenuUI." + std::to_wstring(GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(desktop && SetThreadDesktop(desktop), "isolated menu desktop");
    struct Restore {
        HDESK original, desktop;
        ~Restore() { SetThreadDesktop(original); CloseDesktop(desktop); }
    } restore{original, desktop};
    WNDCLASSW definition{};
    definition.hInstance = GetModuleHandleW(nullptr);
    definition.lpfnWndProc = DefWindowProcW;
    definition.lpszClassName = L"MenuUI.Fixture";
    check(RegisterClassW(&definition) != 0, "register menu fixture");
    auto owner = CreateWindowExW(WS_EX_TOOLWINDOW, definition.lpszClassName, L"menu owner", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                 definition.hInstance, nullptr);
    render::Device device;
    ui::Style style;
    style.init(L"C:\\nonexistent\\shellarchy-menu-test.ini", 96);
    check(device.ready(), "Direct2D device for the menu");
    auto items = layoutMenu();
    HWND parent = nullptr, child = nullptr;
    auto openLayout = [&] {
        return std::vector<std::function<bool()>>{
            [&] { auto open = menus(); if (open.empty()) return false; parent = open[0]; return true; },
            [&] { move(parent, rowCentre(parent, LayoutRow)); return true; },
            [&] { auto open = menus(); if (open.size() < 2) return false; child = open[1]; return true; },
        };
    };
    auto childGone = [&] { return !IsWindow(child); };
    auto escape = [&] { SendMessageW(parent, WM_KEYDOWN, VK_ESCAPE, 0); return true; };

    // 1. Back from the submenu onto another row of the parent: the submenu closes, the parent stays and lights that row.
    {
        auto steps = openLayout();
        steps.push_back([&] { move(child, rowCentre(parent, LayoutRow)); return true; }); // still on "Layout"
        steps.push_back([&] { move(child, rowCentre(parent, 4, -state(parent)->rows[4].right / 3)); return true; });
        steps.push_back(childGone);
        steps.push_back([&] {
            check(IsWindow(parent) && !state(parent)->done, "returning to the parent menu keeps the parent open");
            return state(parent)->sel == 4 && !state(parent)->childOpen;
        });
        steps.push_back(escape);
        check(runScript(device, style, owner, items, std::move(steps)) == 0, "Esc after returning chooses nothing");
    }
    // 2. Left arrow in the submenu goes back to the parent only.
    {
        auto steps = openLayout();
        steps.push_back([&] { SendMessageW(child, WM_KEYDOWN, VK_LEFT, 0); return true; });
        steps.push_back(childGone);
        steps.push_back([&] {
            check(IsWindow(parent) && !state(parent)->done, "Left in a submenu keeps the parent open");
            return !state(parent)->childOpen;
        });
        steps.push_back([&] { SendMessageW(parent, WM_KEYDOWN, VK_ESCAPE, 0); return true; });
        check(runScript(device, style, owner, items, std::move(steps)) == 0, "Esc in the parent after Left chooses nothing");
    }
    // 3. Esc in the submenu closes only the submenu; the parent then still chooses a row.
    {
        auto steps = openLayout();
        steps.push_back([&] { SendMessageW(child, WM_KEYDOWN, VK_ESCAPE, 0); return true; });
        steps.push_back(childGone);
        steps.push_back([&] {
            check(IsWindow(parent) && !state(parent)->done, "Esc in a submenu keeps the parent open");
            return !state(parent)->childOpen;
        });
        steps.push_back([&] {
            auto p = rowCentre(parent, 5);
            ScreenToClient(parent, &p);
            SendMessageW(parent, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y));
            SendMessageW(parent, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y));
            return true;
        });
        check(runScript(device, style, owner, items, std::move(steps)) == 6, "the parent chooses a row after its submenu closed");
    }
    // 4. Off the submenu into empty space, and a diagonal pass over the next parent row towards the submenu: it stays open.
    {
        auto steps = openLayout();
        steps.push_back([&] { move(child, rowCentre(parent, LayoutRow, 40)); return true; });
        steps.push_back([&] {
            RECT card = state(child)->card;
            POINT outside{card.right + 60, card.bottom + 60};
            ClientToScreen(child, &outside);
            move(child, outside);
            return true;
        });
        steps.push_back([&] {
            check(IsWindow(child) && !state(child)->done, "pointer in empty space keeps the submenu open");
            move(child, rowCentre(parent, LayoutRow, 40));
            return true;
        });
        steps.push_back([&] { // a few pixels lower and further right: inside the triangle towards the submenu
            auto& r = state(parent)->rows[LayoutRow + 1];
            POINT p{r.right - 8, r.top + 3};
            ClientToScreen(parent, &p);
            move(child, p);
            return true;
        });
        steps.push_back([&] {
            check(IsWindow(child) && !state(child)->done, "a diagonal move towards the submenu keeps it open");
            check(state(parent)->sel == LayoutRow, "a diagonal move does not switch the parent row");
            auto p = rowCentre(child, 2);
            ScreenToClient(child, &p);
            SendMessageW(child, WM_MOUSEMOVE, 0, MAKELPARAM(p.x, p.y));
            SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y));
            SendMessageW(child, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y));
            return true;
        });
        check(runScript(device, style, owner, items, std::move(steps)) == 33, "a submenu row reached diagonally is chosen");
    }
    DestroyWindow(owner);
    device.reset();
}
// --show: the panel's layout menu in the light palette on the real desktop at the pointer, for checking by hand.
static int show() {
    WNDCLASSW definition{};
    definition.hInstance = GetModuleHandleW(nullptr);
    definition.lpfnWndProc = DefWindowProcW;
    definition.lpszClassName = L"MenuUI.Preview";
    RegisterClassW(&definition);
    auto owner = CreateWindowExW(WS_EX_TOOLWINDOW, definition.lpszClassName, L"menu preview", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                 definition.hInstance, nullptr);
    render::Device device;
    ui::Style style;
    style.init(L"C:\\nonexistent\\shellarchy-menu-test.ini", GetDpiForWindow(owner));
    style.bg = RGB(243, 243, 246);
    style.fg = RGB(28, 28, 32);
    style.accent = RGB(47, 111, 224);
    auto item = [](int id, const wchar_t* label) { ui::MenuItem i; i.id = id; i.label = label; return i; };
    std::vector<ui::MenuItem> items{item(1, L"Запустить приложение"), item(2, L"Приостановить тайлинг"), item(0, L"Раскладка"),
                                    item(4, L"Отменить изменение раскладки"), item(5, L"Сохранить раскладку пространства"),
                                    item(6, L"Восстановить раскладку пространства"), item(7, L"Знакомство с Shellarchy")};
    items[2].sub = {item(31, L"Главное окно и стопка"), item(32, L"Сетка"), item(33, L"Колонки"), item(34, L"Одно окно"),
                    item(35, L"Умная раскладка")};
    ui::MenuPlacement where;
    GetCursorPos(&where.at);
    int id = ui::popup(device, style, owner, items, where);
    std::cout << "chosen " << id << '\n';
    DestroyWindow(owner);
    return 0;
}
int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc > 1 && !wcscmp(argv[1], L"--show")) return show();
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    try {
        run();
        std::cout << menuChecks << " popup menu checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL popup menu: " << error.what() << '\n';
        return 1;
    }
}
