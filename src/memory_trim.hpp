#pragma once
// Cold memory of a background program that has been idle for a while goes back to Windows (its working set is trimmed): what the file index
// holds is touched only by a search, what the Alt+Tab strip holds only while it is up. The pages stay in RAM on the standby list and come
// back in a moment when they are used, but Task Manager and a PC short of memory stop counting them against the program.
#include <windows.h>
#include <atomic>
namespace memtrim {
inline void trim() { SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }
class Idle {
  public:
    void active() {
        last_ = GetTickCount64();
        trimmed_ = false;
    }
    // Called now and then: trims once, after `quietMs` without `active()`.
    void tick(ULONGLONG quietMs) {
        if (!trimmed_ && GetTickCount64() - last_ >= quietMs) {
            trim();
            trimmed_ = true;
        }
    }

  private:
    std::atomic<ULONGLONG> last_{GetTickCount64()};
    std::atomic<bool> trimmed_{false};
};
} // namespace memtrim
