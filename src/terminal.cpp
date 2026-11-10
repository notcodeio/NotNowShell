#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_menu.hpp"
#include "crash_handler.hpp"
#include "terminal_vt.hpp"
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <shellapi.h>
// NotNow Terminal (NotNowTerminal.exe; Mod+Return, the launcher's terminal button, "Open terminal here" in Files). A light terminal:
// tabs (PowerShell, Command Prompt, WSL, any command line), Windows' own pseudo console (ConPTY) as the pipe to the shell, the screen
// model of terminal_vt.hpp, Direct2D/DirectWrite drawing in the theme's colours and mono font. One process per window; no GPU device
// unless `[terminal] gpu=1` (the software rasteriser starts at once and keeps the process near 15 MB). Arguments: --cwd <dir>,
// --profile powershell|cmd|wsl, --command <command line>, --config <ini>.
// Keys: Ctrl+Shift+T new tab, Ctrl+Shift+W close, Ctrl+Tab / Ctrl+Shift+Tab switch, Ctrl+Alt+1..9 tab n, Ctrl+Shift+C / Ctrl+Insert copy
// (Ctrl+C copies while text is selected), Ctrl+Shift+V / Shift+Insert paste, Shift+PgUp/PgDn/Home/End history, Ctrl+wheel and Ctrl+= / -
// / 0 text size. Mouse: drag selects, double click a word, triple click a line, right click copies or pastes, the wheel scrolls.
using namespace tvt;
static const wchar_t* ClassName = L"NotNow.Terminal";
enum : UINT { WM_PTY = WM_APP + 1, WM_CHILD = WM_APP + 2 };
enum : UINT_PTR { BlinkTimer = 1, ExitTimer = 2 };
constexpr size_t InboxLimit = 1 << 20, SliceBytes = 1 << 18; // the reader waits above InboxLimit; the window parses SliceBytes per message

// ---- ConPTY (kernel32, Windows 10 1809+) --------------------------------------------------------------------------------
using CreatePcFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, HPCON*);
using ResizePcFn = HRESULT(WINAPI*)(HPCON, COORD);
using ClosePcFn = void(WINAPI*)(HPCON);
static CreatePcFn createPc;
static ResizePcFn resizePc;
static ClosePcFn closePc;

struct Channel { // between the threads of one tab and the window
    std::mutex m;
    std::condition_variable room, work;
    std::string in;                  // output of the shell not parsed yet
    std::deque<std::string> out;     // input for the shell not written yet
    bool closed = false, posted = false, stop = false;
};
struct Profile {
    std::wstring name, command;
};
struct Selection {
    bool has = false;
    long ar = 0, ac = 0, hr = 0, hc = 0; // anchor and head: absolute row (history first), column
};
struct Tab {
    int id = 0;
    std::wstring title;
    Screen screen;
    HPCON pc = nullptr;
    HANDLE process = nullptr, wait = nullptr;
    std::shared_ptr<Channel> ch;
    long view = 0; // lines scrolled up from the bottom
    bool exited = false;
    Selection sel;
    Tab(int c, int r) : screen(c, r) {}
};
static std::wstring configPath;
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static std::vector<std::unique_ptr<Tab>> tabs;
static int active = 0, nextId = 1, dpi = 96;
static bool focused = true, blinkOn = true, gpu = false, tracking = false;
static float fontSize = 11.f;       // points
static float cw = 8.f;              // cell width in pixels
static int ch = 16, cols = 80, rows = 24, hoverTab = -1, hoverPart = 0; // hoverPart: 1 tab, 2 close, 3 plus, 4 drop-down
static IDWriteTextFormat* fmt[4];   // normal, bold, italic, bold italic
static IDWriteTextFormat *uiFmt, *glyphFmt, *iconFmt; // tab text; the + and x glyphs; dropdown chevron
static IDWriteInlineObject* ellipsis;
static ID2D1SolidColorBrush* brush;
static render::BitmapOwner brushOwner;
static Profile defaultProfile;
static std::wstring startDirectory;
static int px(int n) { return MulDiv(n, dpi, 96); }
static int tabBar() { return px(36); }
static int padding() { return px(8); }
static Tab* current() { return active >= 0 && active < (int)tabs.size() ? tabs[active].get() : nullptr; }
static std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)std::max(n, 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)std::max(n, 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// ---- Colours ---------------------------------------------------------------------------------------------------------------
// The sixteen ANSI colours are fixed hues (light themes get them darkened toward the ink); black and white follow the theme.
static COLORREF fromHex(uint32_t v) { return RGB((v >> 16) & 255, (v >> 8) & 255, v & 255); }
static COLORREF ansi[16];
static void buildPalette() {
    static const uint32_t hue[16] = {0, 0xE78284, 0xA6D189, 0xE5C890, 0x8CAAEE, 0xF4B8E4, 0x81C8BE, 0, 0, 0xEA999C, 0xB5E49B, 0xF2D5A5, 0xA5C0F5, 0xF8CBEB, 0x99D8CF, 0};
    bool light = skin::isLight(style.bg);
    for (int i = 0; i < 16; ++i) ansi[i] = light ? ui::blend(fromHex(hue[i]), style.fg, 45) : fromHex(hue[i]);
    if (light) {
        ansi[0] = ui::blend(style.fg, style.bg, 14);
        ansi[7] = ui::blend(style.bg, style.fg, 14);
        ansi[8] = style.muted;
        ansi[15] = style.bg;
    } else {
        ansi[0] = ui::blend(style.bg, style.fg, 14);
        ansi[7] = ui::blend(style.fg, style.bg, 14);
        ansi[8] = style.muted;
        ansi[15] = style.fg;
    }
}
static COLORREF resolve(uint32_t tagged, COLORREF fallback) {
    if (!tagged) return fallback;
    if (tagged & RgbTag) return RGB((tagged >> 16) & 255, (tagged >> 8) & 255, tagged & 255);
    uint32_t i = tagged & 255;
    if (i < 16) return ansi[i];
    if (i < 232) {
        static const int level[6] = {0, 95, 135, 175, 215, 255};
        i -= 16;
        return RGB(level[i / 36], level[i / 6 % 6], level[i % 6]);
    }
    int g = 8 + 10 * (int)(i - 232);
    return RGB(g, g, g);
}
static COLORREF fgOf(const Cell& c) {
    bool inv = c.ch & Inverse;
    auto v = inv ? resolve(c.bg, style.bg) : resolve(c.fg, style.fg);
    return (c.ch & Dim) ? ui::blend(v, style.bg, 40) : v;
}
static COLORREF bgOf(const Cell& c) { return (c.ch & Inverse) ? resolve(c.fg, style.fg) : resolve(c.bg, style.bg); }

// ---- Fonts and the grid ----------------------------------------------------------------------------------------------------
static void releaseFonts() {
    for (auto& f : fmt) render::release(f);
    render::release(uiFmt);
    render::release(glyphFmt);
    render::release(iconFmt);
    render::release(ellipsis);
}
static void makeFonts() {
    releaseFonts();
    device.factories();
    float px_ = fontSize * dpi / 72.f;
    for (int i = 0; i < 4; ++i) {
        device.write->CreateTextFormat(style.mono.c_str(), nullptr, i & 1 ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                       i & 2 ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px_, L"", &fmt[i]);
        if (fmt[i]) fmt[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    IDWriteTextLayout* layout = nullptr;
    if (fmt[0] && SUCCEEDED(device.write->CreateTextLayout(L"MMMMMMMMMM", 10, fmt[0], 1000, 1000, &layout))) {
        DWRITE_TEXT_METRICS m{};
        layout->GetMetrics(&m);
        cw = m.widthIncludingTrailingWhitespace / 10.f;
        ch = std::max(1, (int)ceilf(m.height));
        layout->Release();
    }
    device.write->CreateTextFormat(style.face.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                   12.5f * dpi / 96.f, L"", &uiFmt);
    device.write->CreateTextFormat(style.face.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                   19.f * dpi / 96.f, L"", &glyphFmt);
    if (glyphFmt) {
        glyphFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        glyphFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    std::wstring iconFace;
    IDWriteFontCollection* fonts = nullptr;
    if (SUCCEEDED(device.write->GetSystemFontCollection(&fonts, FALSE)) && fonts) {
        for (const wchar_t* name : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
            UINT32 index = 0;
            BOOL found = FALSE;
            if (SUCCEEDED(fonts->FindFamilyName(name, &index, &found)) && found) {
                iconFace = name;
                break;
            }
        }
        fonts->Release();
    }
    if (!iconFace.empty()) {
        device.write->CreateTextFormat(iconFace.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                       10.f * dpi / 96.f, L"", &iconFmt);
        if (iconFmt) {
            iconFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            iconFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    if (uiFmt) {
        uiFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        uiFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        device.write->CreateEllipsisTrimmingSign(uiFmt, &ellipsis);
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        uiFmt->SetTrimming(&trimming, ellipsis);
    }
}
static void sendResize(Tab& t) {
    if (t.pc && resizePc) resizePc(t.pc, COORD{(SHORT)cols, (SHORT)rows});
}
// New grid size from the client area; every tab follows.
static void relayout() {
    RECT r;
    GetClientRect(window, &r);
    int nc = std::max(2, (int)((r.right - 2 * padding()) / cw)), nr = std::max(1, (int)(r.bottom - tabBar() - 2 * padding()) / ch);
    if (nc == cols && nr == rows) return;
    cols = nc;
    rows = nr;
    for (auto& t : tabs) {
        t->screen.resize(cols, rows);
        t->view = std::min<long>(t->view, (long)t->screen.history.size());
        sendResize(*t);
    }
}

// ---- Tabs and the shell process ----------------------------------------------------------------------------------------------
static bool onPath(const wchar_t* exe) {
    wchar_t found[MAX_PATH];
    return SearchPathW(nullptr, exe, nullptr, MAX_PATH, found, nullptr) != 0;
}
static std::vector<Profile> profiles() {
    std::vector<Profile> list;
    list.push_back({L"PowerShell", onPath(L"pwsh.exe") ? L"pwsh.exe -NoLogo" : L"powershell.exe -NoLogo"});
    list.push_back({tr::pick(L"Command Prompt", L"Командная строка"), L"cmd.exe"});
    if (onPath(L"wsl.exe")) list.push_back({L"WSL", L"wsl.exe"});
    return list;
}
static Profile profileNamed(const std::wstring& value) {
    auto lower = value;
    for (auto& c : lower) c = (wchar_t)towlower(c);
    auto list = profiles();
    if (lower.empty() || lower == L"powershell" || lower == L"pwsh") return list[0];
    if (lower == L"cmd") return list[1];
    if (lower == L"wsl" && list.size() > 2) return list[2];
    return {value.substr(0, value.find(L' ')), value}; // any other command line
}
static void post(UINT message, int id) { PostMessageW(window, message, (WPARAM)id, 0); }
static void send(Tab& t, std::string bytes) {
    if (bytes.empty() || !t.ch) return;
    {
        std::lock_guard<std::mutex> lock(t.ch->m);
        t.ch->out.push_back(std::move(bytes));
    }
    t.ch->work.notify_one();
}
static void readerThread(std::shared_ptr<Channel> c, HANDLE pipe, int id) {
    std::string buffer(65536, '\0');
    DWORD got = 0;
    while (ReadFile(pipe, buffer.data(), (DWORD)buffer.size(), &got, nullptr) && got) {
        std::unique_lock<std::mutex> lock(c->m);
        c->room.wait(lock, [&] { return c->in.size() < InboxLimit || c->stop; });
        if (c->stop) break;
        c->in.append(buffer.data(), got);
        if (!c->posted) c->posted = true, post(WM_PTY, id);
    }
    CloseHandle(pipe);
    std::lock_guard<std::mutex> lock(c->m);
    c->closed = true;
    if (!c->posted) c->posted = true, post(WM_PTY, id);
}
static void writerThread(std::shared_ptr<Channel> c, HANDLE pipe) {
    std::unique_lock<std::mutex> lock(c->m);
    for (;;) {
        c->work.wait(lock, [&] { return !c->out.empty() || c->stop; });
        if (c->stop) break;
        std::string bytes = std::move(c->out.front());
        c->out.pop_front();
        lock.unlock();
        for (size_t at = 0; at < bytes.size();) { // a shell that stopped reading blocks only this thread
            DWORD put = 0;
            if (!WriteFile(pipe, bytes.data() + at, (DWORD)std::min<size_t>(bytes.size() - at, 16384), &put, nullptr)) break;
            at += put;
        }
        lock.lock();
    }
    CloseHandle(pipe);
}
struct ExitWait {
    int id;
};
static VOID CALLBACK childExited(PVOID context, BOOLEAN) {
    auto* w = (ExitWait*)context;
    post(WM_CHILD, w->id);
    delete w;
}
static void failTab(Tab& t, const std::wstring& what) {
    auto text = utf8(tr::pick(L"Cannot start: ", L"Не удалось запустить: ") + what + L"\r\n");
    t.screen.feed(text.data(), text.size());
    t.exited = true;
}
// ---- Default terminal (ITerminalHandoff3) --------------------------------------------------------------------------------------
// With `HKCU\Console\%%Startup` pointing at this program (`--set-default`), Windows' console host does not open its own window for a
// console program: it calls this COM server, hands over the session (pipes, signal, server and client handles) and the program shows
// up as a new tab here. COM starts `NotNowTerminal.exe -Embedding` when no copy is running; a running copy takes the next one as a tab.
// The interface is the one Windows Terminal serves (microsoft/terminal, src/host/proxy/ITerminalHandoff.idl, MIT); its marshalling
// proxy is registered by Windows. TERMINAL_STARTUP_INFO is not read (the tab is named by the program's own title).
static const GUID ClsidHandoff = {0x7C1D5E24, 0x3B6A, 0x4F0E, {0x9D, 0x7A, 0x5E, 0x8B, 0x1C, 0x2A, 0x4F, 0x60}};
static const GUID IidHandoff3 = {0x6F23DA90, 0x15C5, 0x4203, {0x9D, 0xB0, 0x64, 0xE7, 0x3F, 0x1B, 0x1B, 0x00}};
static const wchar_t* ClsidText = L"{7C1D5E24-3B6A-4F0E-9D7A-5E8B1C2A4F60}";
enum : UINT { WM_HANDOFF = WM_APP + 3 };
using PackPcFn = HRESULT(WINAPI*)(HANDLE, HANDLE, HANDLE, HPCON*);
struct Handoff {
    HPCON pc;
    HANDLE client, outRead, inWrite;
};
struct IHandoff3 : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EstablishPtyHandoff(HANDLE* in, HANDLE* out, HANDLE signal, HANDLE reference, HANDLE server, HANDLE client, const void* startup) = 0;
};
static HANDLE copyHandle(HANDLE h) {
    HANDLE c = nullptr;
    return DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &c, 0, FALSE, DUPLICATE_SAME_ACCESS) ? c : nullptr;
}
// Runs on a COM thread: builds the pipes, takes over the session, and leaves the tab to the window's thread.
struct HandoffObject : IHandoff3 {
    LONG refs = 1;
    virtual ~HandoffObject() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IidHandoff3) *out = static_cast<IHandoff3*>(this), AddRef();
        else *out = nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE EstablishPtyHandoff(HANDLE* in, HANDLE* out, HANDLE signal, HANDLE reference, HANDLE server, HANDLE client, const void*) override {
        static auto pack = (PackPcFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ConptyPackPseudoConsole");
        if (!pack || !in || !out || !window) return E_NOT_VALID_STATE;
        HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &inWrite, nullptr, 65536)) return HRESULT_FROM_WIN32(GetLastError());
        if (!CreatePipe(&outRead, &outWrite, nullptr, 65536)) {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            return HRESULT_FROM_WIN32(GetLastError());
        }
        auto ownedSignal = copyHandle(signal), ownedRef = copyHandle(reference), ownedServer = copyHandle(server), ownedClient = copyHandle(client);
        HPCON pc = nullptr;
        if (!ownedSignal || !ownedRef || !ownedServer || !ownedClient || FAILED(pack(ownedServer, ownedRef, ownedSignal, &pc))) {
            for (HANDLE h : {inRead, inWrite, outRead, outWrite, ownedSignal, ownedRef, ownedServer, ownedClient})
                if (h) CloseHandle(h);
            return E_FAIL;
        }
        *in = inRead; // the console host reads our keystrokes here and writes the screen into `out`; COM closes these two after the call
        *out = outWrite;
        PostMessageW(window, WM_HANDOFF, 0, (LPARAM) new Handoff{pc, ownedClient, outRead, inWrite});
        return S_OK;
    }
};
struct HandoffFactory : IClassFactory {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IClassFactory) *out = static_cast<IClassFactory*>(this);
        else *out = nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID id, void** out) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        auto object = new HandoffObject;
        auto hr = object->QueryInterface(id, out);
        object->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};
static HandoffFactory handoffFactory;
static Tab* attachHandoff(Handoff* h) {
    auto t = std::make_unique<Tab>(cols, rows);
    t->id = nextId++;
    t->title = L"NotNow Terminal";
    t->screen.maxHistory = (size_t)number(configPath.c_str(), L"terminal", L"scrollback", 5000, 0, 100000);
    t->pc = h->pc;
    t->process = h->client;
    t->ch = std::make_shared<Channel>();
    RegisterWaitForSingleObject(&t->wait, h->client, childExited, new ExitWait{t->id}, INFINITE, WT_EXECUTEONLYONCE);
    std::thread(readerThread, t->ch, h->outRead, t->id).detach();
    std::thread(writerThread, t->ch, h->inWrite).detach();
    sendResize(*t);
    tabs.push_back(std::move(t));
    active = (int)tabs.size() - 1;
    delete h;
    return tabs.back().get();
}
// `--register`: this program as a COM server for the handoff (per user, no administrator). `--set-default` / `--unset-default`: the
// delegation keys of Windows' "default terminal" setting; the console side stays the inbox console host, which performs the handoff.
static const wchar_t* ConsoleHostClsid = L"{B23D10C0-E52E-411E-9D5B-C09FDF709C7D}";
static bool setValue(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}
static int registration(const std::wstring& mode) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring server = std::wstring(L"Software\\Classes\\CLSID\\") + ClsidText;
    if (mode == L"--register" || mode == L"--set-default") {
        if (!setValue(HKEY_CURRENT_USER, server, nullptr, L"NotNow Terminal") ||
            !setValue(HKEY_CURRENT_USER, server + L"\\LocalServer32", nullptr, L"\"" + std::wstring(self) + L"\" -Embedding"))
            return 1;
    }
    if (mode == L"--set-default")
        if (!setValue(HKEY_CURRENT_USER, L"Console\\%%Startup", L"DelegationConsole", ConsoleHostClsid) ||
            !setValue(HKEY_CURRENT_USER, L"Console\\%%Startup", L"DelegationTerminal", ClsidText))
            return 1;
    if (mode == L"--unset-default") { // only our own choice is taken back; another terminal's keys stay
        wchar_t now[64]{};
        DWORD bytes = sizeof(now) - sizeof(wchar_t);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Console\\%%Startup", L"DelegationTerminal", RRF_RT_REG_SZ, nullptr, now, &bytes) == ERROR_SUCCESS && !_wcsicmp(now, ClsidText)) {
            RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Console\\%%Startup", L"DelegationTerminal");
            RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Console\\%%Startup", L"DelegationConsole");
        }
        RegDeleteTreeW(HKEY_CURRENT_USER, server.c_str());
    }
    return 0;
}
static bool addTab(const Profile& profile, const std::wstring& directory) {
    if (!createPc) return false;
    auto t = std::make_unique<Tab>(cols, rows);
    t->id = nextId++;
    t->title = profile.name;
    t->screen.maxHistory = (size_t)number(configPath.c_str(), L"terminal", L"scrollback", 5000, 0, 100000);
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, nullptr, 65536)) return false;
    if (!CreatePipe(&outRead, &outWrite, nullptr, 65536)) {
        CloseHandle(inRead);
        CloseHandle(inWrite);
        return false;
    }
    HRESULT made = createPc(COORD{(SHORT)cols, (SHORT)rows}, inRead, outWrite, 0, &t->pc);
    CloseHandle(inRead);
    CloseHandle(outWrite);
    if (FAILED(made)) {
        CloseHandle(inWrite);
        CloseHandle(outRead);
        return false;
    }
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    // Without this a parent whose own stdio is redirected (started from a script) hands that stdio to the shell instead of the pseudo console.
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = INVALID_HANDLE_VALUE;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<char> list(bytes);
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)list.data();
    InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes);
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, t->pc, sizeof(HPCON), nullptr, nullptr);
    std::wstring line = profile.command;
    PROCESS_INFORMATION pi{};
    bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, nullptr,
                                  !directory.empty() && GetFileAttributesW(directory.c_str()) != INVALID_FILE_ATTRIBUTES ? directory.c_str() : nullptr,
                                  &si.StartupInfo, &pi) != 0;
    DeleteProcThreadAttributeList(si.lpAttributeList);
    t->ch = std::make_shared<Channel>();
    if (started) {
        CloseHandle(pi.hThread);
        t->process = pi.hProcess;
        RegisterWaitForSingleObject(&t->wait, pi.hProcess, childExited, new ExitWait{t->id}, INFINITE, WT_EXECUTEONLYONCE);
        std::thread(readerThread, t->ch, outRead, t->id).detach();
        std::thread(writerThread, t->ch, inWrite).detach();
    } else {
        CloseHandle(outRead);
        CloseHandle(inWrite);
        t->ch->stop = true;
        closePc(t->pc);
        t->pc = nullptr;
        failTab(*t, profile.command);
    }
    tabs.push_back(std::move(t));
    active = (int)tabs.size() - 1;
    InvalidateRect(window, nullptr, FALSE);
    return true;
}
static void closeTab(int index) {
    if (index < 0 || index >= (int)tabs.size()) return;
    auto t = std::move(tabs[index]);
    tabs.erase(tabs.begin() + index);
    if (t->wait) UnregisterWaitEx(t->wait, nullptr);
    if (t->process) {
        if (WaitForSingleObject(t->process, 0) == WAIT_TIMEOUT) TerminateProcess(t->process, 0);
        CloseHandle(t->process);
    }
    if (t->ch) {
        std::lock_guard<std::mutex> lock(t->ch->m);
        t->ch->stop = true;
        t->ch->room.notify_all();
        t->ch->work.notify_all();
    }
    if (t->pc) std::thread([pc = t->pc] { closePc(pc); }).detach(); // can wait for the output to drain: not on the window's thread
    if (tabs.empty()) {
        DestroyWindow(window);
        return;
    }
    active = std::min(active > index ? active - 1 : active, (int)tabs.size() - 1);
    InvalidateRect(window, nullptr, FALSE);
}
static Tab* byId(int id) {
    for (auto& t : tabs)
        if (t->id == id) return t.get();
    return nullptr;
}
static void updateTitle() {
    SetWindowTextW(window, L"NotNow Terminal"); // the tab says which shell; the title bar does not repeat it
}
static void invalidateTerminal() { InvalidateRect(window, nullptr, FALSE); }
// Output of one tab: parse a slice, answer its queries, keep a scrolled view still.
static void onOutput(int id) {
    auto t = byId(id);
    if (!t) return;
    std::string slice;
    bool more = false, closed = false;
    {
        std::lock_guard<std::mutex> lock(t->ch->m);
        size_t n = std::min(t->ch->in.size(), SliceBytes);
        slice.assign(t->ch->in, 0, n);
        t->ch->in.erase(0, n);
        more = !t->ch->in.empty();
        closed = t->ch->closed && !more;
        if (!more) t->ch->posted = false;
        t->ch->room.notify_all();
    }
    if (more) post(WM_PTY, id);
    t->screen.feed(slice.data(), slice.size());
    if (!t->screen.reply.empty()) {
        send(*t, std::move(t->screen.reply));
        t->screen.reply.clear();
    }
    if (t->screen.titleChanged) {
        t->screen.titleChanged = false;
        t->title = wide(t->screen.title);
        if (t == current()) updateTitle();
    }
    if (t->screen.added) {
        if (t->view > 0) t->view = std::min<long>(t->view + (long)t->screen.added, (long)t->screen.history.size());
        t->screen.added = 0;
    }
    if (t->screen.alt) t->view = 0;
    if (closed && t->exited) SetTimer(window, ExitTimer, 50, nullptr);
    if (t == current()) {
        invalidateTerminal();
        static DWORD lastPaint;
        DWORD now = GetTickCount();
        if (more && now - lastPaint > 33) lastPaint = now, UpdateWindow(window); // a flood of output still shows frames
    }
}

// ---- Selection and clipboard -------------------------------------------------------------------------------------------------
static long totalRows(Tab& t) { return (long)t.screen.history.size() + t.screen.rows; }
static bool before(long r1, long c1, long r2, long c2) { return r1 < r2 || (r1 == r2 && c1 <= c2); }
static void selectionBounds(const Selection& s, long& r0, long& c0, long& r1, long& c1) {
    if (before(s.ar, s.ac, s.hr, s.hc)) r0 = s.ar, c0 = s.ac, r1 = s.hr, c1 = s.hc;
    else r0 = s.hr, c0 = s.hc, r1 = s.ar, c1 = s.ac;
}
static std::wstring selectedText(Tab& t) {
    if (!t.sel.has) return L"";
    long r0, c0, r1, c1;
    selectionBounds(t.sel, r0, c0, r1, c1);
    std::wstring out;
    for (long r = r0; r <= r1 && r < totalRows(t); ++r) {
        int len = 0;
        const Cell* line = t.screen.row((size_t)r, len);
        long from = r == r0 ? c0 : 0, to = r == r1 ? c1 : INT_MAX;
        std::wstring text;
        for (long x = from; x <= to && x < len; ++x) {
            if (line[x].ch & Tail) continue;
            uint32_t c = line[x].ch & CharMask;
            if (c > 0xFFFF) text += (wchar_t)(0xD800 + ((c - 0x10000) >> 10)), text += (wchar_t)(0xDC00 + ((c - 0x10000) & 0x3FF));
            else text += (wchar_t)c;
        }
        bool wrapped = len > 0 && (line[len - 1].ch & Wrapped);
        if (!wrapped || r == r1)
            while (!text.empty() && text.back() == L' ') text.pop_back();
        out += text;
        if (r != r1 && !wrapped) out += L"\r\n";
    }
    return out;
}
static void copySelection(Tab& t) {
    auto text = selectedText(t);
    if (text.empty() || !OpenClipboard(window)) return;
    EmptyClipboard();
    auto mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (mem) {
        memcpy(GlobalLock(mem), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(mem);
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    }
    CloseClipboard();
}
static void paste(Tab& t) {
    if (!OpenClipboard(window)) return;
    std::wstring text;
    if (auto mem = GetClipboardData(CF_UNICODETEXT))
        if (auto p = (const wchar_t*)GlobalLock(mem)) {
            text = p;
            GlobalUnlock(mem);
        }
    CloseClipboard();
    std::wstring normal;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') continue;
        if (text[i] == 0x1B && t.screen.bracketed) continue; // an escape in the pasted text could close the bracket early
        normal += text[i] == L'\n' ? L'\r' : text[i];
    }
    auto bytes = utf8(normal);
    if (t.screen.bracketed) bytes = "\x1b[200~" + bytes + "\x1b[201~";
    send(t, std::move(bytes));
}
static bool wordChar(uint32_t c) { return c > 0x7F || iswalnum((wint_t)c) || c == '_' || c == '-' || c == '.' || c == '/' || c == '\\' || c == ':' || c == '~'; }
static void selectWord(Tab& t, long r, long c) {
    int len = 0;
    const Cell* line = t.screen.row((size_t)r, len);
    if (c >= len) return;
    bool word = wordChar(line[c].ch & CharMask) && (line[c].ch & CharMask) != ' ';
    long a = c, b = c;
    while (a > 0 && (wordChar(line[a - 1].ch & CharMask) && (line[a - 1].ch & CharMask) != ' ') == word) --a;
    while (b + 1 < len && (wordChar(line[b + 1].ch & CharMask) && (line[b + 1].ch & CharMask) != ' ') == word) ++b;
    t.sel = {true, r, a, r, b};
}

// ---- Geometry of the window --------------------------------------------------------------------------------------------------
struct TabRect {
    RECT whole, close;
};
static void tabLayout(std::vector<TabRect>& out, RECT& plus, RECT& drop) {
    RECT client;
    GetClientRect(window, &client);
    int n = (int)tabs.size(), button = px(34), room = client.right - px(8) - 2 * button - px(8);
    int w = std::max(px(70), std::min(px(210), n ? room / n : px(210))), top = px(5), bottom = tabBar();
    int x = px(8);
    for (int i = 0; i < n; ++i, x += w) {
        RECT whole{x, top, x + w - px(2), bottom};
        out.push_back({whole, RECT{whole.right - px(26), top + px(5), whole.right - px(4), bottom - px(5)}});
    }
    plus = RECT{x + px(2), top, x + px(2) + button, bottom - px(4)};
    drop = RECT{plus.right + px(3), top, plus.right + px(3) + px(28), bottom - px(4)};
}
static RECT gridRect() {
    RECT r;
    GetClientRect(window, &r);
    return RECT{padding(), tabBar() + padding(), padding() + (LONG)(cols * cw), tabBar() + padding() + rows * ch};
}
static bool cellAt(int x, int y, long& row, long& col, bool clamp = true) {
    auto g = gridRect();
    if (!clamp && (x < g.left - padding() || y < g.top || y >= g.bottom)) return false;
    col = std::max(0L, std::min((long)((x - g.left) / cw), (long)cols - 1));
    long line = std::max(0L, std::min((long)((y - g.top) / ch), (long)rows - 1));
    auto t = current();
    row = t ? (long)t->screen.history.size() - t->view + line : line;
    return true;
}

// ---- Drawing -----------------------------------------------------------------------------------------------------------------
static void setBrush(ID2D1RenderTarget* rt, COLORREF c, float alpha = 1.f) {
    if (!brush || !brushOwner.is(rt)) {
        render::release(brush);
        rt->CreateSolidColorBrush(render::color(c), &brush);
        brushOwner.take(rt);
    }
    brush->SetColor(render::color(c, alpha));
}
static void fillRect(ID2D1RenderTarget* rt, float l, float t, float r, float b, COLORREF c, float alpha = 1.f) {
    setBrush(rt, c, alpha);
    rt->FillRectangle(D2D1::RectF(l, t, r, b), brush);
}
static void drawRun(ID2D1RenderTarget* rt, const std::wstring& text, float x, float y, float width, uint32_t flags, COLORREF color) {
    int f = (flags & Bold ? 1 : 0) | (flags & Italic ? 2 : 0);
    if (!fmt[f]) return;
    setBrush(rt, color);
    rt->DrawText(text.c_str(), (UINT32)text.size(), fmt[f], D2D1::RectF(x, y, x + width + cw * 2, y + ch), brush, D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    if (flags & Underline) fillRect(rt, x, y + ch - std::max(1.f, dpi / 96.f * 1.5f), x + width, y + ch - std::max(0.f, dpi / 96.f * .5f), color);
    if (flags & Strike) fillRect(rt, x, y + ch * .5f, x + width, y + ch * .5f + std::max(1.f, dpi / 96.f), color);
}
static void appendCode(std::wstring& s, uint32_t c) {
    if (c > 0xFFFF) s += (wchar_t)(0xD800 + ((c - 0x10000) >> 10)), s += (wchar_t)(0xDC00 + ((c - 0x10000) & 0x3FF));
    else s += (wchar_t)c;
}
static void drawRow(ID2D1RenderTarget* rt, Tab& t, long abs, float y, long selFrom, long selTo) {
    auto g = gridRect();
    float left = (float)g.left;
    int len = 0;
    const Cell* line = t.screen.row((size_t)abs, len);
    Cell blank;
    auto cell = [&](int x) -> const Cell& { return x < len ? line[x] : blank; };
    for (int x = 0; x < cols;) { // backgrounds in runs
        COLORREF bg = bgOf(cell(x));
        int x2 = x + 1;
        while (x2 < cols && bgOf(cell(x2)) == bg) ++x2;
        if (bg != style.bg) fillRect(rt, left + x * cw, y, left + x2 * cw, y + ch, bg);
        x = x2;
    }
    if (selFrom <= selTo) fillRect(rt, left + selFrom * cw, y, left + (selTo + 1) * cw, y + ch, style.accent, .38f);
    std::wstring run;
    float runX = 0;
    uint32_t runFlags = 0;
    COLORREF runColor = 0;
    int runCells = 0;
    auto flush = [&] {
        if (!run.empty()) drawRun(rt, run, runX, y, runCells * cw, runFlags, runColor);
        run.clear();
        runCells = 0;
    };
    for (int x = 0; x < std::min(len, cols); ++x) {
        const Cell& c = line[x];
        if (c.ch & Tail) continue;
        uint32_t code = c.ch & CharMask, kind = c.ch & (Bold | Italic | Underline | Strike);
        COLORREF color = fgOf(c);
        bool plain = code == ' ' && !(kind & (Underline | Strike)), single = code >= 0x2000 || (c.ch & Wide);
        if (single) {
            flush();
            std::wstring one;
            appendCode(one, code);
            drawRun(rt, one, left + x * cw, y, ((c.ch & Wide) ? 2 : 1) * cw, kind, color);
            continue;
        }
        if (!run.empty() && (kind != runFlags || color != runColor)) flush();
        if (run.empty()) {
            if (plain) continue;
            runX = left + x * cw;
            runFlags = kind;
            runColor = color;
        }
        run += (wchar_t)code;
        ++runCells;
    }
    flush();
}
// The tab shows the program, not its path: "PowerShell" from ...\powershell.exe, or the program's own short title.
static std::wstring tabLabel(const Tab& t) {
    auto text = t.title;
    auto cut = text.find_last_of(L"\\/");
    if (cut != std::wstring::npos) text = text.substr(cut + 1);
    if (text.size() > 4 && !_wcsicmp(text.c_str() + text.size() - 4, L".exe")) text.resize(text.size() - 4);
    if (!_wcsicmp(text.c_str(), L"powershell") || !_wcsicmp(text.c_str(), L"pwsh")) return L"PowerShell";
    if (!_wcsicmp(text.c_str(), L"cmd")) return L"Command Prompt";
    if (!_wcsicmp(text.c_str(), L"wsl")) return L"WSL";
    return text.empty() ? t.title : text;
}
static void drawTabs(ID2D1RenderTarget* rt, const RECT& client) {
    fillRect(rt, 0, 0, (float)client.right, (float)tabBar(), style.chrome);
    std::vector<TabRect> list;
    RECT plus, drop;
    tabLayout(list, plus, drop);
    float r = px(7);
    auto round = [&](const RECT& rc, COLORREF c, float a) {
        setBrush(rt, c, a);
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF((float)rc.left, (float)rc.top, (float)rc.right, (float)rc.bottom), r, r), brush);
    };
    auto label = [&](const std::wstring& text, const RECT& rc, COLORREF c, DWRITE_TEXT_ALIGNMENT align, bool glyph = false) {
        auto format = glyph ? glyphFmt : uiFmt;
        if (!format) return;
        if (!glyph) format->SetTextAlignment(align);
        setBrush(rt, c);
        rt->DrawText(text.c_str(), (UINT32)text.size(), format, D2D1::RectF((float)rc.left, (float)rc.top, (float)rc.right, (float)rc.bottom), brush,
                     D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    for (int i = 0; i < (int)list.size(); ++i) {
        bool on = i == active, hot = hoverTab == i;
        // the active tab has the colour of the terminal below it, so the two read as one sheet
        RECT top = list[i].whole;
        if (on) fillRect(rt, (float)top.left, (float)top.top, (float)top.right, (float)top.bottom, style.bg), round(top, style.bg, 1.f);
        else if (hot) round(top, style.fg, .07f);
        RECT text{top.left + px(12), top.top, top.right - px(30), top.bottom};
        label(tabLabel(*tabs[i]), text, on ? style.fg : style.muted, DWRITE_TEXT_ALIGNMENT_LEADING);
        if (on || hot) {
            RECT x = list[i].close;
            if (hot && hoverPart == 2) round(x, style.fg, .16f);
            label(L"×", x, hot && hoverPart == 2 ? style.fg : on ? style.fg : style.muted, DWRITE_TEXT_ALIGNMENT_CENTER, true);
        }
    }
    bool plusHot = hoverPart == 3, dropHot = hoverPart == 4;
    round(plus, style.fg, plusHot ? .18f : .07f); // a plate even at rest: it reads as a button
    label(L"+", plus, plusHot ? style.fg : ui::blend(style.muted, style.fg, 40), DWRITE_TEXT_ALIGNMENT_CENTER, true);
    round(drop, style.fg, dropHot ? .18f : .07f);
    if (iconFmt) {
        setBrush(rt, dropHot ? style.fg : ui::blend(style.muted, style.fg, 40));
        rt->DrawText(L"\uE70D", 1, iconFmt, D2D1::RectF((float)drop.left, (float)drop.top, (float)drop.right, (float)drop.bottom), brush,
                     D2D1_DRAW_TEXT_OPTIONS_CLIP);
    } else {
        label(L"▾", drop, dropHot ? style.fg : ui::blend(style.muted, style.fg, 40), DWRITE_TEXT_ALIGNMENT_CENTER, true);
    }
}
static void paint() {
    PAINTSTRUCT ps;
    BeginPaint(window, &ps);
    ID2D1RenderTarget* rt = target.begin(device, window);
    if (rt) {
        RECT client;
        GetClientRect(window, &client);
        rt->SetDpi(96.f, 96.f);
        rt->PushAxisAlignedClip(render::rect(ps.rcPaint), D2D1_ANTIALIAS_MODE_ALIASED);
        rt->Clear(render::color(style.bg));
        if (ps.rcPaint.top < tabBar()) drawTabs(rt, client);
        if (auto t = current()) {
            auto g = gridRect();
            long first = (long)t->screen.history.size() - t->view;
            long sr0 = 0, sc0 = 0, sr1 = -1, sc1 = 0;
            if (t->sel.has) selectionBounds(t->sel, sr0, sc0, sr1, sc1);
            for (int line = 0; line < rows; ++line) {
                float y = (float)(g.top + line * ch);
                if (y + ch < ps.rcPaint.top || y > ps.rcPaint.bottom) continue;
                long abs = first + line, from = 1, to = 0;
                if (t->sel.has && abs >= sr0 && abs <= sr1) from = abs == sr0 ? sc0 : 0, to = abs == sr1 ? sc1 : cols - 1;
                drawRow(rt, *t, abs, y, from, to);
            }
            auto& s = t->screen;
            bool show = s.cursorVisible && t->view == 0 && !t->exited;
            if (show && (!focused || blinkOn)) {
                float x = (float)g.left + s.cx * cw, y = (float)g.top + s.cy * ch, w = cw * ((s.cells[(size_t)s.cy * s.cols + s.cx].ch & Wide) ? 2 : 1);
                float thick = std::max(1.f, dpi / 96.f * 2);
                if (!focused) {
                    for (auto edge : {D2D1::RectF(x, y, x + w, y + 1), D2D1::RectF(x, y + ch - 1, x + w, y + ch), D2D1::RectF(x, y, x + 1, y + ch), D2D1::RectF(x + w - 1, y, x + w, y + ch)})
                        fillRect(rt, edge.left, edge.top, edge.right, edge.bottom, style.fg);
                } else if (s.cursorStyle >= 5) fillRect(rt, x, y, x + thick, y + ch, style.fg);
                else if (s.cursorStyle >= 3) fillRect(rt, x, y + ch - thick, x + w, y + ch, style.fg);
                else {
                    fillRect(rt, x, y, x + w, y + ch, style.fg);
                    const Cell& under = s.cells[(size_t)s.cy * s.cols + s.cx];
                    uint32_t code = under.ch & CharMask;
                    if (code != ' ') {
                        std::wstring one;
                        appendCode(one, code);
                        drawRun(rt, one, x, y, w, under.ch & (Bold | Italic), style.bg);
                    }
                }
            }
            long history = (long)s.history.size();
            if (history > 0 && !s.alt) { // the scroll bar: thin, over the right padding
                float track = (float)(rows * ch), thumb = std::max((float)px(24), track * rows / (history + rows));
                float pos = history ? (float)(history - t->view) / history * (track - thumb) : 0;
                float x = (float)client.right - px(6);
                fillRect(rt, x, g.top + pos, x + px(4), g.top + pos + thumb, style.fg, t->view > 0 ? .35f : .16f);
            }
        }
        rt->PopAxisAlignedClip();
        target.end();
    }
    EndPaint(window, &ps);
}

// ---- Input -------------------------------------------------------------------------------------------------------------------
static void scrollBy(Tab& t, long lines) {
    t.view = std::max(0L, std::min(t.view + lines, (long)t.screen.history.size()));
    invalidateTerminal();
}
static void showTab(int index) {
    if (index < 0 || index >= (int)tabs.size()) return;
    active = index;
    updateTitle();
    invalidateTerminal();
}
static void newTab(const Profile& profile) {
    // shortcut: a new tab starts in the directory this window was opened with, not in the cwd of the shell of the current tab
    addTab(profile, startDirectory);
    updateTitle();
}
static void profileMenu(const RECT& anchor) {
    auto list = profiles();
    std::vector<ui::MenuItem> items;
    for (size_t i = 0; i < list.size(); ++i) {
        ui::MenuItem item;
        item.id = (int)i + 1;
        item.label = list[i].name;
        items.push_back(item);
    }
    ui::MenuPlacement where;
    where.at = POINT{anchor.left, anchor.bottom};
    ClientToScreen(window, &where.at);
    ui::Style menuStyle = style;
    int id = ui::popup(device, menuStyle, window, items, where);
    if (id > 0 && id <= (int)list.size()) newTab(list[id - 1]);
}
static void applyFont(float points) {
    fontSize = std::max(6.f, std::min(points, 40.f));
    makeFonts();
    cols = rows = 0;
    relayout();
    invalidateTerminal();
}
// Window-level shortcuts. True = handled (the message is not translated into characters).
static bool shortcut(UINT vk, bool ctrl, bool shift, bool alt) {
    auto t = current();
    if (!t) return false;
    if (ctrl && shift && !alt) {
        switch (vk) {
        case 'T': newTab(defaultProfile); return true;
        case 'W': closeTab(active); return true;
        case 'C': copySelection(*t); return true;
        case 'V': paste(*t); return true;
        case 'N': {
            wchar_t self[MAX_PATH];
            GetModuleFileNameW(nullptr, self, MAX_PATH);
            ShellExecuteW(nullptr, L"open", self, (L"--config \"" + configPath + L"\"").c_str(), startDirectory.c_str(), SW_SHOW);
            return true;
        }
        }
    }
    if (ctrl && !alt && vk == VK_INSERT) return copySelection(*t), true;
    if (shift && !ctrl && !alt && vk == VK_INSERT) return paste(*t), true;
    if (ctrl && !shift && !alt && vk == 'C' && t->sel.has) { // copy while text is selected, otherwise Ctrl+C reaches the program
        copySelection(*t);
        t->sel.has = false;
        invalidateTerminal();
        return true;
    }
    if (ctrl && !alt && vk == VK_TAB) {
        showTab(((active + (shift ? -1 : 1)) % (int)tabs.size() + (int)tabs.size()) % (int)tabs.size());
        return true;
    }
    if (ctrl && alt && vk >= '1' && vk <= '9') return showTab((int)(vk - '1')), true;
    if (shift && !ctrl && !alt && !t->screen.alt) {
        if (vk == VK_PRIOR) return scrollBy(*t, rows - 1), true;
        if (vk == VK_NEXT) return scrollBy(*t, -(rows - 1)), true;
        if (vk == VK_HOME) return scrollBy(*t, (long)t->screen.history.size()), true;
        if (vk == VK_END) return scrollBy(*t, -t->view), true;
    }
    if (ctrl && !alt && (vk == VK_OEM_PLUS || vk == VK_ADD)) return applyFont(fontSize + 1), true;
    if (ctrl && !alt && (vk == VK_OEM_MINUS || vk == VK_SUBTRACT)) return applyFont(fontSize - 1), true;
    if (ctrl && !alt && !shift && (vk == '0' || vk == VK_NUMPAD0)) return applyFont((float)number(configPath.c_str(), L"terminal", L"fontSize", 11, 6, 40)), true;
    return false;
}
static bool onKey(const MSG& m) {
    auto t = current();
    if (!t) return false;
    UINT vk = (UINT)m.wParam;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU) return false;
    if (shortcut(vk, ctrl, shift, alt)) return true;
    if (t->exited) return false;
    auto bytes = keyBytes(vk, shift, ctrl, alt, t->screen.appCursor);
    if (bytes.empty() && ctrl && !alt && vk == VK_SPACE) bytes = std::string(1, '\0');
    if (bytes.empty() && ctrl && !alt && vk == VK_BACK) bytes = "\x08";
    if (bytes.empty()) return false;
    t->view = 0;
    t->sel.has = false;
    blinkOn = true;
    send(*t, bytes);
    invalidateTerminal();
    return true;
}
static void typed(wchar_t c) {
    auto t = current();
    if (!t || t->exited) return;
    static wchar_t high = 0;
    std::wstring text;
    if (c >= 0xD800 && c < 0xDC00) return (void)(high = c);
    if (high && c >= 0xDC00 && c < 0xE000) text = std::wstring{high, c};
    else text = std::wstring(1, c == 8 ? (wchar_t)0x7F : c);
    high = 0;
    t->view = 0;
    t->sel.has = false;
    blinkOn = true;
    send(*t, utf8(text));
    invalidateTerminal();
}
static bool mouseReported(Tab& t, UINT message, WPARAM wp, LPARAM lp) {
    if (!t.screen.mouse || (GetKeyState(VK_SHIFT) < 0)) return false;
    POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
    if (message == WM_MOUSEWHEEL) ScreenToClient(window, &p);
    long row, col;
    if (!cellAt(p.x, p.y, row, col)) return false;
    row -= (long)t.screen.history.size() - t.view;
    int button = -1;
    bool release = false, motion = false;
    switch (message) {
    case WM_LBUTTONDOWN: button = 0; break;
    case WM_MBUTTONDOWN: button = 1; break;
    case WM_RBUTTONDOWN: button = 2; break;
    case WM_LBUTTONUP: button = 0, release = true; break;
    case WM_MBUTTONUP: button = 1, release = true; break;
    case WM_RBUTTONUP: button = 2, release = true; break;
    case WM_MOUSEWHEEL: button = (short)HIWORD(wp) > 0 ? 64 : 65; break;
    case WM_MOUSEMOVE:
        if (t.screen.mouse == 1000) return true;
        button = (wp & MK_LBUTTON) ? 0 : (wp & MK_MBUTTON) ? 1 : (wp & MK_RBUTTON) ? 2 : 3;
        if (button == 3 && t.screen.mouse != 1003) return true;
        motion = true;
        break;
    }
    if (button < 0) return false;
    send(t, mouseBytes(t.screen.mouseSgr, button, release, motion, false, GetKeyState(VK_MENU) < 0, GetKeyState(VK_CONTROL) < 0, (int)col, (int)row));
    return true;
}
static int hit(int x, int y, int& part) { // the tab strip: returns the tab index, sets `part` (1 tab, 2 close, 3 plus, 4 drop-down, 0 none)
    part = 0;
    if (y >= tabBar()) return -1;
    std::vector<TabRect> list;
    RECT plus, drop;
    tabLayout(list, plus, drop);
    POINT p{x, y};
    for (int i = 0; i < (int)list.size(); ++i)
        if (PtInRect(&list[i].whole, p)) return part = PtInRect(&list[i].close, p) ? 2 : 1, i;
    if (PtInRect(&plus, p)) part = 3;
    else if (PtInRect(&drop, p)) part = 4;
    return -1;
}
static bool dragBar = false;
static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    Tab* t = current();
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED && !tabs.empty()) {
            relayout();
            invalidateTerminal();
        }
        return 0;
    case WM_DPICHANGED: {
        dpi = HIWORD(wp);
        style.s = dpi / 96.f;
        makeFonts();
        auto* r = (RECT*)lp;
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        cols = rows = 0;
        relayout();
        invalidateTerminal();
        return 0;
    }
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE: {
        style.init(configPath.c_str(), dpi);
        buildPalette();
        makeFonts();
        BOOL dark = !skin::isLight(style.bg);
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        COLORREF caption = style.chrome, ink = style.fg;
        DwmSetWindowAttribute(hwnd, 34, &caption, sizeof(caption));
        DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
        DwmSetWindowAttribute(hwnd, 36, &ink, sizeof(ink));
        invalidateTerminal();
        return 0;
    }
    case WM_PTY: onOutput((int)wp); return 0;
    case WM_HANDOFF: {
        attachHandoff((Handoff*)lp);
        KillTimer(hwnd, ExitTimer + 1);
        updateTitle();
        if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd);
        invalidateTerminal();
        return 0;
    }
    case WM_CHILD:
        if (auto done = byId((int)wp)) {
            done->exited = true; // the last output is still in the pipe: close once it was read
            SetTimer(hwnd, ExitTimer, 150, nullptr);
        }
        return 0;
    case WM_TIMER:
        if (wp == BlinkTimer) {
            blinkOn = !blinkOn;
            if (t && t->view == 0) {
                auto g = gridRect();
                RECT cell{g.left + (LONG)(t->screen.cx * cw) - 1, g.top + t->screen.cy * ch, g.left + (LONG)((t->screen.cx + 2) * cw) + 1, g.top + (t->screen.cy + 1) * ch};
                InvalidateRect(hwnd, &cell, FALSE);
            }
        } else if (wp == ExitTimer + 1) {
            KillTimer(hwnd, ExitTimer + 1);
            if (tabs.empty()) DestroyWindow(hwnd);
        } else if (wp == ExitTimer) {
            KillTimer(hwnd, ExitTimer);
            bool again = false;
            for (int i = (int)tabs.size() - 1; i >= 0; --i) {
                auto& x = *tabs[i];
                if (!x.exited || !x.process) continue; // a tab that never started stays to show why
                bool drained;
                {
                    std::lock_guard<std::mutex> lock(x.ch->m);
                    drained = x.ch->in.empty() && !x.ch->posted;
                }
                if (!drained) again = true;
                else {
                    closeTab(i);
                    if (tabs.empty()) return 0;
                }
            }
            if (again) SetTimer(hwnd, ExitTimer, 50, nullptr);
        }
        return 0;
    case WM_SETFOCUS:
        focused = true;
        blinkOn = true;
        SetTimer(hwnd, BlinkTimer, GetCaretBlinkTime() > 0 ? GetCaretBlinkTime() : 530, nullptr);
        invalidateTerminal();
        return 0;
    case WM_KILLFOCUS:
        focused = false;
        KillTimer(hwnd, BlinkTimer);
        invalidateTerminal();
        return 0;
    case WM_CHAR: typed((wchar_t)wp); return 0;
    case WM_SYSCHAR:
        if (t && !t->exited && wp >= 0x20 && !(GetKeyState(VK_CONTROL) < 0)) { // Alt+key: the key with an Escape in front
            std::wstring one(1, (wchar_t)wp);
            send(*t, "\x1b" + utf8(one));
            return 0;
        }
        break;
    case WM_MOUSEMOVE: {
        POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
        if (!tracking) {
            TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&e);
            tracking = true;
        }
        int part;
        int over = hit(p.x, p.y, part);
        if (over != hoverTab || part != hoverPart) {
            hoverTab = over;
            hoverPart = part;
            RECT strip{0, 0, 32767, tabBar()};
            InvalidateRect(hwnd, &strip, FALSE);
        }
        if (!t) return 0;
        if (dragBar) {
            long history = (long)t->screen.history.size();
            float track = (float)(rows * ch);
            auto g = gridRect();
            t->view = history - (long)(std::max(0.f, std::min(1.f, (p.y - g.top) / track)) * history);
            invalidateTerminal();
            return 0;
        }
        if (mouseReported(*t, message, wp, lp)) return 0;
        if ((wp & MK_LBUTTON) && GetCapture() == hwnd) {
            long r, c;
            cellAt(p.x, p.y, r, c);
            if (p.y < gridRect().top) scrollBy(*t, 1), r = std::max(0L, r - 1);
            else if (p.y > gridRect().bottom) scrollBy(*t, -1);
            if (!t->sel.has && (r != t->sel.ar || c != t->sel.ac)) t->sel.has = true; // the pointer left the cell it went down on
            if (t->sel.has) t->sel.hr = r, t->sel.hc = c;
            invalidateTerminal();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        hoverTab = -1;
        hoverPart = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
        int part;
        int over = hit(p.x, p.y, part);
        if (p.y < tabBar()) {
            if (part == 1) showTab(over);
            else if (part == 2) closeTab(over);
            else if (part == 3) newTab(defaultProfile);
            else if (part == 4) {
                std::vector<TabRect> list;
                RECT plus, drop;
                tabLayout(list, plus, drop);
                profileMenu(drop);
            }
            return 0;
        }
        if (!t) return 0;
        SetFocus(hwnd);
        RECT client;
        GetClientRect(hwnd, &client);
        if (t->screen.history.size() && !t->screen.alt && p.x > client.right - px(14) && !t->screen.mouse) {
            dragBar = true;
            SetCapture(hwnd);
            SendMessageW(hwnd, WM_MOUSEMOVE, wp, lp);
            return 0;
        }
        if (mouseReported(*t, WM_LBUTTONDOWN, wp, lp)) {
            SetCapture(hwnd);
            return 0;
        }
        long r, c;
        cellAt(p.x, p.y, r, c);
        static DWORD lastClick;
        static long lastRow = -1;
        static int clicks = 0;
        DWORD now = GetTickCount();
        clicks = (now - lastClick < GetDoubleClickTime() && lastRow == r) ? clicks + 1 : 1;
        lastClick = now, lastRow = r;
        if (clicks == 2) selectWord(*t, r, c);
        else if (clicks >= 3) t->sel = {true, r, 0, r, cols - 1};
        else t->sel = {false, r, c, r, c};
        SetCapture(hwnd);
        invalidateTerminal();
        return 0;
    }
    case WM_LBUTTONUP:
        dragBar = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (t) {
            if (mouseReported(*t, message, wp, lp)) return 0;
            invalidateTerminal();
        }
        return 0;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: {
        POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
        int part;
        int over = hit(p.x, p.y, part);
        if (message == WM_MBUTTONUP && p.y < tabBar() && over >= 0) closeTab(over);
        else if (t && p.y >= tabBar()) mouseReported(*t, message, wp, lp);
        return 0;
    }
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        if (t && mouseReported(*t, message, wp, lp)) return 0;
        if (t && message == WM_RBUTTONUP && (short)HIWORD(lp) >= tabBar()) {
            if (t->sel.has) copySelection(*t), t->sel.has = false, invalidateTerminal();
            else paste(*t);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        if (!t) return 0;
        int delta = (short)HIWORD(wp);
        if (LOWORD(wp) & MK_CONTROL) return applyFont(fontSize + (delta > 0 ? 1 : -1)), 0;
        if (mouseReported(*t, message, wp, lp)) return 0;
        if (t->screen.alt) { // no mouse mode in a full-screen program: the wheel moves its cursor
            std::string arrow = keyBytes(delta > 0 ? VK_UP : VK_DOWN, false, false, false, t->screen.appCursor);
            std::string all;
            for (int i = 0; i < 3; ++i) all += arrow;
            send(*t, all);
        } else
            scrollBy(*t, delta > 0 ? 3 : -3);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        for (auto& tab : tabs)
            if (tab->process && WaitForSingleObject(tab->process, 0) == WAIT_TIMEOUT) TerminateProcess(tab->process, 0);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}

// ---- Start -------------------------------------------------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowTerminal", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    std::wstring profileName, command;
    bool embedded = false;
    int argc = 0;
    if (auto args = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            std::wstring a = args[i];
            if (a == L"-Embedding") embedded = true;
            else if (a == L"--register" || a == L"--set-default" || a == L"--unset-default") return registration(a);
            if (i + 1 >= argc) break;
            if (a == L"--config") configPath = args[++i];
            else if (a == L"--cwd") startDirectory = args[++i];
            else if (a == L"--profile") profileName = args[++i];
            else if (a == L"--command") command = args[++i];
        }
        LocalFree(args);
    }
    crash::testFault();
    auto kernel = GetModuleHandleW(L"kernel32.dll");
    createPc = (CreatePcFn)GetProcAddress(kernel, "CreatePseudoConsole");
    resizePc = (ResizePcFn)GetProcAddress(kernel, "ResizePseudoConsole");
    closePc = (ClosePcFn)GetProcAddress(kernel, "ClosePseudoConsole");
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    gpu = number(configPath.c_str(), L"terminal", L"gpu", 0, 0, 1) != 0;
    target.software = !gpu;
    fontSize = (float)number(configPath.c_str(), L"terminal", L"fontSize", 11, 6, 40);
    defaultProfile = !command.empty() ? Profile{L"Command", command} : profileNamed(!profileName.empty() ? profileName : ini(configPath.c_str(), L"terminal", L"shell", L"powershell"));
    SetEnvironmentVariableW(L"COLORTERM", L"truecolor");
    SetEnvironmentVariableW(L"TERM_PROGRAM", L"NotNowTerminal");
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = ClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    window = CreateWindowExW(0, ClassName, L"NotNow Terminal", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    buildPalette();
    makeFonts();
    BOOL dark = !skin::isLight(style.bg);
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
    COLORREF caption = style.chrome, ink = style.fg;
    DwmSetWindowAttribute(window, 34, &caption, sizeof(caption));
    DwmSetWindowAttribute(window, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(window, 36, &ink, sizeof(ink));
    int wantCols = number(configPath.c_str(), L"terminal", L"columns", 110, 20, 400), wantRows = number(configPath.c_str(), L"terminal", L"rows", 32, 5, 200);
    RECT frame{0, 0, (LONG)(wantCols * cw) + 2 * padding(), wantRows * ch + tabBar() + 2 * padding()};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    SetWindowPos(window, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    relayout();
    if (embedded) { // started by Windows for a handoff: no tab, no window until the session arrives
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD cookie = 0;
        if (FAILED(CoRegisterClassObject(ClsidHandoff, &handoffFactory, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &cookie))) return 3;
        SetTimer(window, ExitTimer + 1, 15000, nullptr); // nobody came: do not stay around
    } else if (!addTab(defaultProfile, startDirectory)) {
        MessageBoxW(nullptr, tr::pick(L"This version of Windows has no pseudo console (ConPTY).", L"В этой версии Windows нет псевдоконсоли (ConPTY)."), L"NotNow Terminal", MB_ICONERROR);
        return 2;
    }
    if (!embedded) {
        updateTitle();
        ShowWindow(window, SW_SHOWNORMAL);
        SetForegroundWindow(window);
        SetFocus(window);
    }
    SetTimer(window, BlinkTimer, GetCaretBlinkTime() > 0 ? GetCaretBlinkTime() : 530, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if ((m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) && onKey(m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    ExitProcess(0); // detached reader and writer threads may still hold the pipes: no static destructors
}
