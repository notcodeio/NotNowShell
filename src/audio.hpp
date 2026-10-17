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
struct Endpoint {
    IMMDeviceEnumerator* enumerator = nullptr;
    IAudioEndpointVolume* volume = nullptr;
    std::wstring id, name;
    HRESULT lastError = S_OK;
    Endpoint() = default;
    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;
    ~Endpoint() { close(); }
    void close() {
        if (volume) volume->Release();
        if (enumerator) enumerator->Release();
        volume = nullptr;
        enumerator = nullptr;
        id.clear();
        name.clear();
    }
    bool connect() {
        if (!enumerator) {
            lastError = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                         __uuidof(IMMDeviceEnumerator), (void**)&enumerator);
            if (FAILED(lastError)) return false;
        }
        IMMDevice* device = nullptr;
        lastError = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
        if (FAILED(lastError)) {
            if (volume) volume->Release();
            volume = nullptr;
            id.clear();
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
            if (volume) volume->Release();
            volume = nullptr;
            id = next;
            name = L"Устройство вывода";
            lastError =
                device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, (void**)&volume);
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
    static std::wstring fileDescription(const std::wstring& path) {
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
        swprintf(query, 64, L"\\StringFileInfo\\%04x%04x\\FileDescription", translation->language, translation->codepage);
        wchar_t* text = nullptr;
        if (!VerQueryValueW(data.data(), query, (void**)&text, &length) || !text) return {};
        return text;
    }
    std::wstring nameFor(const Session& s) {
        for (auto& entry : names)
            if (entry.first == s.key) return entry.second;
        std::wstring name;
        if (!s.system && !mixer::resourceReference(s.displayName)) name = s.displayName;
        if (name.empty() && !s.system) name = fileDescription(s.path);
        if (name.empty() && !s.system) name = mixer::nameFromPath(s.path);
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
} // namespace audio
