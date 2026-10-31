#include "store_apps.hpp"
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 1;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring output, id;
    if (args) {
        for (int i = 1; i + 1 < argc; ++i) {
            if (!wcscmp(args[i], L"--index"))
                output = args[++i];
            else if (!wcscmp(args[i], L"--activate"))
                id = args[++i];
            else if (!wcscmp(args[i], L"--language")) // the launcher passes [ui] language for the error message
                tr::setLanguage(args[++i]);
        }
        LocalFree(args);
    }
    int code = 0;
    if (!output.empty()) {
        std::vector<store::App> apps;
        if (FAILED(store::enumerate(apps)) || !store::save(output, apps)) code = 2;
    } else if (!id.empty()) {
        auto result = store::activate(id);
        if (FAILED(result)) {
            wchar_t message[160];
            swprintf(message, 160,
                     tr::pick(L"Windows could not start the Store app.\nError code: 0x%08lX",
                              L"Windows не смогла запустить приложение Store.\nКод ошибки: 0x%08lX"),
                     (unsigned long)result);
            MessageBoxW(nullptr, message, L"NotNow Shell", MB_ICONERROR);
            code = 3;
        }
    } else
        code = 4;
    CoUninitialize();
    return code;
}
