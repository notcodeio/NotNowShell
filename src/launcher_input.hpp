#pragma once
// Part of launcher.cpp: glass search box editing, edit control subclass procedure and footer menus
// ---- editing the glass search box (the window gets the keys itself; there is no EDIT control) --------------------------
static std::wstring clipboardText() {
    std::wstring text;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(window)) return text;
    if (auto memory = GetClipboardData(CF_UNICODETEXT))
        if (auto data = (const wchar_t*)GlobalLock(memory)) {
            text = data;
            GlobalUnlock(memory);
        }
    CloseClipboard();
    return text;
}
static void fieldTouched(bool textChanged) {
    fieldInput = GetTickCount64(); // the caret shows solid while typing
    if (textChanged) filter();
    InvalidateRect(window, nullptr, FALSE);
}
// Editing and moving keys; false: not ours (the launcher's own keys follow in launcherKey).
static bool fieldKey(UINT a) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, changed = false;
    switch (a) {
        case VK_LEFT: field.left(shift, ctrl); break;
        case VK_RIGHT: field.right(shift, ctrl); break;
        case VK_HOME: field.home(shift); break;
        case VK_END: field.finish(shift); break;
        case VK_BACK: changed = field.backspace(ctrl); break;
        case VK_DELETE:
            if (shift && field.hasSelection()) { // Shift+Delete cuts, as in the Windows edit control
                copyText(field.selected());
                changed = field.insert(L"");
            } else
                changed = field.del(ctrl);
            break;
        case VK_INSERT:
            if (ctrl && field.hasSelection()) copyText(field.selected());
            else if (shift) changed = field.insert(clipboardText());
            else return false;
            break;
        case 'A':
            if (!ctrl) return false;
            field.selectAll();
            break;
        case 'C':
            if (!ctrl) return false;
            if (field.hasSelection()) copyText(field.selected());
            break;
        case 'X':
            if (!ctrl) return false;
            if (field.hasSelection()) {
                copyText(field.selected());
                changed = field.insert(L"");
            }
            break;
        case 'V':
            if (!ctrl) return false;
            changed = field.insert(clipboardText());
            break;
        default: return false;
    }
    fieldTouched(changed);
    return true;
}
static void fieldChar(wchar_t c) {
    if (c < 32 || c == 127) return; // Enter, Tab, Esc, Backspace and Ctrl+letter arrive as WM_CHAR too
    std::wstring text;
    if (textfield::highSurrogate(c)) {
        pendingHigh = c;
        return;
    }
    if (textfield::lowSurrogate(c)) {
        if (!pendingHigh) return;
        text = std::wstring{pendingHigh, c};
        pendingHigh = 0;
    } else {
        pendingHigh = 0;
        text = std::wstring(1, c);
    }
    fieldTouched(field.insert(text));
}
static LRESULT CALLBACK editProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (settingsPage.active && (m == WM_KEYDOWN || m == WM_CHAR)) {
        if (m == WM_KEYDOWN) settingsPage.key((UINT)a);
        else settingsPage.character((wchar_t)a);
        if (!settingsPage.active) finishSettings();
        fitHeight(); animKick();
        return 0;
    }
    if (m == WM_CHAR && (a == VK_TAB || a == 1 || a == 0x10 || a == 0x14)) return 0; // Ctrl+A, Ctrl+P, Ctrl+T: keys here, not characters
    if (m == WM_PAINT || m == WM_ERASEBKGND) { // placeholder while empty (the native cue banner needs visual styles)
        LRESULT result = CallWindowProcW(oldEdit, w, m, a, b);
        if (m == WM_PAINT && GetWindowTextLengthW(w) == 0) {
            HDC dc = GetDC(w);
            RECT area;
            SendMessageW(w, EM_GETRECT, 0, (LPARAM)&area);
            HGDIOBJ old = SelectObject(dc, theme.font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, ui::blend(theme.bg, theme.fg, 45));
            // The full sentence if it fits the box, else a shorter one, a word at last: never a sentence cut in the middle.
            const wchar_t* options[] = {tr::get(tr::SearchPlaceholder), tr::pick(L"Search apps and files", L"Найти программу или файл"),
                                        tr::pick(L"Search apps", L"Найти программу"), tr::pick(L"Search", L"Поиск")};
            const wchar_t* chosen = options[3];
            for (auto option : options) {
                SIZE size{};
                if (GetTextExtentPoint32W(dc, option, (int)wcslen(option), &size) && size.cx <= area.right - area.left) { chosen = option; break; }
            }
            DrawTextW(dc, chosen, -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(dc, old);
            ReleaseDC(w, dc);
        }
        return result;
    }
    if (m == WM_KEYDOWN) {
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && a == 'A') {
            SendMessageW(w, EM_SETSEL, 0, -1);
            return 0;
        }
        if (launcherKey(a)) return 0;
    }
    LRESULT result = CallWindowProcW(oldEdit, w, m, a, b);
    if ((m == WM_KEYDOWN || m == WM_CHAR || m == WM_CUT || m == WM_CLEAR || m == WM_PASTE || m == WM_UNDO) && GetWindowTextLengthW(w) == 0)
        InvalidateRect(w, nullptr, TRUE); // emptied: bring the placeholder back
    return result;
}
// Footer gear: the two settings places, named by what they configure.
// Footer terminal button and `[keys] terminal=`: `[launcher] terminal=` (a program name or path), else Windows Terminal,
// else PowerShell. Click (and Ctrl+Shift+T) opens it as the user; the right-click menu also runs it
// as administrator (the UAC prompt; "No" there is the user's answer, not a failure).
static std::wstring terminalProgram() {
    auto configured = ini(host.config, L"launcher", L"terminal", L"");
    if (!configured.empty()) return configured;
    wchar_t found[MAX_PATH];
    return SearchPathW(nullptr, L"wt.exe", nullptr, MAX_PATH, found, nullptr) ? L"wt.exe" : L"powershell.exe";
}
static void openTerminal(bool administrator) {
    auto program = terminalProgram();
    run(window, program, nullptr, administrator ? L"runas" : L"open");
    hideWindow();
}
static void terminalMenu(const RECT& button) {
    if (menuOpen) return;
    auto item = [](int id, const std::wstring& label, const wchar_t* hint = L"") {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.detail = hint;
        return entry;
    };
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = POINT{button.right, button.top};
    ClientToScreen(window, &where.at);
    where.aboveRight = true;
    std::vector<ui::MenuItem> items{item(1, tr::pick(L"Open terminal", L"Открыть терминал"), L"Ctrl+Shift+T"),
                                    item(2, tr::pick(L"Run as administrator", L"Запустить от имени администратора"))};
    menuOpen = true;
    terminalMenuOpen = true;
    animKick();
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    terminalMenuOpen = false;
    animKick();
    if (id == 1 || id == 2) openTerminal(id == 2);
    else {
        SetForegroundWindow(window);
        focusQuery();
    }
}
static void settingsMenu(const RECT& button) {
    if (menuOpen) return;
    auto item = [](int id, const std::wstring& label) {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        return entry;
    };
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = POINT{button.right, button.top};
    ClientToScreen(window, &where.at);
    where.aboveRight = true;
    bool own = GetPrivateProfileIntW(L"modules", L"settings", 1, host.config) != 0;
    std::vector<ui::MenuItem> items;
    if (own) items.push_back(item(1, tr::pick(L"NotNow Shell settings (panel, windows, keys)", L"Настройки оболочки (панель, окна, клавиши)")));
    items.push_back(item(2, tr::pick(L"Windows settings (network, display, accounts)", L"Параметры Windows (сеть, экран, учётные записи)")));
    menuOpen = true;
    animKick();
    int id = ui::popup(device, style, window, items, where);
    menuOpen = false;
    animKick();
    if (id == 1) {
        openSettings();
    } else if (id == 2) {
        run(window, L"ms-settings:");
        hideWindow();
    } else {
        SetForegroundWindow(window);
        focusQuery();
    }
}
// Footer power button: lock, sleep, sign out, restart, shut down. The last three ask once more in a second menu.
static void powerMenu(const RECT& button) {
    if (menuOpen) return;
    using ui::MenuItem;
    auto item = [](int id, tr::Id label, bool danger = false) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        entry.danger = danger;
        return entry;
    };
    enum { Lock = 1, Sleep, SignOut, Restart, Shutdown };
    ui::Style style;
    style.init(host.config, dpi);
    ui::MenuPlacement where;
    where.at = POINT{button.right, button.top};
    ClientToScreen(window, &where.at);
    where.aboveRight = true;
    menuOpen = true;
    animKick();
    int id = ui::popup(device, style, window,
                       {item(Lock, tr::PowerLock), item(Sleep, tr::PowerSleep), MenuItem::line(), item(SignOut, tr::PowerSignOut),
                        item(Restart, tr::PowerRestart, true), item(Shutdown, tr::PowerShutdown, true)},
                       where);
    if (id >= SignOut) {
        MenuItem question = item(0, id == Restart ? tr::ConfirmRestart : id == Shutdown ? tr::ConfirmShutdown : tr::ConfirmSignOut);
        question.disabled = true;
        if (ui::popup(device, style, window, {question, MenuItem::line(), item(1, tr::Confirm, true), item(2, tr::Cancel)}, where) != 1)
            id = 0;
    }
    menuOpen = false;
    animKick();
    if (!id) { // dismissed: the launcher stays open and takes the focus back
        SetForegroundWindow(window);
        focusQuery();
        return;
    }
    static const wchar_t* names[] = {L"", L"lock", L"sleep", L"signout", L"restart", L"shutdown"};
    auto arguments = std::wstring(L"--power-action ") + names[id] + L" --config \"" + host.config + L"\"";
    run(nullptr, L"NotNowControl.exe", arguments.c_str());
    hideWindow();
}
