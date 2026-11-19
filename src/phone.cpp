#include <winsock2.h>
#include "common.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "ui_osd.hpp"
#include "ui_notice.hpp"
#include "crash_handler.hpp"
#include "config_transaction.hpp"
#include "phone_actions.hpp"
#include <shellapi.h>
#include <shlobj.h>
// Phone link (NotNowPhone.exe), docs/PHONE.md.
//  --serve   the background part: listens for the paired Android phone (phone_server.hpp), shares the clipboard, passes keys, the
//            pointer, links, programs and files from the phone to Windows. Started by the launcher while `[phone] enabled=1`; ends with the core.
//  --show    the "Phone" window: paired phones, pairing (the number both screens show), what to share. Without options the same as --show.
// Everything is private to the Windows user: the secret of a phone is kept with DPAPI (phone_server.hpp), the port answers only phones that
// were paired, and pairing is open for two minutes after "Connect a phone" on the PC.
static std::wstring configPath;
static DWORD parentPid = 0;
using namespace phone;
static constexpr wchar_t ServeClass[] = L"NotNow.PhoneServe", WindowClass[] = L"NotNow.PhoneWindow";

// ---------------------------------------------------------------------------------------------------------------------------------
// The background part
// ---------------------------------------------------------------------------------------------------------------------------------
namespace serve {
static HWND hwnd = nullptr;
static Server* server = nullptr;
static Store* store = nullptr;
static RealActions* actions = nullptr;
static render::Device device;
static ui::Osd osd;
static std::string pcName;
enum : UINT_PTR { ClipTimer = 1, ParentTimer = 2 };
static HWND windowOf() { return FindWindowW(WindowClass, nullptr); }
static void startWindow(bool pair) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    auto line = L"\"" + std::wstring(path) + L"\" --show" + (pair ? L" --pair" : L"") + L" --config \"" + configPath + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(path, line.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
static void pushState() {
    HWND w = windowOf();
    if (!w) return;
    auto text = actions->stateText(*store, pcName, server->pairingOpen());
    COPYDATASTRUCT data{StateToWindow, (DWORD)((text.size() + 1) * sizeof(wchar_t)), text.data()};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(w, WM_COPYDATA, (WPARAM)hwnd, (LPARAM)&data, SMTO_ABORTIFHUNG, 300, &result);
}
// The clipboard changed: when a phone is connected and the user shares the clipboard, the text goes to it. Never text a password manager
// asked to keep out of clipboard tools (the same formats the clipboard history respects), never an echo of what the phone just set.
static void sendClipboard() {
    if (!actions->setting(L"clipboard") || server->connections() == 0) return;
    static UINT excludeMonitor = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), viewerIgnore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore"),
                canInclude = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    std::wstring text;
    for (int i = 0; i < 10; ++i) {
        if (OpenClipboard(hwnd)) {
            bool hidden = IsClipboardFormatAvailable(excludeMonitor) || IsClipboardFormatAvailable(viewerIgnore);
            if (!hidden && IsClipboardFormatAvailable(canInclude)) {
                if (HANDLE h = GetClipboardData(canInclude)) {
                    if (auto p = (const DWORD*)GlobalLock(h)) {
                        hidden = GlobalSize(h) >= sizeof(DWORD) && *p == 0;
                        GlobalUnlock(h);
                    }
                }
            }
            if (!hidden && IsClipboardFormatAvailable(CF_UNICODETEXT)) {
                if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                    if (auto p = (const wchar_t*)GlobalLock(h)) {
                        size_t room = GlobalSize(h) / sizeof(wchar_t);
                        size_t n = wcsnlen(p, room);
                        if (n <= MaxText) text.assign(p, n);
                        GlobalUnlock(h);
                    }
                }
            }
            CloseClipboard();
            break;
        }
        Sleep(30);
    }
    if (text.empty()) return;
    auto utf8 = utf8Of(text);
    if (utf8 == actions->lastClipboard()) return;
    actions->rememberClipboard(utf8);
    server->broadcast(ClipText, Writer().bytes(utf8).out);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_CLIPBOARDUPDATE: SetTimer(w, ClipTimer, 150, nullptr); return 0;
        case WM_TIMER:
            if (a == ClipTimer) {
                KillTimer(w, ClipTimer);
                sendClipboard();
            } else if (a == ParentTimer) {
                static int missing = 0;
                bool alive = parentPid ? [] {
                    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
                    if (!h) return false;
                    bool running = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
                    CloseHandle(h);
                    return running;
                }() : FindWindowW(L"NotNow.Controller", nullptr) != nullptr;
                missing = alive ? 0 : missing + 1;
                if (missing >= (parentPid ? 1 : 3)) PostQuitMessage(0);
            }
            return 0;
        case RealActions::StateMessage:
            if (a == 1 && !windowOf()) startWindow(false);
            SetPropW(w, L"NotNow.Phone.Online", (HANDLE)(INT_PTR)(server->connections() + 1)); // read by the quick settings tile
            pushState();
            return 0;
        case RealActions::CardMessage: {
            std::unique_ptr<std::wstring> text((std::wstring*)b);
            if (!text) return 0;
            bool file = a == 1;
            device.factories();
            osd.show(device, configPath.c_str(), file ? 0xE8E5 : 0xE8BD, file ? tr::pick(L"File received: ", L"Получен файл: ") + *text : *text, false);
            return 0;
        }
        case WM_COPYDATA: {
            auto data = (COPYDATASTRUCT*)b;
            if (!data) return FALSE;
            std::string body = data->lpData && data->cbData <= 256 ? std::string((const char*)data->lpData, data->cbData) : std::string();
            while (!body.empty() && body.back() == '\0') body.pop_back();
            switch (data->dwData) {
                case CmdState: pushState(); return TRUE;
                case CmdPairOpen: server->openPairing(); return TRUE;
                case CmdPairClose: server->closePairing(); return TRUE;
                case CmdPairAnswer: server->answerPairing(body == "1"); return TRUE;
                case CmdForget: {
                    auto id = unhex(body);
                    if (id.size() == IdSize) {
                        store->remove(id);
                        server->disconnect(id);
                        pushState();
                    }
                    return TRUE;
                }
            }
            return FALSE;
        }
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static std::string computerName() {
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    return GetComputerNameW(name, &size) ? utf8Of(name) : std::string("PC");
}
static int run(HINSTANCE instance) {
    if (FindWindowExW(HWND_MESSAGE, nullptr, ServeClass, nullptr)) return 0; // one per user
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = ServeClass;
    RegisterClassW(&wc);
    hwnd = CreateWindowExW(0, ServeClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (!hwnd) return 1;
    ChangeWindowMessageFilterEx(hwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    pcName = computerName();
    Store phones(configPath + L".phone");
    RealActions real(configPath, hwnd);
    uint16_t port = (uint16_t)GetPrivateProfileIntW(L"phone", L"port", TcpPort, configPath.c_str());
    Server link(phones, real, pcName, port ? port : TcpPort);
    real.server = &link;
    store = &phones;
    actions = &real;
    server = &link;
    if (!link.start()) {
        FILE* f = _wfopen((configPath + L".log").c_str(), L"ab");
        if (f) {
            fputs("Phone: cannot listen on the phone port\n", f);
            fclose(f);
        }
        DestroyWindow(hwnd);
        return 1;
    }
    SetPropW(hwnd, L"NotNow.Phone.Online", (HANDLE)(INT_PTR)1);
    AddClipboardFormatListener(hwnd);
    SetTimer(hwnd, ParentTimer, 2000, nullptr);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    RemoveClipboardFormatListener(hwnd);
    link.stop();
    osd.destroy();
    device.reset();
    return 0;
}
} // namespace serve

// ---------------------------------------------------------------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------------------------------------------------------------
namespace win {
struct Phone {
    std::wstring id, name;
    bool online = false;
    int battery = -1;
    bool charging = false;
};
enum Hit { None = 0, Close, Enable, PairStart, PairStop, Same, NotSame, ToggleClipboard, ToggleNotices, ToggleFiles, OpenFiles, ShowApk, ForgetBase = 100 };
struct Area { int id; RECT box; };
static HWND hwnd = nullptr;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static int dpi = 96;
static std::vector<Phone> phones;
static std::wstring pcName, pairName, pairNumber;
static bool enabled = false, pairing = false, answered = false; // answered: "same" was pressed on the PC, the phone's answer is awaited
static std::vector<Area> areas;
static int hover = None, pressed = None, contentHeight = 400;
constexpr int Width = 420;
static int px(int n) { return MulDiv(n, dpi, 96); }
static bool setting(const wchar_t* key, int fallback) { return GetPrivateProfileIntW(L"phone", key, fallback, configPath.c_str()) != 0; }
static HWND serveWindow() { return FindWindowExW(HWND_MESSAGE, nullptr, ServeClass, nullptr); }
static void command(ULONG_PTR what, const std::string& body = "") {
    HWND s = serveWindow();
    if (!s) return;
    COPYDATASTRUCT data{what, (DWORD)body.size(), (PVOID)body.data()};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(s, WM_COPYDATA, (WPARAM)hwnd, (LPARAM)&data, SMTO_ABORTIFHUNG, 500, &result);
}
static void startServe() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    auto line = L"\"" + std::wstring(path) + L"\" --serve --config \"" + configPath + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(path, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
static void parseState(const std::wstring& text) {
    phones.clear();
    pairName.clear();
    pairNumber.clear();
    for (size_t at = 0; at < text.size();) {
        size_t eol = text.find(L'\n', at);
        if (eol == std::wstring::npos) eol = text.size();
        std::vector<std::wstring> parts;
        for (size_t p = at; p <= eol;) {
            size_t bar = text.find(L'|', p);
            if (bar == std::wstring::npos || bar > eol) bar = eol;
            parts.push_back(text.substr(p, bar - p));
            p = bar + 1;
        }
        at = eol + 1;
        if (parts.empty()) continue;
        if (parts[0] == L"pc" && parts.size() >= 2) pcName = parts[1];
        else if (parts[0] == L"pairing" && parts.size() >= 2) pairing = parts[1] == L"1";
        else if (parts[0] == L"pair" && parts.size() >= 3) pairName = parts[1], pairNumber = parts[2];
        else if (parts[0] == L"phone" && parts.size() >= 6) {
            Phone ph;
            ph.id = parts[1];
            ph.name = parts[2];
            ph.online = parts[3] == L"1";
            ph.battery = _wtoi(parts[4].c_str());
            ph.charging = parts[5] == L"1";
            phones.push_back(ph);
        }
    }
    if (pairNumber.empty()) answered = false;
}
static std::wstring apkPath() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring directory = path;
    directory.resize(directory.find_last_of(L"\\/"));
    return directory + L"\\NotNowPhone.apk";
}
static std::wstring filesFolder() {
    PWSTR downloads = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) && downloads) folder = downloads;
    CoTaskMemFree(downloads);
    return folder;
}
static std::wstring statusLine(const Phone& p) {
    if (!p.online) return tr::pick(L"Not connected", L"Не подключён");
    std::wstring text = tr::pick(L"Connected", L"Подключён");
    if (p.battery >= 0) text += std::wstring(L" · ") + tr::pick(L"battery ", L"заряд ") + std::to_wstring(p.battery) + L"%" + (p.charging ? tr::pick(L", charging", L", заряжается") : L"");
    return text;
}
static void glyph(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    const wchar_t* face = ui::icons::family(c.write);
    if (!face) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, face, size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
// Lays the window out (fills `areas`, sets `contentHeight`) and, when `c` is given, draws it.
static void paint(const ui::Canvas* c) {
    areas.clear();
    float s = style.s;
    int y = px(16), left = px(20), right = px(Width) - px(20);
    auto add = [&](int id, RECT r) { areas.push_back({id, r}); };
    auto state = [&](int id) {
        ui::State st;
        st.hot = hover == id ? 1.f : 0.f;
        st.down = pressed == id && hover == id;
        return st;
    };
    auto rectF = [](RECT r) { return D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom); };
    auto button = [&](int id, RECT r, const std::wstring& caption, ui::Kind kind) {
        add(id, r);
        if (c) ui::button(*c, rectF(r), caption, kind, state(id));
    };
    auto text = [&](const std::wstring& t, RECT r, float size, DWRITE_FONT_WEIGHT w, float alpha, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
        if (c) c->text(t, r, size, w, c->fg(alpha), align);
    };
    auto para = [&](const std::wstring& t, RECT r, float size, float alpha) {
        if (c) c->paragraph(t, r, size, c->fg(alpha));
    };
    // header
    if (c) glyph(*c, 0xE8EA, (float)left + px(12), (float)y + px(18), 20 * s, c->accent());
    text(tr::pick(L"Phone", L"Телефон"), {left + px(36), y, right - px(40), y + px(24)}, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1.f);
    std::wstring sub = !enabled ? tr::pick(L"Phone link is off", L"Связь с телефоном выключена")
                     : phones.empty() ? tr::pick(L"No phone is paired yet", L"Телефон ещё не подключён")
                     : std::to_wstring(phones.size()) + tr::pick(L" paired", L" подключено");
    text(sub, {left + px(36), y + px(24), right - px(40), y + px(44)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, .7f);
    RECT close{right - px(28), y, right, y + px(28)};
    add(Close, close);
    if (c) {
        if (hover == Close) c->fill(rectF(close), ui::radius::Button, c->fg(ui::alpha::Hover));
        glyph(*c, 0xE711, (close.left + close.right) / 2.f, (close.top + close.bottom) / 2.f, 12 * s, c->fg(.8f));
    }
    y += px(54);
    if (c) ui::divider(*c, 0, (float)px(Width), (float)y - px(4));
    if (!enabled) {
        para(tr::pick(L"Share the clipboard, send files and links, see phone notifications and use the PC from your Android phone. "
                      L"Windows may ask to allow NotNow on the network: allow it on private networks.",
                      L"Общий буфер обмена, файлы и ссылки, уведомления телефона и управление компьютером с Android-телефона. "
                      L"Windows может спросить разрешение для NotNow в сети: разрешите для частных сетей."),
             {left, y, right, y + px(96)}, ui::font::Paragraph, .85f);
        y += px(104);
        button(Enable, {left, y, right, y + px(36)}, tr::pick(L"Turn on phone link", L"Включить связь с телефоном"), ui::Kind::Primary);
        y += px(52);
    } else {
        // pairing in progress: the number both screens show
        if (!pairNumber.empty()) {
            RECT card{left, y, right, y + px(150)};
            if (c) c->fill(rectF(card), ui::radius::Card, c->accent(.12f));
            text(pairName + tr::pick(L" wants to connect", L" хочет подключиться"), {left + px(14), y + px(10), right - px(14), y + px(30)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1.f);
            text(tr::pick(L"Is this the same number as on the phone?", L"Это то же число, что на телефоне?"), {left + px(14), y + px(30), right - px(14), y + px(50)}, ui::font::Caption,
                 DWRITE_FONT_WEIGHT_NORMAL, .75f);
            if (c) {
                std::wstring spaced = pairNumber.substr(0, 3) + L" " + pairNumber.substr(3);
                c->text(spaced, {left, y + px(52), right, y + px(100)}, 34.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, c->fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            int half = (right - left - px(30)) / 2;
            if (answered) {
                text(tr::pick(L"Now confirm on the phone…", L"Теперь подтвердите на телефоне…"), {left + px(14), y + px(104), right - px(14), y + px(138)}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, .85f, DWRITE_TEXT_ALIGNMENT_CENTER);
            } else {
                button(Same, {left + px(14), y + px(104), left + px(14) + half, y + px(138)}, tr::pick(L"Same", L"Совпадает"), ui::Kind::Primary);
                button(NotSame, {right - px(14) - half, y + px(104), right - px(14), y + px(138)}, tr::pick(L"Different", L"Не совпадает"), ui::Kind::Normal);
            }
            y += px(164);
        } else if (pairing) {
            RECT card{left, y, right, y + px(112)};
            if (c) c->fill(rectF(card), ui::radius::Card, c->fg(.06f));
            para(tr::pick(L"On the phone: open NotNow, tap “Find computer” and choose this PC. Both screens will show a number.",
                          L"На телефоне: откройте NotNow, нажмите «Найти компьютер» и выберите этот ПК. На обоих экранах появится число."),
                 {left + px(14), y + px(8), right - px(14), y + px(70)}, ui::font::Paragraph, .9f);
            button(PairStop, {left + px(14), y + px(72), right - px(14), y + px(102)}, tr::pick(L"Cancel", L"Отмена"), ui::Kind::Normal);
            y += px(126);
        }
        // phones
        for (size_t i = 0; i < phones.size(); ++i) {
            RECT row{left, y, right, y + px(50)};
            if (c) c->fill(rectF(row), ui::radius::Row, c->fg(.05f));
            if (c) {
                glyph(*c, 0xE8EA, row.left + px(22), (row.top + row.bottom) / 2.f, 18 * s, phones[i].online ? c->accent() : c->fg(.5f));
                if (phones[i].online) c->fill(D2D1::RectF((float)row.left + px(26), (float)row.bottom - px(18), (float)row.left + px(34), (float)row.bottom - px(10)), 4, render::color(style.accent));
            }
            text(phones[i].name, {row.left + px(44), row.top + px(6), row.right - px(110), row.top + px(26)}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, 1.f);
            text(statusLine(phones[i]), {row.left + px(44), row.top + px(26), row.right - px(110), row.bottom - px(4)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, .65f);
            button(ForgetBase + (int)i, {row.right - px(98), row.top + px(9), row.right - px(8), row.bottom - px(9)}, tr::pick(L"Forget", L"Забыть"), ui::Kind::Normal);
            y += px(58);
        }
        if (!pairing && pairNumber.empty()) {
            button(PairStart, {left, y, right, y + px(36)}, phones.empty() ? tr::pick(L"Connect a phone", L"Подключить телефон") : tr::pick(L"Connect another phone", L"Подключить ещё телефон"),
                   phones.empty() ? ui::Kind::Primary : ui::Kind::Normal);
            y += px(48);
        }
        y += px(6);
        if (c) ui::divider(*c, (float)left, (float)right, (float)y - px(4));
        // what to share
        struct Row { int id; const wchar_t* key; int fallback; std::wstring label; } rows[] = {
            {ToggleClipboard, L"clipboard", 1, tr::pick(L"Shared clipboard", L"Общий буфер обмена")},
            {ToggleNotices, L"notifications", 1, tr::pick(L"Phone notifications", L"Уведомления с телефона")},
            {ToggleFiles, L"files", 1, tr::pick(L"Receive files from the phone", L"Принимать файлы с телефона")}};
        for (auto& row : rows) {
            RECT r{left, y, right, y + px(32)};
            add(row.id, r);
            if (c) {
                RECT label{left, y, right - px(52), y + px(32)};
                c->text(row.label, label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c->fg(.95f));
                RECT sw{right - px(40), y + px(6), right, y + px(26)};
                ui::toggle(*c, rectF(sw), setting(row.key, row.fallback), state(row.id));
            }
            y += px(34);
        }
        y += px(8);
        int half = (right - left - px(10)) / 2;
        button(OpenFiles, {left, y, left + half, y + px(32)}, tr::pick(L"Received files", L"Принятые файлы"), ui::Kind::Normal);
        button(ShowApk, {right - half, y, right, y + px(32)}, tr::pick(L"Phone app (APK)", L"Приложение (APK)"), ui::Kind::Normal);
        y += px(46);
    }
    contentHeight = y;
}
static void relayout() {
    paint(nullptr);
    RECT r;
    GetWindowRect(hwnd, &r);
    int h = contentHeight, w = px(Width);
    if (r.right - r.left != w || r.bottom - r.top != h) SetWindowPos(hwnd, nullptr, r.left, r.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(hwnd, nullptr, FALSE);
}
static void draw() {
    auto rt = target.begin(device, hwnd);
    if (!rt) return;
    RECT r;
    GetClientRect(hwnd, &r);
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    paint(&c);
    target.end();
}
static int hitAt(int x, int y) {
    POINT p{x, y};
    for (auto it = areas.rbegin(); it != areas.rend(); ++it)
        if (PtInRect(&it->box, p)) return it->id;
    return None;
}
static void act(int id) {
    auto flip = [](const wchar_t* key, int fallback) { writeConfigValue(configPath.c_str(), L"phone", key, setting(key, fallback) ? L"0" : L"1"); };
    if (id >= ForgetBase) {
        size_t i = (size_t)(id - ForgetBase);
        if (i < phones.size()) command(CmdForget, utf8Of(phones[i].id));
        return;
    }
    switch (id) {
        case Close: DestroyWindow(hwnd); return;
        case Enable:
            writeConfigValue(configPath.c_str(), L"phone", L"enabled", L"1");
            enabled = true;
            if (!serveWindow()) startServe();
            for (int i = 0; i < 30 && !serveWindow(); ++i) Sleep(100);
            command(CmdState);
            break;
        case PairStart:
            if (!serveWindow()) startServe();
            for (int i = 0; i < 30 && !serveWindow(); ++i) Sleep(100);
            command(CmdPairOpen);
            pairing = true;
            break;
        case PairStop:
            command(CmdPairClose);
            pairing = false;
            break;
        case Same:
            command(CmdPairAnswer, "1");
            answered = true;
            break;
        case NotSame:
            command(CmdPairAnswer, "0");
            pairNumber.clear();
            pairing = false;
            answered = false;
            break;
        case ToggleClipboard: flip(L"clipboard", 1); break;
        case ToggleNotices: flip(L"notifications", 1); break;
        case ToggleFiles: flip(L"files", 1); break;
        case OpenFiles: {
            auto folder = filesFolder();
            if (!folder.empty()) {
                CreateDirectoryW(folder.c_str(), nullptr);
                ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            break;
        }
        case ShowApk: {
            auto apk = apkPath();
            if (GetFileAttributesW(apk.c_str()) == INVALID_FILE_ATTRIBUTES) {
                ui::notice(configPath.c_str(), hwnd, tr::pick(L"The phone app file was not found next to NotNow Shell.", L"Файл приложения для телефона не найден рядом с NotNow Shell."), tr::pick(L"OK", L"Закрыть"));
                break;
            }
            ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + apk + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            break;
        }
    }
    relayout();
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_COPYDATA: {
            auto data = (COPYDATASTRUCT*)b;
            if (data && data->dwData == StateToWindow && data->lpData && data->cbData >= sizeof(wchar_t)) {
                parseState(std::wstring((const wchar_t*)data->lpData, data->cbData / sizeof(wchar_t) - 1));
                enabled = true;
                relayout();
            }
            return TRUE;
        }
        case WM_MOUSEMOVE: {
            int id = hitAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            if (id != hover) {
                hover = id;
                InvalidateRect(w, nullptr, FALSE);
                TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, w, 0};
                TrackMouseEvent(&t);
            }
            return 0;
        }
        case WM_MOUSELEAVE: hover = None; InvalidateRect(w, nullptr, FALSE); return 0;
        case WM_LBUTTONDOWN:
            pressed = hitAt(GET_X_LPARAM(b), GET_Y_LPARAM(b));
            SetCapture(w);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP: {
            ReleaseCapture();
            int id = hitAt(GET_X_LPARAM(b), GET_Y_LPARAM(b)), was = pressed;
            pressed = None;
            InvalidateRect(w, nullptr, FALSE);
            if (id != None && id == was) act(id);
            return 0;
        }
        case WM_KEYDOWN:
            if (a == VK_ESCAPE) DestroyWindow(w);
            return 0;
        case WM_TIMER: // the state is asked again now and then (a phone connects or leaves while the window is open)
            command(CmdState);
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DPICHANGED:
            dpi = HIWORD(a);
            style.init(configPath.c_str(), dpi);
            relayout();
            return 0;
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            style.init(configPath.c_str(), dpi);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            EndPaint(w, &ps);
            draw();
            return 0;
        }
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
static int run(HINSTANCE instance, bool pairNow) {
    if (HWND old = FindWindowW(WindowClass, nullptr)) { // one window: a second start brings it up
        SetForegroundWindow(old);
        return 0;
    }
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = WindowClass;
    RegisterClassW(&wc);
    target.software = false;
    hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, WindowClass, tr::pick(L"NotNow Shell — phone", L"NotNow Shell — телефон"), WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;
    ChangeWindowMessageFilterEx(hwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    dpi = GetDpiForWindow(hwnd);
    style.init(configPath.c_str(), dpi);
    DWORD corner = ui::radius::windowCorners();
    DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
    enabled = setting(L"enabled", 0);
    if (enabled && !serveWindow()) startServe();
    paint(nullptr);
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
    int w = px(Width), h = contentHeight;
    SetWindowPos(hwnd, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - h) / 2, w, h, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    SetTimer(hwnd, 1, 2000, nullptr);
    if (enabled) {
        for (int i = 0; i < 30 && !serveWindow(); ++i) Sleep(100);
        if (pairNow) command(CmdPairOpen), pairing = true;
        command(CmdState);
    }
    relayout();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    device.reset();
    return 0;
}
} // namespace win

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowPhone", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    bool doServe = false, pairNow = false;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--parent") && i + 1 < argc) parentPid = (DWORD)_wtoi(args[++i]);
            else if (!wcscmp(args[i], L"--serve")) doServe = true;
            else if (!wcscmp(args[i], L"--pair")) pairNow = true;
        }
        LocalFree(args);
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    if (OleInitialize(nullptr) != S_OK) return 1;
    int result = doServe ? serve::run(instance) : win::run(instance, pairNow);
    OleUninitialize();
    return result;
}
