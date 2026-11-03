#pragma once
// Keep the application behind a native owned dialog / short foreground hand-off. A shell staging HWND is not
// a switch to another application; treating it as one made the panel reverse halfway through a maximize.
#include <windows.h>
#include <cwchar>
namespace foregroundcontext {
class State {
    HWND window=nullptr;
    DWORD pid=0,tid=0;
    HWND lastCandidate=nullptr;
    ULONGLONG lastLookAt=0;
    HWND retained() {
        DWORD p=0;auto t=GetWindowThreadProcessId(window,&p);
        if(!window||p!=pid||t!=tid||!IsWindowVisible(window)||IsIconic(window))clear();
        return window;
    }
  public:
    void clear() { window=nullptr;pid=tid=0;lastCandidate=nullptr; }
    // observe() for a caller that asks many times a second (the panel's auto-hide poll): the same candidate within `ms` gives the
    // answer of the last full look, which costs a dozen window calls.
    HWND observeCached(HWND candidate, ULONGLONG ms) {
        ULONGLONG now = GetTickCount64();
        if (candidate && candidate == lastCandidate && now - lastLookAt < ms) return window;
        lastCandidate = candidate;
        lastLookAt = now;
        return observe(candidate);
    }
    HWND observe(HWND candidate) {
        if(!candidate)return retained();
        wchar_t cls[128]{};GetClassNameW(candidate,cls,128);
        if(!wcscmp(cls,L"ForegroundStaging")||!wcscmp(cls,L"XamlExplorerHostIslandWindow"))return retained();
        DWORD p=0;GetWindowThreadProcessId(candidate,&p);
        if(p==GetCurrentProcessId()&&((!wcsncmp(cls,L"NotNow Shell.",10)&&(GetWindowLongPtrW(candidate,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))||!wcscmp(cls,L"Shell_TrayWnd")))return retained();
        if(!wcscmp(cls,L"Progman")||!wcscmp(cls,L"WorkerW")){clear();return nullptr;}
        auto root=GetAncestor(candidate,GA_ROOTOWNER);
        if(!root||!IsWindowVisible(root))root=candidate;
        if(!IsWindowVisible(root)||IsIconic(root)){clear();return nullptr;}
        window=root;tid=GetWindowThreadProcessId(root,&pid);return window;
    }
};
} // namespace foregroundcontext
