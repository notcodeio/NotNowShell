#pragma once
// Start NotNow Shell at sign-in through the per-user Run key (no administrator rights, no shell replacement). A Store (MSIX)
// copy uses its manifest StartupTask instead (Windows.ApplicationModel.StartupTask, declared by hand like in radios.hpp):
// the manifest ships it disabled, the choice of the user (wizard, config) switches it on.
// The registry key is a parameter so tests and `--autostart-key` can use a throw-away key.
#include "common.hpp"
#include "radios.hpp"
#include "store_package.hpp"
namespace autostart {
inline const wchar_t* taskId = L"NotNowShellStartup"; // packaging/msix/AppxManifest.xml
// Windows.ApplicationModel.StartupTaskState
enum TaskState { TaskUnknown = -1, TaskDisabled = 0, TaskDisabledByUser = 1, TaskEnabled = 2, TaskDisabledByPolicy = 3, TaskEnabledByPolicy = 4 };
// IStartupTaskStatics {EE5B60BD-A148-41A7-B26E-E8B88A1E62F8}: 6 GetForCurrentPackageAsync, 7 GetAsync(taskId).
// IStartupTask {F75C23C8-B5F2-4F6C-88DD-36CB1D599D17}: 6 RequestEnableAsync, 7 Disable, 8 get_State.
// enable: -1 only read, 0 Disable, 1 RequestEnable. Returns the state afterwards (TaskUnknown when WinRT refuses).
inline int taskCall(int enable) {
    using radios::slot, radios::await, radios::release;
    using Hs = radios::HSTR;
    auto& c = radios::combase();
    if (!c.ok()) return TaskUnknown;
    c.initialize(1);
    static const GUID iidStatics = {0xEE5B60BD, 0xA148, 0x41A7, {0xB2, 0x6E, 0xE8, 0xB8, 0x8A, 0x1E, 0x62, 0xF8}};
    Hs className = nullptr, id = nullptr;
    const wchar_t* classText = L"Windows.ApplicationModel.StartupTask";
    if (FAILED(c.create(classText, (UINT32)wcslen(classText), &className))) return TaskUnknown;
    void* statics = nullptr;
    HRESULT hr = c.factory(className, iidStatics, &statics);
    c.destroy(className);
    if (FAILED(hr) || !statics) return TaskUnknown;
    int state = TaskUnknown;
    if (SUCCEEDED(c.create(taskId, (UINT32)wcslen(taskId), &id))) {
        void* operation = nullptr;
        void* task = nullptr;
        if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, Hs, void**))slot(statics, 7))(statics, id, &operation)) &&
            await(operation, &task) && task) {
            if (enable == 0) ((HRESULT(STDMETHODCALLTYPE*)(void*))slot(task, 7))(task);
            if (enable == 1) {
                void* request = nullptr;
                void* ignored = nullptr; // IAsyncOperation<StartupTaskState>: only waited for, the state is read below
                if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(task, 6))(task, &request))) await(request, &ignored, 8000);
                release(request);
            }
            int value = TaskUnknown;
            if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, int*))slot(task, 8))(task, &value))) state = value;
        }
        release(task);
        release(operation);
        c.destroy(id);
    }
    release(statics);
    return state;
}
inline int taskState() { return taskCall(-1); }
inline bool taskOn(int state) { return state == TaskEnabled || state == TaskEnabledByPolicy; }
inline const wchar_t* defaultKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline const wchar_t* valueName = L"NotNow";
// "C:\path\NotNow.exe" --user-config --config "C:\custom.ini" (the options of the current launch that matter at sign-in).
inline std::wstring command(const std::wstring& executable, bool userConfig, const std::wstring& configOverride) {
    std::wstring text = L"\"" + executable + L"\"";
    if (userConfig) text += L" --user-config";
    if (!configOverride.empty()) text += L" --config \"" + configOverride + L"\"";
    return text;
}
inline bool enabled(const std::wstring& key = defaultKey) {
    if (storepkg::packaged() && key == defaultKey) return taskOn(taskState());
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &handle) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = 0;
    bool present = RegQueryValueExW(handle, valueName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(handle);
    return present;
}
// Writes (enable) or deletes the Run value; returns false when the registry refuses.
inline bool apply(bool enable, const std::wstring& commandLine, const std::wstring& key = defaultKey) {
    if (storepkg::packaged() && key == defaultKey) { // a Store copy starts through its StartupTask (store_package.hpp)
        int state = taskCall(enable ? 1 : 0);
        return enable ? taskOn(state) : state != TaskUnknown && !taskOn(state);
    }
    HKEY handle = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS status = enable ? RegSetValueExW(handle, valueName, 0, REG_SZ, (const BYTE*)commandLine.c_str(),
                                             (DWORD)((commandLine.size() + 1) * sizeof(wchar_t)))
                            : RegDeleteValueW(handle, valueName);
    RegCloseKey(handle);
    return status == ERROR_SUCCESS || (!enable && status == ERROR_FILE_NOT_FOUND);
}
// Self-repair: the Run value exists and points at another copy of NotNow.exe (the folder was moved, the app was
// reinstalled elsewhere) -> only the path is rewritten, the options after it stay. A value that is missing or points at
// something that is not NotNow.exe is left alone. True when the value was changed.
inline bool refresh(const std::wstring& executable, const std::wstring& key = defaultKey) {
    if (storepkg::packaged() && key == defaultKey) return false; // nothing to repoint: the Store copy has no Run value
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &handle) != ERROR_SUCCESS) return false;
    wchar_t buffer[2048];
    DWORD type = 0, size = sizeof(buffer) - sizeof(wchar_t);
    bool changed = false;
    if (RegQueryValueExW(handle, valueName, nullptr, &type, (BYTE*)buffer, &size) == ERROR_SUCCESS && type == REG_SZ) {
        buffer[size / sizeof(wchar_t)] = 0;
        std::wstring value = buffer, path, rest;
        if (!value.empty() && value[0] == L'"') {
            auto close = value.find(L'"', 1);
            if (close != std::wstring::npos) path = value.substr(1, close - 1), rest = value.substr(close + 1);
        } else {
            auto space = value.find(L' ');
            path = value.substr(0, space);
            if (space != std::wstring::npos) rest = value.substr(space);
        }
        auto slash = path.find_last_of(L"\\/");
        auto name = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        if (!_wcsicmp(name.c_str(), L"NotNow.exe") && _wcsicmp(path.c_str(), executable.c_str())) {
            std::wstring fixed = L"\"" + executable + L"\"" + rest;
            changed = RegSetValueExW(handle, valueName, 0, REG_SZ, (const BYTE*)fixed.c_str(),
                                     (DWORD)((fixed.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        }
    }
    RegCloseKey(handle);
    return changed;
}
} // namespace autostart
