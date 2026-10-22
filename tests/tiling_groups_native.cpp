#include "suite_lock.hpp"
#include "../src/windows.cpp"
#include <functional>
#include <iostream>
#include <stdexcept>

extern "C" __declspec(dllexport) UINT HostAbiVersion() { return ModuleAbi; }
static unsigned nativeGroupChecks = 0, showCalls = 0;
static unsigned timerTicks = 0;
static WNDPROC previousSink = nullptr;
static LRESULT CALLBACK countedSink(HWND window,UINT message,WPARAM first,LPARAM second) {
    if(message==WM_TIMER&&first==2)++timerTicks;
    return CallWindowProcW(previousSink,window,message,first,second);
}
static HWND refused = nullptr;
static bool deferShows = false;
static std::vector<std::pair<HWND,int>> deferred;
static void check(bool condition, const char* message) {
    ++nativeGroupChecks;
    if (!condition) throw std::runtime_error(message);
}
static void pump() {
    MSG message{};
    while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {TranslateMessage(&message);DispatchMessageW(&message);}
}
static bool until(const std::function<bool()>& predicate, unsigned timeout = 5000) {
    auto deadline = GetTickCount64()+timeout;
    do {pump();if(predicate())return true;Sleep(2);} while(GetTickCount64()<deadline);
    return false;
}
static bool stable() {
    return !ribbon::pending() && std::all_of(clients.begin(),clients.end(),[](const auto& client){return !client.positionedAt;});
}
static BOOL WINAPI nativeShow(HWND window,int operation) {
    ++showCalls;
    if (deferShows) {deferred.push_back({window,operation});return TRUE;}
    return window == refused && operation == SW_SHOWMINNOACTIVE ? TRUE : ShowWindowAsync(window,operation);
}
struct Runtime {
    HDESK original = nullptr, desktop = nullptr;
    HWND controller = nullptr;
    std::wstring config;
    bool owned = false, started = false;
    std::vector<HWND> windows;
    ~Runtime() {
        ribbon::showWindow = ShowWindowAsync;
        if(started)Stop();
        for(auto window:windows)if(IsWindow(window))DestroyWindow(window);
        if(controller)DestroyWindow(controller);
        UnregisterClassW(L"Groups.Fixture",GetModuleHandleW(nullptr));
        if(desktop){SetThreadDesktop(original);CloseDesktop(desktop);}
        if(owned){DeleteFileW(config.c_str());DeleteFileW((config+L".log").c_str());}
    }
    HWND create() {
        auto window = CreateWindowExW(0,L"Groups.Fixture",L"Group fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                                      80,120,500,380,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        check(window != nullptr,"create native group client");
        windows.push_back(window);
        WINDOWPLACEMENT placement{sizeof(placement)};
        GetWindowPlacement(window,&placement);remember(window,placement);
        clients.push_back({window,GetCurrentProcessId(),current,false,false,placement});
        return window;
    }
};
static void join(HWND source,HWND target) {action(GroupBegin,source);action(GroupJoin,target);}
static tilegroups::Board& board(HWND window) {return grouped::stateFor(monitorFor(*find(window))).board;}
static void tests() {
    Runtime runtime;
    wchar_t path[32768]{};GetModuleFileNameW(nullptr,path,32768);
    std::wstring executable=path;
    runtime.config=executable.substr(0,executable.find_last_of(L"\\/"))+L"\\groups-native-test-"+std::to_wstring(GetCurrentProcessId())+L".ini";
    check(GetFileAttributesW(runtime.config.c_str()) == INVALID_FILE_ATTRIBUTES,"private native group profile in canonical build");runtime.owned=true;
    for(auto entry:{std::make_pair(L"layout",L"groups"),std::make_pair(L"smartMinWidth",L"0"),std::make_pair(L"smartMinHeight",L"0")})
        WritePrivateProfileStringW(L"windows",entry.first,entry.second,runtime.config.c_str());
    WritePrivateProfileStringW(L"modules",L"panel",L"0",runtime.config.c_str());
    WritePrivateProfileStringW(L"keys",L"modifier",L"ctrlalt",runtime.config.c_str());
    runtime.original=GetThreadDesktop(GetCurrentThreadId());
    auto name=L"Shellarchy.Groups.Native."+std::to_wstring(GetCurrentProcessId());
    runtime.desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    check(runtime.desktop && SetThreadDesktop(runtime.desktop),"isolated desktop for actual native groups");
    WNDCLASSW definition{};definition.hInstance=GetModuleHandleW(nullptr);definition.lpfnWndProc=DefWindowProcW;definition.lpszClassName=L"Groups.Fixture";
    check(RegisterClassW(&definition)!=0,"register native group fixture");
    runtime.controller=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,1,1,nullptr,nullptr,definition.hInstance,nullptr);
    Host service{runtime.controller,runtime.config.c_str(),FALSE};
    check(Start(&service),"windows module accepts private group experiment profile");runtime.started=true;
    previousSink=(WNDPROC)SetWindowLongPtrW(sink,GWLP_WNDPROC,(LONG_PTR)countedSink);
    ribbon::showWindow=nativeShow;
    auto first=runtime.create(),second=runtime.create(),third=runtime.create(),fourth=runtime.create();
    refresh();
    auto converged=until(stable);
    if(!converged) std::cerr<<"group context mode="<<groupTiling<<" tiling="<<tiling<<" timers="<<timerTicks<<" now="<<GetTickCount64()<<" states="<<grouped::states.size()<<"\n";
    if(!converged) for(const auto& client:clients) std::cerr<<"group settle diagnostic id="<<client.generation<<" floating="<<client.smartFloating
        <<" at="<<client.positionedAt<<" attempts="<<client.positionAttempts<<" iconic="<<IsIconic(client.w)<<" goal="<<client.ribbonGoal<<"\n";
    check(groupTiling && !ribbonTiling && !smartTiling && converged,"group adapter converges using native BSP geometry");
    join(second,first);
    check(until([&]{return stable() && IsIconic(first) && !IsIconic(second);}),"group join parks inactive actual window without hiding it");
    auto firstId=find(first)->generation,secondId=find(second)->generation;
    find(first)->ribbonRestorePending=true;
    find(first)->ribbonGoal=1;
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)first);
    check(!find(first)->smartFloating && find(first)->ribbonParked &&
          board(second).model().groupFor(secondId)->selected==secondId,
          "late own restore acknowledgment does not reject newer group parking or change selected tab");
    refresh();
    check(until(stable),"group converges after delayed own restore acknowledgment");
    check(board(first).leafFor(firstId)==board(second).leafFor(secondId) && board(first).model().groups().size()==1,
          "native members share stable group slot");
    check(IsWindowVisible(first) && GetPropW(first,L"Shellarchy.RibbonParked") && !(GetWindowLongPtrW(first,GWL_EXSTYLE)&WS_EX_TOOLWINDOW),
          "grouped task retains native visibility and ownership marker");
    auto moves=smart::repositionCount;
    auto shows=showCalls;
    for(int iteration=0;iteration<100;++iteration)refresh();
    check(moves==smart::repositionCount && shows==showCalls,"settled native group avoids redundant position and minimize calls");
    auto leaf=board(second).leafFor(secondId);
    action(GroupSelect,first);
    check(until([&]{return stable()&&!IsIconic(first)&&IsIconic(second);}),"explicit tab selection restores first and parks second");
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)first);
    check(board(first).leafFor(firstId)==leaf && board(first).model().groupFor(firstId)->selected==firstId,
          "native tab selection keeps stable leaf identity");
    find(second)->ribbonRestorePending=true;
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZESTART,(LPARAM)second);
    check(!find(second)->ribbonRestorePending,"new native minimize expires unmatched acknowledgment from older restore");
    ShowWindowAsync(second,SW_SHOWNOACTIVATE);
    check(until([&]{return !IsIconic(second);}),"foreign native restore occurs");
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)second);refresh();
    check(until([&]{return stable()&&!IsIconic(second)&&IsIconic(first)&&!find(second)->smartFloating;}),
          "native restore reveals member without forced floating");
    ShowWindowAsync(second,SW_MINIMIZE);
    check(until([&]{return IsIconic(second);}),"user explicitly minimizes selected group tab");
    refresh();
    check(until([&]{return stable()&&!IsIconic(first)&&IsIconic(second)&&!find(second)->ribbonParked;}),
          "group shows remaining tab without undoing genuine user minimize");
    for(int iteration=0;iteration<20;++iteration)refresh();
    check(IsIconic(second)&&!GetPropW(second,L"Shellarchy.RibbonParked"),"ordinary group refresh never claims user minimized tab");
    groupui::Snapshot minimizedTabs;
    check(QueryTilingGroups(&minimizedTabs)&&std::any_of(minimizedTabs.windows,minimizedTabs.windows+minimizedTabs.members,
          [&](const auto& member){return member.window==second&&member.available;}),
          "user minimized member remains an actionable tab in actual UI snapshot");
    action(GroupSelect,second);
    check(until([&]{return stable()&&!IsIconic(second)&&IsIconic(first)&&!find(second)->ribbonParked;})&&
          board(second).model().groupFor(secondId)->selected==secondId,
          "explicit tab selection restores user minimized member through bounded owned transition");
    ShowWindowAsync(second,SW_MINIMIZE);
    check(until([&]{return IsIconic(second);}),"minimize selected tab again before keyboard navigation");refresh();
    check(until([&]{return stable()&&!IsIconic(first)&&!find(second)->ribbonParked;}),"group fallback settles before explicit next tab");
    action(GroupNext,first);
    check(until([&]{return stable()&&!IsIconic(second)&&IsIconic(first);}),"explicit next tab includes user minimized group member");
    action(GroupLeave,first);
    check(until([&]{return stable()&&!IsIconic(first)&&!IsIconic(second);}) && board(first).model().groups().empty(),
          "detach restores owned minimization and dissolves two-tab group");
    action(UndoTiling,first);
    check(until([&]{return stable()&&IsIconic(first)&&!IsIconic(second);}) && board(first).model().groups().size()==1,
          "native undo restores group membership and parking plan together");
    ShowWindowAsync(third,SW_MINIMIZE);check(until([&]{return IsIconic(third);}),"genuine user minimize fixture");refresh();
    action(ToggleTile);
    check(until([&]{return !IsIconic(first)&&!GetPropW(first,L"Shellarchy.RibbonParked");})&&IsIconic(third),
          "pause releases own group parking but preserves user minimize");
    action(ToggleTile);check(until(stable),"group mode resumes");
    action(ToggleFloat,first);
    check(until([&]{return !IsIconic(first)&&!find(first)->ribbonParked;})&&board(second).model().groups().empty(),
          "floating command detaches member and restores accessibility");
    action(ToggleFloat,first);check(until(stable),"detached member returns as separate tile");
    join(second,first);check(until(stable),"native group recreated");
    action(GroupSelect,first);check(until(stable),"first selected for popup test");
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)first);
    auto popup=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"Owned group dialog",WS_POPUP|WS_VISIBLE,100,100,180,100,second,nullptr,definition.hInstance,nullptr);
    check(popup!=nullptr,"create popup owned by inactive member");refresh();
    check(until([&]{return !IsIconic(second)&&!find(second)->ribbonParked;}),"visible owned popup releases and selects its owner");
    DestroyWindow(popup);refresh();check(until(stable),"dialog closure settles native group");
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)second);
    action(MoveWorkspace+1,first);
    check(find(first)->space==1 && board(second).model().groups().empty(),"workspace transfer detaches a tab without transferring unrelated members");
    action(Workspace+1);
    check(until([&]{return !find(first)->hidden&&!IsIconic(first)&&!find(first)->ribbonParked;}),"destination releases transferred group parking");
    action(MoveWorkspace,first);action(Workspace);check(until(stable),"return transfer fixture to original space");
    ShowWindowAsync(third,SW_SHOWNOACTIVATE);check(until([&]{return !IsIconic(third);}),"restore user fixture explicitly");refresh();check(until(stable),"all native clients fit before refusal");
    refused=first;
    join(second,first);
    for(int attempt=0;attempt<6;++attempt){if(auto client=find(first))client->ribbonAt=GetTickCount64()-300;refresh();pump();}
    check(find(first)->smartFloating&&!IsIconic(first)&&!find(first)->ribbonParked,"refused group parking becomes accessible floating window after bounded attempts");
    refused=nullptr;
    action(RetryTiling,first);check(until(stable),"retry returns failed member as ordinary tile");
    join(second,first);check(until(stable),"group prepared for delayed native command race");
    action(GroupSelect,first);check(until(stable),"first selected before delayed race");Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)first);
    deferShows=true;action(GroupSelect,second);
    check(!deferred.empty(),"native group transition has deferred commands");
    action(LayoutMaster);deferShows=false;
    auto queued=std::move(deferred);deferred.clear();for(auto entry:queued)ShowWindowAsync(entry.first,entry.second);
    check(until([&]{refresh();return !IsIconic(first)&&!IsIconic(second)&&!find(first)->ribbonParked&&!find(second)->ribbonParked;}),
          "leaving group mode compensates delayed minimize instead of stranding window");
    action(LayoutGroups);check(until(stable),"group mode can be reentered");
    configure();check(groupTiling,"group experiment persists through validated reload");
    action(NextLayout);check(!groupTiling&&!smartTiling&&!ribbonTiling&&mode==layout::Mode::Master,"ordinary cycle exits group experiment instead of reentering it");
    action(LayoutGroups);join(second,first);check(until(stable),"stop fixture contains native group");
    Stop();runtime.started=false;
    for(auto window:{first,second,third,fourth})check(until([&]{return !IsIconic(window)&&!GetPropW(window,L"Shellarchy.Managed")&&!GetPropW(window,L"Shellarchy.RibbonParked");}),
          "stop restores original native visibility and clears managed ownership");
}
int wmain() {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {tests();std::cout<<nativeGroupChecks<<" native group adapter checks passed on isolated desktop\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL native groups: "<<error.what()<<'\n';return 1;}
}
