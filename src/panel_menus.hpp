#pragma once
// Part of panel.cpp: menus: panel, edit, more, task, pin, why-here
// Placement for a menu opened by a click on `w`: beside the panel bar when `w` is a panel, at the pointer otherwise.
static ui::MenuPlacement menuPlacement(HWND w) {
    ui::MenuPlacement where;
    GetCursorPos(&where.at);
    for (auto p : panels)
        if (p->w == w) {
            RECT window{};
            GetWindowRect(w, &window);
            if (p->layout.bar.right == 0) p->layout = layoutFor(p);
            where.avoid = {window.left + p->layout.bar.left, window.top + p->layout.bar.top, window.left + p->layout.bar.right,
                           window.top + p->layout.bar.bottom};
            where.hasAvoid = true;
        }
    return where;
}
static ui::Style menuStyle(HWND w) {
    ui::Style style;
    style.init(host.config, (int)GetDpiForWindow(w));
    return style;
}
// Safe mode: a click on the amber label offers the way out (a restart, so a stray click does nothing by itself).
static void safeMenu(HWND w) {
    ui::MenuItem leave;
    leave.id = RestartNormal;
    leave.label = tr::pick(L"Exit safe mode (restart)", L"Выйти из безопасного режима (перезапуск)");
    leave.description = tr::pick(L"Safe mode runs without keyboard hooks, taskbar changes, tray takeover and tiling",
                                 L"Безопасный режим работает без перехвата клавиатуры, правок панели задач, значков и авто-раскладки");
    auto c = ui::popup(device, menuStyle(w), w, {leave}, menuPlacement(w));
    if (c) command(host, c);
}
static std::wstring partName(panel::Block b) {
    switch (b) {
        case panel::Block::Launch: return tr::pick(L"Search", L"Поиск");
        case panel::Block::Logo: return tr::pick(L"Logo", L"Логотип");
        case panel::Block::Spaces: return tr::pick(L"Workspaces", L"Рабочие столы");
        case panel::Block::Tasks: return tr::pick(L"Windows", L"Окна");
        case panel::Block::Mode: return tr::pick(L"Tiling badge", L"Значок авто-раскладки");
        case panel::Block::Tray: return tr::pick(L"Tray icons", L"Значки");
        case panel::Block::Clock: return tr::pick(L"Clock", L"Часы");
        case panel::Block::Title: return tr::pick(L"Window title", L"Заголовок окна");
        case panel::Block::Files: return tr::pick(L"File Explorer", L"Проводник");
        case panel::Block::Desktop: return tr::pick(L"Show desktop", L"Показать рабочий стол");
        default: break;
    }
    if (b == panel::Block::WAgents) return tr::pick(L"AI agents", L"ИИ-агенты");
    if (b == panel::Block::WMedia) return tr::pick(L"Player", L"Плеер");
    if (b == panel::Block::WMic) return tr::pick(L"Microphone", L"Микрофон");
    if (b == panel::Block::WDevices) return tr::pick(L"Device charge", L"Заряд устройств");
    if (b == panel::Block::WShelf) return tr::pick(L"File shelf", L"Полка для файлов");
    if (b == panel::Block::WDrawer) return tr::get(tr::TipHiddenIcons);
    if (panel::isWidget(b)) { // a tray widget standing on the bar
        static const wchar_t* en[panel::WidgetCount] = {L"Keyboard layout", L"Network", L"Network speed", L"Sound", L"Battery", L"Quick settings", L"System load"};
        static const wchar_t* ru[panel::WidgetCount] = {L"Раскладка", L"Сеть", L"Скорость сети", L"Звук", L"Батарея", L"Быстрые настройки", L"Нагрузка"};
        int k = (int)b - panel::FirstWidget;
        return tr::pick(en[k], ru[k]);
    }
    return L"";
}
// Explorer is the program Windows starts at sign-in (HKLM Winlogon Shell; absent counts as Explorer).
static bool explorerSignsIn() {
    wchar_t value[MAX_PATH]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"Shell", RRF_RT_REG_SZ,
                     nullptr, value, &size) != ERROR_SUCCESS)
        return true;
    std::wstring shell = value;
    auto name = shell.substr(shell.find_last_of(L"\\/") == std::wstring::npos ? 0 : shell.find_last_of(L"\\/") + 1);
    return !_wcsicmp(name.c_str(), L"explorer.exe") || !_wcsicmp(name.c_str(), L"explorer");
}
static void refreshPanels();
static void minimizeTask(HWND task);
// The show-desktop corner of the bar: every window of the programs goes to the taskbar, the second click brings back exactly those.
static std::vector<HWND> desktopHidden;
static BOOL CALLBACK collectForDesktop(HWND w, LPARAM list) {
    if (appWindow(w) && !IsIconic(w)) ((std::vector<HWND>*)list)->push_back(w);
    return TRUE;
}
static void toggleShowDesktop() {
    if (!desktopHidden.empty()) {
        bool restored = false;
        for (auto w : desktopHidden)
            if (IsWindow(w) && IsIconic(w)) {
                ShowWindowAsync(w, SW_RESTORE);
                restored = true;
            }
        desktopHidden.clear();
        if (restored) return; // the windows were brought back by hand meanwhile: this click hides them again instead of doing nothing
    }
    std::vector<HWND> found;
    EnumWindows(collectForDesktop, (LPARAM)&found);
    for (auto w : found) minimizeTask(w);
    desktopHidden = found;
}
// The editor draws with Direct2D: without graphics acceleration it cannot open, and the user is told instead of getting silence.
static void editorUnavailable(HWND owner) {
    MessageBoxW(owner, tr::pick(L"The panel editor needs graphics acceleration, which is not available on this computer right now.",
                                L"Для редактора панели нужно графическое ускорение, а сейчас оно на этом компьютере недоступно."),
                L"NotNow Shell", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}
static void menu(HWND w) {
    HWND beforeMenu=GetForegroundWindow();
    using ui::MenuItem;
    auto item = [](int id, tr::Id label, glyphs::Kind glyph = glyphs::Kind::None) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        entry.glyph = glyph;
        return entry;
    };
    MenuItem layout = item(0, tr::MenuLayout);
    layout.sub = {item(LayoutMaster, tr::MenuLayoutMaster), item(LayoutGrid, tr::MenuLayoutGrid),
                  item(LayoutColumns, tr::MenuLayoutColumns), item(LayoutMonocle, tr::MenuLayoutMonocle),
                  item(LayoutSmart, tr::MenuLayoutSmart), item(LayoutRibbon, tr::RibbonLayout),item(LayoutGroups,tr::GroupsLayout)};
    layout.sub[5].description = tr::get(tr::RibbonHint);
    layout.sub[6].description = tr::get(tr::GroupsHint);
    { // the layout in force carries a tick
        static const wchar_t* names[] = {L"master", L"grid", L"columns", L"monocle", L"smart", L"ribbon", L"groups"};
        auto current = ini(host.config, L"windows", L"layout", L"master");
        for (size_t i = 0; i < layout.sub.size() && i < 7; ++i)
            if (!_wcsicmp(current.c_str(), names[i])) layout.sub[i].detail = L"✓";
        // Owner, R7 (11.11.2026): four simple layouts; smart, ribbon and groups only while one of them is the layout in force
        std::vector<MenuItem> shown;
        for (size_t i = 0; i < layout.sub.size() && i < 7; ++i)
            if (i < 4 || !layout.sub[i].detail.empty()) shown.push_back(layout.sub[i]);
        layout.sub = shown;
    }
    MenuItem quit = item(Quit, tr::MenuQuit);
    quit.danger = true;
    if (host.shell && !explorerSignsIn()) { // Quit left no desktop: Explorer is a desktop only as the sign-in shell (01.11.2026)
        quit = MenuItem{};
        quit.id = RestartNormal;
        quit.label = tr::pick(L"Restart NotNow", L"Перезапустить NotNow");
    }
    // Short menu (owner, 7.11.2026): layout, settings and help, edit panel, recovery, exit. Launch, tiling pause, notifications,
    // clipboard stay on their hotkeys / the panel itself.
    { // layout-specific actions live inside the layout submenu
        auto mode = ini(host.config, L"windows", L"layout");
        bool extra = false;
        auto more = [&](MenuItem entry) {
            if (!extra) layout.sub.push_back(MenuItem::line());
            extra = true;
            layout.sub.push_back(std::move(entry));
        };
        if (mode == L"groups") more(item(6001, tr::GroupJoinWith));
        if (mode == L"smart" || mode == L"groups") more(item(UndoTiling, tr::SmartUndo));
        if (mode == L"ribbon") {
            more(item(FocusPrevious, tr::RibbonPrevious));
            more(item(FocusNext, tr::RibbonNext));
            more(item(UndoTiling, tr::RibbonUndo));
        }
        if (tilememory::enabled(host.config)) {
            auto saved = item(SaveTilingLayout, tr::LayoutSave);
            saved.description = tr::get(tr::LayoutMemoryHint);
            more(std::move(saved));
            more(item(RestoreTilingLayout, tr::LayoutRestore));
        }
    }
    MenuItem settings = item(ShowSettings, tr::MenuSettings);
    settings.label = tr::pick(L"Settings and help", L"Настройки и справка"); // one entry (owner, 17.11.2026): the guide is on the About page of the settings ("Show the guide")
    settings.detail = hotkeyText(host.config, L"settings", L"Mod+S", host.shell);
    std::vector<MenuItem> items = {layout, settings};
    {
        MenuItem editPanel; // always listed: without graphics acceleration the click says why it does not open
        editPanel.id = 7010;
        editPanel.label = tr::pick(L"Edit panel", L"Редактировать панель");
        items.push_back(std::move(editPanel));
    }
    if (!host.shell) { // safe mode is for running next to Explorer
        MenuItem safe;
        safe.id = safemode::active() ? RestartNormal : RestartSafe;
        safe.label = safemode::active() ? tr::pick(L"Exit safe mode (restart)", L"Выйти из безопасного режима (перезапуск)")
                                        : tr::pick(L"Restart in safe mode", L"Перезапустить в безопасном режиме");
        MenuItem recovery;
        recovery.label = tr::pick(L"Recovery", L"Восстановление");
        recovery.sub.push_back(std::move(safe));
        items.push_back(std::move(recovery));
    }
    items.push_back(MenuItem::line());
    if (host.shell) {
        MenuItem restoreExp = item(RestoreExplorer, tr::MenuRestoreExplorer);
        restoreExp.danger = true;
        items.push_back(std::move(restoreExp));
    }
    items.push_back(quit);
    auto c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 7010) {
        auto panel = (Panel*)GetWindowLongPtrW(w, GWLP_USERDATA);
        if (panel && panel->direct && device.ready()) {setEditing(true,panel);editPreviousFocus=beforeMenu;}
        else editorUnavailable(w);
    } else if (c==6001)tilingGroups.manage(device,host,w);
    else if (c) command(host, c);
}
// Overflow retains the same actions as the visible parts. Snapshot HWNDs; verify again after the popup pumps messages.
static void moreMenu(Panel* p) {
    std::vector<ui::MenuItem> items;
    auto add = [&](int id, const std::wstring& text) { ui::MenuItem item; item.id=id; item.label=text; items.push_back(std::move(item)); };
    auto tasks = p->tasks;
    if(editing) {
        for(auto block:blockOrder) {
            ui::MenuItem entry;
            switch(block) {
                case panel::Block::Launch: entry.label=tr::pick(L"Search",L"Поиск");break;
                case panel::Block::Logo: entry.label=tr::pick(L"Logo",L"Логотип");break;
                case panel::Block::Spaces: entry.label=tr::pick(L"Workspaces",L"Рабочие столы");break;
                case panel::Block::Tasks: entry.label=tr::pick(L"Windows",L"Окна");break;
                case panel::Block::Mode: entry.label=tr::pick(L"Tiling",L"Авто-раскладка окон");break;
                case panel::Block::Tray: entry.label=tr::pick(L"Tray icons",L"Значки");break;
                case panel::Block::Clock: entry.label=tr::pick(L"Clock",L"Часы");break;
                case panel::Block::Title: entry.label=tr::pick(L"Window title",L"Заголовок окна");break;
                default: entry.label=partName(block);break;
            }
            ui::MenuItem select; select.id=9000+(int)block; select.label=tr::pick(L"Select block",L"Выбрать блок");
            entry.sub={select}; items.push_back(std::move(entry));
        }
        int id=ui::popup(device,menuStyle(p->w),p->w,items,menuPlacement(p->w));
        if(id>=9000 && id<9000+panel::BlockCount && editing) {editSelected=id-9000;SetForegroundWindow(p->w);SetFocus(p->w);repaintAll();}
        return;
    }
    for (size_t i=p->layout.tasks.size();i<tasks.size();++i) if (!dividerButton(p, tasks[i])) add(10000+(int)i,title(tasks[i]));
    if(!items.empty()) {
        ui::MenuItem windows;windows.label=tr::pick(L"Windows",L"Окна");
        windows.sub=ui::menuPages(windows.label,std::move(items));items.clear();items.push_back(std::move(windows));
    }
    for (auto block : p->layout.overflow) {
        if (block==panel::Block::Launch) add(7001,tr::pick(L"Search",L"Поиск"));
        if (block==panel::Block::Spaces) for (int i=0;i<spaces;++i) add(8000+i,tr::pick(L"Workspace ",L"Рабочий стол ")+std::to_wstring(i+1));
        if (block==panel::Block::Mode) add(7002,tr::pick(L"Toggle tiling",L"Переключить авто-раскладку"));
        if (block==panel::Block::Clock) add(7003,tr::pick(L"Calendar and notifications",L"Календарь и уведомления"));
        if (block==panel::Block::Tray) add(7004,tr::pick(L"Tray icons",L"Значки"));
    }
    int id=ui::popup(device,menuStyle(p->w),p->w,items,menuPlacement(p->w));
    if (id>=10000 && id-10000<(int)tasks.size()) { if (!editing && IsWindow(tasks[id-10000])) activate(tasks[id-10000], true); }
    else if (id>=8000 && id<8000+spaces) { if (!editing) command(host,Workspace+id-8000); }
    else if (id==7001 && !editing) command(host,Launch);
    else if (id==7002 && !editing) command(host,ToggleTile);
    else if (id==7003 && !editing) openFlyoutAt(p->w,L"NotNowQuick.exe",L"--center",FlyoutClock);
    else if (id==7004 && !editing) {
        for (HWND w=nullptr;(w=FindWindowExW(nullptr,w,L"Shell_TrayWnd",nullptr));) {
            DWORD pid=0; GetWindowThreadProcessId(w,&pid);
            if (pid==GetCurrentProcessId()) { PostMessageW(w,RegisterWindowMessageW(L"NotNow.TrayOverflow.Menu"),(WPARAM)p->w,0); break; }
        }
    }
}
// "Why is this window here?": the windows module explains one window (window_reason.hpp), shown as a card in the menu style.
// Actions act on the window; after a rule is written the card opens again, showing the rule it now follows.
static void whyHere(HWND w, HWND task) {
    for (int round = 0; round < 3; ++round) {
        whyhere::Facts facts;
        DWORD_PTR answered = 0;
        auto sink = (HWND)GetPropW(host.window, L"NotNow.WhySink");
        if (!sink || !SendMessageTimeoutW(sink, MSG_EXPLAIN_WINDOW, (WPARAM)task, (LPARAM)&facts, SMTO_ABORTIFHUNG, 400, &answered) || !answered)
            facts = whyhere::Facts{};
        auto items = ui::whycard::items(whyhere::explain(facts, tr::russian()));
        int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
        if (c == ui::whycard::ToggleFloating) command(host, ToggleFloat, (LPARAM)task);
        else if (c == ui::whycard::Retry) command(host, RetryTiling, (LPARAM)task);
        else if (c == ui::whycard::MakeRule) {
            command(host, RuleFromWindow, (LPARAM)task);
            Sleep(250); // the command is queued to the windows module; the next card shows the new rule
            continue;
        }
        break;
    }
}
// A button of another workspace (taskAllSpaces): go to its workspace first, the window is shown there and gets the focus.
static void activateTask(HWND w) {
    if (GetPropW(w, L"NotNow.Hidden") && (!IsWindowVisible(w) || GetPropW(w, L"NotNow.WorkspaceCloak"))) {
        int space = (int)(UINT_PTR)GetPropW(w, L"NotNow.Workspace") - 1;
        if (space >= 0) command(host, Workspace + space);
        pendingActivate = w;
        if (!panels.empty()) SetTimer(panels.front()->w, 10, 180, nullptr);
    } else
        activate(w, true);
}
static void minimizeTask(HWND task) {
    if (GetPropW(task, L"NotNow.RibbonParked")) command(host, MinimizeManaged, (LPARAM)task);
    else ShowWindowAsync(task, SW_MINIMIZE);
}
// The window behind a task button is the active one (the panel never takes the focus by a click).
static bool isActiveTask(HWND task) {
    return !IsIconic(task) && GetAncestor(GetForegroundWindow(), GA_ROOT) == task;
}
// Middle click without the "close" option: a new window of the same program, like the Windows taskbar.
static void newInstanceOf(HWND task) {
    DWORD pid = 0;
    GetWindowThreadProcessId(task, &pid);
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;
    wchar_t path[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    // Store apps live behind ApplicationFrameHost: the frame is not the program.
    auto slash = wcsrchr(path, L'\\');
    if (ok && _wcsicmp(slash ? slash + 1 : path, L"ApplicationFrameHost.exe")) run(nullptr, path);
}
// The executable behind a button: its pin, else the program of its window ("" for a Store app or a divider).
static std::wstring executableOf(Panel* p, HWND task) {
    if (auto pin = p->pinOf.find(task); pin != p->pinOf.end() && pin->second >= 0 && pin->second < (int)pinList.size()) {
        auto& entry = pinList[pin->second];
        return entry.aumid.empty() && !pins::isDivider(entry) ? entry.target : std::wstring();
    }
    if (isPinProxy(task)) return {};
    auto image = pins::shell::imageOf(task);
    auto slash = image.find_last_of(L'\\');
    if (!_wcsicmp(slash == std::wstring::npos ? image.c_str() : image.c_str() + slash + 1, L"ApplicationFrameHost.exe")) return {};
    return image;
}
// Ctrl+Shift+click: the program starts again with administrator rights (Windows asks for the confirmation itself).
static void runAsAdmin(Panel* p, HWND task) {
    auto exe = executableOf(p, task);
    if (!exe.empty()) ShellExecuteW(nullptr, L"runas", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
// Files let go on a button: the program opens them, as in the Windows taskbar.
static void openFilesWith(Panel* p, HWND task, const std::vector<std::wstring>& files) {
    auto exe = executableOf(p, task);
    if (exe.empty() || files.empty()) return;
    std::wstring parameters;
    for (auto& file : files) parameters += (parameters.empty() ? L"\"" : L" \"") + file + L"\"";
    ShellExecuteW(nullptr, L"open", exe.c_str(), parameters.c_str(), nullptr, SW_SHOWNORMAL);
}
static Panel* panelOf(HWND bar) {
    for (auto p : panels) if (p->w == bar) return p;
    return nullptr;
}
static void refreshPanels() {
    for (auto p : panels) refresh(p);
}
// The Explorer button pulled out of the window strip into a part of its own (dragged off the strip, or from its menu), and back.
// Outside edit mode; it is written at once (`panelOrder`, and `panelZones` on a zoned bar). `at`: where it was let go (screen
// client coordinates of the bar), null = beside the window strip.
static void setFilesDetached(Panel* p, bool on, const POINT* at) {
    auto found = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Files);
    if (on == (found != blockOrder.end()) && !(on && at)) return; // a pointer position moves an island that already stands
    if (on && found != blockOrder.end()) blockOrder.erase(found);
    if (!on) {
        blockOrder.erase(found);
    } else {
        bool vertical = panel::isVertical(edge);
        size_t place = blockOrder.size();
        if (at) {
            long along = vertical ? at->y : at->x;
            for (size_t i = 0; i < blockOrder.size(); ++i) {
                const RECT& r = p->layout.block[(int)blockOrder[i]];
                if (r.right <= r.left || r.bottom <= r.top) continue;
                if ((vertical ? (r.top + r.bottom) / 2 : (r.left + r.right) / 2) > along) { place = i; break; }
            }
        } else {
            place = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Tasks) - blockOrder.begin();
        }
        if (zonedBar) {
            auto neighbour = place < blockOrder.size() ? blockOrder[place] : blockOrder.back();
            blockZone[(int)panel::Block::Files] = blockZone[(int)neighbour];
        }
        blockOrder.insert(blockOrder.begin() + place, panel::Block::Files);
        if (zonedBar) blockOrder = panel::zoneSorted(blockOrder, blockZone);
    }
    if (editing) { refreshPanels(); return; } // the draft is written by Done
    bool ok = saveOrder();
    if (ok && zonedBar) ok = writeConfigValue(host.config, L"appearance", L"panelZones", panel::formatZones(blockZone).c_str());
    (void)ok;
    refreshPanels();
}
static void pinProgram(HWND task) {
    auto target = pins::targetFor(pins::shell::imageOf(task), pins::shell::aumidOf(task));
    if (target.empty() || pins::indexOf(pinList, target) >= 0) return;
    pinList.push_back(pins::classify(target));
    savePins();
    refreshPanels();
}
static void unpinProgram(int index) {
    if (index < 0 || index >= (int)pinList.size()) return;
    pinList.erase(pinList.begin() + index);
    savePins();
    refreshPanels();
}
// A divider after pin `index` (the thin line between two groups of pins); a second one in a row is not added.
static void addDividerAfter(int index) {
    if (index < 0 || index >= (int)pinList.size()) return;
    if (index + 1 < (int)pinList.size() && pins::isDivider(pinList[index + 1])) return;
    pinList.insert(pinList.begin() + index + 1, pins::classify(pins::DividerTarget));
    savePins();
    refreshPanels();
}
// The recent documents of a program (only those that name themselves to the shell), as menu rows 3000...
static void addRecent(std::vector<ui::MenuItem>& items, const std::wstring& aumid, std::vector<pins::shell::Recent>& recent) {
    recent = pins::shell::recentOf(aumid);
    if (recent.empty()) return;
    ui::MenuItem group;
    group.label = tr::pick(L"Recent", L"Недавние");
    for (size_t i = 0; i < recent.size(); ++i) {
        ui::MenuItem entry;
        entry.id = 3000 + (int)i;
        entry.label = recent[i].name;
        group.sub.push_back(entry);
    }
    items.push_back(group);
}
// A pin whose program is not running: open it, take it off the bar, its recent documents.
static void pinMenu(HWND w, HWND task) {
    int index = pinIndexOfProxy(task);
    if (index < 0 || index >= (int)pinList.size()) return;
    using ui::MenuItem;
    if (pins::isDivider(pinList[index])) { // a divider has one action
        MenuItem remove;
        remove.id = 1;
        remove.label = tr::pick(L"Remove divider", L"Убрать разделитель");
        std::vector<MenuItem> only = {remove};
        if (ui::popup(device, menuStyle(w), w, only, menuPlacement(w)) == 1) unpinProgram(index);
        return;
    }
    MenuItem open, unpin;
    open.id = 1;
    open.label = tr::pick(L"Open", L"Открыть");
    unpin.id = 2;
    unpin.label = tr::pick(L"Unpin from panel", L"Открепить от панели");
    std::vector<MenuItem> items = {open};
    std::vector<pins::shell::Recent> recent;
    addRecent(items, pinList[index].aumid, recent);
    items.push_back(MenuItem::line());
    items.push_back(unpin);
    MenuItem divide;
    divide.id = 5;
    divide.label = tr::pick(L"Add a divider after", L"Добавить разделитель после");
    items.push_back(divide);
    auto bar = panelOf(w);
    if (bar && explorerButton(bar, task)) {
        MenuItem island;
        island.id = 4;
        island.label = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Files) != blockOrder.end()
                           ? tr::pick(L"Back to the window strip", L"Вернуть в ряд окон") : tr::pick(L"Make a separate island", L"Вынести отдельным островом");
        items.insert(items.begin() + 1, island);
    }
    int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 1) launchPin(index);
    if (c == 2) unpinProgram(index);
    if (c == 5) addDividerAfter(index);
    if (c == 4 && bar) setFilesDetached(bar, std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Files) == blockOrder.end(), nullptr);
    if (c >= 3000 && c < 3000 + (int)recent.size()) run(nullptr, recent[c - 3000].path);
}
// Win+N (with [keys] winNumbersTasks=1): the Nth button of the bar under the pointer. A pin that is not running starts; a
// program with several windows goes to the next window at every press; the only window of the shown program minimizes.
static void activateNumber(int n) {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    Panel* bar = panels.empty() ? nullptr : panels.front();
    for (auto p : panels) if (p->monitor == monitor) bar = p;
    if (!bar || n < 0) return;
    HWND button = nullptr; // dividers are not counted
    for (auto candidate : bar->tasks) {
        if (dividerButton(bar, candidate)) continue;
        if (n-- == 0) { button = candidate; break; }
    }
    if (!button) return;
    if (isPinProxy(button)) { launchPin(pinIndexOfProxy(button)); return; }
    auto members = windowsOf(bar, button);
    if (members.size() == 1 && clickMinimize && isActiveTask(button)) { minimizeTask(button); return; }
    size_t next = 0;
    for (size_t i = 0; i < members.size(); ++i) if (isForegroundRoot(members[i])) next = i + 1;
    activateTask(members[next % members.size()]);
}
static void taskMenu(HWND w, HWND task) {
    if (isPinProxy(task)) { pinMenu(w, task); return; }
    auto groupSourceGeneration=(std::uint64_t)(UINT_PTR)GetPropW(task,L"NotNow.Generation");
    using ui::MenuItem;
    auto item = [](int id, tr::Id label) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::get(label);
        return entry;
    };
    MenuItem move = item(0, tr::TaskMoveTo);
    for (int i = 0; i < spaces; ++i) {
        MenuItem target;
        target.id = 100 + i;
        target.label = tr::format(tr::get(tr::TaskWorkspace), std::to_wstring(i + 1));
        move.sub.push_back(target);
    }
    MenuItem close = item(3, tr::TaskClose);
    close.danger = true;
    std::vector<MenuItem> items = {item(1, tr::TaskActivate), item(2, tr::TaskMinimize),
                                  item(4, GetPropW(task, L"NotNow.Floating") ? tr::SmartReturn : tr::SettingsFloating),
                                  MenuItem::line(), move};
    MenuItem pin;
    pin.id = 7;
    pin.label = tr::pick(L"Always on top", L"Поверх всех окон");
    if (GetPropW(task, L"NotNow.Pinned")) pin.detail = tr::pick(L"on", L"включено");
    items.insert(items.begin() + 3, pin);
    MenuItem why;
    why.id = 8;
    why.label = tr::pick(L"Why is it here?", L"Почему здесь?");
    if (taskElevated(task)) why.detail = tr::pick(L"Administrator", L"Администратор");
    items.insert(items.begin() + 4, why);
    if (ini(host.config, L"windows", L"layout") == L"smart" || ini(host.config, L"windows", L"layout") == L"ribbon" || ini(host.config,L"windows",L"layout")==L"groups") {
        auto focus = item(0, tr::SmartFocus);
        auto swap = item(0, tr::SmartSwap);
        const tr::Id directions[] = {tr::SettingsLeft, tr::SettingsRight, tr::SettingsTop, tr::SettingsBottom};
        for (int index = 0; index < (ini(host.config, L"windows", L"layout") == L"ribbon" ? 2 : 4); ++index) {
            focus.sub.push_back(item(1000 + FocusLeft + index, directions[index]));
            swap.sub.push_back(item(1000 + SwapLeft + index, directions[index]));
        }
        items.push_back(focus);
        items.push_back(swap);
        items.push_back(item(5, tr::SmartUndo));
    }
    if(ini(host.config,L"windows",L"layout")==L"groups")items.push_back(item(6,tr::GroupJoinWith));
    int pinned = -1;
    if (auto bar = panelOf(w))
        if (auto found = bar->pinOf.find(task); found != bar->pinOf.end()) pinned = found->second;
    MenuItem fresh, keep;
    fresh.id = 20;
    fresh.label = tr::pick(L"New window", L"Новое окно");
    keep.id = 21;
    keep.label = pinned >= 0 ? tr::pick(L"Unpin from panel", L"Открепить от панели") : tr::pick(L"Pin to panel", L"Закрепить на панели");
    items.insert(items.begin(), fresh);
    items.push_back(MenuItem::line());
    std::vector<pins::shell::Recent> recent;
    addRecent(items, pins::shell::aumidOf(task), recent);
    items.push_back(keep);
    if (pinned >= 0) {
        MenuItem divide;
        divide.id = 23;
        divide.label = tr::pick(L"Add a divider after", L"Добавить разделитель после");
        items.push_back(divide);
    }
    auto bar = panelOf(w);
    bool explorerHere = bar && explorerButton(bar, task);
    if (explorerHere) {
        MenuItem island;
        island.id = 22;
        island.label = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Files) != blockOrder.end()
                           ? tr::pick(L"Back to the window strip", L"Вернуть в ряд окон") : tr::pick(L"Make a separate island", L"Вынести отдельным островом");
        items.push_back(island);
    }
    items.push_back(MenuItem::line());
    items.push_back(close);
    int c = ui::popup(device, menuStyle(w), w, items, menuPlacement(w));
    if (c == 20) { if (pinned >= 0) launchPin(pinned); else newInstanceOf(task); }
    if (c == 21) { if (pinned >= 0) unpinProgram(pinned); else pinProgram(task); }
    if (c == 23) addDividerAfter(pinned);
    if (c == 22 && bar) setFilesDetached(bar, std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Files) == blockOrder.end(), nullptr);
    if (c >= 3000 && c < 3000 + (int)recent.size()) run(nullptr, recent[c - 3000].path);
    if (c == 1) activateTask(task);
    if (c == 2) {
        minimizeTask(task);
    }
    if (c == 3) PostMessageW(task, WM_CLOSE, 0, 0);
    if (c == 4) command(host, ToggleFloat, (LPARAM)task);
    if (c == 7) command(host, TogglePin, (LPARAM)task);
    if (c == 8) whyHere(w, task);
    if (c == 5) command(host, UndoTiling, (LPARAM)task);
    if (c == 6)tilingGroups.manage(device,host,w,task,groupSourceGeneration);
    if (c >= 100 && c < 100 + spaces) command(host, MoveWorkspace + c - 100, (LPARAM)task);
    if (c >= 1000 + FocusLeft && c <= 1000 + SwapDown) command(host, c - 1000, (LPARAM)task);
}
