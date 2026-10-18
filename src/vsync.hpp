#pragma once
// Frame pacing for animations. A WM_TIMER cannot tick faster than the Windows timer resolution (about 64 Hz),
// so a 144 Hz display would still see 64 fps. The pump waits for the compositor (DwmFlush returns once per
// display refresh) on a helper thread and posts one message per frame while an animation runs; the window
// handles it like a timer tick and calls ack() first. Idle windows cost nothing: the thread sleeps on an event.
#include <windows.h>
#include <dwmapi.h>
#include <atomic>
namespace vsync {
// Milliseconds from a high resolution clock; GetTickCount64 only moves every 15 ms and would make frames uneven.
inline double nowMs() {
    static const LARGE_INTEGER frequency = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)frequency.QuadPart;
}
class Pump {
  public:
    Pump() = default;
    Pump(const Pump&) = delete;
    Pump& operator=(const Pump&) = delete;
    ~Pump() { stop(); }
    bool start(HWND target, UINT message) {
        if (thread) return true;
        window = target;
        id = message;
        quit = false;
        active = false;
        pending = false;
        wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!wake) return false;
        thread = CreateThread(nullptr, 0, run, this, 0, nullptr);
        if (!thread) {
            CloseHandle(wake);
            wake = nullptr;
        }
        return thread != nullptr;
    }
    // Frames are delivered while on; turning it off lets the thread sleep (one late frame may still arrive).
    void enable(bool on) {
        if (!thread) return;
        active = on;
        if (on) SetEvent(wake);
    }
    // Call first in the handler of the frame message so the next frame can be posted.
    void ack() { pending = false; }
    void stop() {
        if (!thread) return;
        quit = true;
        SetEvent(wake);
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
        CloseHandle(wake);
        thread = wake = nullptr;
    }

  private:
    HWND window = nullptr;
    UINT id = 0;
    HANDLE thread = nullptr, wake = nullptr;
    std::atomic<bool> active{false}, pending{false}, quit{false};
    static DWORD WINAPI run(void* self) {
        auto pump = (Pump*)self;
        while (!pump->quit) {
            if (!pump->active) {
                WaitForSingleObject(pump->wake, INFINITE);
                continue;
            }
            double before = nowMs();
            if (FAILED(DwmFlush())) Sleep(4); // composition off: fall back to a fixed pace
            else if (nowMs() - before < 2.0) Sleep(8); // returned at once (display off, remote session): never spin
            if (pump->quit) break;
            if (pump->active && !pump->pending.exchange(true)) PostMessageW(pump->window, pump->id, 0, 0);
        }
        return 0;
    }
};
} // namespace vsync
