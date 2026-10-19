#pragma once
// Radios of this PC without any SDK projection: Bluetooth through Windows.Devices.Radios (the WinRT interfaces are declared by
// hand, combase.dll is loaded at run time) and the system "airplane mode" through the radio management COM server.
// Every call can fail on machines without the feature; callers show the tile as unavailable then. Not thread safe: use from
// one worker thread that called CoInitializeEx(multithreaded).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <unknwn.h>
#include <climits>
#include <cwchar>
#include <string>
#include <type_traits>
#include <vector>
namespace radios {
using HSTR = void*; // HSTRING
enum Kind { Other = 0, Wifi = 1, MobileBroadband = 2, Bluetooth = 3, FM = 4 };
enum State { Unknown = 0, On = 1, Off = 2, Disabled = 3 };
struct Combase {
    HMODULE dll = nullptr;
    HRESULT(WINAPI* initialize)(int) = nullptr;
    HRESULT(WINAPI* factory)(HSTR, REFIID, void**) = nullptr;
    HRESULT(WINAPI* create)(const wchar_t*, UINT32, HSTR*) = nullptr;
    HRESULT(WINAPI* destroy)(HSTR) = nullptr;
    const wchar_t*(WINAPI* buffer)(HSTR, UINT32*) = nullptr;
    bool ok() const { return initialize && factory && create && destroy && buffer; }
};
inline Combase& combase() {
    static Combase value = [] {
        Combase c;
        c.dll = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!c.dll) return c;
        auto get = [&](auto& slot, const char* name) { slot = (std::remove_reference_t<decltype(slot)>)GetProcAddress(c.dll, name); };
        get(c.initialize, "RoInitialize");
        get(c.factory, "RoGetActivationFactory");
        get(c.create, "WindowsCreateString");
        get(c.destroy, "WindowsDeleteString");
        get(c.buffer, "WindowsGetStringRawBuffer");
        return c;
    }();
    return value;
}
inline void* slot(void* object, int index) {
    return (*(void***)object)[index];
}
inline void release(void* object) {
    if (object) ((ULONG(STDMETHODCALLTYPE*)(void*))slot(object, 2))(object);
}
// IAsyncOperation<T>: wait for completion (IAsyncInfo.Status) and read GetResults, which sits at vtable slot 8.
inline bool await(void* operation, void** result, DWORD timeoutMs = 4000) {
    if (!operation) return false;
    static const GUID iidAsyncInfo = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    void* info = nullptr;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(operation, 0))(operation, iidAsyncInfo, &info)) || !info) return false;
    int status = 0;
    ULONGLONG started = GetTickCount64();
    // IAsyncInfo: 6 get_Id, 7 get_Status
    while (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, int*))slot(info, 7))(info, &status)) && status == 0 && GetTickCount64() - started < timeoutMs)
        Sleep(10);
    release(info);
    if (status != 1) return false;
    return SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(operation, 8))(operation, result));
}
struct Radio {
    int kind = Other, state = Unknown;
    void* object = nullptr; // IRadio, released by release(list)
    std::wstring name;
};
inline void release(std::vector<Radio>& list) {
    for (auto& r : list) release(r.object);
    list.clear();
}
// IRadioStatics {5FB6A12E-67CB-46AE-AAE9-65919F86EFF4}: 6 GetRadiosAsync, 7 GetDeviceSelector, 8 FromIdAsync, 9 RequestAccessAsync.
// IRadio {252118DF-B33E-416A-875F-1CF38AE2D83E}: 6 SetStateAsync, 7 add_StateChanged, 8 remove_StateChanged, 9 get_State,
// 10 get_Name, 11 get_Kind. IVectorView: 6 GetAt, 7 get_Size.
inline bool list(std::vector<Radio>& out, void** statics = nullptr) {
    auto& c = combase();
    if (!c.ok()) return false;
    c.initialize(1); // RO_INIT_MULTITHREADED; S_FALSE or RPC_E_CHANGED_MODE are fine
    static const GUID iidStatics = {0x5FB6A12E, 0x67CB, 0x46AE, {0xAA, 0xE9, 0x65, 0x91, 0x9F, 0x86, 0xEF, 0xF4}};
    HSTR name = nullptr;
    const wchar_t* className = L"Windows.Devices.Radios.Radio";
    if (FAILED(c.create(className, (UINT32)wcslen(className), &name))) return false;
    void* factory = nullptr;
    HRESULT hr = c.factory(name, iidStatics, &factory);
    c.destroy(name);
    if (FAILED(hr) || !factory) return false;
    void* operation = nullptr;
    void* view = nullptr;
    bool ok = SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(factory, 6))(factory, &operation)) && await(operation, &view);
    release(operation);
    if (ok && view) {
        UINT32 count = 0;
        ((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*))slot(view, 7))(view, &count);
        for (UINT32 i = 0; i < count && i < 16; ++i) {
            void* radio = nullptr;
            if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, void**))slot(view, 6))(view, i, &radio)) || !radio) continue;
            Radio r;
            r.object = radio;
            ((HRESULT(STDMETHODCALLTYPE*)(void*, int*))slot(radio, 9))(radio, &r.state);
            ((HRESULT(STDMETHODCALLTYPE*)(void*, int*))slot(radio, 11))(radio, &r.kind);
            HSTR text = nullptr;
            if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, HSTR*))slot(radio, 10))(radio, &text)) && text) {
                UINT32 length = 0;
                auto characters = c.buffer(text, &length);
                if (characters) r.name.assign(characters, length);
                c.destroy(text);
            }
            // A wrong vtable layout would show up here as nonsense: refuse such an entry.
            if (r.kind < 0 || r.kind > 4 || r.state < 0 || r.state > 3) {
                release(radio);
                continue;
            }
            out.push_back(std::move(r));
        }
        release(view);
    }
    if (statics) *statics = factory;
    else release(factory);
    return ok;
}
// Switches one radio; asks for access first (RequestAccessAsync, slot 9 of IRadioStatics). False when refused.
inline bool setState(const Radio& radio, bool on) {
    auto& c = combase();
    if (!c.ok() || !radio.object) return false;
    static const GUID iidStatics = {0x5FB6A12E, 0x67CB, 0x46AE, {0xAA, 0xE9, 0x65, 0x91, 0x9F, 0x86, 0xEF, 0xF4}};
    HSTR name = nullptr;
    const wchar_t* className = L"Windows.Devices.Radios.Radio";
    if (FAILED(c.create(className, (UINT32)wcslen(className), &name))) return false;
    void* factory = nullptr;
    HRESULT hr = c.factory(name, iidStatics, &factory);
    c.destroy(name);
    if (FAILED(hr) || !factory) return false;
    void* access = nullptr;
    void* granted = nullptr;
    bool ok = SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(factory, 9))(factory, &access)) && await(access, &granted);
    release(access);
    release(factory);
    if (!ok || (INT_PTR)granted != 1) return false; // RadioAccessStatus::Allowed
    void* change = nullptr;
    void* status = nullptr;
    ok = SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, int, void**))slot(radio.object, 6))(radio.object, on ? On : Off, &change)) &&
         await(change, &status);
    release(change);
    return ok && (INT_PTR)status == 1;
}
// ---- System airplane mode --------------------------------------------------------------------------------------------------
// CLSID_RadioManagementAPI {581333F6-28DB-41BE-BC7A-FF201F12F3F6}, IRadioManager {DB3AFBFB-08E6-46C6-AA70-BF9A34C30AB7}:
// 3 IsRMSupported, 4 GetUIRadioInstances, 5 GetSystemRadioState, 6 SetSystemRadioState. The state is 1 while radios are on.
struct Airplane {
    void* manager = nullptr;
    ~Airplane() { release(manager); }
    bool open() {
        if (manager) return true;
        static const GUID clsid = {0x581333F6, 0x28DB, 0x41BE, {0xBC, 0x7A, 0xFF, 0x20, 0x1F, 0x12, 0xF3, 0xF6}};
        static const GUID iid = {0xDB3AFBFB, 0x08E6, 0x46C6, {0xAA, 0x70, 0xBF, 0x9A, 0x34, 0xC3, 0x0A, 0xB7}};
        return SUCCEEDED(CoCreateInstance(clsid, nullptr, CLSCTX_ALL, iid, &manager)) && manager;
    }
    // True and `radiosOn` when the state could be read.
    bool read(bool& radiosOn) {
        if (!open()) return false;
        DWORD supported = 0;
        ((HRESULT(STDMETHODCALLTYPE*)(void*, DWORD*))slot(manager, 3))(manager, &supported);
        int state = 0, adjusted = 0, consent = 0;
        if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, int*, int*, int*))slot(manager, 5))(manager, &state, &adjusted, &consent))) return false;
        radiosOn = state != 0;
        return true;
    }
    bool set(bool radiosOn) {
        if (!open()) return false;
        return SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, int))slot(manager, 6))(manager, radiosOn ? 1 : 0));
    }
};
} // namespace radios
