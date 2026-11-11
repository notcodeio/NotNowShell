#pragma once
// Part of launcher.cpp: Start menu watcher and launcher window procedure
// ---- Start menu watcher: an installed or removed program shows up without waiting for refreshSeconds ------------------
static constexpr UINT StartMenuChanged = WM_APP + 76; // 71..74 are taken above (74 = FrameMsg), 79 by shortcut capture
static constexpr UINT_PTR RescanTimer = 7;
static HANDLE startMenuChange[2]{}, startMenuWait[2]{};
static void CALLBACK startMenuSignalled(void* index, BOOLEAN) {
    PostMessageW(window, StartMenuChanged, (WPARAM)(UINT_PTR)index, 0);
}
static void armWatch(int index) {
    if (startMenuChange[index] &&
        !RegisterWaitForSingleObject(&startMenuWait[index], startMenuChange[index], startMenuSignalled, (void*)(UINT_PTR)index, INFINITE,
                                     WT_EXECUTEONLYONCE))
        startMenuWait[index] = nullptr;
}
static void startWatch() {
    const int folders[] = {CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS};
    for (int index = 0; index < 2; ++index) {
        wchar_t path[MAX_PATH];
        if (FAILED(SHGetFolderPathW(nullptr, folders[index], nullptr, SHGFP_TYPE_CURRENT, path))) continue;
        auto change = FindFirstChangeNotificationW(path, TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change == INVALID_HANDLE_VALUE) continue;
        startMenuChange[index] = change;
        armWatch(index);
    }
}
static void stopWatch() {
    for (int index = 0; index < 2; ++index) {
        if (startMenuWait[index]) UnregisterWaitEx(startMenuWait[index], INVALID_HANDLE_VALUE); // waits for a running callback
        startMenuWait[index] = nullptr;
        if (startMenuChange[index]) FindCloseChangeNotification(startMenuChange[index]);
        startMenuChange[index] = nullptr;
    }
}
// Names the footer button under the pointer (0 plus, 1 terminal, 2 gear, 3 power, -1 none) with its key.
static void footerHint(const RECT& client, int which) {
    if (which < 0) {
        if (footerTipOn >= 0) footerTip.leave();
        footerTipOn = -1;
        return;
    }
    static ui::Style style;
    if (which != footerTipOn) style.init(host.config, dpi); // once per button, not on every move
    footerTipOn = which;
    RECT box = which == 0 ? plusRect(client) : which == 1 ? terminalRect(client) : which == 2 ? gearRect(client) : powerRect(client);
    MapWindowPoints(window, nullptr, (POINT*)&box, 2);
    std::wstring text = which == 0   ? (tabsFull() ? tr::pick(L"New tab: no room for more tabs", L"Новая вкладка: больше не помещается")
                                                   : tr::pick(L"New tab (Ctrl+T)", L"Новая вкладка (Ctrl+T)"))
                        : which == 1 ? tr::pick(L"Terminal (Ctrl+Shift+T)", L"Терминал (Ctrl+Shift+T)")
                        : which == 2 ? tr::pick(L"Settings (Ctrl+,)", L"Настройки (Ctrl+,)")
                                     : tr::pick(L"Power (Ctrl+P)", L"Питание (Ctrl+P)");
    footerTip.hover(device, style, text, box, ui::TipSide::Above);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == StartMenuChanged) {
        int index = (int)a;
        if (index >= 0 && index < 2 && startMenuChange[index]) {
            if (startMenuWait[index]) UnregisterWaitEx(startMenuWait[index], nullptr); // the one-shot wait has fired
            startMenuWait[index] = nullptr;
            FindNextChangeNotification(startMenuChange[index]);
            armWatch(index);
        }
        SetTimer(w, RescanTimer, 1500, nullptr); // installers write many files: one rescan once they have settled
        return 0;
    }
    if (m == WM_TIMER && a == RescanTimer) {
        KillTimer(w, RescanTimer);
        indexed = false;
        if (IsWindowVisible(w)) {
            indexApps();
            filter();
        }
        return 0;
    }
    if (m == WM_RBUTTONUP && !settingsPage.active) {
        int y = GET_Y_LPARAM(b), i = (y - listTop()) / row + scroll;
        POINT at{GET_X_LPARAM(b), y};
        {
            RECT client;
            GetClientRect(w, &client);
            if (auto terminal = terminalRect(client); PtInRect(&terminal, at)) { // the footer terminal: open, or as administrator
                terminalMenu(terminal);
                return 0;
            }
        }
        if (y >= headerHeight() && y < listTop()) { // the tab strip
            int t = tabAt(at);
            ClientToScreen(w, &at);
            tabMenu(t, at);
            return 0;
        }
        ClientToScreen(w, &at);
        bool onRow = y >= listTop() && i - scroll < maxResults && i >= 0 && i < (int)results.size();
        if (onRow) {
            selected = i;
            InvalidateRect(w, nullptr, FALSE);
        }
        appMenu(onRow ? (size_t)i : SIZE_MAX, at);
        return 0;
    }
    if (m == StoreReady) {
        if ((UINT_PTR)b == storeGeneration) acceptStore(a != 0);
        return 0;
    }
    if (m == ScanReady) {
        acceptScan((UINT_PTR)b);
        return 0;
    }
    if (m == FilesReady) {
        std::unique_ptr<FileReply> work((FileReply*)b);
        if (work->generation != fileGeneration.load()) return 0; // typed on since
        fileState = work->answered ? work->reply.state : 0;
        // Remember the selected row while its index still means something: the new hits shift every index after the apps.
        if (selected >= 0 && selected < (int)results.size()) selectionHint = entry(results[selected]).target;
        results.clear();
        hits.clear();
        loadRecentFiles();
        for (auto& h : work->reply.hits) {
            App hit;
            auto cut = h.path.find_last_of(L'\\');
            hit.name = h.path.substr(cut == std::wstring::npos ? 0 : cut + 1);
            hit.detail = !h.detail.empty() ? h.detail : cut == std::wstring::npos ? L"" : h.path.substr(0, cut == 2 ? 3 : cut);
            hit.target = h.path;
            hit.folded = searchFold(hit.name);
            hit.file = true;
            hit.dir = h.directory;
            for (auto& r : recentFiles)
                if (r.target == h.path) {
                    hit.last = r.last; // files opened from here come first, newest first
                    hit.uses = r.uses;
                }
            hits.push_back(std::move(hit));
        }
        if (!work->content)
            std::stable_sort(hits.begin(), hits.end(), [](const App& a, const App& b) { return a.last != b.last ? a.last > b.last : false; });
        hitsQuery = (work->content ? L"\x01" : L"") + work->query;
        contentPending = false;
        if (!work->answered) ensureIndexHelper();
        filter(true);
        return 0;
    }
    switch (m) {
        case WM_WINDOWPOSCHANGED: // the caret blinks only while the launcher is on screen (it ticked 4 times a second hidden, 7.11.2026)
            if (glassOn && (((WINDOWPOS*)b)->flags & SWP_SHOWWINDOW)) SetTimer(w, CaretTimer, 265, nullptr);
            break; // DefWindowProc still sends WM_SIZE/WM_MOVE
        case WM_GETOBJECT:
            if (auto object = settingsPage.accessibilityObject(a, b)) return object;
            break;
        case WM_NCDESTROY:
            settingsPage.accessibilityDetach();
            break;
        case a11y::ActionMessage: {
            bool wasActive = settingsPage.active;
            auto accepted = settingsPage.accessibilityAction(a, b);
            if (accepted && wasActive) {
                if (!settingsPage.active) finishSettings();
                fitHeight(); animKick();
            }
            return accepted;
        }
        case WM_HOTKEY:
            if (a == 2) openSettings();
            else if (a == 3) openFlyout(L"NotNowQuick.exe", L"--quick", FlyoutQuick);
            else if (a == 4) openFlyout(L"NotNowQuick.exe", L"--center", FlyoutClock);
            else if (a == 5 || a == 7) openFlyout(L"NotNowOverview.exe", L"");
            else if (a == 15 || a == 16) {
                if (auto strip = FindWindowW(L"NotNow.Switcher", nullptr)) PostMessageW(strip, WM_APP + 2, a == 16, 0);
                else openFlyout(L"NotNowOverview.exe", a == 16 ? L"--switch --prev" : L"--switch");
            }
            else if (a == 6) openFlyout(L"NotNowClip.exe", L"--show"); // stands in the middle of the screen by design (clip.cpp centred())
            else if (a == 8) open();
            else if (a == 9 || a == 13) openFlyout(L"NotNowSnip.exe", L"");
            else if (a == 14) openTerminal(false);
            else if (a == 10) command(host, OpenFiles);
            else if (a == 11) openPeekForExplorer();
            else open();
            return 0;
        case WM_DISPLAYCHANGE: // a mode change resets the gamma ramp: the night light comes back
            applyNightLight();
            return 0;
        case preferences::CaptureMessage:
            if (settingsPage.active) settingsPage.key((UINT)a, (UINT)b);
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (settingsPage.active) {
                settingsPage.key((UINT)a);
                if (!settingsPage.active) finishSettings();
                fitHeight(); animKick();
                return 0;
            }
            if (glassOn && fieldVisible && (fieldKey((UINT)a) || launcherKey((UINT)a))) return 0;
            break;
        case WM_CHAR:
            if (settingsPage.active) { settingsPage.character((wchar_t)a); return 0; }
            if (glassOn && fieldVisible) {
                fieldChar((wchar_t)a);
                return 0;
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            if (glassOn) fieldTouched(false);
            settingsPage.accessibilitySync();
            break;
        case WM_ACTIVATE:
            if (LOWORD(a) != WA_INACTIVE) {
                if (IsWindowVisible(w) && !wantShown) { wantShown = true; animKick(); }
                if (settingsPage.active) settingsPage.resume();
            } else if (!menuOpen && !settingsPage.popupOpen) hideWindow();
            return 0;
        case WM_MOUSEMOVE: {
            RECT client;
            GetClientRect(w, &client);
            if (settingsPage.active) {
                if (settingsPage.dragging) settingsPage.drag(GET_X_LPARAM(b), client);
                else settingsPage.mouse(GET_X_LPARAM(b), GET_Y_LPARAM(b), client, false);
                return 0;
            }
            auto power = powerRect(client);
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            if (glassOn && fieldDragging) { // dragging out a selection in the search box
                field.moveTo(fieldPositionAt(p.x, p.y), true);
                fieldTouched(false);
                return 0;
            }
            if (glassOn && fieldVisible) {
                RECT fr = fieldRect();
                if (PtInRect(&fr, p)) SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
            }
            bool over = PtInRect(&power, p) != 0, gear = false, plus = false, term = false;
            {
                auto g = gearRect(client), pl = plusRect(client), t = terminalRect(client);
                gear = PtInRect(&g, p) != 0;
                plus = PtInRect(&pl, p) != 0;
                term = PtInRect(&t, p) != 0;
            }
            footerHint(client, plus ? 0 : term ? 1 : gear ? 2 : over ? 3 : -1);
            if (over != powerOver || gear != gearOver || plus != plusOver || term != terminalOver) {
                powerOver = over;
                gearOver = gear;
                plusOver = plus;
                terminalOver = term;
                SetCursor(LoadCursorW(nullptr, over || gear || plus || term ? IDC_HAND : IDC_ARROW));
                animKick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (settingsPage.active) settingsPage.pointerLeave();
            if (press.held) {
                press.up();
                animKick();
            }
            footerHint({}, -1);
            if (powerOver || gearOver || plusOver || terminalOver) {
                powerOver = gearOver = plusOver = terminalOver = false;
                animKick();
            }
            return 0;
        case WM_SIZE:
            if (edit)
                MoveWindow(edit, MulDiv(52, dpi, 96), (headerHeight() - MulDiv(30, dpi, 96)) / 2,
                           LOWORD(b) - MulDiv(52 + 124, dpi, 96), MulDiv(30, dpi, 96), TRUE);
            settingsPage.accessibilitySync();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED:
            dpi = HIWORD(a);
            row = MulDiv(ui::density::rows(56), dpi, 96);
            theme.free();
            theme.init(host.config, dpi, (int)(18 * number(host.config, L"appearance", L"textScale", 100, 85, 130) / 100.f + .5f));
            themeChanged(host.config);
            settingsPage.refresh();
            SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
            {
                auto r = (RECT*)b;
                baseX = r->left;
                baseY = r->top;
                SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (settingsPage.active) fitHeight();
            return 0;
        case WM_CTLCOLOREDIT: {
            auto dc = (HDC)a;
            SetTextColor(dc, theme.fg);
            SetBkColor(dc, theme.bg);
            return (LRESULT)theme.brush;
        }
        case IconReady:
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case FrameMsg:
            pump.ack();
            if (animRunning) animStep();
            return 0;
        case WM_TIMER:
            if (a == CaretTimer) { // blinking caret of the glass search box
                if (!glassOn || !IsWindowVisible(w)) KillTimer(w, CaretTimer); // a hidden launcher: started again when it shows
                else if (fieldVisible && !settingsPage.active) InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (a == ContentTimer) {
                KillTimer(w, ContentTimer);
                if (contentPending && !pendingContent.empty()) requestFiles(pendingContent, true);
                return 0;
            }
            if (settingsPage.timer(a)) return 0;
            if (a == AnimTimer) animStep();
            return 0;
        case WM_COMMAND:
            if (HIWORD(a) == EN_CHANGE) filter();
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_LBUTTONDOWN:
            footerTip.hideNow(); // a click opens a menu or a tab: the name card must not sit over it
            if (settingsPage.active) {
                RECT client;
                GetClientRect(w, &client);
                if (settingsPage.beginDrag(GET_X_LPARAM(b), GET_Y_LPARAM(b), client)) SetCapture(w);
                else settingsPage.holdAt(GET_X_LPARAM(b), GET_Y_LPARAM(b), client);
                return 0;
            }
            if (glassOn && fieldVisible) { // caret by click, a drag selects, a double click takes the word
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                RECT fr = fieldRect();
                if (PtInRect(&fr, p)) {
                    ULONGLONG now = GetTickCount64();
                    bool twice = fieldClickAt && now - fieldClickAt <= GetDoubleClickTime() && abs(p.x - fieldClickPoint.x) < 5 && abs(p.y - fieldClickPoint.y) < 5;
                    fieldClickAt = twice ? 0 : now;
                    fieldClickPoint = p;
                    size_t at = fieldPositionAt(p.x, p.y);
                    if (twice) field.selectWordAt(at);
                    else field.moveTo(at, GetKeyState(VK_SHIFT) < 0);
                    fieldDragging = !twice;
                    SetCapture(w);
                    fieldTouched(false);
                    return 0;
                }
            }
            { // the element under the pointer is held until the button comes up (the actions below run on release)
                POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                RECT client;
                GetClientRect(w, &client);
                int key = -1;
                if (auto atPower = powerRect(client); PtInRect(&atPower, p)) key = PressPower;
                else if (auto atPlus = plusRect(client); PtInRect(&atPlus, p)) key = tabsFull() ? -1 : PressPlus;
                else if (auto atGear = gearRect(client); PtInRect(&atGear, p)) key = PressGear;
                else if (auto atTerminal = terminalRect(client); PtInRect(&atTerminal, p)) key = PressTerminal;
                else if (int t = tabAt(p); t >= 0) key = t;
                else if (int i = (p.y - listTop()) / row + scroll; p.y >= listTop() && i - scroll < maxResults && i >= 0 && i < (int)results.size()) key = PressResult + i;
                if (key >= 0) {
                    press.down(key);
                    animKick();
                }
            }
            break;
        case WM_CAPTURECHANGED:
            settingsPage.dragging = false;
            settingsPage.picking = false;
            settingsPage.pressEnd();
            press.up();
            animKick();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (drawDirect()) {
                EndPaint(w, &ps);
                return 0;
            }
            // GDI fallback (no Direct2D): the same tabs, rows and gliding selection, drawn flat. The animation values
            // (tabX, selY, scrollPos) are advanced by animStep for both renderers.
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            auto font = SelectObject(dc, theme.font);
            auto solid = [&](RECT box, COLORREF colour) {
                auto brush = CreateSolidBrush(colour);
                FillRect(dc, &box, brush);
                DeleteObject(brush);
            };
            RECT rule{0, headerHeight(), r.right, headerHeight() + 1};
            solid(rule, ui::blend(theme.bg, theme.fg, 8));
            if (tabW > 0) {
                auto first = tabRect(0);
                solid(RECT{(LONG)tabX, first.top, (LONG)(tabX + tabW), first.bottom}, ui::blend(theme.bg, theme.accent, 18));
            }
            for (int t = 0; t < (int)tabs.size(); ++t)
                label(dc, tabRect(t), tabShownLabel(t, tabRect(t).right - tabRect(t).left), t == tab ? theme.accent : theme.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            int top = listTop(), scrolled = (int)lroundf(scrollPos * row);
            int bottom = std::min<int>(top + maxResults * row, r.bottom - footerHeight());
            IntersectClipRect(dc, 0, top, r.right, bottom);
            if (!results.empty())
                solid(RECT{8, top + (LONG)selY - scrolled, r.right - 8, top + (LONG)selY - scrolled + row}, ui::blend(theme.bg, theme.accent, 16));
            for (size_t i = 0; i < results.size(); ++i) {
                RECT line{24, top + (int)i * row - scrolled, r.right - 24, top + ((int)i + 1) * row - scrolled};
                if (line.bottom < top || line.top > bottom) continue;
                auto& app = entry(results[i]);
                RECT name{line.left, line.top + row / 8, line.right, line.top + row / 2 + 2};
                RECT kind{line.left, line.top + row / 2, line.right, line.bottom - row / 8};
                label(dc, name, app.name, (int)i == selected ? theme.accent : theme.fg);
                label(dc, kind, (app.file || app.special) ? app.detail : std::wstring(app.pinned ? tr::pick(L"Pinned · ", L"Закреплено · ") : L"") +
                                    (app.category == CatGames ? tr::get(tr::KindGame) : kindOf(app.target)),
                      theme.muted);
            }
            SelectClipRgn(dc, nullptr);
            if (results.empty()) {
                RECT line{24, top, r.right - 24, top + row};
                auto typed = queryText();
                label(dc, line,
                      tabKind() == CatAll && !typed.empty() ? tr::format(tr::get(tr::RunQuoted), typed)
                      : tabKind() != CatAll                 ? emptyTabText()
                      : scanning                      ? std::wstring(tr::get(tr::Indexing))
                                                      : std::wstring(tr::get(tr::TypeToSearch)),
                      theme.muted);
            }
            RECT footer{24, r.bottom - footerHeight(), r.right - 24, r.bottom};
            solid(RECT{0, footer.top, r.right, footer.top + 1}, ui::blend(theme.bg, theme.fg, 8));
            label(dc, footer, hintText(), theme.muted);
            SelectObject(dc, font);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (press.held) {
                press.up();
                animKick();
            }
            POINT click{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT client;
            GetClientRect(w, &client);
            if (glassOn && (fieldDragging || GetCapture() == w) && !settingsPage.active) { // end of a drag in the search box
                bool inField = fieldDragging;
                fieldDragging = false;
                if (GetCapture() == w) ReleaseCapture();
                if (inField) return 0;
            }
            if (settingsPage.active) {
                settingsPage.pressEnd();
                if (settingsPage.dragging) {
                    settingsPage.drag(click.x, client);
                    settingsPage.endDrag(); // a window pick (rules page) ends where the button is released
                    settingsPage.dragging = false;
                    ReleaseCapture();
                    animKick();
                    return 0;
                }
                settingsPage.mouse(click.x, click.y, client, true);
                if (!settingsPage.active) finishSettings();
                fitHeight(); animKick();
                return 0;
            }
            auto power = powerRect(client);
            if (PtInRect(&power, click)) {
                powerMenu(power);
                return 0;
            }
            if (auto plus = plusRect(client); PtInRect(&plus, click)) {
                plusPressed();
                return 0;
            }
            if (auto gear = gearRect(client); PtInRect(&gear, click)) {
                settingsMenu(gear);
                return 0;
            }
            if (auto terminal = terminalRect(client); PtInRect(&terminal, click)) {
                openTerminal(false);
                return 0;
            }
            if (int t = tabAt(click); t >= 0) {
                auto now = GetTickCount64();
                bool twice = t == tabClickIndex && now - tabClickAt <= GetDoubleClickTime();
                tabClickIndex = t;
                tabClickAt = now;
                if (renameTab >= 0 && t == renameTab) return 0;
                if (renameTab >= 0) cancelRename();
                tab = t;
                if (twice && t > 0) beginRename(t); // double click: rename in place
                else filter();
                return 0;
            }
            int i = (GET_Y_LPARAM(b) - listTop()) / row + scroll;
            if (GET_Y_LPARAM(b) >= listTop() && i - scroll < maxResults && i >= 0 && i < (int)results.size()) {
                selected = i;
                execute();
            }
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (settingsPage.active) { settingsPage.wheel(GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1); return 0; }
            if (!results.empty()) {
                selected = std::clamp(selected + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1), 0, (int)results.size() - 1);
                ensureVisible();
                animKick();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_CLOSE: hideWindow(); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// The launcher window and everything bound to it. Glass or not is a property of the window itself (a composition window
// cannot become a layered one), so a change of [appearance] glass tears this down and builds it again (rebuildWindow).
