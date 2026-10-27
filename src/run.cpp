#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "run_model.hpp"
#include "text_field.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <mutex>
#include <thread>
// The Run window (Win+R, `[keys] run=`): replaces the system "Run" dialog. A field, suggestions under it (programs found
// through App Paths and PATH, the history of started commands, the entries of a typed folder), Enter starts, Ctrl+Enter
// starts as administrator, Tab completes, Ctrl+O browses. Starting happens on a worker thread (a slow shell handler never
// freezes the window); a command that cannot be started is explained in the card, not in a message box. A second launch
// closes the window. History: `<ini>.run-history`.
static std::wstring configPath;
static std::wstring historyPath() { return configPath + L".run-history"; }
static const wchar_t* RunClass = L"Shellarchy.Run";
enum : UINT { WM_LAUNCHED = WM_APP + 2, WM_PROGRAMS = WM_APP + 3 };
enum : UINT_PTR { AnimTimer = 1, CaretTimer = 2 };
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static glass::Flyout flyout;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static int dpi = 96, panelWidth = 0;
static bool closing = false, activated = false, launching = false, navigated = false, caretOn = true;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float heightShown = 0;
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
constexpr int Pad = 14, FieldH = 46, RowH = 38, FooterH = 36, Gap = 8;
static textfield::Field query;
static std::vector<std::wstring> history;
static std::vector<runcmd::Program> programs;
static std::mutex programLock;
static std::vector<runcmd::Item> items;
static int selected = -1, contentHeight = 0, hover = -1, scrollX = 0;
static std::vector<float> hot;
static ui::Press press;
static std::wstring errorText;
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
// ---- Data ---------------------------------------------------------------------------------------------------------------
static std::wstring readText(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    std::string bytes(1 << 20, '\0');
    DWORD got = 0;
    ReadFile(f, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
    CloseHandle(f);
    bytes.resize(got);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring text((size_t)std::max(n, 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), text.data(), n);
    return text;
}
static void writeText(const std::wstring& path, const std::wstring& text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes((size_t)std::max(n, 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), bytes.data(), n, nullptr, nullptr);
    auto temp = path + L".tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &put, nullptr) && put == bytes.size();
    CloseHandle(f);
    if (ok) MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(temp.c_str());
}
static void saveHistory() { writeText(historyPath(), runcmd::formatHistory(history)); }
static std::wstring expand(const std::wstring& text) {
    if (text.find(L'%') == std::wstring::npos) return text;
    wchar_t out[32768];
    DWORD n = ExpandEnvironmentStringsW(text.c_str(), out, 32768);
    return n > 0 && n <= 32768 ? std::wstring(out) : text;
}
static std::vector<runcmd::Entry> listFolder(const std::wstring& typedDir) {
    std::vector<runcmd::Entry> out;
    auto dir = expand(typedDir);
    if (dir.size() >= 2 && dir[0] == L'\\' && dir[1] == L'\\') return out; // a network share may take minutes to answer
    WIN32_FIND_DATAW data;
    HANDLE h = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        out.push_back({data.cFileName, (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (out.size() < 800 && FindNextFileW(h, &data));
    FindClose(h);
    return out;
}
// Programs the Run box can start by name: App Paths (the registered ones, with their real folder), then every directory of PATH.
static void scanPrograms(HWND notify) {
    std::vector<runcmd::Program> found;
    std::vector<std::wstring> seen;
    auto add = [&](const std::wstring& name, const std::wstring& dir, int rank) {
        auto key = runcmd::lower(name);
        for (auto& s : seen)
            if (s == key) return;
        seen.push_back(key);
        found.push_back({name, dir, rank});
    };
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        HKEY apps = nullptr;
        if (RegOpenKeyExW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths", 0, KEY_READ, &apps) != ERROR_SUCCESS) continue;
        wchar_t name[512];
        for (DWORD i = 0;; ++i) {
            DWORD size = 512;
            if (RegEnumKeyExW(apps, i, name, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::wstring file = name, dir;
            wchar_t path[MAX_PATH * 2]{};
            DWORD bytes = sizeof(path) - sizeof(wchar_t);
            if (RegGetValueW(apps, name, nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, path, &bytes) == ERROR_SUCCESS) {
                auto full = expand(path);
                if (full.size() > 1 && full.front() == L'"') full = full.substr(1, full.find(L'"', 1) - 1);
                auto cut = full.find_last_of(L"\\/");
                if (cut != std::wstring::npos) dir = full.substr(0, cut);
            }
            if (runcmd::lower(file).size() > 4 && runcmd::lower(file).substr(file.size() - 4) == L".exe") add(file, dir, 0);
        }
        RegCloseKey(apps);
    }
    auto path = expand(L"%PATH%");
    auto windows = expand(L"%SystemRoot%");
    for (size_t at = 0; at < path.size();) {
        auto end = path.find(L';', at);
        auto dir = runcmd::trim(path.substr(at, end == std::wstring::npos ? end : end - at));
        at = end == std::wstring::npos ? path.size() : end + 1;
        if (dir.empty()) continue;
        if (dir.size() > 1 && dir.front() == L'"') dir = dir.substr(1, dir.size() - 2);
        int rank = runcmd::startsWith(dir, windows) ? 1 : 2;
        for (const wchar_t* pattern : {L"*.exe", L"*.com", L"*.bat", L"*.cmd"}) {
            WIN32_FIND_DATAW data;
            HANDLE h = FindFirstFileExW((dir + L"\\" + pattern).c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (h == INVALID_HANDLE_VALUE) continue;
            do {
                if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) add(data.cFileName, dir, rank);
            } while (found.size() < 30000 && FindNextFileW(h, &data));
            FindClose(h);
        }
    }
    {
        std::lock_guard<std::mutex> lock(programLock);
        programs = std::move(found);
    }
    if (IsWindow(notify)) PostMessageW(notify, WM_PROGRAMS, 0, 0);
}
// ---- Suggestions and layout -----------------------------------------------------------------------------------------------
static void relayout(bool resetSelection = true) {
    std::vector<runcmd::Program> copy;
    {
        std::lock_guard<std::mutex> lock(programLock);
        copy = programs;
    }
    items = runcmd::suggest(query.text, history, copy, listFolder);
    if (resetSelection) {
        selected = items.empty() || runcmd::trim(query.text).empty() ? -1 : 0;
        navigated = false;
    } else
        selected = std::min(selected, (int)items.size() - 1);
    int rows = (int)items.size();
    contentHeight = px(Pad + FieldH) + (rows ? px(Gap) + px(RowH) * rows : 0) + px(Gap) + px(FooterH);
    hot.resize(items.size(), 0.f);
    InvalidateRect(window, nullptr, FALSE);
    wake();
}
static void applyGeometry() {
    float visible = openVisibility();
    int height = std::max(1, heightShown > 0 ? (int)lroundf(heightShown) : contentHeight);
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, height, contentHeight, dpi), visible, !flyout.on);
}
static RECT fieldRect() { return RECT{px(Pad), px(Pad), panelWidth - px(Pad), px(Pad + FieldH)}; }
static RECT rowRect(int i) {
    int top = px(Pad + FieldH + Gap) + i * px(RowH);
    return RECT{px(Pad - 6), top, panelWidth - px(Pad - 6), top + px(RowH)};
}
static int hitRow(int x, int y) {
    for (int i = 0; i < (int)items.size(); ++i) {
        auto r = rowRect(i);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return i;
    }
    return -1;
}
// ---- Drawing --------------------------------------------------------------------------------------------------------------
static bool iconFontPresent(IDWriteFactory* write) {
    static int state = -1;
    if (state < 0) {
        state = 0;
        IDWriteFontCollection* fonts = nullptr;
        BOOL found = FALSE;
        UINT32 index = 0;
        if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
            if (SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &found)) && found) state = 1;
            fonts->Release();
        }
    }
    return state == 1;
}
static void icon(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    if (!iconFontPresent(c.write)) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, L"Segoe Fluent Icons", size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static wchar_t glyphOf(runcmd::Kind kind) {
    switch (kind) {
        case runcmd::Kind::Program: return 0xECAA;
        case runcmd::Kind::Folder: return 0xE8B7;
        case runcmd::Kind::File: return 0xE8A5;
        case runcmd::Kind::Url: return 0xE774;
        default: return 0xE81C; // history
    }
}
static std::wstring detailOf(const runcmd::Item& item) {
    if (item.kind == runcmd::Kind::History) return tr::pick(L"recent", L"недавнее");
    if (item.kind == runcmd::Kind::Url) return tr::pick(L"link", L"ссылка");
    return item.detail;
}
// "Enter  open": a key chip and its caption; returns the x where the next hint starts, or the same x when it does not fit.
static float hint(const ui::Canvas& c, float x, float right, float cy, const std::wstring& key, const std::wstring& label) {
    float s = style.s, keyW = ui::measure(c.write, key, style.face, ui::font::Label * s) + 12 * s, labelW = ui::measure(c.write, label, style.face, ui::font::Caption * s);
    if (x + keyW + 6 * s + labelW > right) return x;
    auto chip = D2D1::RectF(x, cy - 10 * s, x + keyW, cy + 10 * s);
    c.stroke(chip, 5, c.fg(.30f), 1.f);
    RECT keyBox{(LONG)chip.left, (LONG)chip.top, (LONG)chip.right, (LONG)chip.bottom};
    c.text(key, keyBox, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.72f), DWRITE_TEXT_ALIGNMENT_CENTER);
    RECT labelBox{(LONG)(chip.right + 6 * s), (LONG)(cy - 12 * s), (LONG)(right), (LONG)(cy + 12 * s)};
    c.text(label, labelBox, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.60f));
    return chip.right + 6 * s + labelW + 14 * s;
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    // field
    auto field = render::rect(fieldRect());
    ui::field(c, field, true);
    float cy = (field.top + field.bottom) / 2;
    icon(c, 0xE76C, field.left + px(18), cy, 14 * s, c.accent());
    float textLeft = field.left + px(34), textRight = field.right - px(96);
    RECT label{(LONG)(field.right - px(92)), (LONG)field.top, (LONG)(field.right - px(12)), (LONG)field.bottom};
    c.text(tr::pick(L"Run", L"Выполнить"), label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_TRAILING);
    float size = ui::font::Heading * s;
    auto before = [&](size_t n) { return query.text.empty() ? 0.f : ui::measure(c.write, query.text.substr(0, n), style.face, size); };
    float caretX = before(query.caret), visible = textRight - textLeft;
    if (caretX - scrollX > visible - px(6)) scrollX = (int)(caretX - visible + px(6));
    if (caretX - scrollX < 0) scrollX = (int)caretX;
    if (before(query.text.size()) <= visible) scrollX = 0;
    rt->PushAxisAlignedClip(D2D1::RectF(textLeft, field.top + px(4), textRight, field.bottom - px(4)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    RECT text{(LONG)(textLeft - scrollX), (LONG)field.top, (LONG)(textRight + 4000), (LONG)field.bottom};
    if (query.text.empty()) {
        RECT hintBox{(LONG)textLeft, (LONG)field.top, (LONG)textRight, (LONG)field.bottom};
        c.text(tr::pick(L"Type a program, folder, document or link", L"Программа, папка, документ или ссылка"), hintBox, ui::font::Heading, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.45f));
    } else {
        if (query.hasSelection())
            c.fill(D2D1::RectF(textLeft - scrollX + before(query.begin()), field.top + px(9), textLeft - scrollX + before(query.end()), field.bottom - px(9)), 3, c.accent(.4f));
        c.text(query.text, text, ui::font::Heading, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        // the rest of the selected suggestion, dim after the text (Tab takes it)
        if (selected >= 0 && selected < (int)items.size() && !query.hasSelection() && query.caret == query.text.size() &&
            items[selected].fill.size() > query.text.size() && runcmd::startsWith(items[selected].fill, query.text)) {
            RECT rest{(LONG)(textLeft - scrollX + before(query.text.size())), (LONG)field.top, (LONG)(textRight + 4000), (LONG)field.bottom};
            c.text(items[selected].fill.substr(query.text.size()), rest, ui::font::Heading, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.32f));
        }
    }
    if (caretOn && !closing) c.line(D2D1::Point2F(textLeft - scrollX + caretX, field.top + px(11)), D2D1::Point2F(textLeft - scrollX + caretX, field.bottom - px(11)), c.fg(.85f), 1.f * s);
    rt->PopAxisAlignedClip();
    // rows
    for (int i = 0; i < (int)items.size(); ++i) {
        auto box = render::rect(rowRect(i));
        ui::State state;
        state.hot = i < (int)hot.size() ? hot[i] : 0.f;
        state.pressed = press.of(i);
        bool sel = i == selected;
        float indent = px(30);
        ui::row(c, box, items[i].title, detailOf(items[i]), nullptr, sel, state, false, indent);
        float amount = std::max(state.hot, sel ? 1.f : 0.f);
        bool filled = style.filled(sel);
        icon(c, glyphOf(items[i].kind), box.left + px(12) + px(9), (box.top + box.bottom) / 2, 15 * s, c.ink(c.fg(.55f + .3f * amount), filled));
    }
    // footer: the keys, or why the command did not start
    float footerTop = (float)(contentHeight - px(FooterH));
    ui::divider(c, (float)px(Pad), (float)(r.right - px(Pad)), footerTop - px(Gap) / 2.f);
    float fy = footerTop + px(FooterH) / 2.f - px(3);
    if (!errorText.empty()) {
        icon(c, 0xE783, (float)px(Pad + 8), fy, 14 * s, render::color(style.danger));
        RECT msg{px(Pad + 24), (LONG)(fy - px(14)), r.right - px(Pad), (LONG)(fy + px(14))};
        c.text(errorText, msg, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, render::color(style.danger));
        return;
    }
    float x = (float)px(Pad), right = (float)(r.right - px(Pad));
    x = hint(c, x, right, fy, L"Enter", tr::pick(L"open", L"открыть"));
    x = hint(c, x, right, fy, L"Ctrl+Enter", tr::pick(L"as administrator", L"от администратора"));
    x = hint(c, x, right, fy, L"Tab", tr::pick(L"complete", L"дополнить"));
    x = hint(c, x, right, fy, L"Ctrl+O", tr::pick(L"browse", L"обзор"));
    hint(c, x, right, fy, L"Esc", tr::pick(L"close", L"закрыть"));
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    if (flyout.on) {
        auto rt = flyout.begin(device, window, std::clamp(openVisibility(), 0.f, 1.f), style.bg, style.s);
        if (!rt) return;
        drawContent(rt, r);
        flyout.end();
        return;
    }
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    drawContent(rt, r);
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (int i = 0; i < (int)hot.size(); ++i) busy |= ui::approach(hot[i], i == selected ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= press.step(dt, ui::reducedMotion());
    float goal = (float)contentHeight;
    heightShown = ui::reducedMotion() ? goal : heightShown + (goal - heightShown) * (1.f - expf(-16.f * dt));
    if (fabsf(heightShown - goal) < .6f) heightShown = goal;
    busy |= heightShown != goal;
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
// ---- Starting -------------------------------------------------------------------------------------------------------------
static std::wstring either(const std::wstring& english, const std::wstring& russian) { return tr::russian() ? russian : english; }
static std::wstring explain(DWORD code, const std::wstring& what) {
    auto name = L"«" + what + L"»";
    switch (code) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_BAD_PATHNAME:
            return either(L"Can't find " + name + L". Check the name and try again.", L"Не удаётся найти " + name + L". Проверьте имя и повторите попытку.");
        case ERROR_NO_ASSOCIATION:
            return either(L"There is no app to open " + name + L".", L"Нет приложения, которое открывает " + name + L".");
        case ERROR_ACCESS_DENIED:
            return either(L"Access to " + name + L" is denied.", L"Нет доступа к " + name + L".");
        case ERROR_BAD_EXE_FORMAT:
            return name + either(L" is not a valid program.", L" не является программой.");
        default:
            return either(L"Couldn't start " + name + L" (error " + std::to_wstring(code) + L").", L"Не удалось запустить " + name + L" (ошибка " + std::to_wstring(code) + L").");
    }
}
static std::wstring lastTarget;
// Worker thread: ShellExecute may block as long as the target's handler takes.
static DWORD shellRun(const std::wstring& typed, bool elevated) {
    auto text = runcmd::trim(expand(typed));
    if (text.empty()) return ERROR_FILE_NOT_FOUND;
    auto exists = [](const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
    auto parsed = runcmd::split(text);
    if (text[0] != L'"' && exists(text)) parsed = {text, L""}; // the whole line is one path (spaces in it)
    wchar_t profile[MAX_PATH]{};
    ExpandEnvironmentStringsW(L"%USERPROFILE%", profile, MAX_PATH);
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = elevated ? L"runas" : nullptr;
    info.lpFile = parsed.file.c_str();
    info.lpParameters = parsed.args.empty() ? nullptr : parsed.args.c_str();
    info.lpDirectory = exists(profile) ? profile : nullptr;
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) return 0;
    DWORD code = GetLastError();
    return code ? code : ERROR_FILE_NOT_FOUND;
}
static void launch(const std::wstring& command, bool elevated) {
    auto text = runcmd::trim(command);
    if (text.empty() || launching) return;
    launching = true;
    errorText.clear();
    lastTarget = text;
    HWND notify = window;
    std::thread([text, elevated, notify]() {
        auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        DWORD code = shellRun(text, elevated);
        if (SUCCEEDED(com)) CoUninitialize();
        PostMessageW(notify, WM_LAUNCHED, (WPARAM)code, 0);
    }).detach();
}
// What Enter starts: the row that was chosen (arrows, mouse) or that completes what was typed, else the typed line itself.
static std::wstring commandFor(int row) {
    if (row >= 0 && row < (int)items.size()) {
        const auto& item = items[row];
        bool completes = runcmd::startsWith(item.run, runcmd::trim(query.text));
        if (navigated || completes) {
            // a history entry keeps its arguments; a program the user typed arguments for keeps them too
            auto typed = runcmd::split(query.text);
            if (item.kind == runcmd::Kind::Program && !typed.args.empty()) return item.run + L" " + typed.args;
            return item.run;
        }
    }
    return query.text;
}
static void complete() {
    if (selected < 0 || selected >= (int)items.size()) return;
    auto fill = items[selected].fill;
    auto typed = runcmd::split(query.text);
    if (items[selected].kind == runcmd::Kind::Program && !typed.args.empty()) fill += L" " + typed.args;
    query.setText(fill);
    relayout();
}
static void browse() {
    wchar_t file[MAX_PATH * 2]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = window;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrFilter = L"Programs\0*.exe;*.com;*.bat;*.cmd;*.lnk\0All files\0*.*\0";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    activated = false; // the system dialog takes the focus: that is no reason to close
    bool chosen = GetOpenFileNameW(&ofn) != 0;
    activated = true;
    SetForegroundWindow(window);
    if (!chosen) return;
    std::wstring path = file;
    query.setText(path.find(L' ') == std::wstring::npos ? path : L"\"" + path + L"\"");
    relayout();
}
// ---- Clipboard ------------------------------------------------------------------------------------------------------------
static std::wstring clipboardText() {
    std::wstring text;
    if (!OpenClipboard(window)) return text;
    if (auto h = GetClipboardData(CF_UNICODETEXT))
        if (auto p = (const wchar_t*)GlobalLock(h)) {
            text = p;
            GlobalUnlock(h);
        }
    CloseClipboard();
    return text;
}
static void setClipboardText(const std::wstring& text) {
    if (!OpenClipboard(window)) return;
    EmptyClipboard();
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        if (auto p = (wchar_t*)GlobalLock(h)) {
            memcpy(p, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(h);
            if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
        } else
            GlobalFree(h);
    }
    CloseClipboard();
}
static void edited(bool changed) {
    if (changed) {
        errorText.clear();
        relayout();
    } else
        InvalidateRect(window, nullptr, FALSE);
    caretOn = true;
}
static size_t caretAt(int x) {
    auto field = fieldRect();
    float left = (float)(field.left + px(34) - scrollX), best = 1e9f;
    size_t at = 0;
    if (!device.write) return query.text.size();
    for (size_t i = 0; i <= query.text.size(); i = textfield::next(query.text, i)) {
        float w = i ? ui::measure(device.write, query.text.substr(0, i), style.face, ui::font::Heading * style.s) : 0.f;
        if (fabsf(left + w - x) < best) {
            best = fabsf(left + w - x);
            at = i;
        }
        if (i == query.text.size()) break;
    }
    return at;
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == CaretTimer && !closing) {
                caretOn = !caretOn;
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_PROGRAMS: relayout(false); return 0;
        case WM_LAUNCHED: {
            launching = false;
            DWORD code = (DWORD)a;
            if (code == 0) {
                runcmd::remember(history, lastTarget);
                saveHistory();
                startClose();
            } else if (code == ERROR_CANCELLED) { // "No" at the UAC prompt: nothing to report
                startClose();
            } else {
                errorText = explain(code, runcmd::split(lastTarget).file.empty() ? lastTarget : runcmd::split(lastTarget).file);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            int row = hitRow(x, y);
            if (row >= 0 && row != selected) {
                selected = row;
                navigated = true;
                wake();
            }
            hover = row;
            if (a & MK_LBUTTON) {
                auto field = fieldRect();
                if (y >= field.top && y < field.bottom && !press.held) query.moveTo(caretAt(x), true), InvalidateRect(w, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hover = -1;
            press.up();
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            int row = hitRow(x, y);
            if (row >= 0) {
                press.down(row);
                SetCapture(w);
                wake();
                return 0;
            }
            auto field = fieldRect();
            if (y >= field.top && y < field.bottom) {
                SetCapture(w);
                query.moveTo(caretAt(x), false);
                caretOn = true;
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            auto field = fieldRect();
            if (GET_Y_LPARAM(b) >= field.top && GET_Y_LPARAM(b) < field.bottom) {
                query.selectWordAt(caretAt(GET_X_LPARAM(b)));
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            bool held = press.held;
            int key = press.key;
            press.up();
            if (GetCapture() == w) ReleaseCapture();
            wake();
            if (held && key != ui::Press::None && hitRow(GET_X_LPARAM(b), GET_Y_LPARAM(b)) == key) launch(commandFor(key), GetKeyState(VK_CONTROL) < 0);
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            wake();
            return 0;
        case WM_CHAR:
            if (a >= 32 && a != 127) edited(query.insert(std::wstring(1, (wchar_t)a)));
            return 0;
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
            int count = (int)items.size();
            switch (a) {
                case VK_ESCAPE: startClose(); break;
                case VK_RETURN: launch(commandFor(selected), ctrl); break;
                case VK_DOWN:
                case VK_UP:
                    if (count) {
                        selected = std::clamp((selected < 0 ? (a == VK_DOWN ? -1 : count) : selected) + (a == VK_DOWN ? 1 : -1), 0, count - 1);
                        navigated = true;
                        wake();
                    }
                    break;
                case VK_TAB: complete(); break;
                case VK_BACK: edited(query.backspace(ctrl)); break;
                case VK_DELETE:
                    if (shift && selected >= 0 && selected < count && (items[selected].kind == runcmd::Kind::History || items[selected].kind == runcmd::Kind::Url)) {
                        runcmd::forget(history, items[selected].run);
                        saveHistory();
                        relayout(false);
                    } else
                        edited(query.del(ctrl));
                    break;
                case VK_LEFT: query.left(shift, ctrl), edited(false); break;
                case VK_RIGHT:
                    if (!shift && !ctrl && query.caret == query.text.size() && !query.hasSelection()) complete();
                    else query.right(shift, ctrl), edited(false);
                    break;
                case VK_HOME: query.home(shift), edited(false); break;
                case VK_END: query.finish(shift), edited(false); break;
                case 'A':
                    if (ctrl) query.selectAll(), edited(false);
                    break;
                case 'C':
                    if (ctrl && query.hasSelection()) setClipboardText(query.selected());
                    break;
                case 'X':
                    if (ctrl && query.hasSelection()) setClipboardText(query.selected()), edited(query.insert(L""));
                    break;
                case 'V':
                    if (ctrl) edited(query.insert(clipboardText()));
                    break;
                case 'O':
                    if (ctrl) browse();
                    break;
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !launching) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            frames.stop();
            KillTimer(w, CaretTimer);
            flyout.detach();
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
// Called up from the keyboard: in the middle of the screen under the cursor, a little above the centre.
static flyouts::Placement centred() {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    int workW = mi.rcWork.right - mi.rcWork.left, workH = mi.rcWork.bottom - mi.rcWork.top;
    int tallest = px(Pad + FieldH) + px(Gap) + px(RowH) * (int)runcmd::SuggestLimit + px(Gap + FooterH);
    flyouts::Placement p;
    p.anchoredTop = true;
    p.x = mi.rcWork.left + (workW - panelWidth) / 2;
    p.y = std::max<int>(mi.rcWork.top + px(12), std::min<int>(mi.rcWork.top + workH * 24 / 100, mi.rcWork.bottom - tallest - px(24)));
    return p;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"ShellarchyRun", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\shellarchy.ini";
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i)
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
        LocalFree(args);
    }
    if (!paths::prepareStandalone(configPath)) return 15;
    crash::testFault();
    if (auto open = FindWindowW(RunClass, nullptr)) { // a second launch closes the window
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = RunClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    RegisterClassW(&wc);
    bool glassOn = glass::Flyout::want(configPath.c_str()) && device.ready();
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (glassOn ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED), RunClass,
                             tr::pick(L"Shellarchy — Run", L"Shellarchy — Выполнить"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    if (glassOn) flyout.enable(window, style.bg);
    panelWidth = px((int)(520 * std::max(1.f, ui::font::Percent / 100.f))); // the hint row grows with the text size
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    if (!glassOn) DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    history = runcmd::parseHistory(readText(historyPath()));
    std::thread(scanPrograms, window).detach();
    relayout();
    heightShown = ui::reducedMotion() ? (float)contentHeight : (float)(contentHeight - px(Gap + FooterH) / 2);
    placement = centred();
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, CaretTimer, GetCaretBlinkTime() > 0 ? GetCaretBlinkTime() : 530, nullptr);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
