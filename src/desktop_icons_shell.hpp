#pragma once
// The Explorer side of desktop_icons.hpp: finds the desktop's folder view and moves icons through IFolderView2.
#include "desktop_icons.hpp"
#include <commctrl.h>
#include <exdisp.h>
#include <map>
#include <shlobj.h>
#include <shobjidl.h>
namespace desktopicons {
inline HWND desktopListView() {
    auto find = [](HWND parent) -> HWND {
        auto view = FindWindowExW(parent, nullptr, L"SHELLDLL_DefView", nullptr);
        return view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr) : nullptr;
    };
    if (auto list = find(FindWindowW(L"Progman", nullptr))) return list;
    for (HWND w = FindWindowW(L"WorkerW", nullptr); w; w = FindWindowExW(nullptr, w, L"WorkerW", nullptr))
        if (auto list = find(w)) return list;
    return nullptr;
}
inline IFolderView2* desktopFolderView() {
    IShellWindows* windows = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)))) return nullptr;
    VARIANT location, empty;
    VariantInit(&location);
    VariantInit(&empty);
    location.vt = VT_I4;
    location.lVal = CSIDL_DESKTOP;
    long handle = 0;
    IDispatch* dispatch = nullptr;
    HRESULT hr = windows->FindWindowSW(&location, &empty, SWC_DESKTOP, &handle, SWFO_NEEDDISPATCH, &dispatch);
    windows->Release();
    if (hr != S_OK || !dispatch) return nullptr;
    IServiceProvider* provider = nullptr;
    hr = dispatch->QueryInterface(IID_PPV_ARGS(&provider));
    dispatch->Release();
    if (FAILED(hr) || !provider) return nullptr;
    IShellBrowser* browser = nullptr;
    hr = provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser));
    provider->Release();
    if (FAILED(hr) || !browser) return nullptr;
    IShellView* shellView = nullptr;
    hr = browser->QueryActiveShellView(&shellView);
    browser->Release();
    if (FAILED(hr) || !shellView) return nullptr;
    IFolderView2* folderView = nullptr;
    shellView->QueryInterface(IID_PPV_ARGS(&folderView));
    shellView->Release();
    return folderView;
}
// Returns true when the work was handled (moved, or nothing was in the way) and need not be repeated.
inline bool nudge(const RECT& monitor, const RECT& barRect, int thickness, panel::Edge edge) {
    auto list = desktopListView();
    auto folderView = desktopFolderView();
    if (!list || !folderView) {
        if (folderView) folderView->Release();
        return false;
    }
    RECT origin{};
    GetWindowRect(list, &origin);
    auto shifted = [&](RECT r) { OffsetRect(&r, -origin.left, -origin.top); return r; };
    (void)barRect; // the whole strip the panel reserves, as the work area does (an icon beside a short bar is still outside the work area)
    RECT actualBar = panel::band(monitor, thickness, edge);
    auto band = shifted(actualBar), work = shifted(panel::without(monitor, thickness, edge));
    LRESULT spacing = SendMessageW(list, LVM_GETITEMSPACING, FALSE, 0);
    SIZE cell{LOWORD(spacing), HIWORD(spacing)};
    int count = 0;
    bool handled = false;
    if (SUCCEEDED(folderView->ItemCount(SVGIO_ALLVIEW, &count)) && count > 0) {
        std::vector<Item> items;
        std::vector<PITEMID_CHILD> pidls;
        for (int i = 0; i < count; ++i) {
            PITEMID_CHILD pidl = nullptr;
            POINT point{};
            if (SUCCEEDED(folderView->Item(i, &pidl)) && SUCCEEDED(folderView->GetItemPosition(pidl, &point))) {
                items.push_back({point});
                pidls.push_back(pidl);
            } else if (pidl)
                ILFree(pidl);
        }
        if (plan(items, cell, band, work, edge)) {
            std::vector<PITEMID_CHILD> moving;
            std::vector<POINT> points;
            for (size_t i = 0; i < items.size(); ++i)
                if (items[i].move) {
                    moving.push_back(pidls[i]);
                    points.push_back(items[i].moved);
                }
            handled = SUCCEEDED(folderView->SelectAndPositionItems((UINT)moving.size(), (PCUITEMID_CHILD_ARRAY)moving.data(),
                                                                   points.data(), SVSI_POSITIONITEM));
        } else
            handled = true; // nothing touches the band
        for (auto pidl : pidls) ILFree(pidl);
    }
    folderView->Release();
    return handled;
}
struct Request {
    RECT monitor;
    RECT barRect;
    int thickness;
    panel::Edge edge;
    HMODULE self;
};
inline DWORD WINAPI nudgeThread(void* value) {
    auto request = (Request*)value;
    Sleep(400);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (nudge(request->monitor, request->barRect, request->thickness, request->edge)) {
            break;
        }
        Sleep(1000);
    }
    CoUninitialize();
    HMODULE self = request->self;
    delete request;
    if (self) FreeLibraryAndExitThread(self, 0);
    return 0;
}
inline void nudgePanel(const RECT& monitor, const RECT& barRect, int thickness, panel::Edge edge) {
    // One debounce per monitor: every screen has a bar of its own and all of them are looked at (every two seconds).
    static std::map<LONG, ULONGLONG> lastNudge;
    ULONGLONG now = GetTickCount64();
    auto& last = lastNudge[monitor.left * 31 + monitor.top];
    if (now - last < 500) return; // debounce rapid layout events
    last = now;

    wchar_t desk[64]{};
    DWORD n = 0;
    if (GetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", nullptr, 0) ||
        !GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desk, sizeof(desk), &n) || _wcsicmp(desk, L"Default"))
        return;
    auto request = new Request{monitor, barRect, thickness, edge, nullptr};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&nudgeThread, &request->self);
    HANDLE thread = CreateThread(nullptr, 0, nudgeThread, request, 0, nullptr);
    if (thread) CloseHandle(thread);
    else {
        if (request->self) FreeLibrary(request->self);
        delete request;
    }
}
inline void nudgeOnce(const RECT& monitor, int thickness, panel::Edge edge) {
    nudgePanel(monitor, RECT{}, thickness, edge);
}
} // namespace desktopicons
