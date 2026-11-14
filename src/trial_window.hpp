#pragma once
// `NotNowOnboarding.exe --trial-ended --config <ini>`: the one window of an expired Store trial (store_license.hpp).
// The core started it after giving the Windows taskbar back, and waits for it: exit code license::QuitCode = Exit (the
// core quits the normal way, restoring taskbar, work area and Snap); any other end (bought, a crash) = the shell goes on.
// The card is the app's own (confirm_dialog.hpp, class NotNow.FilesDialog: WM_COMMAND IDOK = Buy, IDCANCEL = Exit). Its
// owner is a transparent 1x1 window in the middle of the work area: it carries the taskbar button and owns the Store's
// purchase dialog (IInitializeWithWindow).
#include "confirm_dialog.hpp"
#include "store_license.hpp"
namespace trialwindow {
inline LRESULT CALLBACK ownerProc(HWND window, UINT message, WPARAM first, LPARAM second) {
    return DefWindowProcW(window, message, first, second);
}
inline void log(const std::wstring& config, const std::wstring& text) {
    if (auto f = openLog(config + L".log")) {
        fwprintf(f, L"%lu licence: %ls\n", GetCurrentProcessId(), text.c_str());
        fclose(f);
    }
}
struct StoreProvider : license::Provider {
    HWND owner = nullptr;
    std::wstring config;
    bool store = license::storeIdentity();
    license::Info read() override {
        license::Info real = store ? license::query(owner, 30000, true) : license::Info{}, fake;
        return license::fake(fake) ? license::stricter(real, fake) : real;
    }
    int purchase() override {
        if (!store) { // the test fake only: nothing to buy, nothing granted (the real licence was never stricter)
            log(config, L"fake licence, purchase simulated");
            return 0;
        }
        std::wstring note;
        int status = license::purchase(owner, note);
        log(config, L"purchase status " + std::to_wstring(status) + (note.empty() ? L"" : L" (" + note + L")"));
        return status;
    }
    void openPage() override { ShellExecuteW(owner, L"open", license::StorePage, nullptr, nullptr, SW_SHOWNORMAL); }
};
inline int run(const std::wstring& config) {
    HMODULE instance = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ownerProc), &instance);
    WNDCLASSW type{};
    type.lpfnWndProc = ownerProc;
    type.hInstance = instance;
    type.lpszClassName = L"NotNow.TrialOwner";
    type.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    RegisterClassW(&type);
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    int x = (area.left + area.right) / 2, y = (area.top + area.bottom) / 2;
    HWND owner = CreateWindowExW(WS_EX_LAYERED, type.lpszClassName, L"NotNow Shell", WS_POPUP, x, y, 1, 1, nullptr, nullptr, instance, nullptr);
    if (owner) {
        SetLayeredWindowAttributes(owner, 0, 0, LWA_ALPHA);
        ShowWindow(owner, SW_SHOWNA);
    }
    StoreProvider provider;
    provider.owner = owner;
    provider.config = config;
    render::Device device;
    ui::Style st;
    st.init(config.c_str(), GetDpiForSystem());
    filesdialog::Spec spec{tr::pick(L"Your free trial has ended", L"Бесплатный пробный период закончился"),
                           tr::pick(L"Thank you for trying NotNow Shell. To keep using it, buy it in the Microsoft Store. Your settings stay as they are.",
                                    L"Спасибо, что попробовали NotNow Shell. Чтобы пользоваться им дальше, купите его в Microsoft Store. Ваши настройки сохранятся."),
                           tr::pick(L"Buy NotNow Shell", L"Купить NotNow Shell"), tr::pick(L"Exit", L"Выйти")};
    spec.primary = true;
    auto ask = [&] {
        if (device.factories()) return filesdialog::ask(device, st, owner, spec);
        return MessageBoxW(owner, (spec.title + L"\n\n" + spec.text).c_str(), L"NotNow Shell", MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND) == IDYES;
    };
    auto next = license::trialEnded(provider, ask);
    log(config, next == license::Next::Quit ? L"trial ended, the user chose Exit" : L"trial ended, bought: the shell goes on");
    device.reset();
    if (owner) DestroyWindow(owner);
    UnregisterClassW(type.lpszClassName, instance);
    return next == license::Next::Quit ? license::QuitCode : 0;
}
} // namespace trialwindow
