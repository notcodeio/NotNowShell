#pragma once
// Cached shell-view cloaking (IApplicationView::SetCloak via ImmersiveShell) and safe crash cleanup
// for cloaked, region-clipped, or border-coloured windows.
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <servprov.h>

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

class Session {
    ViewCollection* views_ = nullptr;
    DWORD ownerThread_ = 0;
    HRESULT comStarted_ = E_FAIL;
    ULONGLONG retryAfter_ = 0;

    static bool isRpcGone(HRESULT hr) {
        return hr == RPC_E_DISCONNECTED || hr == CO_E_OBJNOTCONNECTED || hr == CO_E_SERVER_STOPPING ||
               hr == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE) || hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED);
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
                continue;
            }
            if (FAILED(hr) || !view) return false;
            hr = view->SetCloak(1, hide ? 2 : 0);
            view->Release();
            if (isRpcGone(hr)) {
                release();
                retryAfter_ = 0;
                continue;
            }
            return SUCCEEDED(hr);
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
}

inline bool cloakWindow(HWND window, const wchar_t* mark = MotionMark, Session* session = &sharedSession()) {
    if (!window || !IsWindow(window)) return false;
    if (shell(window, true, session) && cloakedNow(window)) {
        if (SetPropW(window, mark, (HANDLE)(UINT_PTR)GetCurrentProcessId())) return true;
        uncloakWindow(window, mark, session);
        return false;
    }
    shell(window, false, session);
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(window, DwmCloakAttr, &on, sizeof(on))) || !cloakedNow(window)) {
        uncloakWindow(window, mark, session);
        return false;
    }
    if (!SetPropW(window, mark, (HANDLE)(UINT_PTR)GetCurrentProcessId())) {
        uncloakWindow(window, mark, session);
        return false;
    }
    return true;
}

inline void clearClip(HWND window) {
    if (!window || !IsWindow(window) || !GetPropW(window, ClipMark)) return;
    if (!IsHungAppWindow(window)) SetWindowRgn(window, nullptr, TRUE);
    RemovePropW(window, ClipMark);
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
