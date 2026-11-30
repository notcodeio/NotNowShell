#pragma once
#include "../src/window_ghost.hpp"
#include <atomic>
#include <vector>

namespace ghost_tests {

struct MsgWindowThread {
    std::wstring className;
    RECT initialRect{60, 60, 260, 220};
    HANDLE readyEvent = nullptr;
    HANDLE stallEvent = nullptr;
    HANDLE resumeEvent = nullptr;
    HANDLE thread = nullptr;
    std::atomic<HWND> hwnd{nullptr};

    static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_APP + 10) {
            auto* self = reinterpret_cast<MsgWindowThread*>(lp);
            SetEvent(self->stallEvent);
            WaitForSingleObject(self->resumeEvent, 3000);
            return 0;
        }
        if (msg == WM_CLOSE) {
            DestroyWindow(w);
            return 0;
        }
        if (msg == WM_DESTROY) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(w, msg, wp, lp);
    }

    static DWORD WINAPI run(void* param) {
        auto* self = static_cast<MsgWindowThread*>(param);
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = self->className.c_str();
        RegisterClassW(&wc);
        HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, self->className.c_str(), L"GhostProbe",
                                 WS_POPUP | WS_VISIBLE, self->initialRect.left, self->initialRect.top,
                                 self->initialRect.right - self->initialRect.left,
                                 self->initialRect.bottom - self->initialRect.top, nullptr, nullptr, wc.hInstance,
                                 nullptr);
        self->hwnd.store(w, std::memory_order_release);
        SetEvent(self->readyEvent);
        MSG m{};
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        UnregisterClassW(self->className.c_str(), wc.hInstance);
        return 0;
    }

    bool start(const wchar_t* cls, RECT rect = {60, 60, 260, 220}) {
        className = cls;
        initialRect = rect;
        readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        stallEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        resumeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        thread = CreateThread(nullptr, 0, run, this, 0, nullptr);
        if (!thread) return false;
        WaitForSingleObject(readyEvent, 3000);
        return hwnd.load(std::memory_order_acquire) != nullptr;
    }

    void stall() {
        HWND w = hwnd.load(std::memory_order_acquire);
        if (w) PostMessageW(w, WM_APP + 10, 0, reinterpret_cast<LPARAM>(this));
        WaitForSingleObject(stallEvent, 2000);
    }

    void resume() {
        if (resumeEvent) SetEvent(resumeEvent);
    }

    ~MsgWindowThread() {
        resume();
        if (HWND w = hwnd.load(std::memory_order_acquire); w && IsWindow(w)) PostMessageW(w, WM_CLOSE, 0, 0);
        if (thread) {
            WaitForSingleObject(thread, 3000);
            CloseHandle(thread);
        }
        if (readyEvent) CloseHandle(readyEvent);
        if (stallEvent) CloseHandle(stallEvent);
        if (resumeEvent) CloseHandle(resumeEvent);
    }
};

template <typename CheckFn>
inline void runGhostReadyTests(CheckFn& check) {
    // 1. Class-based ceiling policy
    {
        MsgWindowThread chromeWin;
        check(chromeWin.start(L"Chrome_WidgetWin_1_TestProbe"), "ghost: heavy window class started");
        MsgWindowThread plainWin;
        check(plainWin.start(L"NotNow.PlainGhostProbe"), "ghost: plain window class started");
        HWND wc = chromeWin.hwnd.load();
        HWND wp = plainWin.hwnd.load();
        check(winghost::plateCeilingMs(wc) == 200u, "ghost: Chrome_WidgetWin prefix gets 200 ms ceiling");
        check(winghost::plateCeilingMs(wp) == 90u, "ghost: regular window class gets 90 ms ceiling");

        // 2. Responsive heavy window clears Phase 2 via off-thread WM_NULL + DwmFlush well below 200 ms ceiling,
        // fades alpha monotonically in Phase 3 without blocking UI thread, then finishes cleanly.
        RECT from{60, 60, 260, 220};
        RECT to{80, 60, 320, 240};
        bool attached = winghost::attachPlate(wc, from, RGB(32, 34, 38));
        check(attached, "ghost: plate attached on heavy test window");
        if (attached) {
            double maxSettleCallMs = 0.0;
            bool sawPhase2 = false, sawPhase3 = false, sawAlphaFade = false;
            BYTE minAlphaSeen = 255;
            double phase2BeginMs = 0.0, phase2EndMs = 0.0;

            winghost::finish(wc, to);
            double t0 = vsync::nowMs();
            while (winghost::busy() && vsync::nowMs() - t0 < 1200.0) {
                double c0 = vsync::nowMs();
                winghost::settle(false);
                double callMs = vsync::nowMs() - c0;
                if (callMs > maxSettleCallMs) maxSettleCallMs = callMs;

                if (auto* g = winghost::findGhost(wc)) {
                    if (g->phase == 2 && !sawPhase2) {
                        sawPhase2 = true;
                        phase2BeginMs = vsync::nowMs();
                    }
                    if (g->phase == 3) {
                        if (!sawPhase3) {
                            sawPhase3 = true;
                            phase2EndMs = vsync::nowMs();
                        }
                        if (g->alpha < 255) sawAlphaFade = true;
                        if (g->alpha < minAlphaSeen) minAlphaSeen = g->alpha;
                    }
                }
                Sleep(8);
            }
            check(!winghost::busy(), "ghost: responsive heavy window settles and removes ghost");
            check(maxSettleCallMs < 20.0, "ghost: settle() never blocks UI thread on ReadyProbe or DwmFlush");
            check(sawPhase2, "ghost: Phase 2 non-blocking probe started after arrival");
            check(sawPhase3 && sawAlphaFade && minAlphaSeen < 255, "ghost: Phase 3 faded alpha smoothly before destroy");
            if (sawPhase2 && sawPhase3) {
                double phase2Dur = phase2EndMs - phase2BeginMs;
                check(phase2Dur < 140.0, "ghost: responsive heavy window cleared Phase 2 before 200 ms ceiling");
            }
        }

        // 3. Reduced motion skips Phase 3 alpha fade immediately once Phase 2 finishes.
        RECT rTo{90, 90, 290, 250};
        if (winghost::attachPlate(wp, from, RGB(40, 40, 44))) {
            bool sawPhase3Reduced = false;
            winghost::finish(wp, rTo);
            double t0 = vsync::nowMs();
            while (winghost::busy() && vsync::nowMs() - t0 < 900.0) {
                winghost::settle(true);
                if (auto* g = winghost::findGhost(wp); g && g->phase == 3) sawPhase3Reduced = true;
                Sleep(8);
            }
            check(!winghost::busy(), "ghost: reduced-motion window clears ghost cleanly");
            check(!sawPhase3Reduced, "ghost: reduced-motion skips Phase 3 fade immediately");
        }
    }

    // 4. Hung window must NOT block settle() on the UI thread and must still clear via the fallback ceiling.
    {
        RECT pos{60, 60, 260, 220};
        MsgWindowThread hungWin;
        check(hungWin.start(L"NotNow.HungGhostProbe", pos), "ghost: hung probe window started");
        HWND wh = hungWin.hwnd.load();
        hungWin.stall();

        bool attached = winghost::attachPlate(wh, pos, RGB(28, 30, 34));
        check(attached, "ghost: plate attached on stalled probe window");
        double clipT0 = vsync::nowMs();
        winghost::clipTo(wh, RECT{80, 80, 180, 180});
        winghost::clearClip(wh);
        double clipDur = vsync::nowMs() - clipT0;
        check(clipDur < 20.0, "ghost: clipTo and clearClip never block UI thread on stalled window");
        if (attached) {
            winghost::finish(wh, pos); // already at target rect, so Phase 1 -> Phase 2 starts at once while stalled
            double maxSettleMs = 0.0;
            bool stayedAliveAt45ms = false;
            double startMs = vsync::nowMs();
            while (winghost::busy() && vsync::nowMs() - startMs < 900.0) {
                double c0 = vsync::nowMs();
                winghost::settle(false);
                double callMs = vsync::nowMs() - c0;
                if (callMs > maxSettleMs) maxSettleMs = callMs;
                double elapsed = vsync::nowMs() - startMs;
                if (elapsed >= 35.0 && elapsed <= 65.0) {
                    if (auto* g = winghost::findGhost(wh); g && g->phase == 2) stayedAliveAt45ms = true;
                }
                Sleep(8);
            }
            double totalMs = vsync::nowMs() - startMs;
            check(!winghost::busy(), "ghost: hung window hits fallback ceiling and releases ghost");
            check(maxSettleMs < 20.0, "ghost: hung window never blocks UI thread inside settle()");
            check(stayedAliveAt45ms, "ghost: hung window waits cleanly up to ceiling rather than dropping prematurely");
            check(totalMs >= 85.0 && totalMs < 400.0, "ghost: hung fallback ceiling (~90 ms) + fade bounded under 400 ms");
        }
        hungWin.resume();
    }

    // 5. DWM thumbnail attach/finish/settle path completes cleanly with DWM_TNP_OPACITY fade.
    {
        RECT pos{100, 100, 300, 260};
        RECT dest{130, 100, 330, 260};
        MsgWindowThread thumbWin;
        if (thumbWin.start(L"NotNow.ThumbGhostProbe", pos)) {
            HWND wt = thumbWin.hwnd.load();
            if (winghost::attach(wt, pos)) {
                bool sawThumbFade = false;
                winghost::finish(wt, dest);
                double t0 = vsync::nowMs();
                while (winghost::busy() && vsync::nowMs() - t0 < 1000.0) {
                    winghost::settle(false);
                    if (auto* g = winghost::findGhost(wt); g && g->phase == 3 && g->alpha < 255) sawThumbFade = true;
                    Sleep(8);
                }
                check(!winghost::busy(), "ghost: DWM thumbnail settles and cleans up");
                check(sawThumbFade, "ghost: DWM thumbnail updates DWM_TNP_OPACITY in Phase 3");
            }
        }
    }

    winghost::dropAll();
}

template <typename CheckFn>
inline void runGhostSoakTests(CheckFn& check) {
    RECT startRect{80, 80, 320, 260};
    MsgWindowThread targetWin;
    check(targetWin.start(L"NotNow.SoakGhostProbe", startRect), "soak: target window started");
    HWND w = targetWin.hwnd.load();
    DWORD baselineGdi = 0, baselineUser = 0, baselineHandles = 0;

    for (int i = 0; i < 200; ++i) {
        RECT a{80 + (i % 5) * 10, 80, 320 + (i % 5) * 10, 260};
        RECT b{140 + (i % 4) * 15, 100, 420 + (i % 4) * 15, 300};
        bool ok = (i & 1) ? winghost::attachPlate(w, a, RGB(30, 32, 36)) : winghost::attach(w, a);
        check(ok, "soak: ghost attached");
        for (int step = 1; step <= 3; ++step) {
            RECT mid{a.left + (b.left - a.left) * step / 4, a.top + (b.top - a.top) * step / 4,
                     a.right + (b.right - a.right) * step / 4, a.bottom + (b.bottom - a.bottom) * step / 4};
            winghost::move(w, mid);
        }
        if ((i & 3) == 1) winghost::clipTo(w, b);
        winghost::finish(w, b);
        double t0 = vsync::nowMs();
        while (winghost::busy() && vsync::nowMs() - t0 < 500.0) {
            winghost::settle(true);
            Sleep(1);
        }
        winghost::dropAll();

        if (i == 29) {
            baselineGdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            baselineUser = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
            GetProcessHandleCount(GetCurrentProcess(), &baselineHandles);
        }
    }

    DWORD afterGdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD afterUser = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    DWORD afterHandles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &afterHandles);
    long deltaGdi = (long)afterGdi - (long)baselineGdi;
    long deltaUser = (long)afterUser - (long)baselineUser;
    long deltaHandles = (long)afterHandles - (long)baselineHandles;
    check(!winghost::busy() && !FindWindowW(L"NotNow.TileGhost", nullptr), "soak: no lingering ghost hosts after 200 cycles");
    check(deltaGdi <= 12 && deltaUser <= 12 && deltaHandles <= 16,
          "soak: GDI, USER, and kernel handles stay bounded across 200 ghost/region cycles");
}

} // namespace ghost_tests
