// Production panel lifecycle, with no Start(), hooks or real work-area writes.
#include "../src/panel.cpp"
#include "suite_lock.hpp"
static int checks = 0, failed = 0;
static bool propsRemoved = false;
static void check(bool ok, const char* text) { ++checks; if (!ok) { ++failed; printf("FAIL %s\n", text); } }
static LRESULT CALLBACK fixtureProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    auto result = proc(w, m, a, b);
    if (m == WM_DESTROY) {
        propsRemoved = !GetPropW(w, L"Shellarchy.TrayAt") && !GetPropW(w, L"Shellarchy.PanelEditing") &&
                       !GetPropW(w, L"Shellarchy.Concealed") && !GetPropW(w, L"Shellarchy.PanelIconState");
    }
    return result;
}
int main() {
    SuiteLock lock;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"Shellarchy.Batch2.Panel." + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return 2;
    host.shell = TRUE;
    host.config = L"";
    reserveWorkArea = false;
    editing = true;
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = fixtureProc;
    wc.lpszClassName = L"Shellarchy.Panel";
    RegisterClassW(&wc);
    auto monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    createPanel(monitor, nullptr, nullptr, 0);
    check(panels.size() == 1, "panel created during editing");
    if (panels.empty()) return 2;
    auto p = panels.front();
    check(GetPropW(p->w, L"Shellarchy.PanelEditing") != nullptr, "new panel inherits editing property");
    SetPropW(p->w, L"Shellarchy.TrayAt", (HANDLE)1);
    SetPropW(p->w, L"Shellarchy.PanelEditing", (HANDLE)1);
    SetPropW(p->w, L"Shellarchy.Concealed", (HANDLE)1);
    DestroyWindow(p->w);
    check(propsRemoved, "panel properties removed while window still exists at WM_DESTROY");
    p->theme.free();
    delete p;
    panels.clear();
    editing = false;
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    device.reset();
    SetThreadDesktop(original);
    CloseDesktop(desk);
    printf("%d/%d batch2 panel checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
