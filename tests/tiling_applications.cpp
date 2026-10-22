#include "suite_lock.hpp"
#include "../src/common.hpp"
#include <imm.h>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <iomanip>

namespace applications {
static unsigned checks=0;
static HWND measuredWindow=nullptr;
static std::uint64_t locationEvents=0;
static DWORD measuredSince=0;
static void CALLBACK moved(HWINEVENTHOOK,DWORD,HWND window,LONG object,LONG child,DWORD,DWORD time) {
    if(window==measuredWindow&&object==OBJID_WINDOW&&child==CHILDID_SELF&&(LONG)(time-measuredSince)>=0)++locationEvents;
}
static void require(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
    ++checks;std::cout<<"PASS "<<message<<std::endl;
}
static void pump() {
    MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
}
static bool until(const std::function<bool()>& predicate,unsigned timeout=15000) {
    auto deadline=GetTickCount64()+timeout;
    do{pump();if(predicate())return true;Sleep(5);}while(GetTickCount64()<deadline);return false;
}
static void wait(unsigned milliseconds) {
    auto deadline=GetTickCount64()+milliseconds;
    do{pump();Sleep(5);}while(GetTickCount64()<deadline);
}
static std::wstring absolute(const std::wstring& path) {
    wchar_t result[32768]{};
    auto count=GetFullPathNameW(path.c_str(),32768,result,nullptr);
    return count&&count<32768?result:L"";
}
struct Environment {
    HDESK original=nullptr,desktop=nullptr;
    HANDLE browserJob=nullptr,watcher=nullptr;
    PROCESS_INFORMATION core{};
    HWND controller=nullptr;
    std::wstring desktopName,root,directory,profile,browserProfile;
    std::vector<PROCESS_INFORMATION> browserProcesses;
    std::vector<HWND> windows;
    std::vector<RECT> initial;
    bool success=false,directoryOwned=false;
    ~Environment() {
        if(!success) {
            for(auto window:windows) {
                RECT bounds{};GetWindowRect(window,&bounds);
                std::wcerr<<L"application diagnostic hwnd="<<window<<L" iconic="<<IsIconic(window)<<L" visible="<<IsWindowVisible(window)
                    <<L" managed="<<GetPropW(window,L"Shellarchy.Managed")<<L" floating="<<GetPropW(window,L"Shellarchy.Floating")
                    <<L" parked="<<GetPropW(window,L"Shellarchy.RibbonParked")<<L" bounds="<<bounds.left<<L","<<bounds.top<<L","<<bounds.right<<L","<<bounds.bottom<<std::endl;
            }
        }
        if(controller&&IsWindow(controller))PostMessageW(controller,WM_CLOSE,0,0);
        if(core.hProcess) {
            if(!until([&]{return WaitForSingleObject(core.hProcess,0)==WAIT_OBJECT_0;},15000))TerminateProcess(core.hProcess,99);
            WaitForSingleObject(core.hProcess,5000);CloseHandle(core.hProcess);CloseHandle(core.hThread);
        }
        if(watcher){until([&]{return WaitForSingleObject(watcher,0)==WAIT_OBJECT_0;},15000);CloseHandle(watcher);}
        for(auto window:windows)if(IsWindow(window))PostMessageW(window,WM_CLOSE,0,0);
        if(browserJob) {
            until([&]{JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};return QueryInformationJobObject(browserJob,JobObjectBasicAccountingInformation,&accounting,sizeof(accounting),nullptr)&&!accounting.ActiveProcesses;},5000);
            TerminateJobObject(browserJob,0);CloseHandle(browserJob);
        }
        for(auto process:browserProcesses){WaitForSingleObject(process.hProcess,5000);CloseHandle(process.hProcess);CloseHandle(process.hThread);}
        if(desktop){SetThreadDesktop(original);CloseDesktop(desktop);}
        if(directoryOwned)std::wcout<<L"Owned application artifacts: "<<directory<<std::endl;
    }
    bool owns(DWORD pid) const {
        auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);BOOL owned=FALSE;
        if(process){IsProcessInJob(process,browserJob,&owned);CloseHandle(process);}return owned!=FALSE;
    }
    std::vector<HWND> browserWindows() const {
        struct Query {const Environment* environment;std::vector<HWND> result;} query{this};
        EnumDesktopWindows(desktop,[](HWND window,LPARAM value)->BOOL {
            auto& query=*(Query*)value;DWORD pid=0;GetWindowThreadProcessId(window,&pid);
            wchar_t cls[128]{};GetClassNameW(window,cls,128);
            if(!wcscmp(cls,L"Chrome_WidgetWin_1")&&appWindow(window)&&query.environment->owns(pid))query.result.push_back(window);
            return TRUE;
        },(LPARAM)&query);
        return query.result;
    }
    void launchContained(const std::wstring& executable,std::wstring command) {
        STARTUPINFOW startup{sizeof(startup)};startup.lpDesktop=desktopName.data();PROCESS_INFORMATION process{};
        require(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,root.c_str(),&startup,&process)!=0,
                "launch explicitly selected application suspended on private desktop");
        if(!AssignProcessToJobObject(browserJob,process.hProcess)) {
            TerminateProcess(process.hProcess,99);CloseHandle(process.hThread);CloseHandle(process.hProcess);
            throw std::runtime_error("Cannot contain browser process; no uncontained launch permitted");
        }
        browserProcesses.push_back(process);
        require(ResumeThread(process.hThread)!=DWORD(-1),"application is resumed only after assignment to owned job");
    }
    void launchBrowser(const std::wstring& browser) {
        launchContained(browser,L"\""+browser+L"\" --user-data-dir=\""+browserProfile+L"\" --no-first-run --no-default-browser-check --disable-background-networking --new-window about:blank");
    }
    HWND launchFiles(const std::wstring& files) {
        launchContained(files,L"\""+files+L"\" --config \""+profile+L"\" \""+directory+L"\"");
        HWND found=nullptr;
        require(until([&]{
            struct Query {const Environment* environment;HWND found=nullptr;} query{this};
            EnumDesktopWindows(desktop,[](HWND window,LPARAM value)->BOOL {
                auto& query=*(Query*)value;DWORD pid=0;GetWindowThreadProcessId(window,&pid);wchar_t cls[128]{};GetClassNameW(window,cls,128);
                if(!wcscmp(cls,L"Shellarchy.Files")&&appWindow(window)&&query.environment->owns(pid)){query.found=window;return FALSE;}
                return TRUE;
            },(LPARAM)&query);
            found=query.found;return found!=nullptr;
        }),"actual Files window belongs to isolated application job and opens only owned test directory");
        return found;
    }
    void closeBrowser() {
        for(auto window:windows)if(IsWindow(window))PostMessageW(window,WM_CLOSE,0,0);
        auto empty=[&]{JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};return QueryInformationJobObject(browserJob,JobObjectBasicAccountingInformation,&accounting,sizeof(accounting),nullptr)&&!accounting.ActiveProcesses;};
        if(!until(empty,5000))require(TerminateJobObject(browserJob,0)!=0,"terminate only remaining processes in owned fresh-profile job");
        require(until(empty,15000),"owned application job has no remaining processes after cleanup");
    }
};
static bool policyOverride() {
    for(auto hive:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE})
        for(auto key:{L"Software\\Policies\\BraveSoftware\\Brave",L"Software\\Policies\\Google\\Chrome",L"Software\\Policies\\Microsoft\\Edge"}) {
            DWORD size=0;
            if(RegGetValueW(hive,key,L"UserDataDir",RRF_RT_ANY,nullptr,nullptr,&size)==ERROR_SUCCESS)return true;
        }
    return false;
}
static void operation(Environment& environment,int command,HWND window=nullptr) {
    require(PostMessageW(environment.controller,EV_COMMAND,command,(LPARAM)window)!=0,"queue actual core operation for installed application");
}
static bool managed(const Environment& environment) {
    for(auto window:environment.windows)if(!IsWindow(window)||!GetPropW(window,L"Shellarchy.Managed"))return false;
    return true;
}
static bool disjoint(const Environment& environment) {
    std::vector<RECT> rectangles;
    for(auto window:environment.windows) {
        if(IsIconic(window)||!IsWindowVisible(window)||GetPropW(window,L"Shellarchy.Floating"))return false;
        RECT bounds{};
        if(FAILED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&bounds,sizeof(bounds)))&&!GetWindowRect(window,&bounds))return false;
        if(bounds.right<=bounds.left||bounds.bottom<=bounds.top)return false;
        MONITORINFO monitor{sizeof(monitor)};
        if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)||bounds.left<monitor.rcMonitor.left||
            bounds.top<monitor.rcMonitor.top||bounds.right>monitor.rcMonitor.right||bounds.bottom>monitor.rcMonitor.bottom)return false;
        for(const auto& other:rectangles) {RECT overlap{};if(IntersectRect(&overlap,&bounds,&other))return false;}
        rectangles.push_back(bounds);
    }
    return rectangles.size()==environment.windows.size();
}
static std::vector<RECT> rectangles(const Environment& environment) {
    std::vector<RECT> result;
    for(auto window:environment.windows){RECT bounds{};if(!GetWindowRect(window,&bounds))return {};result.push_back(bounds);}
    return result;
}
static bool equal(const std::vector<RECT>& first,const std::vector<RECT>& second) {
    if(first.size()!=second.size())return false;
    for(std::size_t index=0;index<first.size();++index)if(!EqualRect(&first[index],&second[index]))return false;
    return true;
}
static std::uint64_t ticks(FILETIME value) {return (std::uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;}
static std::uint64_t cpu(HANDLE process) {
    FILETIME creation{},exit{},kernel{},user{};
    require(GetProcessTimes(process,&creation,&exit,&kernel,&user)!=0,"read actual core CPU accounting");
    return ticks(kernel)+ticks(user);
}
static double clockMilliseconds() {
    LARGE_INTEGER value{},frequency{};QueryPerformanceCounter(&value);QueryPerformanceFrequency(&frequency);
    return double(value.QuadPart)*1000.0/double(frequency.QuadPart);
}
static void nativeMeasurements(Environment& environment,unsigned idleSeconds) {
    wait(500);
    auto expected=rectangles(environment);
    auto hook=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,moved,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    require(hook!=nullptr,"observe actual browser root location events for displacement acknowledgment");
    struct Hook {
        HWINEVENTHOOK value;
        ~Hook(){UnhookWinEvent(value);measuredWindow=nullptr;}
    } observer{hook};
    std::vector<double> samples;
    for(unsigned index=0;index<42;++index) {
        auto window=environment.windows[index%environment.windows.size()];
        auto before=expected[index%environment.windows.size()];
        measuredWindow=window;measuredSince=GetTickCount();auto events=locationEvents;auto start=clockMilliseconds();
        require(SetWindowPos(window,nullptr,before.left+13,before.top+11,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER|SWP_ASYNCWINDOWPOS)!=0,
                "displace only owned real application window asynchronously");
        require(until([&]{return locationEvents>events;}),"actual native event acknowledges application displacement even if layout already recovered");
        PostMessageW(environment.controller,EV_REFRESH,0,0);
        require(until([&]{return locationEvents>=events+2&&equal(rectangles(environment),expected);}),"actual application displacement and restoration events converge to expected rectangles");
        if(index>=2)samples.push_back(clockMilliseconds()-start);
    }
    std::sort(samples.begin(),samples.end());
    auto start=clockMilliseconds();auto beforeCpu=cpu(environment.core.hProcess);unsigned changes=0;
    auto deadline=GetTickCount64()+idleSeconds*1000;
    do{pump();if(!equal(rectangles(environment),expected))++changes;Sleep(5);}while(GetTickCount64()<deadline);
    auto elapsed=clockMilliseconds()-start;auto cpuMs=double(cpu(environment.core.hProcess)-beforeCpu)/10000.0;
    std::cout<<std::fixed<<std::setprecision(3)<<"real_application_native_roundtrip_samples="<<samples.size()<<", p50_ms="<<samples[(samples.size()+1)/2-1]
        <<", p95_ms="<<samples[(samples.size()*95+99)/100-1]<<", idle_ms="<<elapsed<<", core_cpu_ms="<<cpuMs
        <<", core_one_cpu_percent="<<100.0*cpuMs/elapsed<<", observed_idle_geometry_changes="<<changes
        <<", excludes_application_content_DWM_GPU_watcher=true\n";
    require(changes==0,"real application idle has no observed spontaneous native layout changes");
}
static void run(const std::wstring& executable,const std::wstring& browser,unsigned windowCount,unsigned idleSeconds,const std::wstring& files) {
    require(GetFileAttributesW(executable.c_str())!=INVALID_FILE_ATTRIBUTES,"canonical core executable exists");
    require(GetFileAttributesW(browser.c_str())!=INVALID_FILE_ATTRIBUTES,"explicit installed browser exists");
    require(!policyOverride(),"no enterprise user-data-dir policy can override profile isolation");
    Environment environment;
    environment.root=executable.substr(0,executable.find_last_of(L"\\/"));
    environment.directory=environment.root+L"\\application-test-"+std::to_wstring(GetCurrentProcessId());
    require(CreateDirectoryW(environment.directory.c_str(),nullptr)!=0,"create unique owned application data directory inside canonical build");
    environment.directoryOwned=true;
    environment.profile=environment.directory+L"\\shellarchy.ini";
    environment.browserProfile=environment.directory+L"\\browser-profile";
    require(CreateDirectoryW(environment.browserProfile.c_str(),nullptr)!=0,"create fresh empty browser profile without touching user profile");
    auto write=[&](const wchar_t* section,const wchar_t* key,const wchar_t* value){require(WritePrivateProfileStringW(section,key,value,environment.profile.c_str())!=0,"write isolated application test configuration");};
    write(L"modules",L"windows",L"1");write(L"modules",L"panel",L"0");write(L"modules",L"launcher",L"1");write(L"modules",L"tray",L"0");
    write(L"windows",L"layout",L"smart");write(L"windows",L"tiling",L"1");write(L"windows",L"smartMinWidth",L"0");write(L"windows",L"smartMinHeight",L"0");
    write(L"windows",L"floatClasses",L"");write(L"windows",L"gameFloat",L"0");write(L"windows",L"unfocusedGraceMs",L"0");write(L"keys",L"modifier",L"ctrlalt");
    write(L"keys",L"emergency",L"Ctrl+Alt+Shift+F12");write(L"recovery",L"explorerOnCrash",L"0");write(L"launcher",L"storeApps",L"0");
    environment.original=GetThreadDesktop(GetCurrentThreadId());environment.desktopName=L"Shellarchy.Applications."+std::to_wstring(GetCurrentProcessId());
    environment.desktop=CreateDesktopW(environment.desktopName.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    require(environment.desktop&&SetThreadDesktop(environment.desktop),"create noninteractive private application desktop");
    require(ImmDisableIME(DWORD(-1))!=0,"test driver does not hold shared IME locks");
    environment.browserJob=CreateJobObjectW(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(environment.browserJob&&SetInformationJobObject(environment.browserJob,JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"create owned kill-on-close browser job without disabling its sandbox");
    for(unsigned count=1;count<=windowCount;++count) {
        environment.launchBrowser(browser);
        require(until([&]{return environment.browserWindows().size()>=std::size_t(count);},45000),"installed Chromium browser creates actual native application window");
    }
    environment.windows=environment.browserWindows();
    require(environment.windows.size()>=windowCount&&environment.windows.size()<=20,"all measured browser windows belong to private job and desktop");
    require(GetFileAttributesW((environment.browserProfile+L"\\Local State").c_str())!=INVALID_FILE_ATTRIBUTES,"installed browser wrote Local State in explicit owned profile");
    auto browserCount=environment.windows.size();
    if(!files.empty()) {
        require(GetFileAttributesW(files.c_str())!=INVALID_FILE_ATTRIBUTES,"explicit production Files executable exists");
        environment.windows.push_back(environment.launchFiles(files));
    }
    wait(1000);
    for(auto window:environment.windows){RECT bounds{};require(GetWindowRect(window,&bounds)!=0,"capture real application placement before management");environment.initial.push_back(bounds);}
    std::wcout<<L"Browser executable: "<<browser<<L"\nPrivate profile: "<<environment.browserProfile<<L"\nBrowser windows: "<<browserCount
        <<L"\nApplication windows: "<<environment.windows.size()<<L"\nNative Files included: "<<!files.empty()<<std::endl;
    STARTUPINFOW startup{sizeof(startup)};startup.lpDesktop=environment.desktopName.data();
    auto command=L"\""+executable+L"\" --shell --config \""+environment.profile+L"\"";
    require(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,environment.root.c_str(),&startup,&environment.core)!=0,"start actual core against real browser on private desktop");
    require(until([&]{environment.controller=FindWindowW(L"Shellarchy.Controller",nullptr);return environment.controller&&GetPropW(environment.controller,L"Shellarchy.ConfigRevision")&&FindWindowW(L"Shellarchy.Windows",nullptr);},45000),"actual core and windows module ready");
    require(until([&]{auto watcher=FindWindowW(L"Shellarchy.Recovery",nullptr);DWORD pid=0;if(watcher)GetWindowThreadProcessId(watcher,&pid);if(pid)environment.watcher=OpenProcess(SYNCHRONIZE,FALSE,pid);return environment.watcher!=nullptr;}),"retain independent watcher handle for actual application cleanup");
    require(until([&]{return managed(environment)&&disjoint(environment);}),"Smart tiles actual Chromium windows without floating or overlap");
    for(auto mode:{LayoutMaster,LayoutGrid,LayoutSmart}) {
        auto before=rectangles(environment);
        operation(environment,mode);
        auto name=mode==LayoutMaster?L"master":mode==LayoutGrid?L"grid":L"smart";
        require(until([&]{return ini(environment.profile.c_str(),L"windows",L"layout")==name&&disjoint(environment)&&!equal(rectangles(environment),before);}),"real browser actually changes and accepts selected native layout geometry");
        wait(200);require(disjoint(environment),"real browser layout remains disjoint and on-screen after native settling");
    }
    nativeMeasurements(environment,idleSeconds);
    auto first=environment.windows[0],second=environment.windows[1];
    operation(environment,ToggleFloat,first);
    require(until([&]{return GetPropW(first,L"Shellarchy.Floating")!=nullptr;}),"actual browser can leave automatic tiling explicitly");
    operation(environment,ToggleFloat,first);
    require(until([&]{return disjoint(environment);}),"actual browser returns from floating without overlap");
    operation(environment,MoveWorkspace+1,first);
    require(until([&]{return !IsWindowVisible(first);}),"actual Chromium window hides on another workspace");
    operation(environment,Workspace+1);
    require(until([&]{return IsWindowVisible(first)&&!IsWindowVisible(second);}),"actual Chromium workspace switching preserves ownership");
    operation(environment,MoveWorkspace,first);operation(environment,Workspace);
    require(until([&]{return disjoint(environment);}),"actual Chromium windows rejoin source workspace layout");
    operation(environment,LayoutRibbon);
    require(until([&]{for(auto window:environment.windows)if(IsIconic(window)&&GetPropW(window,L"Shellarchy.RibbonParked"))return true;return false;}),"ribbon parks actual Chromium window using owned native minimize");
    HWND parked=nullptr;for(auto window:environment.windows)if(GetPropW(window,L"Shellarchy.RibbonParked")){parked=window;break;}
    require(parked!=nullptr,"actual ribbon parked browser target found");
    ShowWindowAsync(parked,SW_SHOWNOACTIVATE);
    require(until([&]{return !IsIconic(parked)&&!GetPropW(parked,L"Shellarchy.RibbonParked")&&!GetPropW(parked,L"Shellarchy.Floating");}),"actual Chromium native restore reveals ribbon window without floating");
    operation(environment,LayoutMaster);
    require(until([&]{for(auto window:environment.windows)if(IsIconic(window)||GetPropW(window,L"Shellarchy.RibbonParked"))return false;return true;}),"ribbon exit restores actual browser-owned minimization");
    operation(environment,LayoutGroups);operation(environment,GroupBegin,first);operation(environment,GroupJoin,second);
    require(until([&]{return IsIconic(second)&&GetPropW(second,L"Shellarchy.RibbonParked")&&!IsIconic(first);}),"group adapter parks inactive actual Chromium tab");
    ShowWindowAsync(second,SW_SHOWNOACTIVATE);
    require(until([&]{return !IsIconic(second)&&!GetPropW(second,L"Shellarchy.RibbonParked")&&IsIconic(first)&&!GetPropW(second,L"Shellarchy.Floating");}),"actual Chromium native restore switches group tab safely");
    operation(environment,MinimizeManaged,second);
    require(until([&]{return IsIconic(second)&&!GetPropW(second,L"Shellarchy.RibbonParked")&&!IsIconic(first);}),
            "actual Chromium user minimize is preserved while remaining tab is shown");
    operation(environment,GroupSelect,second);
    require(until([&]{return !IsIconic(second)&&!GetPropW(second,L"Shellarchy.RibbonParked")&&IsIconic(first)&&!GetPropW(second,L"Shellarchy.Floating");}),
            "explicit group tab selection restores genuinely user minimized Chromium window");
    operation(environment,GroupDissolve,second);
    require(until([&]{return !IsIconic(first)&&!IsIconic(second);}),"actual Chromium group dissolution releases inactive tab");
    PostMessageW(environment.controller,WM_CLOSE,0,0);
    require(until([&]{return WaitForSingleObject(environment.core.hProcess,0)==WAIT_OBJECT_0;}),"actual core exits cleanly with installed browser still running");
    require(until([&]{for(std::size_t index=0;index<environment.windows.size();++index){RECT bounds{};if(!IsWindowVisible(environment.windows[index])||IsIconic(environment.windows[index])||GetPropW(environment.windows[index],L"Shellarchy.Managed")||GetPropW(environment.windows[index],L"Shellarchy.RibbonParked")||!GetWindowRect(environment.windows[index],&bounds)||!EqualRect(&bounds,&environment.initial[index]))return false;}return true;}),"real browser geometry and visibility restored after core exit");
    require(until([&]{return WaitForSingleObject(environment.watcher,0)==WAIT_OBJECT_0;}),"independent application-test watcher terminates after clean core exit");
    environment.closeBrowser();environment.success=true;
}
}
int wmain(int argc,wchar_t** argv) {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(argc<3||argc>6){std::cerr<<"Usage: tiling-application-tests.exe <canonical Shellarchy.exe> <installed Chromium browser.exe> [windows=3] [idle-seconds=2] [Files.exe]\n";return 2;}
    try {
        wchar_t* end=nullptr;unsigned count=3,idle=2;
        if(argc>=4){auto value=wcstoul(argv[3],&end,10);if(!*argv[3]||*end||value<3||value>20)throw std::runtime_error("Window count must be 3..20");count=(unsigned)value;}
        if(argc>=5){auto value=wcstoul(argv[4],&end,10);if(!*argv[4]||*end||value<1||value>120)throw std::runtime_error("Idle seconds must be 1..120");idle=(unsigned)value;}
        applications::run(applications::absolute(argv[1]),applications::absolute(argv[2]),count,idle,argc==6?applications::absolute(argv[5]):L"");
        std::cout<<applications::checks<<" real application compatibility checks passed\n";return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL real applications: "<<error.what()<<std::endl;return 1;}
}
