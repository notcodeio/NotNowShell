#pragma once
// Part of tray.cpp: shell tray icon messages, callbacks, pinning and rename
// A hash of the icon's pixels (colour and mask), 0 when they cannot be read; `badge` tells a small red patch on it
// (tray_dots.hpp). The icon is our own copy.
static uint64_t imageHash(HICON icon, bool& badge) {
    badge = false;
    ICONINFO info{};
    if (!icon || !GetIconInfo(icon, &info)) return 0;
    uint64_t h = 0;
    for (HBITMAP bitmap : {info.hbmColor, info.hbmMask}) {
        BITMAP bm{};
        if (!bitmap || !GetObjectW(bitmap, sizeof bm, &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0 || bm.bmWidth > 256 || bm.bmHeight > 256) continue;
        BITMAPINFO header{};
        header.bmiHeader = {sizeof(BITMAPINFOHEADER), bm.bmWidth, -bm.bmHeight, 1, 32, BI_RGB};
        std::vector<uint8_t> bits((size_t)bm.bmWidth * bm.bmHeight * 4);
        HDC dc = GetDC(nullptr);
        int rows = GetDIBits(dc, bitmap, 0, bm.bmHeight, bits.data(), &header, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        if (rows == bm.bmHeight) {
            h = h * 31 + traydots::hash(bits.data(), bits.size());
            if (bitmap == info.hbmColor) badge = traydots::redBadge(bits.data(), (size_t)bm.bmWidth * bm.bmHeight);
        }
    }
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    return h;
}
// Programs whose tray icon changed from its quiet picture carry a property on the tray window; the panel draws a dot on
// their pinned button while the program has no window (panel_taskbuttons.hpp).
static std::set<std::wstring> dotted;
static void publishDots() {
    if (!tray) return;
    std::set<std::wstring> now;
    for (auto& i : icons)
        if (!i.exe.empty() && traydots::lit(i.dot)) now.insert(i.exe);
    if (now == dotted) return;
    for (auto& exe : dotted)
        if (!now.count(exe)) RemovePropW(tray, traydots::property(exe).c_str());
    for (auto& exe : now) SetPropW(tray, traydots::property(exe).c_str(), (HANDLE)1);
    dotted = now;
    PostMessageW(host.window, EV_REFRESH, 0, 0); // the panel draws the dots
}
static bool receive(DWORD message, const WireIcon& n) {
    if (n.size < 24) return false;
    auto it = std::find_if(icons.begin(), icons.end(), [&](auto& i) { return same(i, n); });
    if (message == NIM_DELETE) {
        if (it != icons.end()) {
            cancelNotices(*it);
            if (it->image) DestroyIcon(it->image);
            releaseBitmap(*it);
            icons.erase(it);
        }
        publishDots();
        position();
        return true;
    }
    if (message == NIM_ADD && it == icons.end()) {
        if (!IsWindow((HWND)(UINT_PTR)n.window) || icons.size() >= 256) return false;
        Icon i{};
        i.owner = (HWND)(UINT_PTR)n.window;
        i.id = n.id;
        i.byGuid = (n.flags & NIF_GUID) != 0;
        i.guid = n.guid;
        i.exe = exeOf(i.owner);
        if (i.byGuid) {
            wchar_t text[64]{};
            StringFromGUID2(i.guid, text, 64);
            i.key = traylayout::key(i.exe, text);
        } else
            i.key = traylayout::key(i.exe, std::to_wstring(i.id));
        icons.push_back(i);
        sortIcons();
        it = std::find_if(icons.begin(), icons.end(), [&](auto& x) { return same(x, n); });
    }
    if (it == icons.end()) return false;
    if (message == NIM_SETVERSION) {
        it->version = n.version;
        return true;
    }
    if (message == NIM_SETFOCUS) {
        SetForegroundWindow(tray);
        return true;
    }
    if (message != NIM_ADD && message != NIM_MODIFY) return false;
    // The sender picks the message posted to its window on a click. System messages (WM_CLOSE, WM_SYSCOMMAND, ...)
    // are not callbacks: refusing everything below WM_USER stops an icon from steering NotNow Shell into other windows.
    if (n.flags & NIF_MESSAGE) it->callback = n.callback >= WM_USER ? n.callback : 0;
    if (n.flags & NIF_ICON) {
        if (it->image) DestroyIcon(it->image);
        it->image = CopyIcon((HICON)(UINT_PTR)n.icon);
        releaseBitmap(*it);
        bool badge = false;
        if (auto picture = imageHash(it->image, badge)) traydots::see(it->dot, picture, badge);
        publishDots();
    }
    if (n.flags & NIF_TIP) it->tip = std::wstring(n.tip, wcsnlen(n.tip, 128));
    if (n.flags & NIF_STATE)
        it->hidden = (((it->hidden ? NIS_HIDDEN : 0) & ~n.stateMask) | (n.state & n.stateMask)) & NIS_HIDDEN;
    position();
    if (n.flags & NIF_INFO) receiveNotice(*it, n);
    return true;
}
static bool onChevron(int x) {
    return hasChevron() && x >= leadCells() * cell && x < (leadCells() + 1) * cell;
}
// Pinned icon under slot-axis coordinate `x` (see along(); the chevron slot is not an icon).
static Icon* at(int x) {
    if (x < 0) return nullptr;
    int j = lead() + (hasChevron() ? 1 : 0);
    for (auto& i : icons)
        if (!i.hidden && !inDrawerIcon(i)) {
            if (x >= slotStart(j) && x < slotStart(j) + cell) return &i;
            ++j;
        }
    return nullptr;
}
static void callback(Icon& i, UINT event) {
    if (!IsWindow(i.owner) || !i.callback) return;
    POINT pt;
    GetCursorPos(&pt);
    DWORD ownerProcess = 0;
    GetWindowThreadProcessId(i.owner, &ownerProcess);
    if (ownerProcess) AllowSetForegroundWindow(ownerProcess); // only the icon's own program, not every process
    if (i.version >= NOTIFYICON_VERSION_4)
        PostMessageW(i.owner, i.callback, MAKEWPARAM(pt.x, pt.y), MAKELPARAM(event, i.id));
    else
        PostMessageW(i.owner, i.callback, i.id, event);
}
// Delivers a mouse message on an icon the way Windows does for the legacy and version 4 protocols.
static void forward(Icon& i, UINT m) {
    if (i.version >= NOTIFYICON_VERSION_4) {
        if (m == WM_LBUTTONUP)
            callback(i, NIN_SELECT);
        else if (m == WM_RBUTTONUP)
            callback(i, WM_CONTEXTMENU);
        else if (m == WM_LBUTTONDBLCLK)
            callback(i, m);
    } else
        callback(i, m);
}
// Starts the closing animation; the window is hidden once it has faded out (see stepAnimations).
static void closeDrawer() {
    if (!drawer || !drawerOpen) return;
    drawerOpen = false;
    drawerHover = -1;
    drawerKeys = false;
    drawerSel = -1;
    if (tray) InvalidateRect(tray, nullptr, FALSE);
    kick();
}
static void hideDrawerNow() {
    drawerOpen = false;
    drawerT = 0.f;
    drawerHover = -1;
    drawerKeys = false;
    drawerSel = -1;
    if (drawer) {
        KillTimer(drawer, 1);
        ShowWindow(drawer, SW_HIDE);
    }
}
static void togglePin(Icon& icon) {
    if (!traylayout::toggleKey(pinned, icon.exe, icon.key)) return;
    writeConfigValue(host.config, L"tray", L"pinned", traylayout::join(pinned).c_str());
    closeDrawer();
    position();
}
// Ctrl+left / Ctrl+right click moves an icon one step towards the front / back of its strip (panel or drawer).
static void moveIcon(const Icon& icon, int delta) {
    bool inDrawer = inDrawerIcon(icon);
    std::vector<std::wstring> all, group;
    for (auto& i : icons) {
        all.push_back(i.key);
        if (!i.hidden && inDrawerIcon(i) == inDrawer) group.push_back(i.key);
    }
    if (!traylayout::move(all, group, icon.key, delta)) return;
    order = all;
    writeConfigValue(host.config, L"tray", L"order", traylayout::join(order).c_str());
    sortIcons();
    position();
    if (drawer && IsWindowVisible(drawer)) InvalidateRect(drawer, nullptr, FALSE);
}
// Renaming uses the same modal card as settings and Files; an empty name restores the application's tooltip.
static HWND editor = nullptr; // the icon editor (below); renaming from it returns the focus to it
static bool editorClass = false;
static bool renaming = false;
static HINSTANCE editorInstance = nullptr;
static void openRename(const Icon& icon) {
    const auto key = icon.key; // the modal loop may reorder/remove the original icon
    auto value = displayName(icon);
    ui::Style st; st.init(host.config, GetDpiForWindow(editor ? editor : tray));
    filesdialog::Spec spec{tr::pick(L"Icon name", L"Имя значка"),
                          tr::pick(L"Leave empty to restore the application's name.", L"Оставьте пустым, чтобы вернуть имя приложения."),
                          tr::pick(L"Save", L"Сохранить"), tr::get(tr::Cancel), nullptr, &value};
    renaming = true;
    bool accepted = filesdialog::ask(device, st, editor ? editor : tray, spec);
    renaming = false;
    if (accepted) {
        while (!value.empty() && iswspace(value.back())) value.pop_back();
        while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
        if (key.find_first_of(L"=[];") == std::wstring::npos)
            writeConfigValue(host.config, L"trayNames", key.c_str(), value.empty() ? nullptr : value.c_str());
        if (value.empty()) names.erase(key); else names[key] = value;
    }
    if (editor) { SetForegroundWindow(editor); InvalidateRect(editor, nullptr, FALSE); }
    InvalidateRect(tray, nullptr, FALSE);
}
// Click with a modifier on an icon: Ctrl reorders, Alt+middle renames. True when the click was consumed.
static bool modifierClick(Icon& icon, UINT m) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (ctrl && (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_LBUTTONDBLCLK)) return true;
    if (ctrl && m == WM_LBUTTONUP) {
        moveIcon(icon, -1);
        return true;
    }
    if (ctrl && m == WM_RBUTTONUP) {
        moveIcon(icon, 1);
        return true;
    }
    if (alt && m == WM_MBUTTONDOWN) return true;
    if (alt && m == WM_MBUTTONUP) {
        openRename(icon);
        return true;
    }
    return false;
}
