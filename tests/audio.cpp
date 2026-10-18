#include "../src/audio.hpp"
#include <iostream>
#include <cmath>
int main() {
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        std::cerr << "COM initialization failed\n";
        return 1;
    }
    int result = 0;
    {
        audio::Endpoint endpoint;
        float level = 0;
        BOOL muted = FALSE;
        if (!endpoint.read(level, muted))
            std::cout << "SKIP hardware audio read: no accessible default endpoint, HRESULT=" << std::hex
                      << (unsigned long)endpoint.lastError << "\n";
        else if (level < 0.f || level > 1.f || (muted != FALSE && muted != TRUE) || endpoint.name.empty()) {
            std::cerr << "Invalid endpoint state\n";
            result = 1;
        } else {
            float next = 0;
            BOOL nextMuted = FALSE;
            if (!endpoint.read(next, nextMuted) || next < 0.f || next > 1.f) {
                std::cerr << "Repeated endpoint read failed\n";
                result = 1;
            } else if (!endpoint.setLevel(next) || !endpoint.setMute(nextMuted)) {
                std::cerr << "Idempotent endpoint write failed\n";
                result = 1;
            } else {
                float verified = 0;
                BOOL verifiedMute = FALSE;
                if (!endpoint.read(verified, verifiedMute) || fabsf(verified - next) > .001f ||
                    verifiedMute != nextMuted) {
                    std::cerr << "Endpoint state changed during idempotent check\n";
                    result = 1;
                } else
                    std::cout << "PASS real default endpoint read and idempotent volume/mute writes (same values, no "
                                 "audible change)\n";
            }
        }
    }
    if (result == 0) {
        audio::Sessions sessions;
        std::vector<audio::AppVolume> apps;
        if (!sessions.snapshot(apps))
            std::cout << "SKIP session enumeration: no accessible default endpoint, HRESULT=" << std::hex
                      << (unsigned long)sessions.lastError << std::dec << "\n";
        else {
            bool valid = true;
            for (auto& app : apps) {
                valid &= !app.key.empty() && app.level >= 0.f && app.level <= 1.f && app.peak >= 0.f && app.peak <= 1.001f;
                valid &= app.system || (!app.name.empty() && !app.imagePath.empty());
                for (auto& other : apps) valid &= &other == &app || other.key != app.key;
                // Re-applying the level that was just read changes nothing audible.
                valid &= sessions.apply(app.key, app.level, -1);
            }
            if (!valid) {
                std::cerr << "Invalid session snapshot\n";
                result = 1;
            } else {
                std::cout << "PASS " << apps.size() << " audio programs listed with unique keys and valid levels\n";
                if (!sessions.apply(L"no such program", .5f, -1))
                    std::cout << "PASS applying to an unknown program reports failure\n";
                else {
                    std::cerr << "Unknown program was reported as changed\n";
                    result = 1;
                }
            }
        }
    }
    {
        // Read-only: the device list never switches the user's default output here.
        auto devices = audio::outputs();
        if (devices.empty())
            std::cout << "SKIP output device list: no active playback device\n";
        else {
            int current = 0;
            bool named = true;
            for (auto& device : devices) {
                current += device.current ? 1 : 0;
                named &= !device.id.empty() && !device.name.empty();
            }
            if (current != 1 || !named) {
                std::cerr << "Output device list: " << current << " current devices, names complete=" << named << "\n";
                result = 1;
            } else
                std::cout << "PASS " << devices.size() << " output devices listed, exactly one is the default\n";
        }
    }
    CoUninitialize();
    return result;
}
