#pragma once
#include "../src/task_notifications.hpp"
template<class Check> void runTaskNotificationTests(Check check) {
    auto window=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"Task notification fixture",WS_POPUP,0,0,20,20,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    check(window!=nullptr,"notification state has an owned hidden native window");
    tasknotify::Store state;
    state.shell(HSHELL_FLASH,window,nullptr);
    check(state.get(window)&&state.get(window)->attention,"a native flash requests visible task attention");
    state.shell(HSHELL_REDRAW,window,nullptr);
    check(state.get(window)->attention,"the attention indicator survives a title redraw until the user sees the window");
    auto icon=CopyIcon(LoadIconW(nullptr,IDI_WARNING));
    check(icon&&state.setOverlay(window,icon),"an application overlay is accepted");
    DestroyIcon(icon);
    auto saved=state.get(window)->overlay;
    auto probe=saved?CopyIcon(saved):nullptr;
    bool valid=probe!=nullptr;
    if(probe)DestroyIcon(probe);
    check(valid,"the borrowed overlay was copied before the application's icon was freed");
    state.shell(HSHELL_WINDOWACTIVATED,window,window);
    check(!state.get(window)->attention&&state.get(window)->overlay,"activation clears attention but preserves the application's unread overlay");
    check(state.setOverlay(window,nullptr)&&!state.get(window)->overlay,"only the application clears its overlay through SetOverlayIcon(null)");
    state.shell(HSHELL_FLASH,window,window);
    check(!state.get(window)->attention,"a focused window does not gain an artificial unread dot");
    state.shell(HSHELL_FLASH,window,nullptr);
    state.shell(HSHELL_WINDOWDESTROYED,window,nullptr);
    check(!state.get(window),"destroy notification removes the state before an HWND can be reused");
    state.shell(HSHELL_FLASH,window,nullptr);
    DestroyWindow(window);state.prune();
    check(!state.get(window),"missed destroy events are removed by native identity pruning");
    check(!state.setOverlay(nullptr,nullptr),"invalid overlay targets are rejected");
}
