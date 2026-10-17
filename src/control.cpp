#include <winsock2.h>
#include "common.hpp"
#include <commctrl.h>
#include <iphlpapi.h>
#include <powrprof.h>
static HWND window, description;
static Theme theme;
static std::wstring configPath;
static int dpi = 96, mode = 1; // 1 network, 2 power; --sound hands over to the mixer
enum { Refresh = 102, WindowsSettings = 103, Lock = 110, SleepAction, Restart, Shutdown, SignOut };
static int px(int n) {
    return MulDiv(n, dpi, 96);
}
static HWND widget(const wchar_t* cls, const wchar_t* text, int id, int x, int y, int width, int height,
                   DWORD style = 0) {
    auto w = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(width), px(height), window,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(w, WM_SETFONT, (WPARAM)theme.font, TRUE);
    return w;
}
static void failure(const wchar_t* action) {
    MessageBoxW(window, action, L"AetherUI", MB_ICONERROR);
}
static std::wstring networkState() {
    ULONG size = 16384;
    std::vector<BYTE> data(size);
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        data.resize(size);
        result =
            GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                 nullptr, (IP_ADAPTER_ADDRESSES*)data.data(), &size);
    }
    if (result != NO_ERROR) return L"Не удалось прочитать сетевые интерфейсы.";
    std::wstring text;
    for (auto a = (IP_ADAPTER_ADDRESSES*)data.data(); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        text += a->FriendlyName ? a->FriendlyName : L"Сетевой адаптер";
        text += a->OperStatus == IfOperStatusUp ? L" — подключён\r\n" : L" — нет соединения\r\n";
    }
    return text.empty() ? L"Сетевые интерфейсы не найдены." : text;
}
static std::wstring powerState() {
    SYSTEM_POWER_STATUS power{};
    if (!GetSystemPowerStatus(&power)) return L"Сведения о питании недоступны.";
    std::wstring text = power.ACLineStatus == 1   ? L"Питание от сети"
                        : power.ACLineStatus == 0 ? L"Питание от батареи"
                                                  : L"Источник питания неизвестен";
    if (!(power.BatteryFlag & 128) && power.BatteryLifePercent <= 100)
        text += L"\r\nЗаряд батареи: " + std::to_wstring(power.BatteryLifePercent) + L" %";
    return text;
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
static void powerAction(int command) {
    const wchar_t* question = command == SleepAction ? L"Перевести компьютер в сон?"
                              : command == Restart ? L"Перезагрузить компьютер? Сохраните открытые документы."
                              : command == Shutdown ? L"Выключить компьютер? Сохраните открытые документы."
                              : command == SignOut  ? L"Выйти из системы? Сохраните открытые документы."
                                                    : L"Заблокировать рабочую станцию?";
    if (MessageBoxW(window, question, L"AetherUI — питание", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
        return;
    // Signing out needs no shutdown privilege; without Explorer this is the only sign-out entry point.
    bool success = command == Lock      ? LockWorkStation() != 0
                   : command == SignOut ? ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_APPLICATION) != 0
                                        : shutdownOperation(command);
    if (!success) failure(L"Windows не разрешила выполнить операцию. Приложения не завершаются принудительно.");
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_COMMAND:
            if (LOWORD(a) == Refresh)
                SetWindowTextW(description, mode == 1 ? networkState().c_str() : powerState().c_str());
            if (LOWORD(a) == WindowsSettings) run(w, mode == 1 ? L"ms-settings:network-status" : L"ms-settings:powersleep");
            if (LOWORD(a) >= Lock && LOWORD(a) <= SignOut) powerAction(LOWORD(a));
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            SetTextColor((HDC)a, theme.fg);
            SetBkColor((HDC)a, theme.bg);
            return (LRESULT)theme.brush;
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(w, &r);
            FillRect((HDC)a, &r, theme.brush);
            return 1;
        }
        case WM_DESTROY:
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
            else if (!wcscmp(args[i], L"--sound"))
                mode = 0;
            else if (!wcscmp(args[i], L"--network"))
                mode = 1;
            else if (!wcscmp(args[i], L"--power"))
                mode = 2;
        }
        LocalFree(args);
    }
    if (mode == 0) { // the volume mixer is its own Direct2D window
        auto mixerArguments = L"--config \"" + configPath + L"\"";
        run(nullptr, L"AetherUIMixer.exe", mixerArguments.c_str());
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    dpi = GetDpiForSystem();
    theme.init(configPath.c_str(), dpi);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"AetherUI.Control";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    RECT r{0, 0, px(540), px(330)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE, 0, dpi);
    window = CreateWindowExW(0, wc.lpszClassName,
                             mode == 1 ? L"AetherUI — сеть" : L"AetherUI — питание",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                             r.bottom - r.top, nullptr, nullptr, instance, nullptr);
    if (!window) {
        theme.free();
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    description = widget(L"STATIC", L"", 10, 20, 20, 500, 180);
    SetWindowTextW(description, mode == 1 ? networkState().c_str() : powerState().c_str());
    if (mode == 2) {
        widget(L"BUTTON", L"Блокировка", Lock, 20, 120, 145, 30, WS_TABSTOP);
        widget(L"BUTTON", L"Сон", SleepAction, 180, 120, 145, 30, WS_TABSTOP);
        widget(L"BUTTON", L"Перезагрузка", Restart, 20, 165, 145, 30, WS_TABSTOP);
        widget(L"BUTTON", L"Выключение", Shutdown, 180, 165, 145, 30, WS_TABSTOP);
        widget(L"BUTTON", L"Выйти из системы", SignOut, 340, 120, 180, 30, WS_TABSTOP);
    }
    widget(L"BUTTON", L"Обновить", Refresh, 20, 270, 120, 30, WS_TABSTOP);
    widget(L"BUTTON", L"Настройки Windows", WindowsSettings, 290, 270, 230, 30, WS_TABSTOP);
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindowAsync(window, SW_SHOW);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
            DestroyWindow(window);
            continue;
        }
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    theme.free();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
