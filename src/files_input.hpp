#pragma once
// Part of files.cpp: window chrome, theme tracking, and main window procedure proc
// DWM can bring the system caption back after an activation, a restore or a monitor change; say it again each time.
static void frameless(HWND target) {
    int noFrame = 1; // DWMNCRP_DISABLED
    DwmSetWindowAttribute(target, 2 /* DWMWA_NCRENDERING_POLICY */, &noFrame, sizeof(noFrame));
}
// Light or dark system parts (scrollbars, the inline editors, the window frame) follow the palette's background.
static void applyChrome() {
    bool light = skin::isLight(style.bg);
    BOOL dark = !light;
    DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    // One fixed hairline colour: the default border flips between the accent (active) and grey (inactive) every time a
    // menu takes the focus, which showed as a flash around the whole window.
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    for (auto edit : {address, search, ListView_GetEditControl(list)})
        if (edit) SetWindowTheme(edit, light ? L"CFD" : L"DarkMode_CFD", nullptr);
    SetWindowTheme(list, light ? L"Explorer" : L"DarkMode_Explorer", nullptr);
    ListView_SetBkColor(list, style.bg);
    ListView_SetTextColor(list, style.fg);
    auto brush = CreateSolidBrush(style.bg); // never a flash of the old colour behind unpainted areas
    if (auto old = (HBRUSH)SetClassLongPtrW(window, GCLP_HBRBACKGROUND, (LONG_PTR)brush)) DeleteObject(old);
}
// Files outlives a theme change in Settings (the shell's modules get EV_CONFIG, Files is a separate process): it
// watches the INI folder, the wallpaper colour cache and the system light/dark switch, and re-reads its colours when
// any of them really changed (the INI folder also holds the log, so a change alone is not enough).
static std::wstring themeSignature() {
    auto stamp = [](const std::wstring& path) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return std::wstring(L"-");
        return std::to_wstring(((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime);
    };
    HIGHCONTRASTW contrast{sizeof(contrast)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    return stamp(configPath) + L"|" + stamp(skin::cachePath()) + L"|" + (skin::appsUseLight() ? L"L" : L"D") +
           ((contrast.dwFlags & HCF_HIGHCONTRASTON) ? L"H" : L"");
}
static std::wstring appliedTheme;
static fileswatch::Watcher configWatch, seedWatch;
static void reloadTheme() {
    auto signature = themeSignature();
    if (signature == appliedTheme) return;
    appliedTheme = signature;
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, configPath.c_str()); // drop the INI cache
    tooltip.leave();
    theme.free();
    theme.init(configPath.c_str(), dpi);
    style.init(configPath.c_str(), dpi); style.text = ui::font::Percent / 100.f; // Files draws with literal sizes: textScale applies here
    for (auto child : {address, search, list}) SendMessageW(child, WM_SETFONT, (WPARAM)theme.font, TRUE);
    applyChrome();
    render::release(previewText);
    setView(gridView); // the grid's image list and the font of the list
    SetPropW(window, L"NotNow.Files.ThemeBackground", (HANDLE)(UINT_PTR)(style.bg + 1));
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}
static void watchTheme() {
    auto folder = configPath.substr(0, configPath.find_last_of(L"\\/"));
    auto cache = skin::cachePath();
    configWatch.watch(folder, window, ThemeChanged, ThemeGone);
    seedWatch.watch(cache.substr(0, cache.find_last_of(L"\\/")), window, ThemeChanged, ThemeGone);
    appliedTheme = themeSignature();
}
static LRESULT CALLBACK proc(HWND control, UINT message, WPARAM first, LPARAM second) {
    switch (message) {
        case PreviewReady: {
            auto result = previewWorker.take();
            if (result.kind != filepreview::Kind::None) {
                preview = std::move(result);
                render::release(previewBitmap);
                render::release(previewText);
                previewScroll = 0;
                SetPropW(control, L"NotNow.Files.Preview", (HANDLE)(UINT_PTR)preview.kind);
                InvalidateRect(control, nullptr, FALSE);
            }
            return 0;
        }
        case DropReady: {
            std::unique_ptr<DropJob> job((DropJob*)second);
            if (job->folder == files::dnd::BinTarget) { // dropped on the bin: the same move to the bin as the Del key
                auto from = files::doubleNull(job->paths);
                SHFILEOPSTRUCTW op{};
                op.hwnd = control;
                op.wFunc = FO_DELETE;
                op.pFrom = from.data();
                op.fFlags = FOF_ALLOWUNDO;
                int code = SHFileOperationW(&op);
                if (code && !op.fAnyOperationsAborted) error(tr::get(tr::FilesDeleteError), code);
            } else {
                auto result = files::transfer(control, job->paths, job->folder, job->move);
                if (result.code && !result.cancelled) error(tr::get(tr::FilesPasteError), result.code);
            }
            refresh(false);
            return 0;
        }
        case ListReady: {
            std::unique_ptr<files::ListJob> job((files::ListJob*)second);
            if (job) applyList(*job);
            return 0;
        }
        case DirChanged: { // debounce: 250 ms after the last change, but at least once a second while changes keep coming
            if (first != watcher.current()) return 0;
            auto now = GetTickCount64();
            if (!changeFirst) changeFirst = now;
            SetTimer(control, RefreshTimer, now - changeFirst >= 1000 ? 1 : 250, nullptr);
            return 0;
        }
        case DirGone: {
            std::unique_ptr<std::wstring> survivor((std::wstring*)second);
            if (first != watcher.current()) return 0;
            watcher.stop();
            KillTimer(control, RefreshTimer);
            if (survivor && !survivor->empty() && !GetPropW(control, L"NotNow.Files.Loading")) {
                navigate(*survivor, Visit::Stay, {}, false);
                banner = tr::pick(L"The folder was removed or renamed", L"Папка была удалена или переименована");
                bannerPaths.clear();
            }
            return 0;
        }
        case ThemeChanged: SetTimer(control, ThemeTimer, 300, nullptr); return 0;
        case BinChanged: { // something went into or out of the bin (any program): count again, re-read it when shown
            PIDLIST_ABSOLUTE* items = nullptr;
            LONG event = 0;
            if (auto lock = SHChangeNotification_Lock((HANDLE)first, (DWORD)second, &items, &event)) SHChangeNotification_Unlock(lock);
            SetTimer(control, BinTimer, 400, nullptr);
            return 0;
        }
        case BinCount: {
            std::unique_ptr<ULONGLONG[]> result((ULONGLONG*)second);
            if (result) {
                binItems = result[0];
                binBytes = result[1];
                binKnown = true;
                SetPropW(control, L"NotNow.Files.BinItems", (HANDLE)(UINT_PTR)(binItems + 1));
                InvalidateRect(control, nullptr, FALSE);
            }
            return 0;
        }
        case ThemeGone: delete (std::wstring*)second; return 0;
        case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
            // The light/dark switch, high contrast or a new wallpaper (the shell rewrites the colour cache ~1 s later).
            SetTimer(control, ThemeTimer, 1500, nullptr);
            break;
        case WM_NCCALCSIZE: if (first) return 0; break;
        // The window draws its own title row: stop DWM from painting the system caption on top of it on activation.
        case WM_NCACTIVATE: return DefWindowProcW(control, message, first, -1);
        case WM_NCPAINT: return 0;
        case WM_NCHITTEST: {
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            ScreenToClient(control, &point);
            RECT client{}; GetClientRect(control, &client);
            if (!IsZoomed(control)) {
                bool left = point.x < px(6), right = point.x >= client.right - px(6);
                bool top = point.y < px(6), bottom = point.y >= client.bottom - px(6);
                if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
            }
            if (point.y < px(44) && !hitCommand(point)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_GETMINMAXINFO: {
            auto limits = (MINMAXINFO*)second;
            limits->ptMinTrackSize = {px(860), px(520)};
            MONITORINFO monitor{sizeof(monitor)};
            if (GetMonitorInfoW(MonitorFromWindow(control, MONITOR_DEFAULTTONEAREST), &monitor)) {
                limits->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left, monitor.rcWork.top - monitor.rcMonitor.top};
                limits->ptMaxSize = {monitor.rcWork.right - monitor.rcWork.left, monitor.rcWork.bottom - monitor.rcWork.top};
            }
            return 0;
        }
        case WM_SIZE: frameless(control); arrange(); return 0;
        case WM_DPICHANGED: {
            tooltip.leave();
            render::release(previewText);
            dpi = HIWORD(first);
            theme.free(); theme.init(configPath.c_str(), dpi);
            style.init(configPath.c_str(), dpi); style.text = ui::font::Percent / 100.f; // Files draws with literal sizes: textScale applies here
            for (auto child : {address, search, list}) SendMessageW(child, WM_SETFONT, (WPARAM)theme.font, TRUE);
            auto bounds = (RECT*)second;
            SetWindowPos(control, nullptr, bounds->left, bounds->top, bounds->right - bounds->left, bounds->bottom - bounds->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            arrange();
            setView(gridView);
            SetPropW(control, L"NotNow.Files.Dpi", (HANDLE)(UINT_PTR)dpi);
            return 0;
        }
        case WM_MEASUREITEM: ((MEASUREITEMSTRUCT*)second)->itemHeight = px(ui::density::rows(38)); return TRUE;
        case WM_DRAWITEM: return TRUE;
        case WM_COMMAND:
            if ((HWND)second == search && HIWORD(first) == EN_CHANGE) {
                tabs[activeTab].query = title(search);
                ShowWindow(search, GetFocus() == search || !tabs[activeTab].query.empty() ? SW_SHOW : SW_HIDE);
                populate();
                return 0;
            }
            if ((HWND)second == search && (HIWORD(first) == EN_KILLFOCUS || HIWORD(first) == EN_SETFOCUS)) {
                if (HIWORD(first) == EN_KILLFOCUS && title(search).empty()) ShowWindow(search, SW_HIDE);
                InvalidateRect(control, nullptr, FALSE);
                return 0;
            }
            if ((HWND)second == address) {
                if (HIWORD(first) == EN_KILLFOCUS) {
                    addressEditing = false; ShowWindow(address, SW_HIDE);
                    InvalidateRect(control, nullptr, FALSE);
                }
                return 0;
            }
            action(LOWORD(first));
            return 0;
        case WM_NOTIFY: {
            auto info = (NMHDR*)second;
            if (info->hwndFrom != list) break;
            if (info->code == LVN_ITEMCHANGED) { updateDetails(); return 0; }
            if (info->code == NM_DBLCLK) { openSelected(); return 0; }
            if (info->code == LVN_BEGINDRAG) { // the selection leaves for Explorer, a browser, a mail client...
                auto paths = selected();
                if (!inBin() && !paths.empty() && files::dnd::drag(paths)) refresh(false);
                return 0;
            }
            if (info->code == LVN_BEGINLABELEDITW) {
                auto edit = ListView_GetEditControl(list);
                SetWindowTheme(edit, skin::isLight(style.bg) ? L"CFD" : L"DarkMode_CFD", nullptr);
                SendMessageW(edit, WM_SETFONT, (WPARAM)theme.font, TRUE);
                return FALSE;
            }
            if (info->code == LVN_ENDLABELEDITW) {
                auto change = (NMLVDISPINFOW*)second;
                if (!change->item.pszText || change->item.iItem < 0 || change->item.iItem >= (int)entries.size()) return FALSE;
                DWORD code = 0;
                if (!files::validLeaf(change->item.pszText)) { error(tr::get(tr::FilesInvalidName), ERROR_INVALID_NAME); return FALSE; }
                if (!files::rename(directory, entries[change->item.iItem].name, change->item.pszText, code)) {
                    error(tr::get(tr::FilesRenameError), code); return FALSE;
                }
                renamedTo = change->item.pszText;
                PostMessageW(control, WM_COMMAND, Refresh, 0);
                return TRUE;
            }
            if (info->code == LVN_KEYDOWN) {
                auto key = (NMLVKEYDOWN*)second;
                if (key->wVKey == VK_RETURN) openSelected();
                if (key->wVKey == VK_DELETE) { // Shift+Del and Del in the bin: delete for good (asks in a modal card)
                    if (inBin() || (GetKeyState(VK_SHIFT) & 0x8000)) deleteForever();
                    else removeSelected();
                }
                {
                    // The preview key of `[keys] peek` (Space by default); with the preview off, Space still toggles the pane.
                    UINT mods = 0, vk = VK_SPACE;
                    if (!parseHotkey(ini(configPath.c_str(), L"keys", L"peek", L"Space"), mods, vk)) mods = 0, vk = VK_SPACE;
                    mods &= ~(UINT)MOD_NOREPEAT;
                    UINT held = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) | (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) |
                                ((GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) ? MOD_WIN : 0);
                    bool enabled = GetPrivateProfileIntW(L"peek", L"enabled", 1, configPath.c_str()) != 0;
                    if (enabled && key->wVKey == vk && held == mods) openPeek();
                    else if (!enabled && key->wVKey == VK_SPACE) action(ToggleDetails);
                }
                if (key->wVKey == VK_BACK) action(Up);
                return 0;
            }
            break;
        }
        case WM_CONTEXTMENU: {
            if ((HWND)first != list) break;
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            if (point.x == -1 && point.y == -1) {
                RECT row{};
                int selectedIndex = ListView_GetNextItem(list, -1, LVNI_SELECTED);
                if (selectedIndex >= 0) ListView_GetItemRect(list, selectedIndex, &row, LVIR_BOUNDS);
                point = {px(20), row.bottom};
                ClientToScreen(list, &point);
            }
            showMenu(point);
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            int command = hitCommand(point);
            if (command != hoverCommand) { hoverCommand = command; wake(); }
            tr::Id caption = tr::Count;
            switch (command) {
                case Back: caption = tr::FilesBack; break;
                case Forward: caption = tr::FilesForward; break;
                case Up: caption = tr::FilesUp; break;
                case Copy: caption = tr::FilesCopy; break;
                case Cut: caption = tr::FilesCut; break;
                case Paste: caption = tr::FilesPaste; break;
                case Sort: caption = tr::FilesSort; break;
                case ToggleDetails: caption = tr::FilesPreview; break;
                case ToggleGrid: caption = gridView ? tr::FilesListView : tr::FilesGridView; break;
                case NewTab: caption = tr::FilesNewTab; break;
            }
            if (caption != tr::Count) {
                for (const auto& hit : hits) if (hit.command == command) {
                    RECT anchor = hit.box;
                    MapWindowPoints(control, nullptr, (POINT*)&anchor, 2);
                    tooltip.hover(device, style, tr::get(caption), anchor, ui::TipSide::Below);
                    break;
                }
            } else tooltip.leave();
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, control, 0}; TrackMouseEvent(&tracking);
            return 0;
        }
        case WM_MOUSELEAVE: tooltip.leave(); hoverCommand = 0; wake(); return 0;
        case WM_LBUTTONDOWN: {
            tooltip.leave();
            pressedCommand = hitCommand({GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            if (pressedCommand) {
                SetCapture(control);
                commandPress.down(pressedCommand);
                wake();
            }
            InvalidateRect(control, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            int command = hitCommand({GET_X_LPARAM(second), GET_Y_LPARAM(second)});
            int pressed = pressedCommand;
            pressedCommand = 0;
            commandPress.up();
            wake();
            if (GetCapture() == control) ReleaseCapture();
            if (command && command == pressed) action(command);
            InvalidateRect(control, nullptr, FALSE);
            return 0;
        }
        case WM_XBUTTONUP: // the back and forward buttons of the mouse
            if (GET_XBUTTON_WPARAM(first) == XBUTTON1) action(Back);
            else if (GET_XBUTTON_WPARAM(first) == XBUTTON2) action(Forward);
            return TRUE;
        case WM_APPCOMMAND: // the same buttons when the control under the pointer turned them into a command (and multimedia keys)
            if (GET_APPCOMMAND_LPARAM(second) == APPCOMMAND_BROWSER_BACKWARD) {
                action(Back);
                return TRUE;
            }
            if (GET_APPCOMMAND_LPARAM(second) == APPCOMMAND_BROWSER_FORWARD) {
                action(Forward);
                return TRUE;
            }
            break;
        case WM_CAPTURECHANGED: pressedCommand = 0; commandPress.up(); wake(); InvalidateRect(control, nullptr, FALSE); return 0;
        case WM_COPYDATA: { // the quick preview moved to another file: select it here (NotNowPeek.exe, `--owner`)
            auto data = (COPYDATASTRUCT*)second;
            if (data && data->dwData == 0x4B454550 && data->lpData && data->cbData >= sizeof(wchar_t)) {
                std::wstring path((const wchar_t*)data->lpData, data->cbData / sizeof(wchar_t));
                while (!path.empty() && path.back() == L'\0') path.pop_back();
                auto cut = path.find_last_of(L"\\/");
                if (cut != std::wstring::npos && !_wcsicmp(path.substr(0, cut).c_str(), directory.c_str())) {
                    auto name = path.substr(cut + 1);
                    for (size_t i = 0; i < entries.size(); ++i)
                        if (!_wcsicmp(entries[i].name.c_str(), name.c_str())) {
                            ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
                            ListView_SetItemState(list, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                            ListView_EnsureVisible(list, (int)i, FALSE);
                            break;
                        }
                }
            }
            return TRUE;
        }
        case WM_MOUSEWHEEL: {
            POINT point{GET_X_LPARAM(second), GET_Y_LPARAM(second)};
            ScreenToClient(control, &point);
            if (PtInRect(&sidebarView, point)) {
                int limit = std::max(0, sidebarContentEnd - (int)sidebarView.bottom);
                int moved = std::clamp(sidebarScroll - GET_WHEEL_DELTA_WPARAM(first) * px(60) / 120, 0, limit);
                if (moved != sidebarScroll) {
                    sidebarScroll = moved;
                    InvalidateRect(control, nullptr, FALSE);
                }
                return 0;
            }
            if (PtInRect(&previewBounds, point) && preview.kind == filepreview::Kind::Text) {
                previewScroll = std::clamp(previewScroll - GET_WHEEL_DELTA_WPARAM(first) * px(48) / 120.f, 0.f, previewScrollLimit);
                InvalidateRect(control, &previewBounds, FALSE);
            }
            return 0;
        }
        case WM_TIMER: {
            if (first == LoadingTimer) { // the listing takes a while: say so (the old folder stays on screen meanwhile)
                KillTimer(control, LoadingTimer);
                loadingShown = true;
                InvalidateRect(control, nullptr, FALSE);
                return 0;
            }
            if (first == BinTimer) {
                KillTimer(control, BinTimer);
                countBin();
                if (inBin()) { // the same debounce and wait-for-the-user rules as a watched folder
                    if (!changeFirst) changeFirst = GetTickCount64();
                    SetTimer(control, RefreshTimer, 1, nullptr);
                }
                return 0;
            }
            if (first == ThemeTimer) {
                KillTimer(control, ThemeTimer);
                reloadTheme();
                return 0;
            }
            if (first == RefreshTimer) {
                KillTimer(control, RefreshTimer);
                // Do not pull the list from under the user: an open name editor, a rubber-band selection, an open
                // menu or the delete question wait; a navigation in flight brings fresh contents anyway.
                if (GetPropW(control, L"NotNow.Files.Loading")) { changeFirst = 0; return 0; }
                if (ListView_GetEditControl(list) || GetCapture() == list || menuOpen || !bannerPaths.empty()) {
                    SetTimer(control, RefreshTimer, 250, nullptr);
                    return 0;
                }
                changeFirst = 0;
                refresh(false);
                return 0;
            }
            frames.ack();
            double now = vsync::nowMs();
            float elapsed = (float)std::min(.05, (now - lastFrame) / 1000.0);
            lastFrame = now;
            bool moving = commandPress.step(elapsed, ui::reducedMotion());
            if (hoverCommand) hoverAmounts.try_emplace(hoverCommand, 0);
            if (hoveredRow >= 0) hoverAmounts.try_emplace(900 + hoveredRow, 0);
            if (scrollHot) hoverAmounts.try_emplace(ScrollHot, 0);
            for (auto iterator = hoverAmounts.begin(); iterator != hoverAmounts.end();) {
                bool on = iterator->first == hoverCommand || iterator->first == 900 + hoveredRow ||
                          (iterator->first == ScrollHot && scrollHot);
                moving |= ui::approach(iterator->second, on ? 1.f : 0.f, elapsed, ui::time::Hover);
                if (!on && !iterator->second) iterator = hoverAmounts.erase(iterator);
                else ++iterator;
            }
            InvalidateRect(control, nullptr, FALSE);
            InvalidateRect(list, nullptr, FALSE);
            if (!moving) frames.enable(false);
            return 0;
        }
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)first, style.fg);
            SetBkColor((HDC)first, style.field);
            SetDCBrushColor((HDC)first, style.field);
            return (LRESULT)GetStockObject(DC_BRUSH);
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case WM_ACTIVATE: frameless(control); if (LOWORD(first) == WA_INACTIVE) tooltip.leave(); break;
        case WM_SHOWWINDOW: case WM_DISPLAYCHANGE: case WM_DWMCOMPOSITIONCHANGED: frameless(control); break;
        case WM_DESTROY:
            RevokeDragDrop(list);
            RevokeDragDrop(control);
            ++files::listGeneration; // running listings stop early
            watcher.stop(500);
            configWatch.stop(500);
            seedWatch.stop(500);
            if (binNotify) SHChangeNotifyDeregister(binNotify);
            binNotify = 0;
            previewWorker.stop(); tooltip.destroy(); frames.stop(); return 0;
        case WM_NCDESTROY: { // results posted just before the window went away would never be delivered: free them
            // PeekMessage hands out a pending WM_QUIT whatever the filter, so the quit is posted only after this.
            MSG stale{};
            while (PeekMessageW(&stale, control, ListReady, ListReady, PM_REMOVE)) delete (files::ListJob*)stale.lParam;
            while (PeekMessageW(&stale, control, DirGone, DirGone, PM_REMOVE)) delete (std::wstring*)stale.lParam;
            while (PeekMessageW(&stale, control, DropReady, DropReady, PM_REMOVE)) delete (DropJob*)stale.lParam;
            while (PeekMessageW(&stale, control, ThemeGone, ThemeGone, PM_REMOVE)) delete (std::wstring*)stale.lParam;
            while (PeekMessageW(&stale, control, BinCount, BinCount, PM_REMOVE)) delete[] (ULONGLONG*)stale.lParam;
            PostQuitMessage(0);
            break;
        }
    }
    return DefWindowProcW(control, message, first, second);
}
