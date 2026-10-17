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
    CoUninitialize();
    return result;
}
