#include "../src/common.hpp"
#include "../src/render.hpp"
#include "../src/ui_menu.hpp"
#include "suite_lock.hpp"
static bool offered = false;
namespace ui {
static int fixturePopup(render::Device&, const Style&, HWND, const std::vector<MenuItem>& items, const MenuPlacement&) {
    offered = std::any_of(items.begin(), items.end(), [](const auto& item) { return item.id == 7010; });
    return 0;
}
}
#define popup fixturePopup
#include "../src/panel.cpp"
#undef popup
int main() {
    SuiteLock lock;
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.Batch2.GDI." + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return 2;
    host.shell = TRUE;
    host.config = L"";
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Batch2.GDI.Panel";
    RegisterClassW(&wc);
    Panel p{};
    p.direct = false;
    p.monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 800, 60, nullptr, nullptr, wc.hInstance, &p);
    device.failed = true;
    menu(window);
    // Since 17.11.2026 the entry is always listed: without graphics acceleration the click says why the editor does not open (panel_menus.hpp).
    bool ok = offered;
    if (!ok) printf("FAIL the panel menu does not list Edit panel in the GDI fallback\n");
    DestroyWindow(window);
    p.theme.free();
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    SetThreadDesktop(original);
    CloseDesktop(desk);
    printf("%d/1 batch2 GDI checks passed\n", (int)ok);
    return ok ? 0 : 1;
}
