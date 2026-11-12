#pragma once
#include "common.hpp"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <winver.h>
#include <utility>
#include <functiondiscoverykeys_devpkey.h>
#include "mixer_model.hpp"
// The bundled MinGW headers only forward-declare IAudioMeterInformation; this is the Windows SDK layout
// (IID C02216F6-8C67-4B5B-9D00-D008E73E0064), enough for the session peak meter.
struct IAudioMeter : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 count, float* peaks) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* mask) = 0;
};
inline const GUID iidAudioMeter = {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};
namespace audio {
// Tells the owner that the volume, the mute state or the default output device changed (the audio service calls from its own
// threads, so it only raises a flag). Lets a module read the volume once per change instead of asking the service every second.
class ChangeFlag final : public IAudioEndpointVolumeCallback, public IMMNotificationClient {
  public:
    std::atomic<bool> dirty{true};
    HANDLE wake = nullptr; // optional: an event set with the flag, so a worker can sleep until something changes (not owned)
    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (iid == IID_IUnknown || iid == __uuidof(IAudioEndpointVolumeCallback)) *out = static_cast<IAudioEndpointVolumeCallback*>(this);
        else if (iid == __uuidof(IMMNotificationClient)) *out = static_cast<IMMNotificationClient*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        auto left = --refs_;
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override { return mark(); }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return mark(); }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return mark(); } // a microphone plugged in joins the device list
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return mark(); }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return mark(); }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

  private:
    std::atomic<ULONG> refs_{1};
    HRESULT mark() {
        dirty = true;
        if (wake) SetEvent(wake);
        return S_OK;
    }
};
// The default device of one direction: playback (eRender, the default) or recording (eCapture, the microphone).
struct Endpoint {
    IMMDeviceEnumerator* enumerator = nullptr;
    IAudioEndpointVolume* volume = nullptr;
    IAudioMeter* meter = nullptr;  // only with `metered`: the device's input/output peak
    ChangeFlag* watcher = nullptr; // optional: set before the first connect(); it is released with the endpoint
    EDataFlow flow = eRender;      // set before the first connect()
    bool metered = false;          // set before the first connect()
    std::wstring id, name;
    HRESULT lastError = S_OK;
    Endpoint() = default;
    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;
    ~Endpoint() { close(); }
    void close() {
        if (volume && watcher) volume->UnregisterControlChangeNotify(watcher);
        if (enumerator && watcher) enumerator->UnregisterEndpointNotificationCallback(watcher);
        if (volume) volume->Release();
        if (meter) meter->Release();
        if (enumerator) enumerator->Release();
        if (watcher) watcher->Release();
        watcher = nullptr;
        volume = nullptr;
        meter = nullptr;
        enumerator = nullptr;
        id.clear();
        name.clear();
    }
    // Drops the device (not the enumerator or the watcher): the next call reads the default device again.
    void forget() {
        if (volume && watcher) volume->UnregisterControlChangeNotify(watcher);
        if (volume) volume->Release();
        if (meter) meter->Release();
        volume = nullptr;
        meter = nullptr;
        id.clear();
    }
    const wchar_t* fallbackName() const {
        return flow == eCapture ? tr::pick(L"Microphone", L"Микрофон") : tr::pick(L"Output device", L"Устройство вывода");
    }
    bool connect() {
        if (!enumerator) {
            lastError = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                         __uuidof(IMMDeviceEnumerator), (void**)&enumerator);
            if (FAILED(lastError)) return false;
            if (watcher) enumerator->RegisterEndpointNotificationCallback(watcher);
        }
        IMMDevice* device = nullptr;
        lastError = enumerator->GetDefaultAudioEndpoint(flow, eMultimedia, &device);
        if (FAILED(lastError)) {
            forget();
            return false;
        }
        wchar_t* key = nullptr;
        lastError = device->GetId(&key);
        if (FAILED(lastError)) {
            device->Release();
            return false;
        }
        std::wstring next = key;
        CoTaskMemFree(key);
        if (next != id || !volume) {
            forget();
            id = next;
            name = fallbackName();
            lastError =
                device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, (void**)&volume);
            if (volume && watcher) volume->RegisterControlChangeNotify(watcher);
            if (metered) device->Activate(iidAudioMeter, CLSCTX_INPROC_SERVER, nullptr, (void**)&meter);
            IPropertyStore* properties = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
                PROPVARIANT text;
                PropVariantInit(&text);
                if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &text)) && text.vt == VT_LPWSTR &&
                    text.pwszVal)
                    name = text.pwszVal;
                PropVariantClear(&text);
                properties->Release();
            }
        }
        device->Release();
        return volume != nullptr;
    }
    bool read(float& level, BOOL& muted) {
        if (!connect()) return false;
        lastError = volume->GetMasterVolumeLevelScalar(&level);
        if (FAILED(lastError)) return false;
        lastError = volume->GetMute(&muted);
        return SUCCEEDED(lastError);
    }
    bool setLevel(float level) {
        if (!connect()) return false;
        lastError = volume->SetMasterVolumeLevelScalar(std::clamp(level, 0.f, 1.f), nullptr);
        return SUCCEEDED(lastError);
    }
    bool setMute(BOOL mute) {
        if (!connect()) return false;
        lastError = volume->SetMute(mute, nullptr);
        return SUCCEEDED(lastError);
    }
    // The device's current peak (0..1) without reconnecting (a microphone may stay at 0 while no program records).
    bool peak(float& value) {
        value = 0;
        return meter && SUCCEEDED(meter->GetPeakValue(&value));
    }
};
// One slider of the mixer: every audio session of one program on the default output device.
struct AppVolume {
    std::wstring key, name, imagePath;
    float level = 0, peak = 0;
    bool muted = false, system = false;
};
// Per-application volume through Core Audio sessions. Needs COM initialised on the calling thread.
class Sessions {
  public:
    HRESULT lastError = S_OK;
    Sessions() = default;
    Sessions(const Sessions&) = delete;
    Sessions& operator=(const Sessions&) = delete;
    ~Sessions() {
        if (enumerator) enumerator->Release();
    }
    // Programs with an open stream, system sounds first, then by name. False when the device is unavailable.
    bool snapshot(std::vector<AppVolume>& out) {
        out.clear();
        std::vector<mixer::Merge> merged;
        bool ok = each([&](Session& s) {
            size_t at = 0;
            while (at < out.size() && out[at].key != s.key) ++at;
            if (at == out.size()) {
                AppVolume item;
                item.key = s.key;
                item.system = s.system;
                item.imagePath = s.path;
                item.name = nameFor(s);
                out.push_back(item);
                merged.emplace_back();
            }
            float level = 0, peak = 0;
            BOOL muted = FALSE;
            s.volume->GetMasterVolume(&level);
            s.volume->GetMute(&muted);
            if (s.meter) s.meter->GetPeakValue(&peak);
            merged[at].add(level, peak, muted != FALSE);
        });
        for (size_t i = 0; i < out.size(); ++i) {
            out[i].level = merged[i].level;
            out[i].peak = merged[i].peak;
            out[i].muted = merged[i].muted;
        }
        std::stable_sort(out.begin(), out.end(), [](const AppVolume& a, const AppVolume& b) {
            if (a.system != b.system) return a.system;
            return mixer::lower(a.name) < mixer::lower(b.name);
        });
        return ok;
    }
    // Sets the level (0..1) and/or the mute state (0/1) of every session of `key`; negative values are skipped.
    bool apply(const std::wstring& key, float level, int mute) {
        bool found = false;
        bool ok = each([&](Session& s) {
            if (s.key != key) return;
            found = true;
            if (level >= 0.f) s.volume->SetMasterVolume(std::clamp(level, 0.f, 1.f), nullptr);
            if (mute >= 0) s.volume->SetMute(mute ? TRUE : FALSE, nullptr);
        });
        return ok && found;
    }

  private:
    struct Session {
        std::wstring key, path, displayName;
        bool system = false;
        ISimpleAudioVolume* volume = nullptr;
        IAudioMeter* meter = nullptr;
    };
    IMMDeviceEnumerator* enumerator = nullptr;
    std::vector<std::pair<std::wstring, std::wstring>> names; // key -> friendly name

    static std::wstring imagePathOf(DWORD pid) {
        std::wstring result;
        if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t buffer[32768];
            DWORD size = 32768;
            if (QueryFullProcessImageNameW(process, 0, buffer, &size)) result.assign(buffer, size);
            CloseHandle(process);
        }
        return result;
    }
    static std::wstring fileDescription(const std::wstring& path, const wchar_t* field = L"FileDescription") {
        DWORD handle = 0, size = GetFileVersionInfoSizeW(path.c_str(), &handle);
        if (!size) return {};
        std::vector<BYTE> data(size);
        if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
        struct Translation {
            WORD language, codepage;
        }* translation = nullptr;
        UINT length = 0;
        if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&translation, &length) ||
            length < sizeof(Translation))
            return {};
        wchar_t query[64];
        swprintf(query, 64, L"\\StringFileInfo\\%04x%04x\\%ls", translation->language, translation->codepage, field);
        wchar_t* text = nullptr;
        if (!VerQueryValueW(data.data(), query, (void**)&text, &length) || !text) return {};
        return text;
    }
    std::wstring nameFor(const Session& s) {
        for (auto& entry : names)
            if (entry.first == s.key) return entry.second;
        std::wstring name;
        if (!s.system)
            name = mixer::chooseName(s.displayName, fileDescription(s.path), fileDescription(s.path, L"ProductName"), s.path);
        names.emplace_back(s.key, name); // system sounds get their localised caption from the UI
        return name;
    }
    template <class F> bool each(F visit) {
        if (!enumerator) {
            lastError = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                         __uuidof(IMMDeviceEnumerator), (void**)&enumerator);
            if (FAILED(lastError)) return false;
        }
        IMMDevice* device = nullptr;
        lastError = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
        if (FAILED(lastError)) return false;
        IAudioSessionManager2* manager = nullptr;
        lastError = device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr, (void**)&manager);
        device->Release();
        if (FAILED(lastError)) return false;
        IAudioSessionEnumerator* list = nullptr;
        lastError = manager->GetSessionEnumerator(&list);
        int count = 0;
        if (SUCCEEDED(lastError)) lastError = list->GetCount(&count);
        for (int i = 0; SUCCEEDED(lastError) && i < count; ++i) {
            IAudioSessionControl* control = nullptr;
            if (FAILED(list->GetSession(i, &control))) continue;
            IAudioSessionControl2* control2 = nullptr;
            AudioSessionState state = AudioSessionStateExpired;
            Session s;
            if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&control2)) &&
                SUCCEEDED(control->GetState(&state)) && state != AudioSessionStateExpired &&
                SUCCEEDED(control->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&s.volume))) {
                s.system = control2->IsSystemSoundsSession() == S_OK;
                DWORD pid = 0;
                control2->GetProcessId(&pid);
                if (!s.system) s.path = imagePathOf(pid);
                s.key = mixer::groupKey(s.path, s.system);
                if (!s.system && s.path.empty()) s.key.clear(); // its process is gone
                if (!s.key.empty()) {
                    LPWSTR text = nullptr;
                    if (SUCCEEDED(control->GetDisplayName(&text)) && text) s.displayName = text;
                    CoTaskMemFree(text);
                    control->QueryInterface(iidAudioMeter, (void**)&s.meter);
                    visit(s);
                }
            }
            if (s.meter) s.meter->Release();
            if (s.volume) s.volume->Release();
            if (control2) control2->Release();
            control->Release();
        }
        bool ok = SUCCEEDED(lastError);
        if (list) list->Release();
        manager->Release();
        return ok;
    }
};
// ---- Output devices ---------------------------------------------------------------------------------------------------
struct Device {
    std::wstring id, name;
    bool current = false;
};
// The default device of `flow` ("" when there is none).
inline std::wstring defaultDevice(IMMDeviceEnumerator* enumerator, EDataFlow flow) {
    std::wstring result;
    IMMDevice* device = nullptr;
    if (enumerator && SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eMultimedia, &device))) {
        wchar_t* key = nullptr;
        if (SUCCEEDED(device->GetId(&key))) {
            result = key;
            CoTaskMemFree(key);
        }
        device->Release();
    }
    return result;
}
// Active devices of `flow` with their friendly names; `current` marks the default multimedia device.
inline std::vector<Device> devices(EDataFlow flow) {
    std::vector<Device> result;
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator),
                                (void**)&enumerator)))
        return result;
    std::wstring current = defaultDevice(enumerator, flow);
    IMMDeviceCollection* collection = nullptr;
    UINT count = 0;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)) && SUCCEEDED(collection->GetCount(&count)))
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(collection->Item(i, &device))) continue;
            Device entry;
            wchar_t* key = nullptr;
            if (SUCCEEDED(device->GetId(&key))) {
                entry.id = key;
                CoTaskMemFree(key);
            }
            IPropertyStore* properties = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
                PROPVARIANT text;
                PropVariantInit(&text);
                if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &text)) && text.vt == VT_LPWSTR && text.pwszVal)
                    entry.name = text.pwszVal;
                PropVariantClear(&text);
                properties->Release();
            }
            device->Release();
            if (entry.id.empty()) continue;
            if (entry.name.empty())
                entry.name = flow == eCapture ? tr::pick(L"Microphone", L"Микрофон") : tr::pick(L"Output device", L"Устройство вывода");
            entry.current = entry.id == current;
            result.push_back(entry);
        }
    if (collection) collection->Release();
    enumerator->Release();
    return result;
}
inline std::vector<Device> outputs() { return devices(eRender); }
inline std::vector<Device> inputs() { return devices(eCapture); }
// Windows has no public call to change the default device; its own sound flyout and settings use the PolicyConfig
// client (CLSID 870AF99C-171D-4F9E-AF0D-E63DF40C2BC9, IID F8679F50-850A-41CF-9C72-430F290290C8, Windows 7 and later).
// Only SetDefaultEndpoint is called; the slots before it keep the vtable layout.
struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
inline const GUID clsidPolicyConfig = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};
inline const GUID iidPolicyConfig = {0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}};
// Makes `id` (a playback or a recording device) the default for every role (console, multimedia, communications), like
// Windows' own switch.
inline bool setDefaultDevice(const std::wstring& id) {
    IPolicyConfig* policy = nullptr;
    if (id.empty() || FAILED(CoCreateInstance(clsidPolicyConfig, nullptr, CLSCTX_ALL, iidPolicyConfig, (void**)&policy)) || !policy)
        return false;
    bool ok = true;
    for (auto role : {eConsole, eMultimedia, eCommunications}) ok = SUCCEEDED(policy->SetDefaultEndpoint(id.c_str(), role)) && ok;
    policy->Release();
    return ok;
}
inline bool setDefaultOutput(const std::wstring& id) { return setDefaultDevice(id); }
// The same for a recording device. The interface is undocumented and may refuse (a future Windows, a policy, a device that
// just went away), so success is only reported when Windows names `id` as the default input afterwards; a false answer
// means the default did not change and the caller says so and offers Windows' own sound settings.
inline bool setDefaultInput(const std::wstring& id) {
    if (!setDefaultDevice(id)) return false;
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator),
                                (void**)&enumerator)))
        return false;
    bool done = defaultDevice(enumerator, eCapture) == id;
    enumerator->Release();
    return done;
}
} // namespace audio
