#pragma once

static std::wstring groupAccessibleName(IAccessible* object,LONG id) {
    VARIANT child{};child.vt=VT_I4;child.lVal=id;
    BSTR text=nullptr;object->get_accName(child,&text);
    std::wstring result=text?text:L"";SysFreeString(text);return result;
}
static void groupPopupChoose(tr::Id expected,const std::wstring& caption) {
    IAccessible* menu=nullptr;
    LONG choice=0;
    check(until([&] {
        if(menu){menu->Release();menu=nullptr;}
        auto window=locate(L"NotNow.Menu");
        if(!window||!IsWindowVisible(window)||FAILED(AccessibleObjectFromWindow(window,OBJID_CLIENT,IID_IAccessible,(void**)&menu)))return false;
        LONG count=0;menu->get_accChildCount(&count);
        bool correct=false;choice=0;
        for(LONG id=1;id<=count;++id) {
            auto label=groupAccessibleName(menu,id);
            if(label==tr::get(expected,false)||label==tr::get(expected,true))correct=true;
            if(label==caption)choice=id;
        }
        return correct&&choice;
    }),"actual group chooser exposes requested localized step and window");
    VARIANT child{};child.vt=VT_I4;child.lVal=choice;
    check(SUCCEEDED(menu->accDoDefaultAction(child)),"actual popup selection accepted through marshaled MSAA");menu->Release();
}
static void groupPopupAction(tr::Id label) {
    IAccessible* menu=nullptr;LONG choice=0;
    check(until([&] {
        if(menu){menu->Release();menu=nullptr;}
        std::vector<HWND> menuWindows;
        EnumWindows([](HWND w, LPARAM data) -> BOOL {
            wchar_t name[64]{};
            GetClassNameW(w, name, 64);
            if (!wcscmp(name, L"NotNow.Menu") && IsWindowVisible(w))
                ((std::vector<HWND>*)data)->push_back(w);
            return TRUE;
        }, (LPARAM)&menuWindows);
        for (auto window : menuWindows) {
            if (FAILED(AccessibleObjectFromWindow(window, OBJID_CLIENT, IID_IAccessible, (void**)&menu))) continue;
            LONG count = 0; menu->get_accChildCount(&count); choice = 0;
            for (LONG id = 1; id <= count; ++id) {
                auto text = groupAccessibleName(menu, id);
                if (text == tr::get(label, false) || text == tr::get(label, true)) choice = id;
            }
            if (choice != 0) return true;
            menu->Release(); menu = nullptr;
        }
        return false;
    }),"real panel menu exposes explicit group action");
    VARIANT child{};child.vt=VT_I4;child.lVal=choice;
    check(SUCCEEDED(menu->accDoDefaultAction(child)),"real panel group action opens native chooser");menu->Release();
}
static void groupChoosePair(HWND controller,const std::vector<HWND>& windows,bool launcher) {
    wchar_t first[160]{},second[160]{};GetWindowTextW(windows[0],first,160);GetWindowTextW(windows[1],second,160);
    auto source=L"Group source "+std::to_wstring(GetCurrentProcessId());
    auto target=L"Group target "+std::to_wstring(GetCurrentProcessId());
    SetWindowTextW(windows[0],source.c_str());SetWindowTextW(windows[1],target.c_str());
    if(launcher) {
        PostMessageW(controller,EV_COMMAND,Launch,0);
        check(until([]{auto window=locate(L"NotNow.Launcher");return window&&IsWindowVisible(window);}),"launcher-only group action opens actual launcher");
        auto query=GetDlgItem(locate(L"NotNow.Launcher"),1);
        SendMessageW(query,WM_SETTEXT,0,(LPARAM)tr::get(tr::GroupJoinWith,false));
        PostMessageW(query,WM_KEYDOWN,VK_RETURN,0);
    } else {
        PostMessageW(locate(L"NotNow.Panel"),WM_RBUTTONUP,MK_RBUTTON,MAKELPARAM(1,1));
        HWND panelMenu=nullptr;
        check(until([&]{panelMenu=locate(L"NotNow.Menu");return panelMenu&&IsWindowVisible(panelMenu);}),"panel menu opens");
        SendMessageW(panelMenu,WM_KEYDOWN,VK_HOME,0); // "Layout >" is first row of panel menu
        PostMessageW(panelMenu,WM_KEYDOWN,VK_RIGHT,0); // open submenu
        groupPopupAction(tr::GroupJoinWith);
    }
    groupPopupChoose(tr::GroupPickSource,source);
    groupPopupChoose(tr::GroupPickTarget,target);
    check(until([&]{return IsIconic(windows[1])&&GetPropW(windows[1],L"NotNow.RibbonParked")&&!IsIconic(windows[0]);}),
          "actual two-step chooser groups intended foreign windows");
    SetWindowTextW(windows[0],first);SetWindowTextW(windows[1],second);
}

static void groupsIntegration(HWND controller,const std::wstring& config,const std::vector<HWND>& windows) {
    auto old=ini(config.c_str(),L"windows",L"layout");
    SendMessageW(controller,EV_COMMAND,LayoutGroups,0);
    check(until([&]{return ini(config.c_str(),L"windows",L"layout")==L"groups";}),"real core accepts private group adapter mode");
    groupChoosePair(controller,windows,false);
    check(until([&]{return IsIconic(windows[1])&&GetPropW(windows[1],L"NotNow.RibbonParked")&&!IsIconic(windows[0]);}),
          "real module groups foreign clients with owned native minimization");
    for(auto window:windows)check(IsWindowVisible(window)&&!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW),
          "native group leaves ordinary foreign task visibility intact");
    HWND strip=nullptr;
    check(until([&]{strip=locate(L"NotNow.GroupTabs");return strip&&IsWindowVisible(strip);}),"real panel creates group strip over reserved header");
    IAccessible* tabs=nullptr;
    check(SUCCEEDED(AccessibleObjectFromWindow(strip,OBJID_CLIENT,IID_IAccessible,(void**)&tabs))&&tabs,"foreign accessibility client reaches actual group strip");
    VARIANT tab{};tab.vt=VT_I4;tab.lVal=1;
    check(SUCCEEDED(tabs->accDoDefaultAction(tab))&&until([&]{return !IsIconic(windows[1])&&IsIconic(windows[0]);}),
          "actual MSAA group tab switches foreign windows through generation-checked core bridge");
    ShowWindowAsync(windows[0],SW_SHOWNOACTIVATE);
    check(until([&]{return !IsIconic(windows[0])&&!GetPropW(windows[0],L"NotNow.RibbonParked")&&IsIconic(windows[1]);}),
          "native restore after UI selection reveals the other group member");
    check(SUCCEEDED(tabs->accDoDefaultAction(tab))&&until([&]{return !IsIconic(windows[1])&&IsIconic(windows[0]);}),
          "retained accessible strip follows current membership without stale DLL callback");
    ShowWindowAsync(windows[1],SW_SHOWNOACTIVATE);
    check(until([&]{return !IsIconic(windows[1])&&!GetPropW(windows[1],L"NotNow.RibbonParked")&&
        !GetPropW(windows[1],L"NotNow.Floating")&&IsIconic(windows[0])&&GetPropW(windows[0],L"NotNow.RibbonParked");}),
          "actual WinEvent native restore selects foreign group tab without synthetic event");
    SendMessageW(controller,EV_COMMAND,MinimizeManaged,(LPARAM)windows[1]);
    check(until([&]{return IsIconic(windows[1])&&!GetPropW(windows[1],L"NotNow.RibbonParked")&&!IsIconic(windows[0]);}),
          "genuine user minimize selects remaining tab without silently restoring minimized member");
    check(until([&]{VARIANT state{};auto result=tabs->get_accState(tab,&state);
        bool actionable=SUCCEEDED(result)&&state.vt==VT_I4&&!(state.lVal&STATE_SYSTEM_UNAVAILABLE);VariantClear(&state);return actionable;}),
          "marshaled accessibility keeps genuinely minimized tab actionable");
    check(SUCCEEDED(tabs->accDoDefaultAction(tab))&&until([&]{return !IsIconic(windows[1])&&!GetPropW(windows[1],L"NotNow.RibbonParked")&&IsIconic(windows[0]);}),
          "actual accessible tab explicitly restores user minimized foreign window");
    SendMessageW(controller,EV_COMMAND,GroupDissolve,(LPARAM)windows[1]);
    check(until([&]{return !IsIconic(windows[0])&&!IsIconic(windows[1])&&!GetPropW(windows[0],L"NotNow.RibbonParked");}),
          "real group dissolve restores off-tab foreign task");
    check(until([&]{return !locate(L"NotNow.GroupTabs");})&&FAILED(tabs->accDoDefaultAction(tab)),"dissolved group disconnects retained accessible strip lifetime");
    tabs->Release();
    SendMessageW(controller,EV_COMMAND,UndoTiling,(LPARAM)windows[1]);
    check(until([&]{return IsIconic(windows[0])&&GetPropW(windows[0],L"NotNow.RibbonParked")&&!IsIconic(windows[1]);}),
          "real controller undo restores group transaction");
    SendMessageW(controller,EV_COMMAND,MinimizeManaged,(LPARAM)windows[2]);
    check(until([&]{return IsIconic(windows[2])&&!GetPropW(windows[2],L"NotNow.RibbonParked");}),"group lifecycle fixture has genuine user minimize");
    SendMessageW(controller,EV_COMMAND,ToggleTile,0);
    check(until([&]{return !IsIconic(windows[0])&&!GetPropW(windows[0],L"NotNow.RibbonParked")&&IsIconic(windows[2]);}),
          "real core pause releases group ownership without restoring genuine user minimize");
    SendMessageW(controller,EV_COMMAND,ToggleTile,0);
    check(until([&]{return IsIconic(windows[0])&&GetPropW(windows[0],L"NotNow.RibbonParked");}),"real core resumes group membership");
    SendMessageW(controller,EV_COMMAND,LayoutMaster,0);
    check(until([&]{return !IsIconic(windows[0])&&!GetPropW(windows[0],L"NotNow.RibbonParked")&&IsIconic(windows[2]);}),
          "real group mode exit restores only manager-owned minimization");
    ShowWindowAsync(windows[2],SW_SHOWNOACTIVATE);
    check(until([&]{return !IsIconic(windows[2]);}),"group integration restores explicit user fixture after assertions");
    SendMessageW(controller,EV_COMMAND,LayoutGroups,0);
    SendMessageW(controller,EV_COMMAND,GroupDissolve,(LPARAM)windows[0]);
    check(until([&]{return !IsIconic(windows[0])&&!IsIconic(windows[1]);}),"group lifecycle resets chooser fixture explicitly");
    auto panel=ini(config.c_str(),L"modules",L"panel"),launcher=ini(config.c_str(),L"modules",L"launcher");
    WritePrivateProfileStringW(L"modules",L"panel",L"0",config.c_str());SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    check(until([&]{return !hasModule(child.dwProcessId,L"panel.dll")&&!locate(L"NotNow.GroupTabs");}),"real panel DLL unload removes its group strip");
    groupChoosePair(controller,windows,true);
    HWND fallback=nullptr;
    check(until([&]{fallback=locate(L"NotNow.LauncherGroupTabs");return fallback&&IsWindowVisible(fallback);}),"launcher-only mode creates actual independent group strip");
    IAccessible* retained=nullptr;
    check(SUCCEEDED(AccessibleObjectFromWindow(fallback,OBJID_CLIENT,IID_IAccessible,(void**)&retained))&&retained,
          "external client retains fallback strip interface");
    WritePrivateProfileStringW(L"modules",L"launcher",L"0",config.c_str());SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    check(until([&]{return !hasModule(child.dwProcessId,L"launcher.dll")&&!locate(L"NotNow.LauncherGroupTabs");}),
          "actual launcher unload removes fallback strip without dangling WndProc");
    check(FAILED(retained->accDoDefaultAction(tab)),"retained group provider disconnects after its UI DLL unload");
    check(IsIconic(windows[1])&&GetPropW(windows[1],L"NotNow.RibbonParked"),"UI unload alone preserves native group membership");
    WritePrivateProfileStringW(L"modules",L"launcher",L"1",config.c_str());SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    check(until([&]{return hasModule(child.dwProcessId,L"launcher.dll")&&locate(L"NotNow.LauncherGroupTabs");}),
          "fresh launcher DLL recreates fallback group controls");
    check(FAILED(retained->accDoDefaultAction(tab)),"old group provider cannot operate reloaded UI lifetime");retained->Release();
    WritePrivateProfileStringW(L"modules",L"panel",L"1",config.c_str());SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    check(until([&]{return locate(L"NotNow.GroupTabs")&&!locate(L"NotNow.LauncherGroupTabs");}),"restored panel takes group UI ownership without duplicate fallback");
    WritePrivateProfileStringW(L"modules",L"windows",L"0",config.c_str());SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    check(until([&]{return !hasModule(child.dwProcessId,L"windows.dll")&&!locate(L"NotNow.GroupTabs");}),"windows DLL unload removes published group UI");
    check(until([&]{for(auto window:windows)if(IsIconic(window)||GetPropW(window,L"NotNow.Managed")||GetPropW(window,L"NotNow.RibbonParked"))return false;return true;}),
          "actual windows DLL unload restores every group-owned client");
    WritePrivateProfileStringW(L"modules",L"windows",L"1",config.c_str());SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    check(until([&]{for(auto window:windows)if(!GetPropW(window,L"NotNow.Managed"))return false;return hasModule(child.dwProcessId,L"windows.dll");}),
          "fresh windows DLL rediscovers foreign clients after grouped unload");
    check(!locate(L"NotNow.GroupTabs"),"fresh module does not invent persisted group membership");
    WritePrivateProfileStringW(L"modules",L"panel",panel.empty()?nullptr:panel.c_str(),config.c_str());
    WritePrivateProfileStringW(L"modules",L"launcher",launcher.empty()?nullptr:launcher.c_str(),config.c_str());
    SendMessageW(controller,EV_COMMAND,ReloadConfig,0);
    SendMessageW(controller,EV_COMMAND,old==L"smart"?LayoutSmart:LayoutMaster,0);
    check(until([&]{return ini(config.c_str(),L"windows",L"layout")==old;}),"group integration returns to prior layout");
}

static void groupsCrashRecovery(const std::wstring& exe,const std::wstring& root,const std::wstring& config,
                                STARTUPINFOW& startup,const wchar_t* fixtureClass) {
    auto previous=ini(config.c_str(),L"windows",L"layout");
    WritePrivateProfileStringW(L"windows",L"layout",L"groups",config.c_str());
    auto command=L"\""+exe+L"\" --config \""+config+L"\"";
    check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,root.c_str(),&startup,&child)!=0,
          "independent grouped crash core starts");
    check(until([]{return locate(L"NotNow.Windows")!=nullptr;}),"grouped crash module ready");
    auto controller=locate(L"NotNow.Controller");
    std::vector<HWND> fixtures;std::vector<RECT> original;
    for(int index=0;index<3;++index) {
        auto window=CreateWindowExW(0,fixtureClass,L"Grouped watchdog fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
            150+index*60,170+index*30,500,350,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        check(window!=nullptr,"create grouped crash foreign fixture");fixtures.push_back(window);
        RECT bounds{};GetWindowRect(window,&bounds);original.push_back(bounds);
    }
    PostMessageW(controller,EV_REFRESH,0,0);
    check(until([&]{for(auto window:fixtures)if(!GetPropW(window,L"NotNow.Managed"))return false;return true;}),"crash core discovers foreign group clients");
    SendMessageW(controller,EV_COMMAND,GroupBegin,(LPARAM)fixtures[0]);
    SendMessageW(controller,EV_COMMAND,GroupJoin,(LPARAM)fixtures[1]);
    check(until([&]{return IsIconic(fixtures[1])&&GetPropW(fixtures[1],L"NotNow.RibbonParked");}),"crash fixture has actual inactive group tab ownership");
    SendMessageW(controller,EV_COMMAND,MinimizeManaged,(LPARAM)fixtures[2]);
    check(until([&]{return IsIconic(fixtures[2])&&!GetPropW(fixtures[2],L"NotNow.RibbonParked");}),"group crash fixture distinguishes genuine user minimize");
    SendMessageW(controller,EV_COMMAND,Workspace+1,0);
    check(until([&]{for(auto window:fixtures)if(IsWindowVisible(window))return false;return true;}),"group crash fixtures are hidden on inactive workspace");
    check(TerminateProcess(child.hProcess,99)!=0,"simulate actual core crash while group tab is parked");
    for(std::size_t index=0;index<fixtures.size();++index) {
        auto window=fixtures[index];
        check(until([&]{return IsWindowVisible(window)&&!GetPropW(window,L"NotNow.Managed")&&!GetPropW(window,L"NotNow.RibbonParked")&&
            (index==2?IsIconic(window):!IsIconic(window));}),"independent watchdog restores grouped ownership and preserves genuine user minimize");
        if(index<2) {
            RECT restored{};GetWindowRect(window,&restored);
            check(EqualRect(&restored,&original[index])!=0,"group watchdog restores original foreign window geometry");
        }
        DestroyWindow(window);
    }
    CloseHandle(child.hProcess);CloseHandle(child.hThread);child={};
    WritePrivateProfileStringW(L"windows",L"layout",previous.c_str(),config.c_str());
}
