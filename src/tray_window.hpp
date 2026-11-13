#pragma once
// Part of tray.cpp: indicator context menus, tray strip drawing and window procedure
// Right click on a module: what each one can do besides its click (device and layout choice, Windows settings).
// `slot` is the module's place in the tray row, -1 for a widget standing on the bar in a window of its own (tray_satellite.hpp):
// `at`/`avoid` say where the menu opens, `flyout` where a flyout opened from it hangs.
static void indicatorMenuAt(const Indicator& indicator, POINT at, RECT avoid, POINT flyout, int slot) {
    const Indicator shown = indicator; // a copy: the modules may be read again while the menu is open
    auto kind = shown.kind;
    tip.hideNow();
    tipMuted = slot;
    closeDrawer();
    HWND previous = GetForegroundWindow(); // a layout is switched for the window that had the focus
    enum { OpenCard = 1, SoundSettings, NetworkSettings, WifiSettings, PowerSettings, LanguageSettings, Mute, MediaPlay, MediaNext, MediaPrevious, MediaHide, OpenTaskManager, MicOn, AgentsConnect, AgentsDisconnect, ShelfOpen, ShelfOff, Device = 100, Layout = 200, AgentRow = 300 };
    auto item = [](int id, const wchar_t* label, const std::wstring& detail = L"") {
        ui::MenuItem entry;
        entry.id = id;
        entry.label = label;
        entry.detail = detail;
        return entry;
    };
    std::vector<ui::MenuItem> items;
    std::vector<audio::Device> devices;
    std::vector<HKL> layouts;
    if (kind == Indicator::Sound) {
        devices = audio::outputs();
        if (devices.size() > 1) {
            for (size_t k = 0; k < devices.size() && k < 32; ++k)
                items.push_back(item(Device + (int)k, devices[k].name.c_str(), devices[k].current ? L"✓" : L""));
            items.push_back(ui::MenuItem::line());
        }
        items.push_back(item(Mute, volumeMuted ? tr::pick(L"Unmute", L"Включить звук") : tr::pick(L"Mute", L"Выключить звук")));
        items.push_back(item(OpenCard, tr::pick(L"Volume mixer", L"Микшер громкости")));
        items.push_back(item(SoundSettings, tr::pick(L"Sound settings", L"Параметры звука")));
    } else if (kind == Indicator::Mic) {
        items.push_back(item(MicOn, tr::pick(L"Turn the microphone on", L"Включить микрофон"), hotkeyText(host.config, L"micMute", mic::DefaultHotkey, host.shell)));
        items.push_back(item(OpenCard, tr::pick(L"Volume mixer", L"Микшер громкости")));
        items.push_back(item(SoundSettings, tr::pick(L"Sound settings", L"Параметры звука")));
    } else if (kind == Indicator::Network) {
        items.push_back(item(OpenCard, tr::pick(L"Networks and Wi-Fi", L"Сети и Wi-Fi")));
        items.push_back(item(NetworkSettings, tr::pick(L"Network settings", L"Параметры сети")));
        items.push_back(item(WifiSettings, tr::pick(L"Wi-Fi settings", L"Параметры Wi-Fi")));
    } else if (kind == Indicator::Speed) {
        items.push_back(item(OpenCard, tr::pick(L"Networks and Wi-Fi", L"Сети и Wi-Fi")));
        items.push_back(item(NetworkSettings, tr::pick(L"Network settings", L"Параметры сети")));
    } else if (kind == Indicator::Battery) {
        items.push_back(item(OpenCard, tr::pick(L"Power", L"Питание")));
        items.push_back(item(PowerSettings, tr::pick(L"Power and battery settings", L"Параметры питания и батареи")));
    } else if (kind == Indicator::Layout) {
        HKL list[32];
        int count = GetKeyboardLayoutList(32, list);
        HKL current = previous ? GetKeyboardLayout(GetWindowThreadProcessId(previous, nullptr)) : nullptr;
        std::vector<std::wstring> names;
        for (int k = 0; k < count; ++k) {
            wchar_t locale[LOCALE_NAME_MAX_LENGTH]{}, name[128]{};
            if (LCIDToLocaleName(MAKELCID(LOWORD((UINT_PTR)list[k]), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0))
                GetLocaleInfoEx(locale, LOCALE_SLOCALIZEDDISPLAYNAME, name, 128);
            std::wstring label = name[0] ? name : locale;
            int same = (int)std::count(names.begin(), names.end(), label);
            names.push_back(label);
            if (same) label += L" (" + std::to_wstring(same + 1) + L")"; // two layouts of one language
            layouts.push_back(list[k]);
            items.push_back(item(Layout + k, label.c_str(), (UINT_PTR)list[k] == (UINT_PTR)current ? L"✓" : L""));
        }
        if (!items.empty()) items.push_back(ui::MenuItem::line());
        items.push_back(item(LanguageSettings, tr::pick(L"Language and keyboard settings", L"Параметры языка и клавиатуры")));
    } else if (kind == Indicator::System) {
        items.push_back(item(OpenCard, tr::pick(L"System load", L"Нагрузка системы")));
        items.push_back(item(OpenTaskManager, tr::pick(L"Task Manager", L"Диспетчер задач")));
    } else if (kind == Indicator::Quick || kind == Indicator::Devices) {
        items.push_back(item(OpenCard, tr::pick(L"Quick settings", L"Быстрые настройки")));
    } else if (kind == Indicator::Agents) {
        agentstatus::poll();
        for (size_t k = 0; k < agentstatus::records.size() && k < 32; ++k) {
            auto& r = agentstatus::records[k];
            auto entry = item(AgentRow + (int)k, agentstatus::nameOf(r).c_str(), agentstatus::stateText(r.state));
            entry.disabled = !r.window;
            items.push_back(entry);
        }
        if (agentstatus::connected && agentstatus::records.empty()) {
            ui::MenuItem none;
            none.info = true;
            none.label = tr::pick(L"No Claude Code sessions yet", L"Сессий Claude Code пока нет");
            items.push_back(none);
        }
        if (!items.empty()) items.push_back(ui::MenuItem::line());
        if (agentstatus::connected) items.push_back(item(AgentsDisconnect, tr::pick(L"Disconnect Claude Code", L"Отключить Claude Code")));
        else {
            auto entry = item(AgentsConnect, tr::pick(L"Connect Claude Code", L"Подключить Claude Code"));
            entry.description = tr::pick(L"Adds NotNow to the Claude Code hooks; works for new sessions",
                                         L"Добавит NotNow в хуки Claude Code; работает для новых сессий");
            items.push_back(entry);
        }
    } else if (kind == Indicator::Shelf) {
        items.push_back(item(ShelfOpen, tr::pick(L"Open the shelf", L"Открыть полку")));
        items.push_back(ui::MenuItem::line());
        items.push_back(item(ShelfOff, tr::pick(L"Turn the shelf off", L"Выключить полку")));
    } else if (kind == Indicator::Media) {
        auto now = mediaService.snapshot();
        items.push_back(item(MediaPlay, now.playing() ? tr::pick(L"Pause", L"Пауза") : tr::pick(L"Play", L"Играть")));
        if (now.canNext) items.push_back(item(MediaNext, tr::pick(L"Next track", L"Следующий трек")));
        if (now.canPrevious) items.push_back(item(MediaPrevious, tr::pick(L"Previous track", L"Предыдущий трек")));
        items.push_back(ui::MenuItem::line());
        items.push_back(item(MediaHide, tr::pick(L"Hide the player", L"Скрыть плеер")));
    }
    ui::Style menuStyle;
    menuStyle.init(host.config, GetDpiForWindow(tray));
    ui::MenuPlacement where;
    where.at = at;
    where.avoid = avoid; // opens on the side of the bar that faces the middle of the screen
    where.hasAvoid = true;
    pressedSlot = -1;
    int id = ui::popup(device, menuStyle, tray, items, where);
    InvalidateRect(tray, nullptr, FALSE);
    if (id >= Layout && id - Layout < (int)layouts.size()) {
        if (previous) {
            SetForegroundWindow(previous);
            PostMessageW(previous, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)layouts[id - Layout]);
        }
        SetTimer(tray, IndicatorTimer, 150, nullptr);
    } else if (id >= Device && id - Device < (int)devices.size()) {
        audio::setDefaultOutput(devices[id - Device].id);
        SetTimer(tray, IndicatorTimer, 150, nullptr); // the module follows the new device
    } else if (id >= AgentRow && id - AgentRow < (int)agentstatus::records.size()) {
        agentstatus::show(agentstatus::records[id - AgentRow]);
    } else if (id == AgentsConnect || id == AgentsDisconnect) {
        bool on = id == AgentsConnect;
        if (!agentstatus::connect(on))
            receiveToast(new IncomingToast{L"NotNow Shell", L"", L"Claude Code",
                                           tr::pick(L"Could not change the Claude Code settings (settings.json).", L"Не удалось изменить настройки Claude Code (settings.json).")});
        else if (on)
            receiveToast(new IncomingToast{L"NotNow Shell", L"", tr::pick(L"Claude Code connected", L"Claude Code подключён"),
                                           tr::pick(L"New sessions show on the panel. Restart the sessions already open.",
                                                    L"Новые сессии появятся на панели. Уже открытые сессии перезапустите.")});
        SetTimer(tray, IndicatorTimer, 30, nullptr);
    } else if (id == ShelfOpen) {
        if (HWND shelf = shelfWindow()) PostMessageW(shelf, WM_APP + 1, (WPARAM)flyout.x, (LPARAM)flyout.y);
    } else if (id == ShelfOff) {
        writeConfigValue(host.config, L"shelf", L"enabled", L"0");
        command(host, ReloadConfig);
    } else if (id == MicOn) {
        toggleMic(false);
    } else if (id == Mute) {
        toggleVolumeMute();
        SetTimer(tray, IndicatorTimer, 30, nullptr);
    } else if (id == MediaPlay)
        mediaService.send(media::Command::PlayPause);
    else if (id == MediaNext)
        mediaService.send(media::Command::Next);
    else if (id == MediaPrevious)
        mediaService.send(media::Command::Previous);
    else if (id == MediaHide) { // the place of the player is the user's choice: the INI says it, the core reloads
        writeConfigValue(host.config, L"media", L"mode", L"off");
        command(host, ReloadConfig);
    } else if (id == OpenCard)
        activateIndicatorAt(shown, flyout, false, slot);
    else if (id == OpenTaskManager)
        run(nullptr, L"taskmgr.exe");
    else if (id) {
        const wchar_t* page = id == SoundSettings     ? L"ms-settings:sound"
                              : id == NetworkSettings ? L"ms-settings:network-status"
                              : id == WifiSettings    ? L"ms-settings:network-wifi"
                              : id == PowerSettings   ? L"ms-settings:powersleep"
                                                      : L"ms-settings:regionlanguage";
        run(nullptr, page);
    }
}
// Icons float inside the panel bar: hover pills fade in, icons swell and pop in, the chevron turns as the drawer opens.
static void indicatorMenu(int slot) {
    if (slot < 0 || slot >= lead()) return;
    RECT bar{};
    GetWindowRect(tray, &bar);
    int along = slotStart(slot) + slotLength(slot) / 2;
    POINT at = vertical() ? POINT{bar.left, bar.top + along} : POINT{bar.left + along, bar.top};
    indicatorMenuAt(indicators[slot], at, bar, flyoutPoint(along), slot);
}
static bool drawTray() {
    if (!trayDirect) return false;
    auto dc = acquire(traySurface, tray);
    if (!dc) return false;
    RECT r;
    GetClientRect(tray, &r);
    float s = GetDpiForWindow(tray) / 96.f;
    ui::Style drawStyle = drawStyleFor(tray);
    ui::Canvas canvas{dc, device.write, drawStyle};
    float slotHalf = (cell - 4 * s) / 2;
    // Every slot is a square around its centre; along the long axis they are `cell` apart (a row, or a column on a left/right panel).
    auto squareAt = [&](int slot, float inset = 0) {
        auto c = slotCenter(slot, r);
        return D2D1::RectF(c.x - slotHalf + inset, c.y - slotHalf + inset, c.x + slotHalf - inset, c.y + slotHalf - inset);
    };
    int size = std::max(16, (int)(20 * s + .5f)), j = 0;
    for (int k = 0; k < lead(); ++k) {
        auto c = slotCenter(k, r, indicators[k].cells() > 1 ? 0.f : -1.f);
        auto t = slotCenter(k, r, indicators[k].cells() > 1 ? 1.f : -1.f);
        float start = (float)slotStart(k), length = (float)slotLength(k);
        if (indicators[k].cells() > 1 && indicators[k].kind != Indicator::Speed) { // icon + percentage read as one group: close up, not a cell apart
            float pull = 4 * s;
            (vertical() ? c.y : c.x) += pull;
            (vertical() ? t.y : t.x) -= pull;
        }
        auto pill = vertical() ? D2D1::RectF(c.x - slotHalf, start + 2 * s, c.x + slotHalf, start + length - 2 * s)
                               : D2D1::RectF(start + 2 * s, c.y - slotHalf, start + length - 2 * s, c.y + slotHalf);
        float held = stripPress.of(-k - 1);
        pill = ui::pressedBox(pill, held, s);
        drawIndicator(dc, indicators[k], c, t, pill, s, slotAmt[k]);
        ui::pressShade(canvas, pill, ui::radius::Button, held);
    }
    j = lead();
    if (hasChevron()) {
        // Slot 0 opens the drawer: four rounded tiles that spread, turn into a diamond and take the accent colour while it is open.
        auto center = slotCenter(lead(), r);
        float cx = center.x, cy = center.y, open = ui::ease(drawerT), amount = slotAmt[lead()], emphasis = std::max(amount, open);
        float held = stripPress.of(-lead() - 1);
        auto slotRect = ui::pressedBox(squareAt(lead()), held, s);
        if (amount > .01f) render::fillRound(dc, slotRect, ui::radius::Button * s, render::color(theme.fg, .10f * amount * (1 - open)));
        if (open > .01f) render::fillRound(dc, slotRect, ui::radius::Button * s, render::color(theme.accent, .20f * open));
        ui::pressShade(canvas, slotRect, ui::radius::Button, held);
        auto base = render::color(theme.fg, .65f + .25f * amount), lit = render::color(theme.accent);
        auto mix = [&](float a, float b) { return a + (b - a) * open; };
        auto fill = D2D1::ColorF(mix(base.r, lit.r), mix(base.g, lit.g), mix(base.b, lit.b), mix(base.a, 1.f));
        ID2D1SolidColorBrush* brush = nullptr;
        dc->CreateSolidColorBrush(fill, &brush);
        if (brush) {
            dc->SetTransform(D2D1::Matrix3x2F::Rotation(45.f * open, D2D1::Point2F(cx, cy)));
            float tile = 3.6f * s, gap = (1.8f + 1.2f * emphasis) * s, half = tile + gap / 2;
            for (int k = 0; k < 4; ++k) {
                float x = cx + ((k & 1) ? gap / 2 : -half), y = cy + ((k & 2) ? gap / 2 : -half);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + tile, y + tile), 1.3f * s, 1.3f * s), brush);
            }
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
        }
        render::release(brush);
        j = lead() + 1;
    }
    for (auto& i : icons) {
        if (i.hidden || inDrawerIcon(i)) continue;
        float amount = j < 260 ? slotAmt[j] : 0.f, entrance = ui::ease(i.appear);
        auto center = slotCenter(j, r);
        float held = stripPress.of(iconMotionId(i));
        auto backing = ui::pressedBox(squareAt(j), held, s);
        if (amount > .01f) render::fillRound(dc, backing, ui::radius::Button * s, render::color(theme.fg, .12f * amount));
        ui::pressShade(canvas, backing, ui::radius::Button, held);
        if (auto bitmap = iconBitmap(dc, i, size)) {
            float scale = (.55f + .45f * entrance) * (1.f + .12f * amount) * (1 - ui::press::Scale * held), half = size * scale / 2;
            float x = center.x, y = center.y - (1 - entrance) * 4 * s;
            dc->DrawBitmap(bitmap, render::iconRect(x, y, half), entrance,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        ++j;
    }
    traySurface.end();
    if (!traySurface.ok()) dropBitmaps();
    return true;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == flyoutAnchorMessage()) { // a hotkey asks where the quick-settings module (or the tray as a whole) is
        RECT window{};
        GetWindowRect(w, &window);
        int along = (vertical() ? window.bottom - window.top : window.right - window.left) / 2;
        int want = a == FlyoutQuick ? Indicator::Quick : a == FlyoutSound ? Indicator::Sound : a == FlyoutNetwork ? Indicator::Network
                 : a == FlyoutPower ? Indicator::Battery : -1;
        for (int k = 0; k < lead() && want >= 0; ++k)
            if (indicators[k].kind == want) along = slotStart(k) + slotLength(k) / 2;
        return want >= 0 || a == FlyoutTray ? packAnchor(flyoutPoint(along)) : 0;
    }
    if (m == RegisterWindowMessageW(L"NotNow.TrayOverflow.Menu")) {
        DWORD pid=0; GetWindowThreadProcessId((HWND)a,&pid);
        if (pid!=GetCurrentProcessId() || !GetPropW((HWND)a,L"NotNow.TrayOverflow")) return 0;
        auto snapshot=icons;
        std::vector<ui::MenuItem> entries;
        auto add=[&](int id,const std::wstring& text) { ui::MenuItem item; item.id=id; item.label=text; entries.push_back(std::move(item)); };
        for (int i=0;i<lead();++i) add(100+i,indicators[i].tip);
        for (size_t i=0;i<snapshot.size();++i) if (!snapshot[i].hidden) {
            ui::MenuItem entry; entry.label=displayName(snapshot[i]);
            ui::MenuItem open; open.id=1000+(int)i*2; open.label=tr::pick(L"Open",L"Открыть");
            ui::MenuItem context; context.id=open.id+1; context.label=tr::pick(L"Context menu",L"Меню значка");
            entry.sub={open,context}; entries.push_back(std::move(entry));
        }
        ui::Style style; style.init(host.config,GetDpiForWindow(w));
        ui::MenuPlacement where; GetCursorPos(&where.at);
        entries=ui::menuPages(tr::pick(L"Tray icons",L"Значки"),std::move(entries));
        int id=ui::popup(device,style,(HWND)a,entries,where);
        if (id>=100 && id<100+lead()) activateIndicator(id-100,false);
        if (id>=1000 && (id-1000)/2<(int)snapshot.size()) {
            auto key=snapshot[(id-1000)/2].key;
            auto found=std::find_if(icons.begin(),icons.end(),[&](const Icon& icon){return icon.key==key;});
            if (found!=icons.end() && IsWindow(found->owner)) {
                callback(*found,WM_MOUSEMOVE);
                forward(*found,(id-1000)%2 ? WM_RBUTTONUP : WM_LBUTTONUP);
            }
        }
        return 0;
    }
    if (m == WM_COPYDATA) {
        auto data = (COPYDATASTRUCT*)b;
        if (!data || !data->lpData || data->cbData > 65536) return FALSE;
        if (data->dwData == 3) {
            if (data->cbData < sizeof(WireIdentifier)) return FALSE;
            WireIdentifier id{};
            memcpy(&id, data->lpData, sizeof(id));
            if (id.message != 1 && id.message != 2) return FALSE;
            RECT r;
            GetWindowRect(tray, &r);
            int index = lead() + (hasChevron() ? 1 : 0);
            GUID empty{};
            for (auto& icon : icons) {
                bool match = (!IsEqualGUID(id.guid, empty) && icon.byGuid && IsEqualGUID(icon.guid, id.guid)) ||
                             (icon.owner == (HWND)(UINT_PTR)id.window && icon.id == id.id);
                if (match) {
                    if (icon.hidden) return FALSE;
                    // Icons in the drawer are reported at the chevron, like Windows does for the overflow area.
                    int slot = slotStart(inDrawerIcon(icon) ? lead() : index);
                    int left = r.left + (vertical() ? 0 : slot), top = r.top + (vertical() ? slot : 0);
                    int width = vertical() ? r.right - r.left : cell;
                    return id.message == 1 ? MAKELPARAM(left, top) : MAKELPARAM(left + width, top + cell);
                }
                if (!icon.hidden && !inDrawerIcon(icon)) ++index;
            }
            return FALSE;
        }
        if (data->dwData != 1 || data->cbData < 8 + 24) return FALSE;
        WirePacket p{};
        memcpy(&p, data->lpData, std::min((size_t)data->cbData, sizeof(p)));
        if (p.icon.size > sizeof(WireIcon) || data->cbData < 8 + std::min(p.icon.size, (DWORD)sizeof(WireIcon)))
            return FALSE;
        return receive(p.message, p.icon);
    }
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (drawTray()) {
                EndPaint(w, &ps);
                return 0;
            }
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            int j = lead() + (hasChevron() ? 1 : 0);
            for (auto& i : icons)
                if (!i.hidden && !inDrawerIcon(i)) {
                    if (i.image) {
                        auto c = slotCenter(j, r);
                        DrawIconEx(dc, (int)c.x - 10, (int)c.y - 10, i.image, 20, 20, 0, nullptr, DI_NORMAL);
                    }
                    ++j;
                }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSELEAVE:
            tip.leave();
            stripPress.up(); kick();
            tipMuted = -1;
            if (pressedSlot >= 0) {
                pressedSlot = -1;
                InvalidateRect(w, nullptr, FALSE);
            }
            if (hover >= 0) {
                hover = -1;
                kick();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int index = slotAt(along(b));
            bool overIndicator = along(b) >= 0 && along(b) < leadCells() * cell;
            auto icon = at(along(b));
            if (!icon && !onChevron(along(b)) && !overIndicator) index = -1;
            if (index != hover) {
                hover = index;
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            if (icon) callback(*icon, WM_MOUSEMOVE);
            // Tooltip: the module's state, "hidden icons" at the chevron, or the application's own name.
            if (tipMuted >= 0 && index != tipMuted) tipMuted = -1;
            if (index == tipMuted)
                tip.leave();
            else if (overIndicator)
                showTip(indicators[index].tip, index);
            else if (onChevron(along(b)) && drawerOpen)
                tip.leave();
            else if (onChevron(along(b)))
                showTip(std::wstring(tr::get(tr::TipHiddenIcons)) + tr::pick(L" · right click: arrange", L" · правая кнопка: настроить"), index);
            else if (icon)
                showTip(displayName(*icon), index);
            else
                tip.leave();
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) {
                tip.hideNow();
                tipMuted = slotAt(along(b));
            }
            // Pressed look while a button is held on a slot (module, chevron or icon).
            int pressedNow = m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN ? slotAt(along(b)) : -1;
            if (pressedNow != pressedSlot) {
                pressedSlot = pressedNow;
                if (pressedNow >= 0) { auto icon = at(along(b)); stripPress.down(icon ? iconMotionId(*icon) : -pressedNow - 1); }
                else stripPress.up();
                kick();
                InvalidateRect(w, nullptr, FALSE);
            }
            int x = along(b);
            if (x >= 0 && x < leadCells() * cell) {
                if (m == WM_LBUTTONUP || m == WM_MBUTTONUP) activateIndicator(slotAt(x), m == WM_MBUTTONUP);
                if (m == WM_RBUTTONUP) indicatorMenu(slotAt(x));
                return 0;
            }
            if (onChevron(x)) {
                if (m == WM_LBUTTONUP) toggleDrawer();
                if (m == WM_RBUTTONUP) openEditor();
                return 0;
            }
            if (auto i = at(x)) {
                if (modifierClick(*i, m)) return 0;
                // Middle click unpins an icon from the panel (it moves back into the drawer).
                if (collapsing() && (m == WM_MBUTTONDOWN || m == WM_MBUTTONUP)) {
                    if (m == WM_MBUTTONUP) togglePin(*i);
                    return 0;
                }
                forward(*i, m);
            } else if (m == WM_RBUTTONUP)
                openEditor(); // the free part of the tray: arrange the icons
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &at);
            int slot = slotAt(vertical() ? at.y : at.x);
            if (slot >= 0 && slot < lead() && indicators[slot].kind == Indicator::Sound) {
                nudgeVolume(GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA);
                if (refreshIndicators()) {
                    position();
                    kick();
                }
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            break;
        }
        case ToastMsg: receiveToast((IncomingToast*)b); return 0;
        case DevicesMsg: receiveDevices((std::vector<battery::Device>*)b); return 0;
        case MicMsg: receiveMic(b); return 0;
        case WM_HOTKEY:
            if (a == MicHotkeyId) {
                toggleMic(true);
                return 0;
            }
            break;
        case MediaMsg:
            if (refreshIndicators()) {
                position();
                kick();
            }
            return 0;
        case FrameMsg:
            pump.ack();
            if (animRunning) stepAnimations();
            return 0;
        case WM_TIMER:
            if (a == IndicatorTimer) {
                if (gameFront) { // asleep: EV_GAME(0) starts the poll again
                    KillTimer(w, IndicatorTimer);
                    return 0;
                }
                SetTimer(w, IndicatorTimer, 1000, nullptr);
                if (refreshIndicators()) {
                    position();
                    kick();
                }
                return 0;
            }
            if (a == AnimTimer) {
                stepAnimations();
                return 0;
            }
            break;
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            drawStyleStale = true;
            if (!gameFront) position();
            return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
