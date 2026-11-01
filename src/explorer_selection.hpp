#pragma once
// The file paths selected in a Windows Explorer window (top = its top-level window, focus = the control that had the focus) or on the
// desktop. Needs COM (apartment) on the calling thread. The tab that owns the focus is the one; folders are skipped by the caller.
#include "desktop_selection.hpp"
#include <windows.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <string>
#include <vector>
namespace explorersel {
inline std::vector<std::wstring> ofView(IDispatch* dispatch, HWND focus) {
    std::vector<std::wstring> paths;
    IServiceProvider* services = nullptr;
    if (FAILED(dispatch->QueryInterface(IID_PPV_ARGS(&services)))) return paths;
    IShellBrowser* browser = nullptr;
    if (SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) && browser) {
        IShellView* view = nullptr;
        HWND viewWindow = nullptr;
        if (SUCCEEDED(browser->QueryActiveShellView(&view)) && view) {
            IFolderView* folder = nullptr;
            if (SUCCEEDED(view->GetWindow(&viewWindow)) && viewWindow && (viewWindow == focus || IsChild(viewWindow, focus)) &&
                SUCCEEDED(view->QueryInterface(IID_PPV_ARGS(&folder)))) {
                IShellItemArray* items = nullptr;
                DWORD count = 0;
                if (SUCCEEDED(folder->Items(SVGIO_SELECTION, IID_PPV_ARGS(&items))) && items) {
                    items->GetCount(&count);
                    for (DWORD i = 0; i < count; ++i) {
                        IShellItem* item = nullptr;
                        PWSTR name = nullptr;
                        if (SUCCEEDED(items->GetItemAt(i, &item)) && item) {
                            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) paths.push_back(name);
                            CoTaskMemFree(name);
                            item->Release();
                        }
                    }
                    items->Release();
                }
                folder->Release();
            }
            view->Release();
        }
        browser->Release();
    }
    services->Release();
    return paths;
}
inline std::vector<std::wstring> get(HWND top, HWND focus) {
    std::vector<std::wstring> paths;
    wchar_t cls[64]{};
    GetClassNameW(top, cls, 64);
    if (desktopsel::isHost(cls)) return desktopsel::read(top); // the shell's own desktop: its view lives in NotNowDesktop.exe
    IShellWindows* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) return paths;
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) {
        VARIANT location, root;
        VariantInit(&location);
        VariantInit(&root);
        location.vt = VT_I4;
        location.lVal = CSIDL_DESKTOP;
        long found = 0;
        IDispatch* dispatch = nullptr;
        if (SUCCEEDED(shell->FindWindowSW(&location, &root, SWC_DESKTOP, &found, SWFO_NEEDDISPATCH, &dispatch)) && dispatch) {
            paths = ofView(dispatch, focus);
            dispatch->Release();
        }
    } else {
        long count = 0;
        shell->get_Count(&count);
        for (long i = 0; i < count && paths.empty(); ++i) {
            VARIANT index;
            VariantInit(&index);
            index.vt = VT_I4;
            index.lVal = i;
            IDispatch* dispatch = nullptr;
            if (FAILED(shell->Item(index, &dispatch)) || !dispatch) continue;
            IWebBrowser2* browser = nullptr;
            if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&browser)))) {
                SHANDLE_PTR handle = 0;
                if (SUCCEEDED(browser->get_HWND(&handle)) && (HWND)handle == top) paths = ofView(dispatch, focus);
                browser->Release();
            }
            dispatch->Release();
        }
    }
    shell->Release();
    return paths;
}
} // namespace explorersel
