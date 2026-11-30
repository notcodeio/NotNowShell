// One button per program, pinned programs, and what a button shows of its windows: the production panel code on a private desktop.
#include "../src/panel.cpp"
#include "suite_lock.hpp"
static int checks = 0, failed = 0;
static void check(bool ok, const char* text) { ++checks; if (!ok) { ++failed; printf("FAIL %s\n", text); } }
static HWND makeWindow(const wchar_t* title) {
    return CreateWindowExW(0, L"NotNow.PanelTasksFixture", title, WS_OVERLAPPEDWINDOW, 0, 0, 200, 150, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}
// The application id the shell reads from a window (System.AppUserModel.ID).
static bool setAppId(HWND w, const wchar_t* id) {
    IPropertyStore* store = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(w, IID_PPV_ARGS(&store))) || !store) return false;
    const PROPERTYKEY key{{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
    PROPVARIANT value;
    PropVariantInit(&value);
    value.vt = VT_LPWSTR;
    value.pwszVal = (LPWSTR)id; // borrowed: not cleared below
    bool ok = SUCCEEDED(store->SetValue(key, value)) && SUCCEEDED(store->Commit());
    store->Release();
    return ok;
}
int main() {
    SuiteLock lock;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.PanelTasks." + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) { printf("no desktop %lu\n", GetLastError()); return 2; }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // after SetThreadDesktop: COM makes a window, and a thread with windows cannot move
    host.shell = TRUE;
    host.config = L"";
    reserveWorkArea = false;
    WNDCLASSW fixture{};
    fixture.hInstance = GetModuleHandleW(nullptr);
    fixture.lpfnWndProc = DefWindowProcW;
    fixture.lpszClassName = L"NotNow.PanelTasksFixture";
    RegisterClassW(&fixture);
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"NotNow.Panel";
    RegisterClassW(&wc);
    createPanel(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), nullptr, nullptr, 0);
    if (panels.empty()) { printf("no panel\n"); return 2; }
    auto p = panels.front();
    HWND a = makeWindow(L"A1"), b = makeWindow(L"A2"), c = makeWindow(L"A3"), d = makeWindow(L"Store app");
    check(a && b && c && d, "fixture windows exist");
    check(setAppId(d, L"Vendor.Store!App"), "one fixture window names its application");
    // --- grouping ---
    groupOn = true;
    pinList.clear();
    p->tasks = {a, b, c, d};
    groupTasks(p);
    check(p->tasks.size() == 2 && p->tasks[0] == a && p->tasks[1] == d, "windows of one program share one button, a program with its own id keeps its own");
    check(windowsOf(p, a).size() == 3 && windowsOf(p, a)[1] == b && windowsOf(p, d).size() == 1, "the button knows every window behind it, in bar order");
    p->tasks = {b, a, c, d};
    groupTasks(p);
    check(p->tasks[0] == b && windowsOf(p, b).size() == 3, "the first window in the bar's order stands for the program");
    groupOn = false;
    p->tasks = {a, b, c, d};
    groupTasks(p);
    check(p->tasks.size() == 4 && windowsOf(p, c).size() == 1, "with grouping off every window keeps its own button");
    groupOn = true;
    // --- what a button shows ---
    p->tasks = {a, b, c, d};
    groupTasks(p);
    taskNotifications.attention(c, true);
    taskNotifications.setProgressState(b, tasknotify::Normal);
    taskNotifications.setProgressValue(b, 32768);
    auto shown = groupEntry(p, a);
    check(shown && shown->attention && shown->progress == tasknotify::Normal && shown->value > .49f && shown->value < .51f, "a button shows the attention and the progress of any of its windows");
    check(!groupEntry(p, d), "a button of windows without any notification shows none");
    check(!buttonFocused(p, a), "no focus, no focused button");
    // --- pins ---
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    pinList = pins::parse(std::wstring(L"C:\\Not\\Running\\program.exe|") + self);
    p->tasks = {a, b, c, d};
    groupTasks(p);
    check(p->tasks.size() == 3, "a pin that is not running adds a button, a pin of a running program does not");
    check(p->tasks.size() == 3 && isPinProxy(p->tasks[0]) && pinIndexOfProxy(p->tasks[0]) == 0, "the pin that is not running stands first, as a proxy");
    check(p->tasks.size() == 3 && p->tasks[1] == a && p->pinOf[a] == 1 && windowsOf(p, a).size() == 3, "the running program takes the place of its pin and keeps its windows");
    check(p->tasks.size() == 3 && p->tasks[2] == d && p->pinOf.find(d) == p->pinOf.end(), "unpinned programs follow the pins");
    wchar_t text[256]{};
    if (p->tasks.size() == 3) GetWindowTextW(p->tasks[0], text, 256);
    check(!wcscmp(text, L"program.exe") || !wcscmp(text, L"program"), "the proxy carries the name of the program");
    HWND firstProxy = p->tasks.empty() ? nullptr : p->tasks[0];
    p->tasks = {a, b, c, d};
    groupTasks(p);
    check(p->tasks.size() == 3 && p->tasks[0] == firstProxy, "the proxy of a pin is kept between refreshes");
    pinList = pins::parse(self);
    p->tasks = {a, b, c, d};
    groupTasks(p);
    check(p->tasks.size() == 2 && p->pinOf.size() == 1 && !IsWindow(firstProxy), "unpinning the program that is not running removes its proxy");
    pinList.clear();
    p->tasks = {a, b, c, d};
    groupTasks(p);
    check(p->tasks.size() == 2 && p->pinOf.empty(), "nothing pinned, nothing marked");
    // --- UIPI / Administrator badge & label formatting ---
    check(!taskElevated(a) && !taskElevated(nullptr), "panel buttons belonging to the shell are never treated as elevated");
    {
        static int probeCalls = 0;
        auto probeOnce = [](HWND) -> bool { ++probeCalls; return true; };
        check(taskElevatedWith(a, probeOnce) && probeCalls == 1, "elevated probe runs once and caches per PID");
        check(taskElevatedWith(a, probeOnce) && probeCalls == 1, "elevated state is served from PID cache within TTL");
        bool wasRu = tr::russian();
        tr::setLanguage(L"en");
        check(formatTaskLabel(L"AdminApp", true, false) == L"AdminApp — Administrator", "EN button preview appends Administrator");
        check(formatTaskLabel(L"AdminApp", true, true) == L"AdminApp — Administrator (not tiled)", "EN button tooltip explains not tiled");
        check(formatTaskLabel(L"Normal", false, true) == L"Normal", "non-elevated label stays untouched");
        tr::setLanguage(L"ru");
        check(formatTaskLabel(L"AdminApp", true, false) == L"AdminApp — Администратор", "RU button preview appends Администратор");
        check(formatTaskLabel(L"AdminApp", true, true) == L"AdminApp — Администратор (без тайлинга)", "RU button tooltip explains not tiled");
        tr::setLanguage(wasRu ? L"ru" : L"en");
    }
    // --- other workspaces: a window hidden by the tiler is listed only when asked ---
    check(!appWindow(a) && !appWindow(a, true), "a window of this process is never a task (the shell's own windows)");
    for (auto w : {a, b, c, d}) DestroyWindow(w);
    dropProxies(p, 0);
    DestroyWindow(p->w);
    p->theme.free();
    delete p;
    panels.clear();
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    UnregisterClassW(fixture.lpszClassName, fixture.hInstance);
    device.reset();
    SetThreadDesktop(original);
    CloseDesktop(desk);
    printf("%d/%d panel task checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
