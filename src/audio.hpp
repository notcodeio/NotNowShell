#pragma once
#include "common.hpp"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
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
} // namespace audio
