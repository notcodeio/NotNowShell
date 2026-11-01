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
        // Without Explorer (logon shell) ActivateApplication starts the app at once but does not return (seen >100 s,
        // 01.11.2026): it runs on its own thread, and a call still blocked after ActivationWaitMs counts as started.
        constexpr DWORD ActivationWaitMs = 10000;
        struct Call {
            std::wstring id;
            HRESULT result = E_PENDING;
        } call{id};
        auto thread = CreateThread(nullptr, 0, [](void* value) -> DWORD {
            auto c = (Call*)value;
            auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            c->result = store::activate(c->id);
            if (SUCCEEDED(com)) CoUninitialize();
            return 0;
        }, &call, 0, nullptr);
        if (!thread) call.result = store::activate(id);
        else if (WaitForSingleObject(thread, ActivationWaitMs) == WAIT_TIMEOUT) ExitProcess(0); // the blocked call ends with us
        else CloseHandle(thread);
        auto result = call.result;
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
