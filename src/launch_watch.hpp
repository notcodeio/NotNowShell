#pragma once
// A program that is slow to start (R92): a dead network drive can keep ShellExecute busy for tens of seconds, and by then the
// launcher window is already closed. run() (common.hpp) starts the program on a worker; this file holds what makes the wait
// visible and bounded, kept apart from common.hpp so it can be tested alone:
//   - Watch: after HintAfterMs without an answer the caller shows "Launching <name>...", after GiveUpMs an error instead of silence.
//     The start itself cannot be cancelled (the system call is still waiting): the program may still start if the drive wakes up.
//   - Inflight: the same start asked again while the first still waits is not started a second time (no pile of windows).
// The interface is shown by the module that has the card kit (launcher.cpp sets the hooks in common.hpp).
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <set>
#include <string>
#include <thread>
namespace launchwatch {
inline constexpr DWORD HintAfterMs = 1000, GiveUpMs = 15000;
// The name the person knows the program by: the file name without folder and extension ("D:\Tools\Editor.exe" -> "Editor").
// A Store id ("shell:AppsFolder\Publisher.App_xyz!App") or an address is shown as it is after the last separator.
inline std::wstring nameOf(const std::wstring& target) {
    std::wstring text = target;
    while (!text.empty() && (text.back() == L'\\' || text.back() == L'/')) text.pop_back();
    auto cut = text.find_last_of(L"\\/");
    if (cut != std::wstring::npos) text = text.substr(cut + 1);
    auto dot = text.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0 && text.size() - dot <= 5 && text.find(L'!') == std::wstring::npos) text.resize(dot);
    return text.empty() ? target : text;
}
// True for a path on another computer: \\server\share\... or a letter that Windows reports as a network drive.
// The drive type is a local table lookup: it does not wait for the network.
inline bool networkTarget(const std::wstring& target) {
    if (target.size() >= 2 && target[0] == L'\\' && target[1] == L'\\') return target.size() < 4 || target[2] != L'?';
    if (target.size() >= 3 && target[1] == L':' && (target[2] == L'\\' || target[2] == L'/')) {
        wchar_t root[4] = {target[0], L':', L'\\', 0};
        return GetDriveTypeW(root) == DRIVE_REMOTE;
    }
    return false;
}
inline std::wstring keyOf(const std::wstring& verb, const std::wstring& target, const std::wstring& arguments) {
    std::wstring key = verb + L"|" + target + L"|" + arguments;
    for (auto& c : key) c = (wchar_t)towlower(c);
    return key;
}
class Inflight {
  public:
    // False: the same start is already waiting, the caller must not start it again.
    bool begin(const std::wstring& key) {
        std::lock_guard<std::mutex> lock(lock_);
        return waiting_.insert(key).second;
    }
    void end(const std::wstring& key) {
        std::lock_guard<std::mutex> lock(lock_);
        waiting_.erase(key);
    }
    size_t count() {
        std::lock_guard<std::mutex> lock(lock_);
        return waiting_.size();
    }

  private:
    std::mutex lock_;
    std::set<std::wstring> waiting_;
};
// Launch workers that have not finished: a short-lived program (the notification centre) waits for them before it exits, so a start it
// asked for is not cut off and its error is not lost.
inline std::atomic<int>& workers() {
    static std::atomic<int> count{0};
    return count;
}
inline Inflight& inflight() {
    static Inflight instance;
    return instance;
}
// Runs a small thread beside the slow call. `onHint` fires once after `hintAfter` ms, `onGiveUp` once after `giveUp` ms, both from
// the watch thread, and neither fires when finish() came first. finish() ends the watch and joins the thread: it never waits
// for the caller's call, only for a hook that is still running.
class Watch {
  public:
    template <class Hint, class GiveUp>
    Watch(DWORD hintAfter, DWORD giveUp, Hint onHint, GiveUp onGiveUp) {
        thread_ = std::thread([this, hintAfter, giveUp, onHint, onGiveUp]() {
            std::unique_lock<std::mutex> lock(lock_);
            if (wake_.wait_for(lock, std::chrono::milliseconds(hintAfter), [this] { return done_; })) return;
            hinted_ = true;
            lock.unlock();
            onHint();
            lock.lock();
            DWORD rest = giveUp > hintAfter ? giveUp - hintAfter : 0;
            if (wake_.wait_for(lock, std::chrono::milliseconds(rest), [this] { return done_; })) return;
            gaveUp_ = true;
            lock.unlock();
            onGiveUp();
        });
    }
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;
    ~Watch() { finish(); }
    void finish() {
        {
            std::lock_guard<std::mutex> lock(lock_);
            done_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    bool hinted() {
        std::lock_guard<std::mutex> lock(lock_);
        return hinted_;
    }
    bool gaveUp() {
        std::lock_guard<std::mutex> lock(lock_);
        return gaveUp_;
    }

  private:
    std::mutex lock_;
    std::condition_variable wake_;
    bool done_ = false, hinted_ = false, gaveUp_ = false;
    std::thread thread_;
};
} // namespace launchwatch
