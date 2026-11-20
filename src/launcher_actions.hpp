#pragma once
// Part of launcher.cpp: result execution, launcher opening, settings page and item text drawing
// "Copied": a copied result closes the window only after a moment, so the footer can say what happened.
static constexpr UINT_PTR CopiedTimer = 10;
static bool copiedFlash = false;
// `administrator`: Ctrl+Shift+Enter and the menu item run a program with the elevation prompt, as in the Start menu.
static void execute(bool administrator = false) {
    if (!results.empty() && selected >= (int)results.size()) selected = 0;
    if (!results.empty() && entry(results[selected]).special) {
        auto row = entry(results[selected]); // a copy
        if (row.special == 3) return; // a status row
        if (row.special == 1 || row.special == 6) {
            copyText(row.target);
            copiedFlash = true;
            SetTimer(window, CopiedTimer, 700, nullptr);
            InvalidateRect(window, nullptr, FALSE);
            return;
        }
        else if (row.special == 4) saveNote(row.target);
        else if (row.special == 5) {
            auto path = notesPath();
            if (!path.empty() && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) saveNote(L"");
            if (!path.empty()) run(window, path);
        }
        else run(window, row.target);
        hideWindow();
        return;
    }
    if (!results.empty() && entry(results[selected]).file) {
        auto hit = entry(results[selected]); // a copy: filter() may replace the hits
        bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
        loadRecentFiles();
        if (GetPrivateProfileIntW(L"launcher", L"history", 1, host.config)) {
            history::record(recentFiles, hit.target);
            history::save(recentFilesPath(), recentFiles);
        }
        if (alt) copyText(hit.target);
        else if (ctrl) revealFile(hit.target);
        else
            run(window, hit.target); // worker thread; a failure comes back as EV_LAUNCH_FAILED
        hideWindow();
        return;
    }
    if (!results.empty()) {
        auto target = apps[results[selected]].target;
        if (target == L"action:snip") { hideNow(); openFlyout(L"NotNowSnip.exe", L""); return; } // the launcher must not be in the shot
        if (target == L"action:record") { hideNow(); openFlyout(L"NotNowSnip.exe", L"--record"); return; }
        if (target == L"action:phone") { hideNow(); openFlyout(L"NotNowQuick.exe", L"--quick --phone", FlyoutQuick); return; }
        if (target == L"action:group-windows") {
            if(menuOpen)return;
            menuOpen=true;animKick();
            fallbackGroups.manage(device,host,window);
            menuOpen=false;hideWindow();return;
        }
        bool launched = false;
        if (target.rfind(L"action:", 0) == 0) {
            int action = target == L"action:ribbon-previous" ? FocusPrevious
                         : target == L"action:ribbon-next" ? FocusNext
                         : target == L"action:save-layout" ? SaveTilingLayout
                         : target == L"action:restore-layout" ? RestoreTilingLayout
                         : target == L"action:files"      ? OpenFiles
                         : target == L"action:sound"    ? OpenSound
                         : target == L"action:network"  ? OpenNetwork
                         : target == L"action:power"    ? OpenPower
                         : target == L"action:settings" ? ShowSettings
                                                        : 0;
            if (action) launched = PostMessageW(host.window, EV_COMMAND, action, 0) != 0;
        } else if (target.rfind(L"store:", 0) == 0) {
            auto activation = L"--activate \"" + target.substr(6) + L"\" --language " + tr::code();
            launched = run(window, L"NotNowApps.exe", activation.c_str());
        } else
            launched = run(window, target, nullptr, administrator ? L"runas" : L"open");
        if (launched && GetPrivateProfileIntW(L"launcher", L"history", 1, host.config)) {
            history::record(recent, target);
            history::save(std::wstring(host.config) + L".history.ini", recent);
            for (auto& app : apps)
                if (app.target == target)
                    for (auto& entry : recent)
                        if (entry.target == target) {
                            app.uses = entry.uses;
                            app.last = entry.last;
                            break;
                        }
        }
    } else {
        // Nothing matched: the typed text is run as a command, but only on the "All" tab, where the window says so, and
        // not while an answer of the file index is still on its way (it may be exactly the file that was meant).
        auto s = queryText();
        if (!s.empty() && tabKind() == CatAll && !filesStale && !contentPending) {
            // Explicit input may be a URL, executable, or quoted command with arguments.
            std::wstring whole = s;
            while (!whole.empty() && iswspace(whole.back())) whole.pop_back();
            // An unquoted path with spaces (drive, folder with a space in it) is one file, not a program and its arguments.
            if (whole.size() > 3 && whole[1] == L':' && whole[2] == L'\\' && whole[0] != L'"' && whole.find(L' ') != std::wstring::npos) {
                wchar_t root[4] = {whole[0], L':', L'\\', 0};
                if (GetDriveTypeW(root) != DRIVE_REMOTE && GetFileAttributesW(whole.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    run(window, whole);
                    hideWindow();
                    return;
                }
            }
            int argc = 0;
            auto argv = CommandLineToArgvW(s.c_str(), &argc);
            if (argv && argc) {
                auto file = std::wstring(argv[0]);
                std::wstring args;
                for (int i = 1; i < argc; ++i) {
                    if (i > 1) args += L" ";
                    args += quoteArgument(argv[i]);
                }
                run(window, file, args.empty() ? nullptr : args.c_str()); // worker thread; a failure comes back as EV_LAUNCH_FAILED
            }
            if (argv) LocalFree(argv);
        } else if (!s.empty())
            return; // the window stays: nothing was run
    }
    hideWindow();
}
static void open(bool force = false) {
    if (IsWindowVisible(window) && wantShown && !force) {
        hideWindow();
        return;
    }
    if (GetTickCount64() - builtAt > (ULONGLONG)number(host.config, L"launcher", L"refreshSeconds", 60, 5, 3600) * 1000)
        indexed = false;
    if (indexed && (memoryActionsIncluded != tilememory::enabled(host.config) || ribbonActionsIncluded != ribbonActionsEnabled() ||
        groupActionsIncluded != (ini(host.config,L"windows",L"layout")==L"groups" && GetPrivateProfileIntW(L"modules",L"windows",1,host.config)))) compose();
    indexApps();
    ensureIndexHelper(false); // the elevation prompt of the MFT index belongs to the start of the shell, not to the hotkey
    // The screen of the window being worked in (the keyboard way: the mouse may rest on the other screen); the desktop, the
    // taskbar and an empty desktop have no say, then the cursor decides.
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (HWND active = GetForegroundWindow(); active && active != window && IsWindowVisible(active) && !IsIconic(active)) {
        wchar_t name[40]{};
        GetClassNameW(active, name, 40);
        if (_wcsicmp(name, L"Progman") && _wcsicmp(name, L"WorkerW") && _wcsicmp(name, L"Shell_TrayWnd") && _wcsicmp(name, L"Shell_SecondaryTrayWnd"))
            monitor = MonitorFromWindow(active, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    copiedFlash = false;
    KillTimer(window, CopiedTimer);
    renameTab = -1;
    loadTabs();
    tab = 0;
    int width = MulDiv((int)(number(host.config, L"launcher", L"width", 560, 420, 900) * std::max(1.f, ui::font::Percent / 100.f)), dpi, 96), height = listTop() + maxResults * row + MulDiv(8, dpi, 96) + footerHeight();
    width = std::min<int>(width, mi.rcWork.right - mi.rcWork.left - 24);
    height = std::min<int>(height, mi.rcWork.bottom - mi.rcWork.top - 24);
    baseX = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    baseY = mi.rcWork.top + std::max<int>(12, (mi.rcWork.bottom - mi.rcWork.top - height) / 3);
    if (!IsWindowVisible(window)) shown = 0;
    wantShown = true;
    applyWindowAnim();
    SetWindowPos(window, HWND_TOPMOST, baseX, baseY, width, height, SWP_SHOWWINDOW);
    applyWindowAnim();
    setQuery(L"");
    filter();
    animSnap();
    animKick();
    SetForegroundWindow(window);
    focusQuery();
}
// NotNow Shell's settings are a window of their own (settings_window.hpp); `group` opens one section (-1: the first).
static void openSettings(int group) {
    hideNow(); // a launcher that is open when the gear or the hotkey is used steps aside
    settingswin::open(group);
}
// Footer: the keys that matter for the selected row.
static std::wstring hintText() {
    if (copiedFlash) return tr::pick(L"Copied to the clipboard", L"Скопировано в буфер обмена");
    if (renameTab >= 0) return tr::pick(L"Type a name · Enter save · Esc cancel", L"Введите имя · Enter сохранить · Esc отмена");
    if (plusOver) return tabsFull() ? tr::pick(L"No room for more tabs", L"Для новых вкладок нет места") : tr::pick(L"New tab · Ctrl+T", L"Новая вкладка · Ctrl+T");
    if (terminalOver) return tr::pick(L"Terminal · Ctrl+Shift+T · right click: as administrator", L"Терминал · Ctrl+Shift+T · правый клик: от администратора");
    if (gearOver) return tr::pick(L"Settings · Ctrl+,", L"Настройки · Ctrl+,");
    if (powerOver) return tr::pick(L"Lock, sleep, restart, shut down · Ctrl+P", L"Блокировка, сон, перезагрузка, выключение · Ctrl+P");
    if (!results.empty() && selected >= 0 && selected < (int)results.size()) {
        auto& row = entry(results[selected]);
        if (row.file)
            return tr::pick(L"Enter open · Ctrl+Enter folder · Alt+Enter path · Esc close",
                            L"Enter открыть · Ctrl+Enter папка · Alt+Enter путь · Esc закрыть");
        if (row.special == 1 || row.special == 6) return tr::pick(L"Enter copies the result · Esc close", L"Enter копирует результат · Esc закрыть");
        if (row.special == 4) return tr::pick(L"Enter saves the note · Esc close", L"Enter сохраняет заметку · Esc закрыть");
        if (row.special == 5) return tr::pick(L"Enter opens the notes file · Esc close", L"Enter открывает файл заметок · Esc закрыть");
        if (row.file && !row.detail.empty() && !row.dir && hitsQuery.size() && hitsQuery[0] == L'\x01')
            return tr::pick(L"Enter open · Ctrl+Enter folder · Alt+Enter path · Esc close", L"Enter открыть · Ctrl+Enter папка · Alt+Enter путь · Esc закрыть");
    }
    if (queryEmpty())
        return tr::pick(L"? web search · c text in files · Tab category · Esc close", L"? — в сети · латинская c — в файлах · Tab — вкладка · Esc — закрыть");
    return tr::get(tr::Hints);
}
static const wchar_t* kindOf(const std::wstring& target) {
    if (target.rfind(L"action:setting:", 0) == 0) return tr::pick(L"NotNow setting", L"Настройка NotNow");
    if (target.rfind(L"action:", 0) == 0) return tr::get(tr::KindAction);
    if (target.rfind(L"ms-settings:", 0) == 0) return tr::get(tr::KindWinSettings);
    if (target.rfind(L"store:", 0) == 0) return tr::get(tr::KindStore);
    auto dot = target.find_last_of(L'.');
    if (dot != std::wstring::npos && _wcsicmp(target.c_str() + dot, L".url") == 0) return tr::get(tr::KindLink);
    return tr::get(tr::KindApp);
}
static void drawName(ID2D1RenderTarget* rt, const std::wstring& name, const std::wstring& folded, const std::wstring& query,
                     const RECT& box, float size, D2D1_COLOR_F base, D2D1_COLOR_F highlight) {
    IDWriteTextFormat* format = nullptr;
    if (FAILED(device.write->CreateTextFormat(fontFace.c_str(), nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)))
        return;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    IDWriteTextLayout* layout = nullptr;
    device.write->CreateTextLayout(name.c_str(), (UINT32)name.size(), format, (float)(box.right - box.left),
                                   (float)(box.bottom - box.top), &layout);
    ID2D1SolidColorBrush *baseBrush = nullptr, *accentBrush = nullptr;
    rt->CreateSolidColorBrush(base, &baseBrush);
    rt->CreateSolidColorBrush(highlight, &accentBrush);
    if (layout && baseBrush && accentBrush) {
        // Folding keeps lengths for ordinary text; skip highlighting when it does not.
        if (folded.size() == name.size())
            for (auto position : matchPositions(folded, query)) {
                DWRITE_TEXT_RANGE range{(UINT32)position, 1};
                layout->SetDrawingEffect(accentBrush, range);
                layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, range);
            }
        rt->DrawTextLayout(D2D1::Point2F((float)box.left, (float)box.top), layout, baseBrush,
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    render::release(accentBrush);
    render::release(baseBrush);
    render::release(layout);
    render::release(format);
}
// Secondary text ink (glass used to make it a little stronger).
static float soft(float alpha) { return alpha; }
static void endTarget() { target.end(); }
