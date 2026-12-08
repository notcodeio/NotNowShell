#pragma once
#include "../src/window_cloak.hpp"
#include <atomic>
#include <string>
#include <vector>

namespace cloak_tests {

struct FakeAppView final : cloak::AppView {
    std::atomic<ULONG> refs{1};
    HRESULT setCloakHr = S_OK;
    int calls = 0;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetRuntimeClassName(void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetTrustLevel(void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetFocus() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SwitchTo() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TryInvokeBack(UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetThumbnailWindow(HWND*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetMonitor(void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetVisibility(void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetCloak(UINT, INT) override {
        ++calls;
        return setCloakHr;
    }
};

struct FakeViewCollection final : cloak::ViewCollection {
    std::atomic<ULONG> refs{1};
    HRESULT getViewHr = S_OK;
    FakeAppView* view = nullptr;
    HWND lastHwnd = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE GetViews(void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetViewsByZOrder(void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetViewsByAppUserModelId(const wchar_t*, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetViewForHwnd(HWND w, void** out) override {
        lastHwnd = w;
        if (!out) return E_POINTER;
        *out = nullptr;
        if (FAILED(getViewHr) || !view) return FAILED(getViewHr) ? getViewHr : E_FAIL;
        view->AddRef();
        *out = view;
        return S_OK;
    }
};

} // namespace cloak_tests

template <typename Check>
inline void runCloakTests(Check& check) {
    auto capture = [](void* ctx, const wchar_t* msg) {
        auto* list = static_cast<std::vector<std::wstring>*>(ctx);
        list->push_back(msg ? msg : L"");
    };

    SetEnvironmentVariableW(L"NOTNOW_FAKE_WINDOWS_BUILD", L"26300");

    // 1. SetCloak refusal logs once with HRESULT + Windows build number and increments failure stats.
    {
        auto* view = new cloak_tests::FakeAppView();
        view->setCloakHr = E_ACCESSDENIED; // 0x80070005
        auto* views = new cloak_tests::FakeViewCollection();
        views->view = view;

        HWND utility = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"NotNow.TestUtility",
                                       WS_POPUP, -32000, -32000, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(utility != nullptr, "cloak test utility window created");

        std::vector<std::wstring> logs;
        cloak::Session session;
        session.setLogger(capture, &logs);
        session.setViewsForTest(views);

        check(!session.probeWindow(utility), "startup utility cloak probe fails when SetCloak denies access");
        check(logs.size() == 1, "SetCloak failure logs a warning on first refusal");
        check(logs[0].find(L"SetCloak") != std::wstring::npos && logs[0].find(L"0x80070005") != std::wstring::npos &&
                  logs[0].find(L"build=26300") != std::wstring::npos,
              "SetCloak warning includes stage, HRESULT, and Windows build number");

        check(!session.apply(utility, true), "subsequent apply also returns false when SetCloak refuses");
        check(!session.apply(utility, false), "uncloak attempt also returns false when SetCloak refuses");
        check(logs.size() == 1, "repeated SetCloak failures do not spam the log");

        session.noteSwHide(true);
        session.noteSwHide(false);
        const auto& st = session.stats();
        check(st.startupProbed && st.startupConnectOk && st.startupViewTested && !st.startupSetCloakOk,
              "startup probe telemetry distinguishes view lookup and SetCloak refusal");
        check(st.setCloakFailures == 3 && st.lastFailureHr == E_ACCESSDENIED && st.lastFailureBuild == 26300 &&
                  st.swHideCalls == 2 && st.swHideFallbacks == 1,
              "cloak session tracks SetCloak failures and SW_HIDE fallback counters");
        auto summary = session.formatSummary();
        check(summary.find(L"fail=3") != std::wstring::npos && summary.find(L"swHide=2") != std::wstring::npos &&
                  summary.find(L"fallbackSwHide=1") != std::wstring::npos,
              "cloak stats summary formats failure and SW_HIDE fallback counts");

        DestroyWindow(utility);
        session.release();
        views->Release();
        view->Release();
    }

    // 2. Startup probe handles TYPE_E_ELEMENTNOTFOUND cleanly on an unattached utility HWND without touching user windows.
    {
        auto* views = new cloak_tests::FakeViewCollection();
        views->getViewHr = (HRESULT)0x8002802BL; // TYPE_E_ELEMENTNOTFOUND
        HWND userWin = CreateWindowExW(0, L"STATIC", L"NotNow.UntouchedUserWin", WS_OVERLAPPEDWINDOW, 100, 100, 200, 200,
                                       nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(userWin != nullptr, "dummy user window created for isolation assertion");

        std::vector<std::wstring> logs;
        cloak::Session session;
        session.setLogger(capture, &logs);
        session.setViewsForTest(views);
        check(session.probeStartup(GetModuleHandleW(nullptr)),
              "probeStartup tolerates TYPE_E_ELEMENTNOTFOUND on an unshown utility window");
        check(views->lastHwnd != nullptr && views->lastHwnd != userWin,
              "startup probe creates its own temporary utility window instead of touching user windows");
        check(!IsWindow(views->lastHwnd), "startup probe destroys its temporary utility window cleanly");
        check(logs.empty(), "expected utility-window ELEMENTNOTFOUND does not emit false error warning");

        // Real runtime miss logs once, not repeatedly.
        check(!session.apply(userWin, true) && !session.apply(userWin, true),
              "GetViewForHwnd failure returns false consistently");
        check(logs.size() == 1 && logs[0].find(L"0x8002802B") != std::wstring::npos &&
                  session.stats().getViewFailures == 2,
              "GetViewForHwnd miss logs once with HRESULT and counts misses");

        DestroyWindow(userWin);
        session.release();
        views->Release();
    }

    // 3. Real COM probeStartup runs safely without throwing or crashing.
    {
        std::vector<std::wstring> logs;
        cloak::Session realSession;
        realSession.setLogger(capture, &logs);
        realSession.probeStartup(GetModuleHandleW(nullptr));
        check(realSession.stats().startupProbed, "real COM probeStartup completes safely");
        realSession.release();
    }

    SetEnvironmentVariableW(L"NOTNOW_FAKE_WINDOWS_BUILD", nullptr);
}
