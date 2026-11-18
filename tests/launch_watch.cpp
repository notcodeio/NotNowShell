// R92: the wait for a slow start is visible and bounded (src/launch_watch.hpp): the hint after a short time, the error after a longer
// one, nothing when the start answers in time, no second start of the same thing while the first waits.
#include "../src/launch_watch.hpp"
#include <atomic>
#include <cstdio>
static int checks = 0, failed = 0;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        ++failed;
        printf("FAIL %s\n", text);
    }
}
int wmain() {
    using namespace launchwatch;
    check(HintAfterMs >= 800 && HintAfterMs <= 1500, "the hint comes after about a second");
    check(GiveUpMs >= 12000 && GiveUpMs <= 20000, "the error comes after about fifteen seconds");
    check(nameOf(L"D:\\Tools\\Editor.exe") == L"Editor", "name: folder and extension are dropped");
    check(nameOf(L"notepad.exe") == L"notepad", "name: a bare file name");
    check(nameOf(L"\\\\server\\share\\Tool.EXE") == L"Tool", "name: a network path");
    check(nameOf(L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App") == L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App",
          "name: a Store id is kept whole after the last separator");
    check(nameOf(L"C:\\Folder\\") == L"Folder", "name: a folder");
    check(nameOf(L"") == L"", "name: empty");
    check(networkTarget(L"\\\\server\\share\\a.exe"), "a UNC path is a network target");
    check(!networkTarget(L"\\\\?\\C:\\a.exe"), "a long local path is not");
    check(!networkTarget(L"C:\\Windows\\notepad.exe"), "the system drive is not a network drive");
    check(!networkTarget(L"notepad.exe") && !networkTarget(L"ms-settings:display"), "a bare name or an address is not");
    check(keyOf(L"open", L"C:\\A.exe", L"-x") == keyOf(L"OPEN", L"c:\\a.EXE", L"-X"), "the key ignores case");
    check(keyOf(L"open", L"C:\\A.exe", L"") != keyOf(L"runas", L"C:\\A.exe", L""), "another verb is another start");
    check(keyOf(L"open", L"C:\\A.exe", L"1") != keyOf(L"open", L"C:\\A.exe", L"2"), "other arguments are another start");
    {
        Inflight set;
        check(set.begin(L"a"), "the first start is allowed");
        check(!set.begin(L"a"), "the same start while it waits is refused");
        check(set.begin(L"b"), "another start is allowed");
        check(set.count() == 2, "two starts wait");
        set.end(L"a");
        check(set.begin(L"a"), "after the first is done the same start is allowed again");
    }
    { // answers in time: no hint, no error
        std::atomic<int> hints{0}, gaveUp{0};
        {
            Watch watch(200, 600, [&] { ++hints; }, [&] { ++gaveUp; });
            Sleep(50);
            watch.finish();
        }
        Sleep(700);
        check(hints == 0 && gaveUp == 0, "a quick start shows nothing");
    }
    { // slower than the hint, in time for the error
        std::atomic<int> hints{0}, gaveUp{0};
        Watch watch(100, 1500, [&] { ++hints; }, [&] { ++gaveUp; });
        Sleep(400);
        check(hints == 1 && gaveUp == 0 && watch.hinted() && !watch.gaveUp(), "a slow start shows the hint once and no error yet");
        watch.finish();
        Sleep(300);
        check(hints == 1 && gaveUp == 0, "finishing before the limit cancels the error");
    }
    { // never answers
        std::atomic<int> hints{0}, gaveUp{0};
        Watch watch(100, 400, [&] { ++hints; }, [&] { ++gaveUp; });
        Sleep(900);
        check(hints == 1 && gaveUp == 1 && watch.gaveUp(), "a start that never answers gets the hint and then the error, each once");
        auto begin = GetTickCount64();
        watch.finish();
        check(GetTickCount64() - begin < 200, "finish does not wait for the call");
    }
    printf("%d/%d launch watch checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
