#include "../src/audio.hpp"
#include "../src/mic_worker.hpp"
#include <iostream>
#include <cmath>
static int failures = 0, passes = 0;
static void check(bool ok, const char* what) {
    if (ok) ++passes;
    else {
        ++failures;
        std::cerr << "FAIL " << what << "\n";
    }
}
// The microphone model: no hardware, no COM.
static void micModelTests() {
    check(mic::takeReading(4, 4, false) && !mic::takeReading(3, 4, false) && !mic::takeReading(4, 4, true),
          "a reading is shown only when it follows the latest request and the slider is not held");
    check(mic::toggled(true, false) == 1 && mic::toggled(true, true) == 0 && mic::toggled(false, false) == -1 && mic::toggled(false, true) == -1,
          "the hotkey mutes, unmutes, and does nothing without a microphone");
    check(mic::hintFor(true, true) == mic::Hint::Muted && mic::hintFor(true, false) == mic::Hint::Unmuted &&
              mic::hintFor(false, true) == mic::Hint::NoDevice,
          "the on-screen hint follows the new state");
    check(mic::trayIconShown(true, true, true) && !mic::trayIconShown(true, true, false) && !mic::trayIconShown(true, false, true) &&
              !mic::trayIconShown(false, true, true),
          "the panel icon shows only for an existing muted microphone, and only when enabled");
    {
        float shown = 0;
        shown = mic::meterStep(shown, 1.f, .016f);
        bool rises = shown > .4f;
        float before = shown = 1.f;
        shown = mic::meterStep(shown, 0.f, .016f);
        check(rises && shown < before && shown > .8f, "the level meter rises fast and falls slowly");
        check(mic::meterStep(.5f, .5f, .016f) == .5f && mic::meterStep(0, 7.f, 10.f) == 1.f && mic::meterStep(.3f, -1.f, 10.f) == 0.f,
              "the level meter settles and stays in range");
        check(mic::meterStep(.4f, 1.f, -1.f) == .4f, "a negative frame time does not move the meter");
    }
    std::vector<mic::Entry> list{{L"a", L"USB", false}, {L"b", L"Headset", true}, {L"c", L"Line", false}};
    check(mic::currentIndex(list) == 1 && mic::currentIndex({}) == -1 && mic::currentIndex({{L"x", L"X", false}}) == -1,
          "the current microphone is found in the list");
    check(mic::menuWanted(list) && !mic::menuWanted({{L"x", L"X", true}}) && !mic::menuWanted({}), "the device list opens only with a choice");
    check(mic::switchTarget(list, 0) == L"a" && mic::switchTarget(list, 1).empty() && mic::switchTarget(list, 3).empty() &&
              mic::switchTarget(list, -1).empty(),
          "picking the current device or a missing item switches nothing");
    check(mic::afterSwitch(true) == mic::Switch::Idle && mic::afterSwitch(false) == mic::Switch::Failed, "a failed switch is kept for the notice");
    check(mic::sectionHeight(true) - mic::sectionHeight(false) == mic::Notice && mic::sectionHeight(false) % 4 == 0 && mic::sectionHeight(true) % 4 == 0,
          "the notice adds its own band and the section keeps the 4 dp grid");
    {
        auto f = mic::Fake::make(2, false);
        check(f.list.size() == 2 && f.present() && f.name() == L"Microphone (USB Audio)", "two test microphones, the first is current");
        check(f.select(L"fake-mic-1") && f.name() == L"Headset Microphone (Bluetooth)" && mic::currentIndex(f.list) == 1, "a test switch moves the default");
        check(!f.select(L"missing") && mic::currentIndex(f.list) == 1, "switching to a missing device fails and changes nothing");
        f.muted = true;
        check(f.peak(1.0) == 0.f, "a muted test microphone shows no level");
        auto failing = mic::Fake::make(3, true);
        check(!failing.select(L"fake-mic-2") && mic::currentIndex(failing.list) == 0, "a refused switch keeps the old device");
        auto none = mic::Fake::make(0, false);
        check(!none.present() && none.name().empty() && none.peak(1.0) == 0.f, "no test microphone: nothing is present");
        check(mic::Fake::make(9, false).list.size() == 4 && mic::Fake::make(-2, false).list.empty(), "the test device count is clamped");
    }
}
// The worker with test microphones (NOTNOW_FAKE_MIC): requests, readings and a refused switch, without touching Windows' sound.
static HWND sink;
static bool waitEvent(LPARAM want, DWORD ms, unsigned* applied = nullptr) {
    auto until = GetTickCount64() + ms;
    MSG message;
    while (GetTickCount64() < until) {
        while (PeekMessageW(&message, sink, 0, 0, PM_REMOVE))
            if (message.message == WM_APP + 1 && message.lParam == want) {
                if (applied) *applied = (unsigned)message.wParam;
                return true;
            }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_POSTMESSAGE);
    }
    return false;
}
static void micWorkerTests() {
    sink = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    SetEnvironmentVariableW(L"NOTNOW_FAKE_MIC", L"2");
    SetEnvironmentVariableW(L"NOTNOW_FAKE_MIC_FAIL", nullptr);
    {
        mic::Worker worker;
        check(worker.start(sink, WM_APP + 1, true, true), "the microphone worker starts");
        check(waitEvent(mic::Reading, 2000), "the first reading arrives");
        auto state = worker.read();
        check(state.known && state.devices.size() == 2 && state.name == L"Microphone (USB Audio)", "the reading names the test devices");
        worker.setLevel(.25f);
        unsigned applied = 0;
        bool read = false;
        for (int i = 0; i < 40 && !read; ++i) read = waitEvent(mic::Reading, 100, &applied) && applied == worker.requests();
        check(read && std::fabs(worker.read().level - .25f) < .001f, "a level request is applied and read back");
        worker.toggle();
        check(waitEvent(mic::Toggled, 2000) && worker.read().muted, "the hotkey toggle mutes");
        worker.toggle();
        check(waitEvent(mic::Toggled, 2000) && !worker.read().muted, "a second toggle unmutes");
        worker.select(L"fake-mic-1");
        check(waitEvent(mic::SwitchDone, 2000) && worker.read().name == L"Headset Microphone (Bluetooth)", "a switch is reported and followed");
        worker.stop();
        check(!worker.running(), "the worker stops");
    }
    SetEnvironmentVariableW(L"NOTNOW_FAKE_MIC_FAIL", L"1");
    {
        mic::Worker worker;
        worker.start(sink, WM_APP + 1, false, true);
        waitEvent(mic::Reading, 2000);
        worker.select(L"fake-mic-1");
        check(waitEvent(mic::SwitchFailed, 2000) && worker.read().name == L"Microphone (USB Audio)", "a refused switch is reported and keeps the device");
    }
    SetEnvironmentVariableW(L"NOTNOW_FAKE_MIC", L"0");
    SetEnvironmentVariableW(L"NOTNOW_FAKE_MIC_FAIL", nullptr);
    {
        mic::Worker worker;
        worker.start(sink, WM_APP + 1, false, false);
        waitEvent(mic::Reading, 2000);
        worker.toggle();
        check(waitEvent(mic::Toggled, 2000) && !worker.read().known && !worker.read().muted, "without a microphone the toggle changes nothing");
    }
    SetEnvironmentVariableW(L"NOTNOW_FAKE_MIC", nullptr);
    DestroyWindow(sink);
}
int main() {
    micModelTests();
    micWorkerTests();
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        std::cerr << "COM initialization failed\n";
        return 1;
    }
    int result = failures ? 1 : 0;
    std::cout << (failures ? "FAIL " : "PASS ") << passes << " microphone model and worker checks, " << failures << " failed\n";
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
    {
        // Read-only as well: the microphone list and the default microphone's state; nothing is switched or muted.
        auto devices = audio::inputs();
        audio::Endpoint microphone;
        microphone.flow = eCapture;
        microphone.metered = true;
        float level = 0, peak = 0;
        BOOL muted = FALSE;
        bool read = microphone.read(level, muted);
        if (devices.empty()) {
            if (read) {
                std::cerr << "A default microphone was read but the list is empty\n";
                result = 1;
            } else
                std::cout << "SKIP microphone list: no active recording device on this PC (selection, volume and mute not tried on hardware)\n";
        } else {
            int current = 0;
            for (auto& device : devices) current += device.current ? 1 : 0;
            bool meter = microphone.peak(peak) && peak >= 0.f && peak <= 1.001f;
            if (current != 1 || !read || level < 0.f || level > 1.f || !meter) {
                std::cerr << "Microphone list or state invalid: current=" << current << " read=" << read << " meter=" << meter << "\n";
                result = 1;
            } else
                std::cout << "PASS " << devices.size() << " microphones listed, the default one read with its level meter\n";
        }
    }
    CoUninitialize();
    return result;
}
