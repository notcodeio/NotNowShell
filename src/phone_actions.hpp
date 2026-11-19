#pragma once
// Phone link, what the PC really does for the phone (NotNowPhone.exe --serve): the clipboard, keys and the pointer, links and programs,
// received files, a card and a history line for a phone notification, and the state the "Phone" window shows.
// `NOTNOW_PHONE_FAKE_INPUT=<file>` (tests): the actions that would touch the desktop (keys, mouse, lock, sleep, links, programs) are
// written to that file instead of being done.
#include <winsock2.h>
#include <shellapi.h>
#include <powrprof.h>
#include <shlobj.h>
#include "phone_server.hpp"
#include "quick_model.hpp"
#include "notify_history.hpp"

namespace phone {
constexpr UINT WindowMessage = 0x4E50;        // WM_COPYDATA dwData: serve -> window (state text)
enum : ULONG_PTR { CmdState = 1, CmdPairOpen = 2, CmdPairAnswer = 3, CmdForget = 4, CmdPairClose = 5, StateToWindow = 0x4E51 };

class RealActions : public Actions {
public:
    RealActions(std::wstring config, HWND serveWindow) : config_(std::move(config)), window_(serveWindow) {
        wchar_t fake[MAX_PATH];
        if (GetEnvironmentVariableW(L"NOTNOW_PHONE_FAKE_INPUT", fake, MAX_PATH) > 0) fakeFile_ = fake;
    }
    Server* server = nullptr;
    bool setting(const wchar_t* key, int fallback = 1) const { return GetPrivateProfileIntW(L"phone", key, fallback, config_.c_str()) != 0; }
    std::string lastClipboard() { std::lock_guard<std::mutex> l(m_); return lastClip_; }

    // ---- clipboard ----
    void clipboardText(const std::string& utf8) override {
        if (!setting(L"clipboard") || utf8.empty()) return;
        auto text = wideOf(utf8);
        if (text.size() > MaxText) return;
        {
            std::lock_guard<std::mutex> l(m_);
            lastClip_ = utf8; // the listener sees our own change and does not send it back
        }
        for (int i = 0; i < 10; ++i) {
            if (OpenClipboard(window_)) {
                EmptyClipboard();
                size_t bytes = (text.size() + 1) * sizeof(wchar_t);
                HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
                if (mem) {
                    memcpy(GlobalLock(mem), text.c_str(), bytes);
                    GlobalUnlock(mem);
                    if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
                }
                CloseClipboard();
                return;
            }
            Sleep(30);
        }
    }
    void rememberClipboard(const std::string& utf8) { std::lock_guard<std::mutex> l(m_); lastClip_ = utf8; }
    // ---- notifications: a line in the notification history (the centre shows it) and a short card ----
    void notify(const std::string& device, const std::string&, const std::string& app, const std::string& title, const std::string& text) override {
        if (!setting(L"notifications")) return;
        std::wstring who = wideOf(device) + (app.empty() ? L"" : L" · " + wideOf(app));
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        if (GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, config_.c_str()))
            quick::appendHistory(config_ + L".notifications.log", quick::formatLine(((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime, who, wideOf(title), wideOf(text)));
        if (GetPrivateProfileIntW(L"notifications", L"dnd", 0, config_.c_str())) return;
        PostMessageW(window_, CardMessage, 0, (LPARAM) new std::wstring(wideOf(title).empty() ? who + L": " + wideOf(text) : who + L": " + wideOf(title)));
    }
    void notifyGone(const std::string&) override {}
    // ---- keys and pointer ----
    void key(const std::string& name) override {
        if (fake("key " + name)) return;
        if (name == "lock") { LockWorkStation(); return; }
        if (name == "sleep") { SetSuspendState(FALSE, FALSE, FALSE); return; }
        WORD vk = name == "playpause" ? VK_MEDIA_PLAY_PAUSE : name == "next" ? VK_MEDIA_NEXT_TRACK : name == "prev" ? VK_MEDIA_PREV_TRACK
                : name == "volup" ? VK_VOLUME_UP : name == "voldown" ? VK_VOLUME_DOWN : name == "mute" ? VK_VOLUME_MUTE : 0;
        if (vk) tap(vk, false);
    }
    void mouse(int dx, int dy) override {
        if (fake("mouse " + std::to_string(dx) + "," + std::to_string(dy))) return;
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dx = dx;
        in.mi.dy = dy;
        in.mi.dwFlags = MOUSEEVENTF_MOVE;
        SendInput(1, &in, sizeof in);
    }
    void click(int button, int count) override {
        if (fake("click " + std::to_string(button) + "," + std::to_string(count))) return;
        DWORD down = button == 1 ? MOUSEEVENTF_RIGHTDOWN : button == 2 ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_LEFTDOWN;
        DWORD up = button == 1 ? MOUSEEVENTF_RIGHTUP : button == 2 ? MOUSEEVENTF_MIDDLEUP : MOUSEEVENTF_LEFTUP;
        for (int i = 0; i < count; ++i) {
            INPUT in[2]{};
            in[0].type = in[1].type = INPUT_MOUSE;
            in[0].mi.dwFlags = down;
            in[1].mi.dwFlags = up;
            SendInput(2, in, sizeof(INPUT));
            if (i + 1 < count) Sleep(40);
        }
    }
    void scroll(int tenths) override { // 10 = one notch up
        if (fake("scroll " + std::to_string(tenths))) return;
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = MOUSEEVENTF_WHEEL;
        in.mi.mouseData = (DWORD)(tenths * 12);
        SendInput(1, &in, sizeof in);
    }
    void typeText(const std::string& utf8) override {
        if (fake("type " + utf8)) return;
        for (wchar_t ch : wideOf(utf8)) {
            if (ch == L'\r') continue;
            if (ch == L'\n') { tap(VK_RETURN, false); continue; }
            if (ch == L'\t') { tap(VK_TAB, false); continue; }
            if (ch < 32) continue;
            INPUT in[2]{};
            in[0].type = in[1].type = INPUT_KEYBOARD;
            in[0].ki.wScan = in[1].ki.wScan = ch;
            in[0].ki.dwFlags = KEYEVENTF_UNICODE;
            in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(INPUT));
        }
    }
    void typeKey(const std::string& name) override {
        if (fake("typekey " + name)) return;
        struct Map { const char* name; WORD vk; bool extended; };
        static const Map map[] = {{"enter", VK_RETURN, false}, {"backspace", VK_BACK, false}, {"tab", VK_TAB, false}, {"esc", VK_ESCAPE, false},
                                  {"left", VK_LEFT, true}, {"right", VK_RIGHT, true}, {"up", VK_UP, true}, {"down", VK_DOWN, true},
                                  {"home", VK_HOME, true}, {"end", VK_END, true}, {"delete", VK_DELETE, true}, {"pageup", VK_PRIOR, true},
                                  {"pagedown", VK_NEXT, true}, {"space", VK_SPACE, false}};
        for (auto& m : map)
            if (name == m.name) { tap(m.vk, m.extended); return; }
    }
    // ---- links and programs ----
    bool openUrl(const std::string& url) override {
        if (fake("url " + url)) return true;
        return (INT_PTR)ShellExecuteW(nullptr, L"open", wideOf(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
    }
    bool launch(const std::string& name) override {
        auto wanted = wideOf(name);
        for (auto& app : programs())
            if (app.first == wanted) {
                if (fake("launch " + name)) return true;
                return (INT_PTR)ShellExecuteW(nullptr, L"open", app.second.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
            }
        return false; // only what the user put into [applications]: a phone cannot start an arbitrary command
    }
    std::vector<std::string> apps() override {
        std::vector<std::string> out;
        for (auto& app : programs()) out.push_back(utf8Of(app.first));
        return out;
    }
    // ---- files from the phone: Downloads\NotNow Phone\<name>, written as .part and renamed when the whole file is in ----
    bool fileOpen(const std::string& safeName, uint64_t) override {
        if (!setting(L"files")) return false;
        std::lock_guard<std::mutex> l(m_);
        closeFileLocked(false);
        PWSTR downloads = nullptr;
        std::wstring folder;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) && downloads) folder = downloads;
        CoTaskMemFree(downloads);
        if (folder.empty()) return false;
        folder += L"\\NotNow Phone";
        CreateDirectoryW(folder.c_str(), nullptr);
        auto name = wideOf(safeName);
        std::wstring stem = name, ext;
        auto dot = name.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) stem = name.substr(0, dot), ext = name.substr(dot);
        std::wstring target = folder + L"\\" + name;
        for (int n = 2; GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES && n < 1000; ++n) target = folder + L"\\" + stem + L" (" + std::to_wstring(n) + L")" + ext;
        file_ = CreateFileW((target + L".part").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) { file_ = nullptr; return false; }
        filePath_ = target;
        return true;
    }
    bool fileWrite(const std::string& bytes) override {
        std::lock_guard<std::mutex> l(m_);
        if (!file_) return false;
        DWORD wrote = 0;
        return WriteFile(file_, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr) && wrote == bytes.size();
    }
    void fileClose(bool ok) override {
        std::wstring done;
        {
            std::lock_guard<std::mutex> l(m_);
            if (!file_) return;
            done = closeFileLocked(ok);
        }
        if (!done.empty()) {
            auto leaf = done.substr(done.find_last_of(L'\\') + 1);
            PostMessageW(window_, CardMessage, 1, (LPARAM) new std::wstring(leaf));
        }
    }
    void log(const std::string& line) override {
        SYSTEMTIME t;
        GetLocalTime(&t);
        char stamp[32];
        snprintf(stamp, sizeof stamp, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
        FILE* f = _wfopen((config_ + L".log").c_str(), L"ab");
        if (f) {
            fputs((std::string(stamp) + "Phone: " + line + "\n").c_str(), f);
            fclose(f);
        }
    }
    // ---- the window ----
    void pairNumber(const std::string& deviceName, const std::string& number) override {
        {
            std::lock_guard<std::mutex> l(m_);
            pairName_ = wideOf(deviceName);
            pairNumber_ = wideOf(number);
        }
        PostMessageW(window_, StateMessage, 1, 0); // opens the window if it is not open
    }
    void pairEnded(bool, const std::string&) override {
        {
            std::lock_guard<std::mutex> l(m_);
            pairName_.clear();
            pairNumber_.clear();
        }
        PostMessageW(window_, StateMessage, 0, 0);
    }
    void connected(const std::string& deviceId, const std::string&, bool yes) override {
        {
            std::lock_guard<std::mutex> l(m_);
            auto id = wideOf(hexOf(deviceId));
            if (yes) online_[id] = {-1, false};
            else online_.erase(id);
        }
        PostMessageW(window_, StateMessage, 0, 0);
    }
    void phoneInfo(const std::string& deviceId, int battery, bool charging) override {
        {
            std::lock_guard<std::mutex> l(m_);
            auto it = online_.find(wideOf(hexOf(deviceId)));
            if (it != online_.end()) it->second = {battery, charging};
        }
        PostMessageW(window_, StateMessage, 0, 0);
    }
    // The text pushed to the window: "pair|name|number", "phone|id|name|online|battery|charging" per paired phone, "pc|name".
    std::wstring stateText(Store& store, const std::string& pcName, bool pairingOpen) {
        std::lock_guard<std::mutex> l(m_);
        std::wstring out = L"pc|" + wideOf(pcName) + L"\npairing|" + (pairingOpen ? L"1" : L"0") + L"\n";
        if (!pairNumber_.empty()) out += L"pair|" + pairName_ + L"|" + pairNumber_ + L"\n";
        for (auto& d : store.list()) {
            auto name = wideOf(d.name);
            auto it = online_.find(wideOf(hexOf(d.id)));
            out += L"phone|" + wideOf(hexOf(d.id)) + L"|" + name + L"|" + (it != online_.end() ? L"1" : L"0") + L"|" +
                   std::to_wstring(it != online_.end() ? it->second.first : -1) + L"|" + (it != online_.end() && it->second.second ? L"1" : L"0") + L"\n";
        }
        return out;
    }
    static constexpr UINT StateMessage = WM_APP + 41, CardMessage = WM_APP + 42;

private:
    bool fake(const std::string& line) {
        if (fakeFile_.empty()) return false;
        std::lock_guard<std::mutex> l(m_);
        FILE* f = _wfopen(fakeFile_.c_str(), L"ab");
        if (f) {
            fputs((line + "\n").c_str(), f);
            fclose(f);
        }
        return true;
    }
    static void tap(WORD vk, bool extended) {
        INPUT in[2]{};
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[1].ki.wVk = vk;
        in[0].ki.dwFlags = extended ? KEYEVENTF_EXTENDEDKEY : 0;
        in[1].ki.dwFlags = KEYEVENTF_KEYUP | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
        SendInput(2, in, sizeof(INPUT));
    }
    std::vector<std::pair<std::wstring, std::wstring>> programs() {
        std::vector<std::pair<std::wstring, std::wstring>> out;
        std::vector<wchar_t> entries(16384);
        GetPrivateProfileSectionW(L"applications", entries.data(), (DWORD)entries.size(), config_.c_str());
        for (auto p = entries.data(); *p; p += wcslen(p) + 1) {
            std::wstring s = p;
            auto pos = s.find(L'=');
            if (pos == std::wstring::npos || pos == 0 || pos + 1 >= s.size()) continue;
            auto name = s.substr(0, pos);
            if (name == L"File Manager") continue; // that key is the file manager setting, not a program
            out.push_back({name, s.substr(pos + 1)});
        }
        return out;
    }
    std::wstring closeFileLocked(bool ok) { // returns the final path when the file was kept
        if (!file_) return {};
        CloseHandle(file_);
        file_ = nullptr;
        auto part = filePath_ + L".part";
        if (ok && MoveFileExW(part.c_str(), filePath_.c_str(), 0)) return filePath_;
        DeleteFileW(part.c_str());
        return {};
    }
    std::wstring config_;
    HWND window_;
    std::wstring fakeFile_;
    std::mutex m_;
    std::string lastClip_;
    std::wstring pairName_, pairNumber_, filePath_;
    std::map<std::wstring, std::pair<int, bool>> online_;
    HANDLE file_ = nullptr;
};
} // namespace phone
