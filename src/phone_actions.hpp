#pragma once
// Phone link, what the PC really does for the phone (NotNowPhone.exe --serve): the clipboard, keys and the pointer, links and programs,
// received files, a card and a history line for a phone notification, and the state the "Phone" window shows.
// `NOTNOW_PHONE_FAKE_INPUT=<file>` (tests): the actions that would touch the desktop (keys, mouse, lock, sleep, links, programs) are
// written to that file instead of being done.
#include <winsock2.h>
#include <iphlpapi.h>
#include <shellapi.h>
#include <powrprof.h>
#include <shlobj.h>
#include <algorithm>
#include <shobjidl.h>
#include <wincodec.h>
#include "config_transaction.hpp"
#include "phone_server.hpp"
#include "quick_model.hpp"
#include "notify_history.hpp"
#include "phone_client.hpp"
#include "phone_programs.hpp"
#include "sysmon.hpp"
#include "media.hpp"

namespace phone {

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
        if (name == "shutdown" || name == "restart" || name == "logoff") { // [phone] power=0 keeps a phone from doing these
            if (setting(L"power")) powerOff(name);
            return;
        }
        WORD vk = name == "playpause" ? VK_MEDIA_PLAY_PAUSE : name == "next" ? VK_MEDIA_NEXT_TRACK : name == "prev" ? VK_MEDIA_PREV_TRACK
                : name == "volup" ? VK_VOLUME_UP : name == "voldown" ? VK_VOLUME_DOWN : name == "mute" ? VK_VOLUME_MUTE : 0;
        if (vk) tap(vk, false);
    }
    // Shut down, restart or sign out like the Start menu does: programs with unsaved work may still stop it (no force).
    static void powerOff(const std::string& what) {
        HANDLE token = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
            TOKEN_PRIVILEGES tp{};
            tp.PrivilegeCount = 1;
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &tp.Privileges[0].Luid)) AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
            CloseHandle(token);
        }
        UINT flag = what == "restart" ? EWX_REBOOT : what == "logoff" ? EWX_LOGOFF : EWX_SHUTDOWN;
        ExitWindowsEx(flag, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED);
    }
    // The network cards that can switch this PC on: the phone keeps their addresses and sends a magic packet when the PC is off.
    std::vector<std::string> wakeAddresses() override {
        std::vector<WakeAdapter> cards;
        ULONG size = 32 * 1024;
        std::vector<char> buffer(size);
        ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        auto first = (IP_ADAPTER_ADDRESSES*)buffer.data();
        ULONG result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, first, &size);
        if (result == ERROR_BUFFER_OVERFLOW) {
            buffer.resize(size);
            first = (IP_ADAPTER_ADDRESSES*)buffer.data();
            result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, first, &size);
        }
        if (result != NO_ERROR) return {};
        for (auto a = first; a; a = a->Next) {
            if (a->PhysicalAddressLength != 6) continue;
            WakeAdapter card;
            card.type = (int)a->IfType;
            card.up = a->OperStatus == IfOperStatusUp;
            card.gateway = a->FirstGatewayAddress != nullptr;
            std::wstring words = std::wstring(a->Description ? a->Description : L"") + L" " + (a->FriendlyName ? a->FriendlyName : L"");
            for (auto& c : words) c = (wchar_t)towlower(c);
            for (auto bad : {L"virtual", L"vethernet", L"hyper-v", L"vmware", L"vpn", L"tap-", L"wintun", L"tunnel", L"bluetooth", L"loopback", L"wan miniport", L"wireguard"})
                if (words.find(bad) != std::wstring::npos) card.isVirtual = true;
            memcpy(card.mac, a->PhysicalAddress, 6);
            cards.push_back(card);
        }
        return phone::wakeAddresses(cards);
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
        for (auto& app : phoneprograms::chosen(config_))
            if (app.first == wanted) {
                if (fake("launch " + name)) return true;
                return (INT_PTR)ShellExecuteW(nullptr, L"open", app.second.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
            }
        return false; // only a name of phoneprograms::chosen(): a phone cannot start an arbitrary command
    }
    std::vector<std::string> apps() override {
        std::vector<std::string> out;
        for (auto& app : phoneprograms::chosen(config_)) out.push_back(utf8Of(app.first));
        return out;
    }
    // The icon of a program of the list, 64x64 PNG as the shell draws it (the phone keeps it and asks only for the ones it has not got).
    std::string appIcon(const std::string& name) override {
        auto wanted = wideOf(name);
        std::wstring target;
        for (auto& app : phoneprograms::chosen(config_))
            if (app.first == wanted) { target = app.second; break; }
        if (target.empty()) return {};
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto png = iconPng(target);
        if (SUCCEEDED(co)) CoUninitialize();
        return png;
    }
    static std::string iconPng(std::wstring target) {
        if (target.find(L':') == std::wstring::npos) { // a bare program name: found next to us or on PATH
            wchar_t found[MAX_PATH];
            if (SearchPathW(nullptr, target.c_str(), L".exe", MAX_PATH, found, nullptr) == 0) return {};
            target = found;
        } else if (!(target.size() > 2 && target[1] == L':') && target.rfind(L"shell:AppsFolder", 0) != 0) {
            return {}; // an address (ms-settings:) has no file to take an icon from
        }
        IShellItemImageFactory* factory = nullptr;
        if (FAILED(SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&factory))) || !factory) return {};
        HBITMAP bitmap = nullptr;
        SIZE size{64, 64};
        HRESULT hr = factory->GetImage(size, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
        factory->Release();
        if (FAILED(hr) || !bitmap) return {};
        BITMAP info{};
        GetObjectW(bitmap, sizeof info, &info);
        int w = info.bmWidth, h = info.bmHeight;
        std::vector<uint32_t> pixels;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            pixels.resize((size_t)w * h);
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h; // top-down
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            HDC dc = GetDC(nullptr);
            if (!GetDIBits(dc, bitmap, 0, (UINT)h, pixels.data(), &bi, DIB_RGB_COLORS)) pixels.clear();
            ReleaseDC(nullptr, dc);
        }
        DeleteObject(bitmap);
        if (pixels.empty()) return {};
        // premultiplied colours (no channel above the alpha) are made straight, which is what PNG holds
        bool premultiplied = true;
        for (auto p : pixels) {
            uint32_t a = p >> 24;
            if (((p >> 16) & 255) > a || ((p >> 8) & 255) > a || (p & 255) > a) { premultiplied = false; break; }
        }
        if (premultiplied)
            for (auto& p : pixels) {
                uint32_t a = p >> 24;
                if (a == 0 || a == 255) continue;
                uint32_t r = std::min<uint32_t>(255, ((p >> 16) & 255) * 255 / a), g = std::min<uint32_t>(255, ((p >> 8) & 255) * 255 / a), b = std::min<uint32_t>(255, (p & 255) * 255 / a);
                p = (a << 24) | (r << 16) | (g << 8) | b;
            }
        std::string out;
        IWICImagingFactory* wic = nullptr;
        IStream* stream = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) {
            IWICBitmapEncoder* encoder = nullptr;
            IWICBitmapFrameEncode* frame = nullptr;
            IPropertyBag2* bag = nullptr;
            bool ok = SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
                      SUCCEEDED(encoder->CreateNewFrame(&frame, &bag)) && SUCCEEDED(frame->Initialize(bag)) && SUCCEEDED(frame->SetSize((UINT)w, (UINT)h));
            WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
            ok = ok && SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WritePixels((UINT)h, (UINT)w * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data())) &&
                 SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
            if (ok) {
                HGLOBAL mem = nullptr;
                STATSTG stat{};
                if (SUCCEEDED(GetHGlobalFromStream(stream, &mem)) && SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)))
                    if (auto data = (const char*)GlobalLock(mem)) {
                        out.assign(data, data + stat.cbSize.LowPart);
                        GlobalUnlock(mem);
                    }
            }
            if (bag) bag->Release();
            if (frame) frame->Release();
            if (encoder) encoder->Release();
        }
        if (stream) stream->Release();
        if (wic) wic->Release();
        return out;
    }
    // ---- files from the phone: Downloads\<name>, written as .part and renamed when the whole file is in ----
    bool fileOpen(const std::string& safeName, uint64_t) override {
        if (!setting(L"files")) return false;
        std::lock_guard<std::mutex> l(m_);
        closeFileLocked(false);
        PWSTR downloads = nullptr;
        std::wstring folder;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) && downloads) folder = downloads;
        CoTaskMemFree(downloads);
        if (folder.empty()) return false;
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
    // What the phone's status card shows: the PC's battery, the load of the processor, memory and graphics card, and what plays. The
    // samplers (load once a second, the media sessions) run only while a phone is connected and has asked. `[phone] status=0` answers "nothing".
    PcStatus status() override {
        PcStatus s;
        if (!setting(L"status")) {
            s.cpu = s.memory = -1; // the phone hides the card
            return s;
        }
        startMonitors();
        SYSTEM_POWER_STATUS power{};
        if (GetSystemPowerStatus(&power) && !(power.BatteryFlag & 128) && power.BatteryLifePercent <= 100) {
            s.battery = power.BatteryLifePercent;
            s.charging = power.ACLineStatus == 1 && (power.BatteryFlag & 8);
        }
        auto load = sampler_.snapshot();
        s.cpu = load.cpu;
        s.memory = load.memory;
        s.gpu = load.gpuKnown ? load.gpu : -1;
        auto playing = player_.snapshot();
        s.media = !playing.present() ? 0 : playing.playing() ? 2 : 1;
        if (playing.present()) {
            s.app = utf8Of(playing.app);
            s.title = utf8Of(playing.title);
            s.artist = utf8Of(playing.artist);
        }
        return s;
    }
    void startMonitors() {
        std::lock_guard<std::mutex> l(m_);
        if (monitors_) return;
        monitors_ = true;
        sampler_.start();
        player_.start(nullptr, 0);
    }
    void stopMonitors() { // the last phone went away
        {
            std::lock_guard<std::mutex> l(m_);
            if (!monitors_) return;
            monitors_ = false;
        }
        sampler_.stop();
        player_.stop();
    }
    void connected(const std::string& deviceId, const std::string&, bool yes) override {
        bool none = false;
        {
            std::lock_guard<std::mutex> l(m_);
            auto id = wideOf(hexOf(deviceId));
            if (yes) online_[id] = {-1, false};
            else online_.erase(id);
            none = online_.empty();
        }
        if (!yes && none) stopMonitors();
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
    // Charge of the first connected phone that has told it, for the Phone tile: level + 1 (+ 1000 while charging), 0 when no phone said.
    int tileCharge() {
        std::lock_guard<std::mutex> l(m_);
        for (auto& entry : online_)
            if (entry.second.first >= 0) return entry.second.first + 1 + (entry.second.second ? 1000 : 0);
        return 0;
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
    sysmon::Sampler sampler_;
    media::Service player_;
    bool monitors_ = false;
    std::string lastClip_;
    std::wstring pairName_, pairNumber_, filePath_;
    std::map<std::wstring, std::pair<int, bool>> online_;
    HANDLE file_ = nullptr;
};
} // namespace phone
