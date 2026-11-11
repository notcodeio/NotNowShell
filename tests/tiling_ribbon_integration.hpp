#pragma once

static void ribbonIntegration(HWND controller, const std::wstring& config, const std::vector<HWND>& windows) {
    auto old = ini(config.c_str(),L"windows",L"layout");
    PostMessageW(locate(L"NotNow.Panel"),WM_RBUTTONUP,MK_RBUTTON,MAKELPARAM(1,1));
    HWND menu=nullptr;
    check(until([&]{menu=locate(L"NotNow.Menu");return menu&&IsWindowVisible(menu);}),"the real panel menu opens");
    SendMessageW(menu,WM_KEYDOWN,VK_HOME,0); // "Layout >" is the first row of the short panel menu (8.11.2026)
    PostMessageW(menu,WM_KEYDOWN,VK_RIGHT,0);
    HWND submenu=nullptr;
    check(until([&]{submenu=locate(L"NotNow.Menu");return submenu&&submenu!=menu&&IsWindowVisible(submenu);}),"native-styled layout submenu opens");
    { // owner, R7 (11.11.2026): four simple layouts; ribbon, smart and groups are listed only while one of them is in force
        IAccessible* list=nullptr;
        bool offered=false;
        LONG count=0;
        if(SUCCEEDED(AccessibleObjectFromWindow(submenu,OBJID_CLIENT,IID_IAccessible,(void**)&list))&&list){
            list->get_accChildCount(&count);
            for(LONG id=1;id<=count;++id){
                VARIANT child{};child.vt=VT_I4;child.lVal=id;
                BSTR name=nullptr;
                if(SUCCEEDED(list->get_accName(child,&name))&&name){
                    std::wstring text(name,SysStringLen(name));
                    // the layout in force (smart here, set earlier in the run) stays listed and ticked; the other two must not be
                    offered|=(text==tr::get(tr::RibbonLayout)&&old!=L"ribbon")||(text==tr::get(tr::GroupsLayout)&&old!=L"groups")||
                             (text==tr::get(tr::MenuLayoutSmart)&&old!=L"smart");
                }
                SysFreeString(name);
            }
            list->Release();
        }
        check(count>=4&&!offered,"the layout submenu offers the four simple layouts and only the experimental one in force");
    }
    SendMessageW(submenu,WM_KEYDOWN,VK_ESCAPE,0);
    SendMessageW(menu,WM_KEYDOWN,VK_ESCAPE,0);
    check(until([&]{auto open=locate(L"NotNow.Menu");return !open||!IsWindowVisible(open);}),"the panel menu closes");
    SendMessageW(controller,EV_COMMAND,LayoutRibbon,0); // the experimental layout, chosen by command as the groups test does
    HWND parked=nullptr;
    check(until([&]{
        for(auto window:windows) if(IsIconic(window)&&GetPropW(window,L"NotNow.RibbonParked")) parked=window;
        return ini(config.c_str(),L"windows",L"layout")==L"ribbon"&&parked;
    }),"real controller enters opt-in ribbon and parks off-view foreign window");
    for(auto window:windows) check(IsWindowVisible(window)&&!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW),
        "ribbon keeps normal foreign task visibility");
    // The taskbar restores a window and activates it; a restore that leaves the activation where it was lets the foreground
    // hand-off after the park (to another column) re-select that column and park this window again.
    ShowWindowAsync(parked,SW_RESTORE);
    SetForegroundWindow(parked);
    auto revealed=until([&]{return !IsIconic(parked)&&!GetPropW(parked,L"NotNow.RibbonParked")&&!GetPropW(parked,L"NotNow.Floating");});
    if(!revealed) for(auto window:windows) std::cerr << "ribbon restore diagnostic hwnd=" << window << " selected=" << (window==parked)
        << " iconic=" << IsIconic(window) << " visible=" << IsWindowVisible(window) << " owned=" << GetPropW(window,L"NotNow.RibbonParked")
        << " floating=" << GetPropW(window,L"NotNow.Floating") << " managed=" << GetPropW(window,L"NotNow.Managed") << std::endl;
    check(revealed,
        "real native restore event reveals ribbon window without synthetic refresh");
    PostMessageW(controller,EV_COMMAND,Launch,0);
    check(until([]{return IsWindowVisible(locate(L"NotNow.Launcher"))!=0;}),"ribbon navigation available without task focus");
    auto query=GetDlgItem(locate(L"NotNow.Launcher"),1);
    SendMessageW(query,WM_SETTEXT,0,LPARAM(tr::get(tr::RibbonNext)));
    PostMessageW(query,WM_KEYDOWN,VK_RETURN,0);
    check(until([&]{return IsIconic(parked)&&GetPropW(parked,L"NotNow.RibbonParked");}),
        "localized launcher next action advances actual ribbon viewport");
    SendMessageW(controller,EV_COMMAND,LayoutMaster,0);
    check(until([&]{for(auto window:windows)if(IsIconic(window)||GetPropW(window,L"NotNow.RibbonParked"))return false;return true;}),
        "mode exit restores manager-minimized foreign windows");
    SendMessageW(controller,EV_COMMAND,old==L"smart" ? LayoutSmart : LayoutMaster,0);
    check(until([&]{return ini(config.c_str(),L"windows",L"layout")==old;}),"ribbon test returns to original selected mode");
}
