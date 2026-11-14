#pragma once
// Brings the window of an agent session forward: the same way the panel's task buttons do it (activate(), which can take the focus
// where a plain SetForegroundWindow only flashes), and from another workspace the workspace is shown first.
#include "common.hpp"
#include "agents_model.hpp"
#include "agents_install.hpp"
namespace agentfiles {
inline void show(const agents::Record& r) {
    HWND w = (HWND)(UINT_PTR)r.window;
    if (!w || !IsWindow(w)) return;
    if (GetPropW(w, L"NotNow.Hidden") && !IsWindowVisible(w)) { // a terminal of another workspace: hidden by the tiling module
        int space = (int)(UINT_PTR)GetPropW(w, L"NotNow.Workspace") - 1;
        if (HWND controller = FindWindowW(L"NotNow.Controller", nullptr); controller && space >= 0) PostMessageW(controller, EV_COMMAND, Workspace + space, 0);
        // The workspace appears within a few frames: wait for the window on a thread of its own, then raise it.
        CreateThread(nullptr, 0, [](void* arg) -> DWORD {
            HWND target = (HWND)arg;
            for (int i = 0; i < 40 && IsWindow(target) && !IsWindowVisible(target); ++i) Sleep(50);
            if (IsWindow(target)) activate(target, true);
            return 0;
        }, w, 0, nullptr);
        return;
    }
    activate(w, true);
}
} // namespace agentfiles
