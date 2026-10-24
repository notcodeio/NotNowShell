#include "../src/panel.cpp"
#include "suite_lock.hpp"
#include <thread>
int main() {
    SuiteLock lock;
    SetProcessDPIAware();
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"Shellarchy.Batch2.Icons." + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return 2;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr), stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<HWND> hung;
    std::thread app([&] {
        SetThreadDesktop(desk);
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.lpszClassName = L"Shellarchy.Batch2.HungIcon";
        RegisterClassW(&wc);
        for (int i = 0; i < 12; ++i)
            hung.push_back(CreateWindowExW(0, wc.lpszClassName, L"Hung icon fixture", WS_OVERLAPPEDWINDOW,
                                           100, 100, 300, 200, nullptr, nullptr, wc.hInstance, nullptr));
        SetEvent(ready);
        WaitForSingleObject(stop, 10000); // deliberately no message pump
        for (auto w : hung) DestroyWindow(w);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
    });
    WaitForSingleObject(ready, 3000);
    host.shell = TRUE;
    host.config = L"";
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"Shellarchy.Batch2.IconPanel";
    RegisterClassW(&wc);
    Panel p{};
    p.monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    p.tasks = hung;
    HWND panelWindow = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 800, 60, nullptr, nullptr, wc.hInstance, &p);
    auto start = GetTickCount64();
    syncIcons(&p);
    auto elapsed = GetTickCount64() - start;
    printf("12 hung windows, one UI syncIcons pass: %llu ms\n", elapsed);
    int checks = 1, failed = elapsed > 100 ? 1 : 0;
    if (failed) printf("FAIL hung icon batch must not hold UI for more than 100 ms\n");
#ifdef SHELLARCHY_PANEL_ASYNC_ICONS
    for (auto end = GetTickCount64() + 1500; GetTickCount64() < end;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        bool any = false;
        for (auto& icon : p.icons) any = any || icon.second.icon != nullptr;
        if (any) break;
        Sleep(5);
    }
    ++checks;
    bool any = false;
    for (auto& icon : p.icons) any = any || icon.second.icon != nullptr;
    if (!any) { ++failed; printf("FAIL worker returns a copied class icon\n"); }
    // Removing the identity mark models destruction followed by reuse of an
    // HWND, even when PID/TID and class remain the same.
    syncIcons(&p);
    for (auto& icon : p.icons) RemovePropW(icon.first, panelIconProperty().c_str());
    ++checks;
    bool identitiesGone = true;
    for (auto& icon : p.icons) identitiesGone = identitiesGone && !sameIconWindow(icon.first, icon.second);
    if (!identitiesGone) { ++failed; printf("FAIL reused window identities are rejected\n"); }
    if (!p.icons.empty()) {
        auto& first = *p.icons.begin();
        HICON previous = first.second.icon;
        auto stale = std::make_unique<PanelIconAnswer>();
        stale->window = first.first;
        stale->pid = first.second.pid;
        stale->tid = first.second.tid;
        stale->token = first.second.token;
        stale->icon = CopyIcon(LoadIconW(nullptr, IDI_WARNING));
        {
            std::lock_guard<std::mutex> guard(p.iconState->lock);
            p.iconState->ready.push_back(std::move(stale));
        }
        acceptIcons(&p);
        ++checks;
        if (first.second.icon != previous) { ++failed; printf("FAIL stale icon replaces a recycled window's icon\n"); }
    }
    DestroyWindow(panelWindow);
    ++checks;
    for (auto end = GetTickCount64() + 2000; iconWorkerBusy && GetTickCount64() < end;) Sleep(5);
    if (iconWorkerBusy) { ++failed; printf("FAIL destroyed panel cancels icon batch\n"); }
    {
        std::lock_guard<std::mutex> guard(p.iconState->lock);
        ++checks;
        if (!p.iconState->ready.empty()) { ++failed; printf("FAIL destroyed panel retains icon replies\n"); }
    }
#else
    DestroyWindow(panelWindow);
#endif
    p.theme.free();
    SetEvent(stop);
    app.join();
    CloseHandle(ready);
    CloseHandle(stop);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    SetThreadDesktop(original);
    CloseDesktop(desk);
    printf("%d/%d batch2 icon checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
