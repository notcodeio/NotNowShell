#include "suite_lock.hpp"
#include "../src/windows.cpp"
#include <iostream>
#include <random>
#include <stdexcept>
#include <functional>

extern "C" __declspec(dllexport) UINT HostAbiVersion() { return ModuleAbi; }
static unsigned ribbonChecks = 0, showCalls = 0;
static HWND refusedWindow = nullptr;
static bool deferShows = false;
static std::vector<std::pair<HWND,int>> deferred;
static WNDPROC originalSink = nullptr;
static unsigned layoutTicks = 0;
static LRESULT CALLBACK countedSink(HWND window,UINT message,WPARAM first,LPARAM second) {
    if(message==WM_TIMER&&first==2) ++layoutTicks;
    return CallWindowProcW(originalSink,window,message,first,second);
}
static void check(bool condition, const char* message) {
    ++ribbonChecks;
    if (!condition) throw std::runtime_error(message);
}
static void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
}
static bool until(const std::function<bool()>& predicate, unsigned timeout = 5000) {
    auto deadline = GetTickCount64() + timeout;
    do { pump(); if (predicate()) return true; Sleep(2); } while (GetTickCount64() < deadline);
    return false;
}
static BOOL WINAPI show(HWND window, int command) {
    ++showCalls;
    if (deferShows) { deferred.push_back({window,command}); return TRUE; }
    return window == refusedWindow && command == SW_SHOWMINNOACTIVE ? TRUE : ShowWindowAsync(window, command);
}
static void modelTests() {
    for (int count : {1,2,3,5,7,10,20,100,256}) for (int percent : {25,45,70,100}) {
        std::vector<tileribbon::Column> columns;
        for (int index = 0; index < count; ++index) columns.push_back({tiletree::WindowId(100 + index), {320,200}});
        tileribbon::Model model;
        check(model.sync(columns), "reconcile bounded column identities");
        for (const auto& column : columns) {
            model.selected = column.window;
            auto view = model.solve({-1800,-600,1800,1200}, 10, percent, columns);
            check(view.status == tiletree::Status::Ready && view.selected == column.window, "every ribbon column can be fully revealed");
            std::set<tiletree::WindowId> covered;
            int previousRight = -1800;
            for (const auto& placement : view.visible) {
                check(placement.bounds.x >= previousRight && placement.bounds.y == -590 &&
                    placement.bounds.w >= 320 && placement.bounds.h == 1180 &&
                    placement.bounds.x + placement.bounds.w <= -10, "visible columns fit physical work area and real minima");
                previousRight = placement.bounds.x + placement.bounds.w + 10;
                check(covered.insert(placement.window).second, "visible identities unique");
            }
            for (auto window : view.parked) check(covered.insert(window).second, "parked identity never also visible");
            check(covered.size() == columns.size() && covered.count(view.selected), "viewport partitions every eligible window without loss");
            model.anchor = view.anchor;
        }
    }
    tileribbon::Model model;
    std::vector<tileribbon::Column> columns{{1}, {2}, {3}, {4}};
    model.sync(columns); model.selected = 3;
    columns[2].active = false;
    auto view = model.solve({0,0,1000,800}, 10, 45, columns);
    check(view.selected == 4 && view.parked.size() + view.visible.size() == 3, "manual minimize selects next active column without parking it");
    columns[1].minimum.w = 10000;
    view = model.solve({0,0,1000,800}, 10, 45, columns);
    check(view.rejected.size() == 1 && view.rejected.front() == 2, "unplaceable window is rejected, not clipped");
    auto original = model.order;
    auto duplicate = columns; duplicate.push_back(columns.front());
    check(!model.sync(duplicate) && model.order == original, "duplicate input rejected without mutating order");
    check(model.neighbor(1, -1, columns, true) == 4 && !model.neighbor(1, -1, columns), "wrap and non-wrap navigation are distinct");
    check(model.solve({INT32_MAX-20,0,20,20}, 1, 100, {{1,{1,1}}}).visible.front().bounds.w == 18,
          "edge coordinates do not overflow final cursor");
    check(model.solve({0,0,20,20}, 10, 45, columns).status != tiletree::Status::Ready, "tiny area never creates strips");
    {
        tileribbon::Model centeredModel;
        std::vector<tileribbon::Column> single{{1, {100, 100}, 450, true}};
        centeredModel.sync(single);
        auto singleCentered = centeredModel.solve({0, 0, 1020, 800}, 10, 45, single, true);
        check(singleCentered.visible.size() == 1 && singleCentered.visible.front().bounds.x == 10 + (1000 - 450) / 2,
              "centered ribbon places solitary narrow column in center of workspace");

        std::vector<tileribbon::Column> five{{1,{100,100},300,true},{2,{100,100},300,true},{3,{100,100},300,true},{4,{100,100},300,true},{5,{100,100},300,true}};
        centeredModel = tileribbon::Model{};
        centeredModel.sync(five);
        centeredModel.selected = 3;
        auto multiCentered = centeredModel.solve({0, 0, 1020, 800}, 10, 45, five, true);
        check(multiCentered.visible.size() == 3 && multiCentered.visible[0].window == 2 &&
                  multiCentered.visible[1].window == 3 && multiCentered.visible[2].window == 4 &&
                  multiCentered.parked.size() == 2,
              "centered ribbon keeps active middle column flanked by neighbors");
    }
    std::mt19937 random(0x52494242);
    for (int sample = 0; sample < 5000; ++sample) {
        int count = 1 + random() % 30;
        columns.clear();
        for (int index = 0; index < count; ++index)
            columns.push_back({tiletree::WindowId(index + 1), {int(1 + random()%600),int(1 + random()%400)}, int(random()%2000), bool(random()%4)});
        tileribbon::Model trial; trial.sync(columns); trial.selected = 1 + random()%count;
        auto result = trial.solve({-2000,-1000,2000,1500}, random()%40, 25+random()%76, columns);
        check(result.status == tiletree::Status::Ready, "random valid viewport solves");
        std::set<tiletree::WindowId> ids;
        for (const auto& placement : result.visible) {
            check(ids.insert(placement.window).second && placement.bounds.x >= -2000 && placement.bounds.y >= -1000 &&
                std::int64_t(placement.bounds.x)+placement.bounds.w <= 0 && placement.bounds.y+placement.bounds.h <= 500,
                "random native targets remain inside physical area");
        }
        for (auto window : result.parked) check(ids.insert(window).second, "random parked set disjoint");
    }
}
struct Runtime {
    HDESK original = nullptr, desktop = nullptr;
    HWND controller = nullptr;
    std::wstring config;
    bool owned = false, started = false;
    std::vector<HWND> windows;
    ~Runtime() {
        ribbon::showWindow = ShowWindowAsync;
        if (started) Stop();
        for (auto window : windows) if (IsWindow(window)) DestroyWindow(window);
        if (controller) DestroyWindow(controller);
        UnregisterClassW(L"Ribbon.Fixture", GetModuleHandleW(nullptr));
        if (desktop) { SetThreadDesktop(original); CloseDesktop(desktop); }
        if (owned) { DeleteFileW(config.c_str()); DeleteFileW((config + L".log").c_str()); }
    }
    HWND create() {
        auto window = CreateWindowExW(0, L"Ribbon.Fixture", L"Ribbon fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      100,100,500,350,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        check(window != nullptr, "native ribbon fixture created");
        windows.push_back(window);
        WINDOWPLACEMENT placement{sizeof(placement)};
        GetWindowPlacement(window, &placement); remember(window, placement);
        clients.push_back({window,GetCurrentProcessId(),current,false,false,placement});
        return window;
    }
};
static void nativeTests() {
    Runtime runtime;
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    std::wstring root = executable;
    runtime.config = root.substr(0,root.find_last_of(L"\\/")) + L"\\ribbon-test-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    check(GetFileAttributesW(runtime.config.c_str()) == INVALID_FILE_ATTRIBUTES, "unique profile in canonical build"); runtime.owned = true;
    for (auto setting : {std::make_pair(L"layout",L"ribbon"),std::make_pair(L"smartMinWidth",L"0"),std::make_pair(L"smartMinHeight",L"0")})
        WritePrivateProfileStringW(L"windows",setting.first,setting.second,runtime.config.c_str());
    WritePrivateProfileStringW(L"modules",L"panel",L"0",runtime.config.c_str());
    WritePrivateProfileStringW(L"keys",L"modifier",L"ctrlalt",runtime.config.c_str());
    runtime.original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"NotNow.RibbonTests." + std::to_wstring(GetCurrentProcessId());
    runtime.desktop = CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    check(runtime.desktop && SetThreadDesktop(runtime.desktop), "isolated ribbon desktop");
    WNDCLASSW definition{}; definition.lpfnWndProc = DefWindowProcW; definition.hInstance = GetModuleHandleW(nullptr);
    definition.lpszClassName = L"Ribbon.Fixture";
    check(RegisterClassW(&definition) != 0, "register native class");
    runtime.controller = CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,1,1,nullptr,nullptr,definition.hInstance,nullptr);
    Host service{runtime.controller,runtime.config.c_str(),FALSE};
    check(Start(&service), "real module starts in opt-in ribbon"); runtime.started = true;
    originalSink=(WNDPROC)SetWindowLongPtrW(sink,GWLP_WNDPROC,(LONG_PTR)countedSink);
    ribbon::showWindow = show;
    auto first = runtime.create(), second = runtime.create(), third = runtime.create(), fourth = runtime.create();
    refresh();
    check(minimumQueries == 0 && std::count_if(clients.begin(),clients.end(),[](const auto& client){return client.minimumChecked != 0;}) == 2,
          "ribbon first refresh shares bounded two-query native minimum budget");
    auto stable = [&] { return !ribbon::pending() && std::all_of(clients.begin(),clients.end(),[](const auto& client){return !client.positionedAt;}); };
    check(until(stable), "native viewport converges without permanent timer");
    check(!IsIconic(first) && !IsIconic(second) && IsIconic(third) && IsIconic(fourth), "two columns visible, others natively minimized");
    for (auto window : {third,fourth}) check(IsWindowVisible(window) && GetPropW(window,L"NotNow.RibbonParked") &&
        !(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW), "parked windows retain normal task visibility and ownership marker");
    auto moves = smart::repositionCount; auto shows = showCalls;
    auto selectedBeforeAck=ribbon::stateFor(monitorFor(*find(third))).model.selected;
    find(third)->ribbonRestorePending=true;
    find(third)->ribbonGoal=1;
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZEEND,(LPARAM)third);
    check(!find(third)->smartFloating && find(third)->ribbonParked &&
          ribbon::stateFor(monitorFor(*find(third))).model.selected==selectedBeforeAck,
          "late own restore acknowledgment preserves newer ribbon parking and selection");
    refresh();
    check(until(stable),"ribbon converges after delayed own restore acknowledgment");
    find(third)->ribbonRestorePending=true;
    Event(EV_MINIMIZE,EVENT_SYSTEM_MINIMIZESTART,(LPARAM)third);
    check(!find(third)->ribbonRestorePending,"new ribbon minimize expires older unmatched restore acknowledgment");
    for (int iteration=0;iteration<100;++iteration) refresh();
    check(showCalls == shows && smart::repositionCount == moves, "idle-equivalent refreshes issue no native park or geometry requests");
    auto waitFor=[&](unsigned milliseconds){auto deadline=GetTickCount64()+milliseconds;do{pump();Sleep(2);}while(GetTickCount64()<deadline);};
    waitFor(300);
    auto ticks=layoutTicks; shows=showCalls; moves=smart::repositionCount;
    waitFor(350);
    check(layoutTicks==ticks&&showCalls==shows&&smart::repositionCount==moves,"quiescent ribbon has no permanent layout timer or native activity");
    action(FocusNext,second);
    check(until([&]{return stable() && !IsIconic(third) && IsIconic(first);}), "navigation reveals off-view native window");
    auto oldOrder = ribbon::stateFor(monitorFor(*find(third))).model.order;
    action(SwapRight,third);
    check(ribbon::stateFor(monitorFor(*find(third))).model.order != oldOrder, "directional reorder changes stable ribbon order");
    action(UndoTiling);
    check(ribbon::stateFor(monitorFor(*find(third))).model.order == oldOrder, "ribbon reorder undo restores order");
    check(until(stable), "undo viewport settles");
    ShowWindowAsync(fourth,SW_SHOWNOACTIVATE); refresh();
    check(until([&]{refresh(); return stable() && ribbon::stateFor(monitorFor(*find(fourth))).model.selected==find(fourth)->generation && !IsIconic(fourth);}),
          "external native restore reveals its column");
    RECT beforeResize{}; GetWindowRect(fourth,&beforeResize);
    dragEvent(EVENT_SYSTEM_MOVESIZESTART,fourth);
    SetWindowPos(fourth,nullptr,0,0,beforeResize.right-beforeResize.left+30,beforeResize.bottom-beforeResize.top,
                 SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
    dragEvent(EVENT_SYSTEM_MOVESIZEEND,fourth);
    check(find(fourth)->ribbonWidthDip>0,"native width resize stores per-window DIP preference");
    action(UndoTiling);
    check(find(fourth)->ribbonWidthDip==0,"width resize participates in ribbon undo");
    check(until(stable),"width undo converges");
    auto owner = IsIconic(first) ? first : second;
    auto popup = CreateWindowExW(WS_EX_DLGMODALFRAME,L"STATIC",L"Owned dialog",WS_POPUP|WS_CAPTION|WS_VISIBLE,
        150,150,300,200,owner,nullptr,definition.hInstance,nullptr);
    runtime.windows.push_back(popup); refresh();
    check(until([&]{return !IsIconic(owner) && !find(owner)->ribbonParked;}), "visible owned popup releases its parked parent");
    check(IsWindowVisible(popup), "owned popup remains available"); DestroyWindow(popup); refresh();
    check(until(stable), "dialog close resumes viewport");
    HWND manuallyMinimized = nullptr;
    for (auto window : {first,second,third,fourth}) if (find(window)->ribbonParked) {manuallyMinimized=window;break;}
    check(manuallyMinimized != nullptr,"find owned parking for explicit user minimize");
    action(MinimizeManaged,manuallyMinimized);
    check(IsIconic(manuallyMinimized) && !find(manuallyMinimized)->ribbonParked && !GetPropW(manuallyMinimized,L"NotNow.RibbonParked"),
          "explicit user minimize relinquishes manager ownership");
    action(ToggleTile);
    check(until([&]{for(const auto& client:clients) if(client.ribbonParked)return false;return true;}), "pause restores only manager-minimized windows");
    check(IsIconic(manuallyMinimized), "pause preserves genuine user minimization");
    action(ToggleTile); check(until(stable),"ribbon resumes");
    refusedWindow = runtime.create();
    auto& refusalModel = ribbon::stateFor(monitorFor(*find(refusedWindow))).model;
    for (auto window : refusalModel.order) if (auto client = smart::clientFor(window))
        if (client->w != manuallyMinimized && !client->floating && !client->smartFloating) {
            refusalModel.selected = refusalModel.anchor = window; break;
        }
    auto victim = find(refusedWindow);
    refresh();
    check(victim->ribbonParked && victim->ribbonAttempts == 1, "refusal fixture actually requests off-view parking");
    for(int attempt=0;attempt<5;++attempt) {victim=find(refusedWindow);victim->ribbonAt=GetTickCount64()-300;refresh();}
    check(victim->ribbonFailed && victim->smartFloating && !IsIconic(refusedWindow) && !victim->ribbonParked,
          "silent minimize refusal has bounded fallback and leaves window accessible");
    refusedWindow=nullptr;
    action(LayoutMaster);
    check(until([&]{for(const auto& client:clients)if(client.ribbonParked)return false;return true;}),"leaving ribbon releases all current owned parking");
    check(IsIconic(manuallyMinimized),"layout change preserves user minimization");
    action(LayoutRibbon); configure(); check(ribbonTiling && !smartTiling,"ribbon persists through validated reload");
    action(NextLayout); check(!ribbonTiling && !smartTiling && mode==layout::Mode::Master,"ordinary layout cycle exits experiment");
    deferShows=true;
    action(LayoutRibbon);
    check(!deferred.empty(),"queue delayed native parking regression");
    auto pendingCount=deferred.size();
    action(LayoutMaster);
    check(deferred.size()>pendingCount,"mode exit queues compensation even before native minimize is observed");
    deferShows=false;
    for(auto operation:deferred) ShowWindowAsync(operation.first,operation.second);
    deferred.clear();
    check(until([&]{refresh();for(const auto& client:clients)if(client.w!=manuallyMinimized&&IsIconic(client.w))return false;return true;}),
          "delayed minimize cannot strand a window after leaving ribbon");
    action(LayoutRibbon); refresh(); check(until(stable),"final ribbon viewport settles");
    Stop(); runtime.started=false;
    for(auto window:{first,second,third,fourth}) {
        check(until([&] { return !GetPropW(window,L"NotNow.RibbonParked") &&
            (window==manuallyMinimized ? IsIconic(window) : !IsIconic(window)); }),
            "stop releases owned minimization and preserves user state");
    }
}
int wmain() {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try { modelTests(); nativeTests(); std::cout<<ribbonChecks<<" ribbon model/Win32 checks passed on isolated desktop\n"; return 0; }
    catch(const std::exception& error){std::cerr<<"FAIL ribbon: "<<error.what()<<std::endl;return 1;}
}
