#include "../src/panel.cpp"
#include <cstdio>
int main() {
    wchar_t temp[MAX_PATH], name[MAX_PATH]; GetTempPathW(MAX_PATH,temp); GetTempFileNameW(temp,L"B2S",0,name);
    host.config=name;
    ConfigTransaction tx(name); bool seeded=tx.begin() && tx.write(L"appearance",L"panelOrder",L"logo,spaces,tasks,mode,tray,clock") && tx.commit();
    auto locked=CreateFileW(name,GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    blockOrder=panel::parseOrder(L"clock,logo,spaces,tasks,mode,tray"); auto desired=blockOrder;
    saveOrder();
#ifdef SHELLARCHY_PANEL_SAVE_ERRORS
    bool ok=seeded && saveFailedUntil>GetTickCount64() && blockOrder==desired;
#else
    bool ok=false;
#endif
    CloseHandle(locked);
    saveOrder();
#ifdef SHELLARCHY_PANEL_SAVE_ERRORS
    ok &= !saveFailedUntil && blockOrder==desired && ini(name,L"appearance",L"panelOrder")==panel::formatOrder(desired);
#endif
    DeleteFileW(name);
    printf("%s locked INI preserves order, reports failure and retries\n",ok?"PASS":"FAIL");
    return ok?0:1;
}
