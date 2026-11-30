#pragma once
#include "../src/window_ghost.hpp"
#include "../src/recovery.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>

namespace noredir_tests {

struct DCompHarness {
    ID3D11Device* d3d = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGIFactory2* factory = nullptr;
    IDCompositionDevice* dcomp = nullptr;

    bool init() {
        D3D_FEATURE_LEVEL fl{};
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                     0, D3D11_SDK_VERSION, &d3d, &fl, &ctx)))
            if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                         0, D3D11_SDK_VERSION, &d3d, &fl, &ctx)))
                return false;
        IDXGIDevice* dxgi = nullptr;
        if (FAILED(d3d->QueryInterface(IID_PPV_ARGS(&dxgi))) || !dxgi) return false;
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter) {
            adapter->GetParent(IID_PPV_ARGS(&factory));
            adapter->Release();
        }
        DCompositionCreateDevice(dxgi, IID_PPV_ARGS(&dcomp));
        dxgi->Release();
        return factory && dcomp;
    }

    ~DCompHarness() {
        if (dcomp) dcomp->Release();
        if (factory) factory->Release();
        if (ctx) ctx->Release();
        if (d3d) d3d->Release();
    }
};

struct DCompWin {
    DCompHarness* gfx = nullptr;
    HWND hwnd = nullptr;
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;
    IDXGISwapChain1* swap = nullptr;
    int sizeCount = 0;
    int paintCount = 0;
    int presentCount = 0;
    float color[4] = {0.f, 0.85f, 0.25f, 1.f};

    void draw() {
        if (!swap || !gfx) return;
        if (cloak::cloakedNow(hwnd)) return;
        ID3D11Texture2D* tex = nullptr;
        if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&tex))) || !tex) return;
        ID3D11RenderTargetView* rtv = nullptr;
        if (SUCCEEDED(gfx->d3d->CreateRenderTargetView(tex, nullptr, &rtv)) && rtv) {
            gfx->ctx->ClearRenderTargetView(rtv, color);
            rtv->Release();
            swap->Present(1, 0);
            gfx->dcomp->Commit();
            ++presentCount;
        }
        tex->Release();
    }

    void resize(int w, int h) {
        if (w <= 0 || h <= 0 || !visual || !gfx) return;
        if (swap) swap->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0);
        else {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = (UINT)w;
            desc.Height = (UINT)h;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            gfx->factory->CreateSwapChainForComposition(gfx->d3d, &desc, nullptr, &swap);
            visual->SetContent(swap);
            gfx->dcomp->Commit();
        }
    }

    void reset() {
        if (swap) { swap->Release(); swap = nullptr; }
        if (visual) { visual->Release(); visual = nullptr; }
        if (target) { target->Release(); target = nullptr; }
    }
};

struct GdiWin {
    int sizeCount = 0;
    int paintCount = 0;
};

inline LRESULT CALLBACK dcompProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    auto* st = (DCompWin*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        st = (DCompWin*)((CREATESTRUCTW*)b)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)st);
        st->hwnd = w;
    }
    if (st && m == WM_SIZE) {
        int cw = LOWORD(b), ch = HIWORD(b);
        if (cw > 0 && ch > 0 && st->visual) {
            ++st->sizeCount;
            st->resize(cw, ch);
            InvalidateRect(w, nullptr, FALSE);
        }
    }
    if (st && m == WM_PAINT) {
        PAINTSTRUCT ps{};
        BeginPaint(w, &ps);
        ++st->paintCount;
        st->draw();
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}

inline LRESULT CALLBACK gdiProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    auto* st = (GdiWin*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        st = (GdiWin*)((CREATESTRUCTW*)b)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)st);
    }
    if (st && m == WM_SIZE) {
        ++st->sizeCount;
        InvalidateRect(w, nullptr, TRUE);
    }
    if (st && m == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        RECT rc{};
        GetClientRect(w, &rc);
        HBRUSH br = CreateSolidBrush(RGB(25, 115, 242));
        FillRect(dc, &rc, br);
        DeleteObject(br);
        ++st->paintCount;
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}

inline void pumpMs(int ms) {
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
}

} // namespace noredir_tests

template <typename Check>
inline void runNoRedirMatrixTests(Check& check) {
    noredir_tests::DCompHarness gfx;
    check(gfx.init(), "noredir matrix: DirectComposition/DXGI harness initialized");

    WNDCLASSW wc1{};
    wc1.lpfnWndProc = noredir_tests::dcompProc;
    wc1.hInstance = GetModuleHandleW(nullptr);
    wc1.lpszClassName = L"NotNow.Test.DCompNoRedir";
    RegisterClassW(&wc1);

    WNDCLASSW wc2{};
    wc2.lpfnWndProc = noredir_tests::gdiProc;
    wc2.hInstance = GetModuleHandleW(nullptr);
    wc2.lpszClassName = L"NotNow.Test.GdiControl";
    RegisterClassW(&wc2);

    // 1. Matrix across {same, small, large} x {cloaked, hidden} x {SetWindowPos, SetWindowPlacement}
    // verifies uncloakWindow -> refreshNoRedirection -> place restores frame commits cleanly in a single pass.
    for (int sz : {0, 1, 2}) {
        for (int state : {1, 2}) {
            for (int api : {0, 1}) {
                noredir_tests::DCompWin dc{};
                dc.gfx = &gfx;
                HWND w = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, wc1.lpszClassName, L"DC",
                                         WS_POPUP, 100, 100, 260, 200, nullptr, nullptr, wc1.hInstance, &dc);
                check(w != nullptr, "noredir matrix: DComp window created");
                gfx.dcomp->CreateTargetForHwnd(w, TRUE, &dc.target);
                gfx.dcomp->CreateVisual(&dc.visual);
                dc.target->SetRoot(dc.visual);
                dc.resize(260, 200);
                dc.draw();
                ShowWindow(w, SW_SHOWNOACTIVATE);
                noredir_tests::pumpMs(40);
                dc.paintCount = dc.sizeCount = dc.presentCount = 0;

                if (state == 1) {
                    SetPropW(w, cloak::WorkspaceMark, (HANDLE)(UINT_PTR)GetCurrentProcessId());
                    BOOL on = TRUE;
                    DwmSetWindowAttribute(w, cloak::DwmCloakAttr, &on, sizeof(on));
                } else {
                    ShowWindow(w, SW_HIDE);
                }
                noredir_tests::pumpMs(25);

                int newW = sz == 0 ? 260 : sz == 1 ? 272 : 540;
                int newH = sz == 0 ? 200 : sz == 1 ? 208 : 420;
                if (state == 1) cloak::uncloakWindow(w, cloak::WorkspaceMark);
                else {
                    ShowWindowAsync(w, SW_SHOWNA);
                    cloak::refreshNoRedirection(w);
                }
                if (api == 0) {
                    SetWindowPos(w, HWND_TOP, 100, 100, newW, newH, SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                } else {
                    WINDOWPLACEMENT wp{sizeof(wp)};
                    GetWindowPlacement(w, &wp);
                    wp.showCmd = SW_SHOWNOACTIVATE;
                    wp.flags |= WPF_ASYNCWINDOWPLACEMENT;
                    wp.rcNormalPosition = {100, 100, 100 + newW, 100 + newH};
                    SetWindowPlacement(w, &wp);
                }
                noredir_tests::pumpMs(60);

                RECT got{};
                GetWindowRect(w, &got);
                check(got.right - got.left == newW && got.bottom - got.top == newH && !cloak::cloakedNow(w),
                      "noredir matrix: geometry and uncloak restored");
                check(dc.presentCount >= 1 && dc.sizeCount == (sz == 0 ? 0 : 1),
                      "noredir matrix: DirectComposition presents after restore without w+1 resize thrash");
                dc.reset();
                DestroyWindow(w);
            }
        }
    }

    // 2. winghost::finish/settle (place while cloaked -> uncloak in settle) wakes WS_EX_NOREDIRECTIONBITMAP cleanly;
    // clipTo skips SetWindowRgn on WS_EX_NOREDIRECTIONBITMAP while clipping the control GDI window normally.
    {
        noredir_tests::DCompWin dc{};
        dc.gfx = &gfx;
        HWND wDc = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, wc1.lpszClassName, L"DCGlide",
                                   WS_POPUP, 100, 100, 260, 200, nullptr, nullptr, wc1.hInstance, &dc);
        gfx.dcomp->CreateTargetForHwnd(wDc, TRUE, &dc.target);
        gfx.dcomp->CreateVisual(&dc.visual);
        dc.target->SetRoot(dc.visual);
        dc.resize(260, 200);
        dc.draw();
        ShowWindow(wDc, SW_SHOWNOACTIVATE);
        noredir_tests::pumpMs(30);
        dc.paintCount = dc.sizeCount = dc.presentCount = 0;

        RECT clipBox{100, 100, 150, 150};
        winghost::clipTo(wDc, clipBox);
        check(!GetPropW(wDc, cloak::ClipMark), "noredir: clipTo skips SetWindowRgn on WS_EX_NOREDIRECTIONBITMAP");

        SetPropW(wDc, cloak::MotionMark, (HANDLE)(UINT_PTR)GetCurrentProcessId());
        BOOL on = TRUE;
        DwmSetWindowAttribute(wDc, cloak::DwmCloakAttr, &on, sizeof(on));
        SetWindowPos(wDc, nullptr, 100, 100, 460, 360, SWP_NOACTIVATE | SWP_NOZORDER | SWP_ASYNCWINDOWPOS);
        noredir_tests::pumpMs(30);
        check(dc.presentCount == 0, "noredir settle baseline: occluded DComp skipped present while cloaked");
        cloak::uncloakWindow(wDc, cloak::MotionMark);
        noredir_tests::pumpMs(50);
        check(dc.presentCount >= 1 && !cloak::cloakedNow(wDc),
              "noredir: uncloakWindow wakes WS_EX_NOREDIRECTIONBITMAP presentation even after pre-uncloak resize");
        dc.reset();
        DestroyWindow(wDc);

        noredir_tests::GdiWin gc{};
        HWND wGdi = CreateWindowExW(WS_EX_TOOLWINDOW, wc2.lpszClassName, L"GdiCtrl", WS_POPUP | WS_VISIBLE,
                                    100, 100, 260, 200, nullptr, nullptr, wc2.hInstance, &gc);
        winghost::clipTo(wGdi, clipBox);
        check(GetPropW(wGdi, cloak::ClipMark) != nullptr, "control GDI window still accepts clipTo region");
        cloak::clearClip(wGdi);
        DestroyWindow(wGdi);
    }

    // 3. Tray-hidden (invisible) WS_EX_NOREDIRECTIONBITMAP window stays hidden on uncloakWindow (hiddenEvent safety).
    {
        noredir_tests::DCompWin dc{};
        dc.gfx = &gfx;
        HWND wTray = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, wc1.lpszClassName, L"TrayHidden",
                                     WS_POPUP, 100, 100, 200, 150, nullptr, nullptr, wc1.hInstance, &dc);
        gfx.dcomp->CreateTargetForHwnd(wTray, TRUE, &dc.target);
        gfx.dcomp->CreateVisual(&dc.visual);
        dc.target->SetRoot(dc.visual);
        SetPropW(wTray, cloak::WorkspaceMark, (HANDLE)(UINT_PTR)GetCurrentProcessId());
        cloak::uncloakWindow(wTray, cloak::WorkspaceMark);
        noredir_tests::pumpMs(30);
        check(!IsWindowVisible(wTray), "uncloakWindow does not reveal an already-hidden WS_EX_NOREDIRECTIONBITMAP window");
        dc.reset();
        DestroyWindow(wTray);
    }

    UnregisterClassW(wc1.lpszClassName, wc1.hInstance);
    UnregisterClassW(wc2.lpszClassName, wc2.hInstance);
}
