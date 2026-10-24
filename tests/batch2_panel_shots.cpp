#include "../src/panel.cpp"
#include <cstdio>
static bool legacyShot=false;
static Theme canvasTheme;
static LRESULT CALLBACK canvasProc(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m==WM_PAINT) {PAINTSTRUCT ps;auto dc=BeginPaint(w,&ps);RECT r;GetClientRect(w,&r);FillRect(dc,&r,canvasTheme.brush);EndPaint(w,&ps);return 0;}
    return DefWindowProcW(w,m,a,b);
}
static LRESULT CALLBACK shotProc(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m==WM_PAINT && legacyShot) {
        PAINTSTRUCT ps;BeginPaint(w,&ps);auto p=(Panel*)GetWindowLongPtrW(w,GWLP_USERDATA);RECT r;GetClientRect(w,&r);
        panel::Metrics metrics;metrics.width=r.right;metrics.height=r.bottom;metrics.dpi=p->dpi;metrics.tasks=(int)p->tasks.size();metrics.editing=editing;
        p->layout=panel::computeLegacy(metrics);drawDirect(p,p->layout);EndPaint(w,&ps);return 0;
    }
    return proc(w,m,a,b);
}
static void pump(UINT milliseconds) {auto until=GetTickCount64()+milliseconds;while(GetTickCount64()<until){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}Sleep(5);}}
static bool capture(HWND canvas,const std::wstring& path) {
    RECT r;GetWindowRect(canvas,&r);int width=r.right-r.left,height=r.bottom-r.top;
    auto screen=GetDC(nullptr),dc=CreateCompatibleDC(screen);auto bitmap=CreateCompatibleBitmap(screen,width,height);auto old=SelectObject(dc,bitmap);
    DwmFlush();BitBlt(dc,0,0,width,height,screen,r.left,r.top,SRCCOPY|CAPTUREBLT);SelectObject(dc,old);
    IWICImagingFactory* factory=nullptr;IWICBitmap* pixels=nullptr;IWICStream* stream=nullptr;IWICBitmapEncoder* encoder=nullptr;IWICBitmapFrameEncode* frame=nullptr;
    HRESULT hr=CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory));
    if(SUCCEEDED(hr))hr=factory->CreateBitmapFromHBITMAP(bitmap,nullptr,WICBitmapIgnoreAlpha,&pixels);
    if(SUCCEEDED(hr))hr=factory->CreateStream(&stream);
    if(SUCCEEDED(hr))hr=stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE);
    if(SUCCEEDED(hr))hr=factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder);
    if(SUCCEEDED(hr))hr=encoder->Initialize(stream,WICBitmapEncoderNoCache);
    if(SUCCEEDED(hr))hr=encoder->CreateNewFrame(&frame,nullptr);
    if(SUCCEEDED(hr))hr=frame->Initialize(nullptr);
    if(SUCCEEDED(hr))hr=frame->WriteSource(pixels,nullptr);
    if(SUCCEEDED(hr))hr=frame->Commit();
    if(SUCCEEDED(hr))hr=encoder->Commit();
    render::release(frame);render::release(encoder);render::release(stream);render::release(pixels);render::release(factory);
    DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(nullptr,screen);return SUCCEEDED(hr);
}
int wmain(int argc,wchar_t**argv) {
    if(argc!=2)return 2;SetProcessDPIAware();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    RECT workBefore{},workAfter{};SystemParametersInfoW(SPI_GETWORKAREA,0,&workBefore,0);
    HWND explorerTray=FindWindowW(L"Shell_TrayWnd",nullptr);BOOL trayWasVisible=IsWindowVisible(explorerTray);
    wchar_t temp[MAX_PATH],iniPath[MAX_PATH];GetTempPathW(MAX_PATH,temp);GetTempFileNameW(temp,L"B2V",0,iniPath);
    host.config=iniPath;host.shell=TRUE;panelOpacity=100;
    {ConfigTransaction tx(iniPath);tx.begin();tx.write(L"ui",L"language",L"ru");tx.commit();}
    tr::setLanguage(L"ru");canvasTheme.init(iniPath,144);device.ready();
    auto instance=GetModuleHandleW(nullptr);WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=canvasProc;wc.lpszClassName=L"Shellarchy.Batch2.Canvas";RegisterClassW(&wc);
    HWND canvas=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,wc.lpszClassName,L"",WS_POPUP,120,250,1640,260,nullptr,nullptr,instance,nullptr);
    wc.lpfnWndProc=shotProc;wc.lpszClassName=L"Shellarchy.Batch2.VisualPanel";RegisterClassW(&wc);
    Panel p{};p.direct=true;p.monitor=MonitorFromWindow(canvas,MONITOR_DEFAULTTONEAREST);
    HWND window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOREDIRECTIONBITMAP|WS_EX_NOACTIVATE,wc.lpszClassName,L"",WS_POPUP,140,270,1600,87,canvas,nullptr,instance,&p);
    KillTimer(window,5);panels.push_back(&p);
    for(int i=0;i<60;++i) p.tasks.push_back(CreateWindowExW(0,L"STATIC",(L"Sample "+std::to_wstring(i+1)).c_str(),WS_POPUP,0,0,1,1,nullptr,nullptr,instance,nullptr));
    ShowWindow(canvas,SW_SHOWNOACTIVATE);ShowWindow(window,SW_SHOWNOACTIVATE);
    auto shot=[&](const wchar_t* name,int dpWidth,bool before,bool edit) {
        if(editing)setEditing(false);
        legacyShot=before;
        if(edit)setEditing(true);
        int width=MulDiv(dpWidth,p.dpi,96);
        SetWindowPos(canvas,HWND_TOPMOST,120,250,width+40,260,SWP_NOACTIVATE);
        SetWindowPos(window,HWND_TOPMOST,140,270,width,MulDiv(58,p.dpi,96),SWP_NOACTIVATE);
        InvalidateRect(canvas,nullptr,FALSE);InvalidateRect(window,nullptr,FALSE);pump(180);
        return capture(canvas,std::wstring(argv[1])+L"\\"+name);
    };
    bool ok=shot(L"before-60-tasks.png",720,true,false);
    ok &= shot(L"after-60-tasks.png",720,false,false);
    ok &= shot(L"narrow-320.png",320,false,false);
    ok &= shot(L"editor-cancel-320.png",320,false,true);
    ok &= shot(L"editor-cancel.png",1000,false,true);
    auto blocked=CreateFileW(iniPath,GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    editKey(window,VK_RIGHT,false,false);bool refused=!finishEditing();pump(200);
    ok &= refused && capture(canvas,std::wstring(argv[1])+L"\\save-error.png");CloseHandle(blocked);
    setEditing(false);p.saveNotice.destroy();auto tasks=p.tasks;panels.clear();DestroyWindow(window);p.theme.free();
    for(auto task:tasks)DestroyWindow(task);DestroyWindow(canvas);canvasTheme.free();device.reset();
    UnregisterClassW(L"Shellarchy.Batch2.VisualPanel",instance);UnregisterClassW(L"Shellarchy.Batch2.Canvas",instance);
    DeleteFileW(iniPath);DeleteFileW((std::wstring(iniPath)+L".log").c_str());CoUninitialize();
    SystemParametersInfoW(SPI_GETWORKAREA,0,&workAfter,0);
    ok &= EqualRect(&workBefore,&workAfter) && trayWasVisible==IsWindowVisible(explorerTray);
    printf("%s six fixture screenshots; no core Start, appbar or taskbar takeover\n",ok?"PASS":"FAIL");return ok?0:1;
}
