#include "suite_lock.hpp"
#include "../src/ui_tiling_groups.hpp"
#include "../src/accessibility_provider.hpp"
#include <functional>
#include <iostream>
#include <stdexcept>

static unsigned groupUiChecks=0;
static std::unique_ptr<groupui::Snapshot> data;
static groupui::Request lastRequest;
static ui::TilingGroups* renderer=nullptr;
static render::Device* graphics=nullptr;
static Host service{};
static bool demonstration=false;
static std::function<void()> popupCheck;
extern "C" __declspec(dllexport) BOOL ShellarchyQueryGroups(groupui::Snapshot* result) {
    if(!result||result->size!=sizeof(*result)||!data)return FALSE;
    *result=*data;return TRUE;
}
extern "C" __declspec(dllexport) BOOL ShellarchyGroupCommand(const groupui::Request* request) {
    if(!request||!IsWindow(request->source)||(std::uint64_t)(UINT_PTR)GetPropW(request->source,L"Shellarchy.Generation")!=request->generation)return FALSE;
    lastRequest=*request;
    if(request->operation==GroupSelect) {
        data->cards[0].selected=request->source;
        PostMessageW(service.window,EV_GROUPS,0,0);
    }
    return TRUE;
}
static void check(bool condition,const char* message) {
    ++groupUiChecks;if(!condition)throw std::runtime_error(message);
}
static void pump() {
    MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
}
static bool until(const std::function<bool()>& predicate,unsigned timeout=5000) {
    auto deadline=GetTickCount64()+timeout;
    do{pump();if(predicate())return true;Sleep(2);}while(GetTickCount64()<deadline);return false;
}
static LRESULT CALLBACK controllerProc(HWND window,UINT message,WPARAM first,LPARAM second) {
    if(message==WM_APP+81&&popupCheck){popupCheck();return 0;}
    if(message==EV_GROUPS&&renderer&&graphics){renderer->update(*graphics,service);return 0;}
    if(demonstration&&(message==WM_CLOSE||(message==WM_KEYDOWN&&first==VK_ESCAPE))){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,first,second);
}
struct Runtime {
    HDESK original=nullptr,desktop=nullptr;
    std::vector<HWND> windows;
    render::Device device;
    ui::TilingGroups groups;
    std::wstring config;
    ~Runtime(){renderer=nullptr;groups.destroy();for(auto window:windows)DestroyWindow(window);device.reset();if(desktop){SetThreadDesktop(original);CloseDesktop(desktop);}}
};
static VARIANT child(LONG id) {VARIANT value{};value.vt=VT_I4;value.lVal=id;return value;}
static void run(bool show) {
    Runtime runtime;
    wchar_t path[32768]{};GetModuleFileNameW(nullptr,path,32768);
    runtime.config=path;runtime.config=runtime.config.substr(0,runtime.config.find_last_of(L"\\/"))+L"\\shellarchy.ini";
    if(!show) {
        runtime.original=GetThreadDesktop(GetCurrentThreadId());
        auto name=L"Shellarchy.GroupUI."+std::to_wstring(GetCurrentProcessId());
        runtime.desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        check(runtime.desktop&&SetThreadDesktop(runtime.desktop),"isolated group strip desktop");
    }
    check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"group UI accessibility apartment");
    WNDCLASSW definition{};definition.hInstance=GetModuleHandleW(nullptr);definition.lpfnWndProc=controllerProc;definition.lpszClassName=L"GroupUI.Fixture";
    check(RegisterClassW(&definition)!=0,"register group UI fixture");
    auto controller=CreateWindowExW(show?WS_EX_APPWINDOW|WS_EX_NOACTIVATE:WS_EX_TOOLWINDOW,definition.lpszClassName,L"Shellarchy · Groups preview",
        show?WS_OVERLAPPEDWINDOW:WS_POPUP,0,0,1,1,nullptr,nullptr,definition.hInstance,nullptr);
    runtime.windows.push_back(controller);
    service={controller,runtime.config.c_str(),FALSE};renderer=&runtime.groups;graphics=&runtime.device;
    data=std::make_unique<groupui::Snapshot>();
    data->count=1;data->members=data->candidates=show?4:20;
    auto monitor=MonitorFromWindow(controller,MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};GetMonitorInfoW(monitor,&info);
    int width=std::min(1100L,info.rcWork.right-info.rcWork.left-100);
    int left=info.rcWork.left+(info.rcWork.right-info.rcWork.left-width)/2;
    int top=info.rcWork.top+120;
    for(UINT index=0;index<data->members;++index) {
        auto title=std::wstring(index==0?L"Files · Проект Shellarchy":index==1?L"Редактор · tiling_groups.cpp":index==2?L"Браузер · Документация":L"Терминал · Проверки");
        if(!show)title+=L" #"+std::to_wstring(index);
        auto window=CreateWindowExW(WS_EX_TOOLWINDOW,definition.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW,
            left,top+42,width,520,nullptr,nullptr,definition.hInstance,nullptr);
        check(window!=nullptr,"create generation-tagged UI fixture");runtime.windows.push_back(window);
        SetPropW(window,L"Shellarchy.Generation",(HANDLE)(UINT_PTR)(index+100));
        auto& member=data->windows[index];member.window=window;member.monitor=monitor;member.generation=index+100;member.available=TRUE;
        wcsncpy(member.title,title.c_str(),159);data->choices[index]=member;
    }
    data->cards[0]={0,monitor,1,{left,top,left+width,top+42},data->windows[0].window,0,data->members};
    if(show)SetWindowPos(controller,HWND_TOP,left,top-60,width,620,SWP_SHOWWINDOW|SWP_NOACTIVATE);
    for(bool russian:{false,true}) {
        if(show&&!russian)continue;
        tr::setLanguage(russian?L"ru":L"en");
        runtime.groups.update(runtime.device,service,true);pump();
        auto strip=FindWindowW(L"Shellarchy.GroupTabs",nullptr);
        check(strip&&IsWindowVisible(strip),"actual Direct2D or fallback group strip appears");
        IAccessible* accessible=nullptr;
        check(SUCCEEDED(AccessibleObjectFromWindow(strip,OBJID_CLIENT,IID_IAccessible,(void**)&accessible))&&accessible,
              "group strip exposes core-owned accessible object");
        VARIANT role{};
        check(SUCCEEDED(accessible->get_accRole(child(CHILDID_SELF),&role))&&role.vt==VT_I4&&role.lVal==ROLE_SYSTEM_PAGETABLIST,
              "group strip has actual tab-list accessibility role");VariantClear(&role);
        LONG count=0;accessible->get_accChildCount(&count);
        check(count==(LONG)data->members+3,"all tabs remain accessible even when overflowed");
        SendMessageW(strip,WM_CLOSE,0,0);
        check(IsWindow(strip),"Alt-F4 on focused group strip does not destroy live group controls");
        BSTR name=nullptr;
        check(SUCCEEDED(accessible->get_accName(child(1),&name))&&name&&std::wstring(name)==data->windows[0].title,
              "Unicode tab caption preserved in accessibility");SysFreeString(name);
        if(show){accessible->Release();break;}
        LONG x=0,y=0,tabWidth=0,tabHeight=0;
        check(SUCCEEDED(accessible->accLocation(&x,&y,&tabWidth,&tabHeight,child(1)))&&tabWidth>0,"visible first tab exposes hit bounds");
        runtime.groups.update(runtime.device,service);runtime.groups.update(runtime.device,service);pump();lastRequest={};
        POINT point{x+tabWidth/2,y+tabHeight/2};ScreenToClient(strip,&point);
        SendMessageW(strip,WM_LBUTTONUP,0,MAKELPARAM(point.x,point.y));
        check(until([]{return lastRequest.operation==GroupSelect;}),"unchanged group updates preserve real painted tab hit bounds");
        lastRequest={};
        check(SUCCEEDED(accessible->accDoDefaultAction(child(2)))&&until([]{return lastRequest.operation==GroupSelect;}),
              "accessible tab activation reaches generation-checked command bridge");
        check(lastRequest.source==data->windows[1].window&&lastRequest.generation==data->windows[1].generation,
              "tab activation carries actual client generation rather than slot key");
        auto old=data->windows[0];
        for(UINT index=1;index<data->members;++index)data->windows[index-1]=data->windows[index];
        --data->members;--data->cards[0].count;
        runtime.groups.update(runtime.device,service);pump();lastRequest={};
        check(FAILED(accessible->accDoDefaultAction(child(1))),"retained stale child ID cannot activate replacement tab");
        auto captured=accessible;
        runtime.groups.destroy();pump();
        check(FAILED(captured->accDoDefaultAction(child(2))),"retained provider disconnects after strip destruction");captured->Release();
        for(UINT index=data->members;index>0;--index)data->windows[index]=data->windows[index-1];
        data->windows[0]=old;++data->members;++data->cards[0].count;
        data->cards[0].header.right=data->cards[0].header.left+80;
        runtime.groups.update(runtime.device,service);pump();
        strip=FindWindowW(L"Shellarchy.GroupTabs",nullptr);
        RECT bounds{};GetWindowRect(strip,&bounds);
        check(bounds.right-bounds.left==80,"narrow group header stays within allocated geometry");
        runtime.groups.destroy();data->cards[0].header.right=data->cards[0].header.left+width;
    }
    if(show) {
        MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
    } else {
        data->cards[0].selected=data->windows[0].window;
        runtime.groups.update(runtime.device,service);pump();lastRequest={};
        int pageChecks=0;
        popupCheck=[&] {
            check(++pageChecks<=20,"paged tab menu has bounded navigation");
            auto menu=FindWindowW(L"Shellarchy.Menu",nullptr);
            IAccessible* accessible=nullptr;
            check(menu&&SUCCEEDED(AccessibleObjectFromWindow(menu,OBJID_CLIENT,IID_IAccessible,(void**)&accessible)),"paged tab menu exposes actual kit accessibility");
            LONG count=0;accessible->get_accChildCount(&count);
            LONG desired=0,forward=0;
            for(LONG index=1;index<=count;++index) {
                BSTR caption=nullptr;accessible->get_accName(child(index),&caption);
                if(caption&&std::wstring(caption)==data->windows[data->members-1].title)desired=index;
                if(caption&&std::wstring(caption)==tr::get(tr::FilesForward))forward=index;
                SysFreeString(caption);
            }
            check(desired||forward,"last tab remains reachable through bounded menu pages");
            check(SUCCEEDED(accessible->accDoDefaultAction(child(desired?desired:forward))),"paged accessible menu action accepted");
            accessible->Release();
            if(!desired)PostMessageW(controller,WM_APP+81,0,0);
        };
        auto strip=FindWindowW(L"Shellarchy.GroupTabs",nullptr);RECT client{};GetClientRect(strip,&client);
        PostMessageW(controller,WM_APP+81,0,0);
        SendMessageW(strip,WM_LBUTTONUP,0,MAKELPARAM(client.right-8,client.bottom/2));
        check(until([]{return lastRequest.operation==GroupSelect&&lastRequest.generation==data->windows[data->members-1].generation;}),
              "last overflow tab is selected through real paged menu");popupCheck={};runtime.groups.destroy();
        WNDCLASSW registered{};
        check(!GetClassInfoW(GetModuleHandleW(nullptr),L"Shellarchy.Menu",&registered),"completed paged popup releases callback class registration");
        ui::TilingGroups fallback{L"Shellarchy.LauncherGroupTabs"};fallback.update(runtime.device,service);pump();
        check(FindWindowW(L"Shellarchy.LauncherGroupTabs",nullptr)!=nullptr,"launcher fallback owns independent registered strip class");fallback.destroy();
        runtime.groups.update(runtime.device,service);pump();data->count=0;runtime.groups.update(runtime.device,service);
        check(!FindWindowW(L"Shellarchy.GroupTabs",nullptr),"empty scene removes all strips without background timer");
    }
    runtime.groups.destroy();data.reset();CoUninitialize();
}
int wmain(int argc,wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    demonstration=argc>1&&!wcscmp(argv[1],L"--show");
    try{run(demonstration);std::cout<<groupUiChecks<<" group strip UI/accessibility checks passed\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL group UI: "<<error.what()<<'\n';return 1;}
}
