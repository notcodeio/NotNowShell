#pragma once
// The microphone on a worker thread, shared by the mixer's "Input" section and the panel (mute hotkey, muted icon).
// Every Core Audio call is a round trip to the audio service, and switching the default device can take a while, so none
// of them runs on a window's thread (the same pattern as volumeWorker in quick.cpp). The worker sleeps until the window asks
// for something or the audio service reports a change (ChangeFlag): no reading once a second. Only with the level meter on
// (the mixer, while its window is open) it also wakes every 50 ms to read the peak.
// Muting is Windows' own endpoint mute: it shows in Windows' sound settings too, and nothing has to be undone when NotNow
// stops or is killed.
#include "audio.hpp"
#include "mic_model.hpp"
#include <memory>
#include <mutex>
namespace mic {
struct State {
    bool known = false; // a default microphone exists and was read
    float level = 0, peak = 0;
    bool muted = false;
    std::wstring name;
    std::vector<Entry> devices; // only with `listDevices`
};
// lParam of the worker's message.
enum Event : LPARAM { Reading = 0, SwitchDone = 1, SwitchFailed = 2, Toggled = 3 };
class Worker {
  public:
    Worker() = default;
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;
    ~Worker() { stop(); }
    // Posts `message` to `notify` after each reading: wParam = the request count it follows (takeReading), lParam = Event.
    bool start(HWND notify, UINT message, bool meter, bool listDevices) {
        if (thread_) return true;
        auto shared = std::make_shared<Shared>();
        shared->notify = notify;
        shared->message = message;
        shared->meter = meter;
        shared->listDevices = listDevices;
        shared->signal = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!shared->signal) return false;
        auto* copy = new std::shared_ptr<Shared>(shared);
        thread_ = CreateThread(nullptr, 0, run, copy, 0, nullptr);
        if (!thread_) {
            delete copy;
            return false;
        }
        shared_ = shared;
        return true;
    }
    // Asks the worker to finish and waits a moment for it. A worker stuck in the audio service is left behind: it owns its
    // data (shared_ptr) and never touches this object again.
    void stop() {
        if (!thread_) return;
        shared_->quit = true;
        SetEvent(shared_->signal);
        WaitForSingleObject(thread_, 2000);
        CloseHandle(thread_);
        thread_ = nullptr;
        shared_.reset();
    }
    bool running() const { return thread_ != nullptr; }
    unsigned requests() const { return shared_ ? shared_->requests.load() : 0; }
    void setLevel(float level) { ask([&](Shared& s) { s.wantLevel = std::clamp(level, 0.f, 1.f); }); }
    void setMute(bool mute) { ask([&](Shared& s) { s.wantMute = mute ? 1 : 0; }); }
    void toggle() { ask([&](Shared& s) { s.wantToggle = true; }); }
    void select(const std::wstring& id) {
        ask([&](Shared& s) {
            std::lock_guard<std::mutex> lock(s.lock);
            s.wantDevice = id;
        });
    }
    void refresh() {
        if (shared_) SetEvent(shared_->signal);
    }
    State read() const {
        if (!shared_) return {};
        std::lock_guard<std::mutex> lock(shared_->lock);
        return shared_->state;
    }

  private:
    struct Shared {
        HWND notify = nullptr;
        UINT message = 0;
        bool meter = false, listDevices = false;
        HANDLE signal = nullptr;
        std::atomic<bool> quit{false}, wantToggle{false};
        std::atomic<float> wantLevel{-1.f};
        std::atomic<int> wantMute{-1};
        std::atomic<unsigned> requests{0};
        std::mutex lock; // guards state and wantDevice
        std::wstring wantDevice;
        State state;
        ~Shared() {
            if (signal) CloseHandle(signal);
        }
    };
    std::shared_ptr<Shared> shared_;
    HANDLE thread_ = nullptr;
    template <class F> void ask(F change) {
        if (!shared_) return;
        change(*shared_);
        ++shared_->requests;
        SetEvent(shared_->signal);
    }
    static int fakeCount() {
        wchar_t text[16]{};
        if (!GetEnvironmentVariableW(L"NOTNOW_FAKE_MIC", text, 16)) return -1;
        return std::clamp(_wtoi(text), 0, 4);
    }
    static bool fakeFail() {
        wchar_t text[16]{};
        return GetEnvironmentVariableW(L"NOTNOW_FAKE_MIC_FAIL", text, 16) && text[0] == L'1';
    }
    static DWORD WINAPI run(void* context) {
        std::shared_ptr<Shared> s = *(std::shared_ptr<Shared>*)context;
        delete (std::shared_ptr<Shared>*)context;
        auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        work(*s);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    static void work(Shared& s) {
        int fakes = fakeCount();
        bool fake = fakes >= 0;
        Fake test = Fake::make(std::max(fakes, 0), fakeFail());
        audio::Endpoint endpoint; // only this thread touches it
        endpoint.flow = eCapture;
        endpoint.metered = s.meter;
        if (!fake) {
            endpoint.watcher = new audio::ChangeFlag;
            endpoint.watcher->wake = s.signal;
        }
        auto started = GetTickCount64();
        float lastPeak = -1.f;
        bool first = true;
        while (!s.quit) {
            unsigned applied = s.requests.load(); // taken first: a request after it makes this reading stale
            LPARAM event = Reading;
            std::wstring device;
            {
                std::lock_guard<std::mutex> lock(s.lock);
                device.swap(s.wantDevice);
            }
            bool changed = first;
            if (!device.empty()) {
                bool ok = fake ? test.select(device) : audio::setDefaultInput(device);
                if (!fake) endpoint.forget(); // the next read follows the new default (or confirms the old one)
                event = ok ? SwitchDone : SwitchFailed;
                changed = true;
            }
            float level = s.wantLevel.exchange(-1.f);
            int mute = s.wantMute.exchange(-1);
            if (s.wantToggle.exchange(false)) {
                bool known = fake ? test.present() : false;
                bool muted = fake ? test.muted : false;
                if (!fake) {
                    float unused = 0;
                    BOOL now = FALSE;
                    known = endpoint.read(unused, now);
                    muted = now != FALSE;
                }
                mute = toggled(known, muted);
                event = Toggled;
                changed = true;
            }
            if (level >= 0.f) {
                if (fake) test.level = level;
                else endpoint.setLevel(level);
                changed = true;
            }
            if (mute >= 0) {
                if (fake) test.muted = test.present() && mute;
                else endpoint.setMute(mute ? TRUE : FALSE);
                changed = true;
            }
            if (!fake && endpoint.watcher && endpoint.watcher->dirty.exchange(false)) changed = true;
            State next;
            {
                std::lock_guard<std::mutex> lock(s.lock);
                next = s.state;
            }
            if (changed) {
                if (fake) {
                    next.known = test.present();
                    next.level = test.level;
                    next.muted = test.muted;
                    next.name = test.name();
                    if (s.listDevices) next.devices = test.list;
                } else {
                    float now = 0;
                    BOOL silent = FALSE;
                    next.known = endpoint.read(now, silent);
                    next.level = next.known ? now : 0.f;
                    next.muted = next.known && silent;
                    next.name = next.known ? endpoint.name : L"";
                    if (s.listDevices) {
                        next.devices.clear();
                        for (auto& d : audio::inputs()) next.devices.push_back({d.id, d.name, d.current});
                    }
                }
            }
            float peak = 0;
            if (s.meter) {
                if (fake) peak = test.peak((GetTickCount64() - started) / 1000.0);
                else if (next.known) endpoint.peak(peak);
            }
            next.peak = peak;
            bool moved = s.meter && std::fabs(peak - lastPeak) > .002f;
            lastPeak = peak;
            {
                std::lock_guard<std::mutex> lock(s.lock);
                s.state = next;
            }
            if (changed || moved || event != Reading) PostMessageW(s.notify, s.message, applied, event);
            first = false;
            WaitForSingleObject(s.signal, s.meter ? 50 : INFINITE);
        }
        endpoint.close();
    }
};
} // namespace mic
