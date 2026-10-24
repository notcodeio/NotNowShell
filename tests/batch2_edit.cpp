#include "../src/common.hpp"
static int replacements=0;
static BOOL countedReplace(LPCWSTR from,LPCWSTR to,DWORD flags) { ++replacements; return MoveFileExW(from,to,flags); }
#define MoveFileExW countedReplace
#include "../src/panel.cpp"
#undef MoveFileExW
#include "suite_lock.hpp"
#include <cstdio>
static int passed=0, failed=0;
static void check(bool ok,const char* text) { if(ok) ++passed; else { ++failed; printf("FAIL %s\n",text); } }
static std::vector<char> bytes(const wchar_t* name) {
    auto h=CreateFileW(name,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(h==INVALID_HANDLE_VALUE)return {}; DWORD size=GetFileSize(h,nullptr),got=0; std::vector<char> b(size); ReadFile(h,b.data(),size,&got,nullptr); CloseHandle(h); return b;
}
int main() {
#ifndef SHELLARCHY_PANEL_DRAFT
    printf("FAIL panel has no cancellable draft\n"); return 1;
#else
    SuiteLock lock;
    auto originalDesktop=GetThreadDesktop(GetCurrentThreadId());
    auto desktopName=L"Shellarchy.Batch2.Edit."+std::to_wstring(GetCurrentProcessId());
    auto desk=CreateDesktopW(desktopName.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desk || !SetThreadDesktop(desk))return 2;
    wchar_t temp[MAX_PATH],name[MAX_PATH]; GetTempPathW(MAX_PATH,temp); GetTempFileNameW(temp,L"B2E",0,name);
    host.config=name; host.shell=TRUE;
    { ConfigTransaction tx(name); tx.begin(); tx.write(L"appearance",L"panelHeight",L"42"); tx.commit(); }
    auto original=bytes(name);
    WNDCLASSW wc{}; wc.hInstance=GetModuleHandleW(nullptr); wc.lpfnWndProc=proc; wc.lpszClassName=L"Shellarchy.Batch2.Edit"; RegisterClassW(&wc);
    Panel p{}; p.monitor=MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY);
    CreateWindowExW(WS_EX_NOACTIVATE,wc.lpszClassName,L"",WS_POPUP,0,0,960,58,nullptr,nullptr,wc.hInstance,&p);
    panels.push_back(&p); auto baseline=blockOrder;
    setEditing(true); editKey(p.w,VK_RIGHT,false,false); changeDraftHeight(6);
    check(editing && blockOrder!=baseline && bytes(name)==original,"draft changes never write INI");
    setEditing(false);
    check(!editing && blockOrder==baseline && panelHeight==42 && bytes(name)==original,"Cancel restores order height and byte-identical INI");
    setEditing(true);
    for(int i=0;i<25;++i) editKey(p.w,(i%2)?VK_LEFT:VK_RIGHT,false,false);
    check(editUndo.size()==20,"Undo retains at most twenty steps");
    int undone=0; while(!editUndo.empty()) { undoEdit(); ++undone; }
    check(undone==20 && bytes(name)==original,"twenty Undo operations do not write INI");
    setEditing(false); setEditing(true); editKey(p.w,VK_RIGHT,false,false); p.dragBlock=0; p.blockMoved=true;
    SendMessageW(p.w,WM_CAPTURECHANGED,0,0);
    check(!editing && blockOrder==baseline && bytes(name)==original,"capture loss cancels the entire draft");
    setEditing(true); editKey(p.w,VK_RIGHT,false,false); auto chosen=blockOrder;
    int before=replacements;
    check(finishEditing() && replacements==before+1 && !editing && ini(name,L"appearance",L"panelOrder")==panel::formatOrder(chosen),"Done commits draft order and height in exactly one replacement");
    original=bytes(name); baseline=blockOrder;
    setEditing(true); editKey(p.w,VK_RIGHT,false,false);
    auto locked=CreateFileW(name,GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    auto wanted=blockOrder;
    check(!finishEditing() && editing && blockOrder==wanted && saveFailedUntil>GetTickCount64(),"failed Done keeps visible draft and error");
    CloseHandle(locked); setEditing(false);
    check(bytes(name)==original && blockOrder==baseline,"Cancel after failed Done preserves original bytes");
    setEditing(true); editKey(p.w,VK_RIGHT,false,false); cancelForDisplayChange();
    check(!editing && bytes(name)==original,"display topology change cancels draft before monitor removal");
    setEditing(true); editKey(p.w,VK_ESCAPE,false,false);
    check(!editing && bytes(name)==original,"Escape cancels without a write");
    setEditing(true); editKey(p.w,VK_TAB,false,false); check(editSelected==1,"Tab selects next block");
    editKey(p.w,VK_TAB,false,true); check(editSelected==0,"Shift Tab selects previous block");
    auto previousOrder=blockOrder; editKey(p.w,VK_RIGHT,false,false); editKey(p.w,'Z',true,false);
    check(blockOrder==previousOrder,"Ctrl Z restores previous block order");
    resetDraftOrder(); undoEdit(); check(blockOrder==previousOrder,"default order is an undoable draft step");
    setEditing(false); check((GetWindowLongPtrW(p.w,GWL_EXSTYLE)&WS_EX_NOACTIVATE)!=0,"normal panel restores no-activate style");
    auto first=CreateWindowExW(0,L"STATIC",L"A",WS_POPUP,0,0,10,10,nullptr,nullptr,wc.hInstance,nullptr);
    auto second=CreateWindowExW(0,L"STATIC",L"B",WS_POPUP,0,0,10,10,nullptr,nullptr,wc.hInstance,nullptr);
    p.tasks={first,second};p.order=p.tasks;p.customOrder=true;
    setEditing(true);rememberEdit();std::swap(p.tasks[0],p.tasks[1]);p.order=p.tasks;undoEdit();
    check(p.tasks==std::vector<HWND>{first,second},"Undo restores transient task icon order");
    rememberEdit();std::swap(p.tasks[0],p.tasks[1]);p.order=p.tasks;setEditing(false);
    check(p.tasks==std::vector<HWND>{first,second} && bytes(name)==original,"Cancel restores transient tasks without writing INI");
    setEditing(true);auto r=p.layout.cancel;auto at=MAKELPARAM((r.left+r.right)/2,(r.top+r.bottom)/2);
    SendMessageW(p.w,WM_LBUTTONUP,0,at);check(editing,"stray release does not activate Cancel");
    SendMessageW(p.w,WM_LBUTTONDOWN,MK_LBUTTON,at);SendMessageW(p.w,WM_LBUTTONUP,0,at);
    check(!editing && bytes(name)==original,"pressed Cancel button cancels the draft");
    p.tasks.clear();p.order.clear();DestroyWindow(first);DestroyWindow(second);
    panels.clear(); DestroyWindow(p.w); p.theme.free(); device.reset(); UnregisterClassW(wc.lpszClassName,wc.hInstance);
    DeleteFileW(name); SetThreadDesktop(originalDesktop); CloseDesktop(desk);
    printf("%d/%d batch2 editor checks passed\n",passed,passed+failed); return failed?1:0;
#endif
}
