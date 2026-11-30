#pragma once
// Cached shell-view cloaking (IApplicationView::SetCloak via ImmersiveShell) and safe crash cleanup
// for cloaked, region-clipped, or border-coloured windows.
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <servprov.h>
#include <cwchar>
#include <string>
#include "windows_version.hpp"

namespace cloak {
constexpr wchar_t MotionMark[] = L"NotNow.MotionCloak";
constexpr wchar_t WorkspaceMark[] = L"NotNow.WorkspaceCloak";
constexpr wchar_t ParkedMark[] = L"NotNow.ParkedCloak";
constexpr wchar_t ClipMark[] = L"NotNow.PlateClip";
constexpr wchar_t BorderMark[] = L"NotNow.BorderStyled";

constexpr UINT DwmCloakAttr = 13;       // DWMWA_CLOAK
constexpr UINT DwmCloakedAttr = 14;     // DWMWA_CLOAKED
constexpr UINT DwmBorderColorAttr = 34; // DWMWA_BORDER_COLOR
constexpr COLORREF DwmColorDefault = 0xFFFFFFFFu;

// DWMWA_CLOAK is refused on other programs. The shell view is what actually cloaks foreign windows.
struct ViewCollection : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetViews(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewsByZOrder(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewsByAppUserModelId(const wchar_t*, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewForHwnd(HWND, void**) = 0;
};
struct AppView : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetFocus() = 0;
    virtual HRESULT STDMETHODCALLTYPE SwitchTo() = 0;
    virtual HRESULT STDMETHODCALLTYPE TryInvokeBack(UINT) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetThumbnailWindow(HWND*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMonitor(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVisibility(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCloak(UINT type, INT flags) = 0;
};

struct Stats {
    unsigned long long setCloakCalls = 0;
    unsigned long long setCloakSuccesses = 0;
    unsigned long long setCloakFailures = 0;
    unsigned long long connectFailures = 0;
    unsigned long long getViewFailures = 0;
    unsigned long long swHideCalls = 0;
    unsigned long long swHideFallbacks = 0;
    HRESULT lastFailureHr = S_OK;
    DWORD lastFailureBuild = 0;
    const wchar_t* lastFailureStage = L"none";
    bool startupProbed = false;
    bool startupConnectOk = false;
    bool startupViewTested = false;
    bool startupSetCloakOk = false;
    HRESULT startupHr = S_OK;
};

using LogFn = void (*)(void* ctx, const wchar_t* message);

class Session {
    ViewCollection* views_ = nullptr;
    DWORD ownerThread_ = 0;
    HRESULT comStarted_ = E_FAIL;
    ULONGLONG retryAfter_ = 0;
    Stats stats_{};
    LogFn logFn_ = nullptr;
    void* logCtx_ = nullptr;
    bool warnedConnect_ = false;
    bool warnedGetView_ = false;
    bool warnedSetCloak_ = false;

    static bool isRpcGone(HRESULT hr) {
        return hr == RPC_E_DISCONNECTED || hr == CO_E_OBJNOTCONNECTED || hr == CO_E_SERVER_STOPPING ||
               hr == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE) || hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED);
    }

    void emitWarningOnce(bool& warnedFlag, const wchar_t* stage, HRESULT hr) {
        stats_.lastFailureHr = hr;
        stats_.lastFailureBuild = winversion::build();
        stats_.lastFailureStage = stage;
        if (warnedFlag) return;
        warnedFlag = true;
        if (!logFn_) return;
        wchar_t buf[256]{};
        swprintf_s(buf, L"cloak: %ls failed (hr=0x%08X, build=%lu); using SW_HIDE fallback", stage, (unsigned)hr,
                   (unsigned long)stats_.lastFailureBuild);
        logFn_(logCtx_, buf);
    }

    bool connect() {
        DWORD self = GetCurrentThreadId();
        if (views_ && ownerThread_ == self) return true;
        if (ownerThread_ != 0 && ownerThread_ != self) return false;
        ULONGLONG now = GetTickCount64();
        if (retryAfter_ && now < retryAfter_) return false;
        if (FAILED(comStarted_)) comStarted_ = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const GUID shellClass = {0xC2F03A33, 0x21F5, 0x47FA, {0xB4, 0xBB, 0x15, 0x63, 0x62, 0xA2, 0xF2, 0x39}};
        const GUID collectionId = {0x1841C6D7, 0x4F9D, 0x42C0, {0xAF, 0x41, 0x87, 0x47, 0x53, 0x8F, 0x10, 0xE5}};
        const GUID providerId = {0x6D5140C1, 0x7436, 0x11CE, {0x80, 0x34, 0x00, 0xAA, 0x00, 0x60, 0x09, 0xFA}};
        IServiceProvider* provider = nullptr;
        HRESULT hr = CoCreateInstance(shellClass, nullptr, CLSCTX_LOCAL_SERVER, providerId, (void**)&provider);
        if (FAILED(hr) || !provider) {
            ++stats_.connectFailures;
            emitWarningOnce(warnedConnect_, L"ImmersiveShell::CoCreateInstance", FAILED(hr) ? hr : E_POINTER);
            retryAfter_ = now + 3000;
            if (comStarted_ == S_OK) {
                CoUninitialize();
                comStarted_ = E_FAIL;
            }
            return false;
        }
        hr = provider->QueryService(collectionId, collectionId, (void**)&views_);
        provider->Release();
        if (FAILED(hr) || !views_) {
            ++stats_.connectFailures;
            emitWarningOnce(warnedConnect_, L"IApplicationViewCollection::QueryService", FAILED(hr) ? hr : E_POINTER);
            views_ = nullptr;
            retryAfter_ = now + 3000;
            if (comStarted_ == S_OK) {
                CoUninitialize();
                comStarted_ = E_FAIL;
            }
            return false;
        }
        ownerThread_ = self;
        retryAfter_ = 0;
        return true;
    }

public:
    void setLogger(LogFn fn, void* ctx = nullptr) {
        logFn_ = fn;
        logCtx_ = ctx;
    }

    void setViewsForTest(ViewCollection* views) {
        release();
        if (views) {
            views->AddRef();
            views_ = views;
            ownerThread_ = GetCurrentThreadId();
            retryAfter_ = 0;
        }
    }

    void resetStats() {
        stats_ = Stats{};
        warnedConnect_ = warnedGetView_ = warnedSetCloak_ = false;
    }

    const Stats& stats() const { return stats_; }

    void noteSwHide(bool fallbackFromCloak) {
        ++stats_.swHideCalls;
        if (fallbackFromCloak) ++stats_.swHideFallbacks;
    }

    std::wstring formatSummary() const {
        if (!stats_.setCloakCalls && !stats_.connectFailures && !stats_.getViewFailures && !stats_.swHideCalls) return {};
        wchar_t buf[320]{};
        swprintf_s(buf,
                   L"cloak summary: setCloak ok=%llu fail=%llu viewMiss=%llu connectFail=%llu swHide=%llu fallbackSwHide=%llu lastHr=0x%08X stage=%ls build=%lu",
                   stats_.setCloakSuccesses, stats_.setCloakFailures, stats_.getViewFailures, stats_.connectFailures,
                   stats_.swHideCalls, stats_.swHideFallbacks, (unsigned)stats_.lastFailureHr,
                   stats_.lastFailureStage ? stats_.lastFailureStage : L"none",
                   (unsigned long)(stats_.lastFailureBuild ? stats_.lastFailureBuild : winversion::build()));
        return buf;
    }

    // Verifies COM/view cloaking on a temporary utility window (never touches a user window).
    bool probeWindow(HWND utilityWindow) {
        stats_.startupProbed = true;
        stats_.startupConnectOk = false;
        stats_.startupViewTested = false;
        stats_.startupSetCloakOk = false;
        stats_.startupHr = S_OK;
        if (!connect()) {
            stats_.startupHr = stats_.lastFailureHr;
            return false;
        }
        stats_.startupConnectOk = true;
        if (!utilityWindow || !IsWindow(utilityWindow)) return true;
        AppView* view = nullptr;
        HRESULT hr = views_->GetViewForHwnd(utilityWindow, (void**)&view);
        if (isRpcGone(hr)) {
            release();
            retryAfter_ = 0;
            if (connect()) hr = views_->GetViewForHwnd(utilityWindow, (void**)&view);
        }
        if (FAILED(hr) || !view) {
            stats_.startupHr = FAILED(hr) ? hr : E_POINTER;
            constexpr HRESULT ElementNotFound = (HRESULT)0x8002802BL;
            if (hr != ElementNotFound)
                emitWarningOnce(warnedGetView_, L"IApplicationViewCollection::GetViewForHwnd(probe)", stats_.startupHr);
            return hr == ElementNotFound;
        }
        stats_.startupViewTested = true;
        ++stats_.setCloakCalls;
        hr = view->SetCloak(1, 2);
        if (SUCCEEDED(hr)) hr = view->SetCloak(1, 0);
        view->Release();
        stats_.startupHr = hr;
        if (FAILED(hr)) {
            ++stats_.setCloakFailures;
            emitWarningOnce(warnedSetCloak_, L"IApplicationView::SetCloak", hr);
            return false;
        }
        ++stats_.setCloakSuccesses;
        stats_.startupSetCloakOk = true;
        return true;
    }

    bool probeStartup(HINSTANCE instance = GetModuleHandleW(nullptr)) {
        HWND utility = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"NotNow.CloakProbe",
                                       WS_POPUP, -32000, -32000, 1, 1, nullptr, nullptr, instance, nullptr);
        bool ok = probeWindow(utility);
        if (utility) DestroyWindow(utility);
        return ok;
    }

    void resetCooldown() { retryAfter_ = 0; }

    void release() {
        DWORD self = GetCurrentThreadId();
        if (ownerThread_ != 0 && ownerThread_ != self) return;
        if (views_) {
            views_->Release();
            views_ = nullptr;
        }
        if (comStarted_ == S_OK) CoUninitialize();
        comStarted_ = E_FAIL;
        ownerThread_ = 0;
    }

    bool available() { return connect(); }

    bool apply(HWND window, bool hide) {
        if (!window || !IsWindow(window)) return false;
        DWORD self = GetCurrentThreadId();
        if (ownerThread_ != 0 && ownerThread_ != self) {
            Session local;
            local.setLogger(logFn_, logCtx_);
            bool ok = local.apply(window, hide);
            local.release();
            return ok;
        }
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!connect()) return false;
            AppView* view = nullptr;
            HRESULT hr = views_->GetViewForHwnd(window, (void**)&view);
            if (isRpcGone(hr)) {
                release();
                retryAfter_ = 0;
                if (attempt == 0) continue;
            }
            if (FAILED(hr) || !view) {
                ++stats_.getViewFailures;
                emitWarningOnce(warnedGetView_, L"IApplicationViewCollection::GetViewForHwnd", FAILED(hr) ? hr : E_POINTER);
                return false;
            }
            ++stats_.setCloakCalls;
            hr = view->SetCloak(1, hide ? 2 : 0);
            view->Release();
            if (isRpcGone(hr)) {
                release();
                retryAfter_ = 0;
                if (attempt == 0) continue;
            }
            if (FAILED(hr)) {
                ++stats_.setCloakFailures;
                emitWarningOnce(warnedSetCloak_, L"IApplicationView::SetCloak", hr);
                return false;
            }
            ++stats_.setCloakSuccesses;
            return true;
        }
        return false;
    }
};

// Caller owns release() on the UI thread before DLL unload (Stop/dropAll).
inline Session& sharedSession() {
    static Session instance;
    return instance;
}

struct ScopedSession {
    Session session;
    ~ScopedSession() { session.release(); }
};

inline bool shell(HWND window, bool hide, Session* session = &sharedSession()) {
    return (session ? *session : sharedSession()).apply(window, hide);
}

inline bool cloakedNow(HWND window) {
    DWORD state = 0;
    return SUCCEEDED(DwmGetWindowAttribute(window, DwmCloakedAttr, &state, sizeof(state))) && state != 0;
}

inline bool isNoRedirectionBitmap(HWND window) {
    return window && IsWindow(window) && (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0;
}

// Restores DirectComposition/DXGI frame presentation on a WS_EX_NOREDIRECTIONBITMAP window without resizing it.
// Only runs when visible (or immediately after unhiding), never unhiding tray-hidden windows on hiddenEvent.
inline void refreshNoRedirection(HWND window) {
    if (!isNoRedirectionBitmap(window) || IsHungAppWindow(window)) return;
    if (IsWindowVisible(window)) ShowWindowAsync(window, SW_SHOWNOACTIVATE);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

inline bool isParkedNow(HWND window) {
    return IsIconic(window) || GetPropW(window, ParkedMark) != nullptr;
}

inline bool parkedRevealedExternally(HWND window, bool ribbonParked, int ribbonGoal, bool hidden) {
    if (!ribbonParked || ribbonGoal || hidden) return false;
    if (GetPropW(window, ParkedMark)) return !cloakedNow(window);
    return !IsIconic(window) && IsWindowVisible(window);
}

inline void uncloakWindow(HWND window, const wchar_t* mark = nullptr, Session* session = &sharedSession()) {
    if (!window || !IsWindow(window)) return;
    if (mark) RemovePropW(window, mark);
    else {
        RemovePropW(window, MotionMark);
        RemovePropW(window, WorkspaceMark);
        RemovePropW(window, ParkedMark);
    }
    if (mark && (GetPropW(window, MotionMark) || GetPropW(window, WorkspaceMark) || GetPropW(window, ParkedMark)))
        return; // another NotNow cloak reason still owns visibility of this window
    shell(window, false, session);
    BOOL off = FALSE;
    DwmSetWindowAttribute(window, DwmCloakAttr, &off, sizeof(off));
    if (IsWindowVisible(window)) refreshNoRedirection(window);
}

inline bool cloakWindow(HWND window, const wchar_t* mark = MotionMark, Session* session = &sharedSession()) {
    if (!window || !IsWindow(window)) return false;
    // Mark before cloaking so WinEvent hooks recognize our own EVENT_OBJECT_CLOAKED immediately.
    if (!GetPropW(window, mark) && !SetPropW(window, mark, (HANDLE)(UINT_PTR)GetCurrentProcessId())) return false;
    bool shelled = shell(window, true, session);
    if (shelled && cloakedNow(window)) return true;
    if (shelled) shell(window, false, session);
    BOOL on = TRUE;
    if (SUCCEEDED(DwmSetWindowAttribute(window, DwmCloakAttr, &on, sizeof(on))) && cloakedNow(window)) return true;
    uncloakWindow(window, mark, session);
    return false;
}

struct RegionTask {
    HWND window = nullptr;
    HRGN region = nullptr;
    HMODULE self = nullptr;
};

inline DWORD WINAPI regionWorkerThread(void* param) {
    auto* task = static_cast<RegionTask*>(param);
    DWORD_PTR reply = 0;
    bool applied = false;
    if (task->window && IsWindow(task->window) && !IsHungAppWindow(task->window) &&
        SendMessageTimeoutW(task->window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 80, &reply)) {
        applied = SetWindowRgn(task->window, task->region, FALSE) != FALSE;
        if (applied) RedrawWindow(task->window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
    }
    if (!applied && task->region) DeleteObject(task->region);
    HMODULE mod = task->self;
    delete task;
    if (mod) FreeLibraryAndExitThread(mod, 0);
    return 0;
}

// SetWindowRgn is synchronous when called on another thread's HWND (~3s+ hang if the owner stalls). Same-thread
// windows update synchronously; foreign windows first confirm responsiveness off-thread so the UI thread never blocks.
inline bool applyWindowRegion(HWND window, HRGN region) {
    if (!window || !IsWindow(window) || IsHungAppWindow(window)) {
        if (region) DeleteObject(region);
        return false;
    }
    DWORD tid = GetWindowThreadProcessId(window, nullptr);
    if (tid == GetCurrentThreadId()) {
        if (SetWindowRgn(window, region, TRUE)) return true;
        if (region) DeleteObject(region);
        return false;
    }
    auto* task = new RegionTask{window, region, nullptr};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&regionWorkerThread, &task->self);
    HANDLE thread = CreateThread(nullptr, 0, regionWorkerThread, task, 0, nullptr);
    if (!thread) {
        if (task->self) FreeLibrary(task->self);
        if (region) DeleteObject(region);
        delete task;
        return false;
    }
    CloseHandle(thread);
    return true;
}

inline void clearClip(HWND window) {
    if (!window || !IsWindow(window) || !GetPropW(window, ClipMark)) return;
    RemovePropW(window, ClipMark);
    applyWindowRegion(window, nullptr);
}

inline void clearBorderColor(HWND window) {
    if (!window || !IsWindow(window) || !GetPropW(window, BorderMark)) return;
    COLORREF def = DwmColorDefault;
    DwmSetWindowAttribute(window, DwmBorderColorAttr, &def, sizeof(def));
    RemovePropW(window, BorderMark);
}

inline bool ownsProp(HWND window, const wchar_t* prop, DWORD pid, bool managedMatch) {
    HANDLE val = GetPropW(window, prop);
    if (!val) return false;
    DWORD stored = (DWORD)(UINT_PTR)val;
    return stored == pid || (managedMatch && stored == 1);
}
} // namespace cloak
