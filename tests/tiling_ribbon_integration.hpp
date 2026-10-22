#pragma once

static void ribbonIntegration(HWND controller, const std::wstring& config, const std::vector<HWND>& windows) {
    auto old = ini(config.c_str(),L"windows",L"layout");
    PostMessageW(locate(L"Shellarchy.Panel"),WM_RBUTTONUP,MK_RBUTTON,MAKELPARAM(1,1));
    HWND menu=nullptr;
    check(until([&]{menu=locate(L"Shellarchy.Menu");return menu&&IsWindowVisible(menu);}),"ribbon is available from real panel layout menu");
    SendMessageW(menu,WM_KEYDOWN,VK_HOME,0);
    SendMessageW(menu,WM_KEYDOWN,VK_DOWN,0); SendMessageW(menu,WM_KEYDOWN,VK_DOWN,0);
    PostMessageW(menu,WM_KEYDOWN,VK_RIGHT,0);
    HWND submenu=nullptr;
    check(until([&]{submenu=locate(L"Shellarchy.Menu");return submenu&&submenu!=menu&&IsWindowVisible(submenu);}),"native-styled layout submenu opens");
    SendMessageW(submenu,WM_KEYDOWN,VK_HOME,0);
    for(int index=0;index<5;++index) SendMessageW(submenu,WM_KEYDOWN,VK_DOWN,0);
    SendMessageW(submenu,WM_KEYDOWN,VK_RETURN,0);
    HWND parked=nullptr;
    check(until([&]{
        for(auto window:windows) if(IsIconic(window)&&GetPropW(window,L"Shellarchy.RibbonParked")) parked=window;
        return ini(config.c_str(),L"windows",L"layout")==L"ribbon"&&parked;
    }),"real controller enters opt-in ribbon and parks off-view foreign window");
    for(auto window:windows) check(IsWindowVisible(window)&&!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW),
        "ribbon keeps normal foreign task visibility");
    // The taskbar restores a window and activates it; a restore that leaves the activation where it was lets the foreground
    // hand-off after the park (to another column) re-select that column and park this window again.
    ShowWindowAsync(parked,SW_RESTORE);
    auto revealed=until([&]{return !IsIconic(parked)&&!GetPropW(parked,L"Shellarchy.RibbonParked")&&!GetPropW(parked,L"Shellarchy.Floating");});
    if(!revealed) for(auto window:windows) std::cerr << "ribbon restore diagnostic hwnd=" << window << " selected=" << (window==parked)
        << " iconic=" << IsIconic(window) << " visible=" << IsWindowVisible(window) << " owned=" << GetPropW(window,L"Shellarchy.RibbonParked")
        << " floating=" << GetPropW(window,L"Shellarchy.Floating") << " managed=" << GetPropW(window,L"Shellarchy.Managed") << std::endl;
    check(revealed,
        "real native restore event reveals ribbon window without synthetic refresh");
    PostMessageW(controller,EV_COMMAND,Launch,0);
    check(until([]{return IsWindowVisible(locate(L"Shellarchy.Launcher"))!=0;}),"ribbon navigation available without task focus");
    auto query=GetDlgItem(locate(L"Shellarchy.Launcher"),1);
    SendMessageW(query,WM_SETTEXT,0,LPARAM(tr::get(tr::RibbonNext)));
    PostMessageW(query,WM_KEYDOWN,VK_RETURN,0);
    check(until([&]{return IsIconic(parked)&&GetPropW(parked,L"Shellarchy.RibbonParked");}),
        "localized launcher next action advances actual ribbon viewport");
    SendMessageW(controller,EV_COMMAND,LayoutMaster,0);
    check(until([&]{for(auto window:windows)if(IsIconic(window)||GetPropW(window,L"Shellarchy.RibbonParked"))return false;return true;}),
        "mode exit restores manager-minimized foreign windows");
    SendMessageW(controller,EV_COMMAND,old==L"smart" ? LayoutSmart : LayoutMaster,0);
    check(until([&]{return ini(config.c_str(),L"windows",L"layout")==old;}),"ribbon test returns to original selected mode");
}
