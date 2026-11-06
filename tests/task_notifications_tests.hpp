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
    {   // TaskbarButtonCreated: an application that started before us sets its unread badge again when it receives it
        auto w3=CreateWindowExW(0,L"STATIC",L"Button announce fixture",WS_POPUP,0,0,20,20,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        UINT created=RegisterWindowMessageW(L"TaskbarButtonCreated");
        tasknotify::announceButton(w3);
        MSG msg{};bool got=false;
        for(int i=0;i<50&&!got;++i){got=PeekMessageW(&msg,w3,created,created,PM_REMOVE)!=0;if(!got)Sleep(10);}
        check(got,"a window is told that its taskbar button exists");
        tasknotify::announceButton(nullptr);tasknotify::announceButton((HWND)(UINT_PTR)0x7fff7);
        check(true,"announcing to a missing window is harmless");
        DestroyWindow(w3);
    }
    {   // ITaskbarList3 progress: state and value arrive as separate messages (values scaled to 65535, as measured)
        auto w2=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"Progress fixture",WS_POPUP,0,0,20,20,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        tasknotify::Store p;
        p.setProgressState(w2,tasknotify::NoProgress);
        check(!p.get(w2),"clearing progress of a window that has none creates no state");
        p.setProgressState(w2,tasknotify::Normal);p.setProgressValue(w2,0x4ccc);
        check(p.get(w2)&&p.get(w2)->progress==tasknotify::Normal&&p.get(w2)->value>.29f&&p.get(w2)->value<.31f,"30 percent of progress is kept as 0.3");
        p.setProgressState(w2,tasknotify::Indeterminate);
        check(p.anyIndeterminate(),"an indeterminate bar asks for animation frames");
        p.setProgressState(w2,tasknotify::Error);
        check(!p.anyIndeterminate()&&p.get(w2)->progress==tasknotify::Error&&p.get(w2)->value>.29f,"the error state keeps the value");
        p.setProgressValue(w2,0xFFFFFF);
        check(p.get(w2)->value==1.f,"a value above the scale is clamped");
        p.setProgressState(w2,tasknotify::NoProgress);
        check(p.get(w2)->progress==tasknotify::NoProgress&&p.get(w2)->value==0.f,"no-progress clears the bar");
        DestroyWindow(w2);
    }
}
