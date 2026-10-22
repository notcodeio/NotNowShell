// Old ABI stand-in: the new core must reject it before invoking Start.
#include <windows.h>
extern "C" __declspec(dllexport) unsigned AbiVersion() {
    return 2;
}
extern "C" __declspec(dllexport) BOOL Start(const void*) {
    wchar_t path[32768]{};
    if (GetEnvironmentVariableW(L"SHELLARCHY_BAD_MODULE_CALLED", path, 32768)) {
        auto file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    return FALSE;
}
extern "C" __declspec(dllexport) void Stop() {}
