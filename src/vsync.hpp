#pragma once
// Frame pacing for animations. A WM_TIMER cannot tick faster than the Windows timer resolution (about 64 Hz),
// so a 144 or 160 Hz display would still see 64 fps. The pump waits on a helper thread for the vertical blank of
// the display its window is on (IDXGIOutput::WaitForVBlank, any adapter: the Intel output of a hybrid PC included)
// and posts one message per frame while an animation runs; the window handles it like a timer tick and calls ack()
// first. When no output can be found (remote session, display off) it falls back to DwmFlush, then to the refresh
// rate of the monitor. Idle windows cost nothing: the thread sleeps on an event.
#include <windows.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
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
// Refresh period of a monitor in milliseconds (fallback pacing only).
inline double periodMs(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (monitor && GetMonitorInfoW(monitor, &info) && EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) &&
        mode.dmDisplayFrequency > 1)
        return 1000.0 / mode.dmDisplayFrequency;
    return 1000.0 / 60.0;
}
// The DXGI output that scans out `monitor`, from any adapter (dxgi.dll is loaded on demand: no import needed).
inline IDXGIOutput* outputFor(HMONITOR monitor) {
    using Create = HRESULT(WINAPI*)(REFIID, void**);
    static auto create = (Create)GetProcAddress(LoadLibraryW(L"dxgi.dll"), "CreateDXGIFactory1");
    if (!create || !monitor) return nullptr;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(create(__uuidof(IDXGIFactory1), (void**)&factory))) return nullptr;
    IDXGIOutput* found = nullptr;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT a = 0; !found && factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
        IDXGIOutput* output = nullptr;
        for (UINT o = 0; !found && adapter->EnumOutputs(o, &output) == S_OK; ++o) {
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor) found = output;
            else output->Release();
        }
        adapter->Release();
    }
    factory->Release();
    return found;
}
class Pump {
  public:
    Pump() = default;
    Pump(const Pump&) = delete;
    Pump& operator=(const Pump&) = delete;
    ~Pump() { stop(); }
    bool start(HWND target, UINT message, WPARAM parameter = 0) {
        if (state) return true;
        auto fresh = new State;
        fresh->window = target;
        fresh->id = message;
        fresh->parameter = parameter;
        fresh->wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        // The thread keeps this module mapped until it has returned, so stop() never has to wait for a stuck vblank.
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&run, &fresh->self);
        HANDLE thread = fresh->wake ? CreateThread(nullptr, 0, run, fresh, 0, nullptr) : nullptr;
        if (!thread) {
            if (fresh->self) FreeLibrary(fresh->self);
            fresh->references = 1;
            fresh->release();
            return false;
        }
        CloseHandle(thread);
        state = fresh;
        return true;
    }
    bool running() const { return state != nullptr; }
    // Frames are delivered while on; turning it off lets the thread sleep (one late frame may still arrive).
    void enable(bool on) {
        if (!state) return;
        state->active = on;
        if (on) SetEvent(state->wake);
    }
    // The display whose vblank paces the frames (the one the animated window is on); null = the display of the target window.
    void follow(HMONITOR monitor) {
        if (state) state->monitor = monitor;
    }
    // Call first in the handler of the frame message so the next frame can be posted.
    void ack() {
        if (state) state->pending = false;
    }
    void stop() {
        if (!state) return;
        state->quit = true;
        SetEvent(state->wake);
        state->release();
        state = nullptr;
    }

  private:
    struct State {
        HWND window = nullptr;
        UINT id = 0;
        WPARAM parameter = 0; // e.g. WM_TIMER with the id of the timer the pump replaces
        HANDLE wake = nullptr;
        HMODULE self = nullptr;
        std::atomic<HMONITOR> monitor{nullptr};
        std::atomic<bool> active{false}, pending{false}, quit{false};
        std::atomic<int> references{2}; // the pump and its thread
        void release() {
            if (--references == 0) {
                if (wake) CloseHandle(wake);
                delete this;
            }
        }
    };
    State* state = nullptr;
    static DWORD WINAPI run(void* value) {
        auto pump = (State*)value;
        // The thread only waits for a vblank and posts one message: above normal, so a busy machine (a game, a build) does not
        // delay the frame message and turn an even animation into an uneven one.
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        HMONITOR monitor = nullptr;
        IDXGIOutput* output = nullptr;
        double period = 1000.0 / 60.0, lookedUp = 0;
        int quick = 0; // vblank waits in a row that returned at once
        while (!pump->quit) {
            if (!pump->active) {
                WaitForSingleObject(pump->wake, INFINITE);
                continue;
            }
            // Follow the window to another display; look the output up again now and then (displays come and go).
            HMONITOR followed = pump->monitor;
            auto now = followed ? followed : MonitorFromWindow(pump->window, MONITOR_DEFAULTTONEAREST);
            if (now != monitor || nowMs() - lookedUp > 5000) {
                if (output) output->Release();
                monitor = now;
                output = outputFor(monitor);
                period = periodMs(monitor);
                lookedUp = nowMs();
                quick = 0;
            }
            double before = nowMs();
            bool waited = output && quick < 4 && SUCCEEDED(output->WaitForVBlank());
            // One early return is a vblank that was just due; several in a row mean the output does not block.
            if (waited) quick = nowMs() - before < 0.5 ? quick + 1 : 0;
            if (!waited || quick >= 4) {
                before = nowMs();
                waited = SUCCEEDED(DwmFlush()) && nowMs() - before >= 0.5;
                // Neither clock blocked (display off, remote session): pace at the monitor's own refresh rate, never spin.
                if (!waited) Sleep((DWORD)(period > 2 ? period : 2));
                if (quick >= 4 && nowMs() - lookedUp > 1000) lookedUp = 0; // try the output again soon
            }
            if (pump->quit) break;
            if (pump->active && !pump->pending.exchange(true)) PostMessageW(pump->window, pump->id, pump->parameter, 0);
        }
        if (output) output->Release();
        HMODULE self = pump->self;
        pump->release();
        if (self) FreeLibraryAndExitThread(self, 0);
        return 0;
    }
};
} // namespace vsync
