#pragma once
// Part of tray.cpp: notification card, toast bridge, queue and display lifecycle
struct Notice {
    Icon source;
    std::wstring title, text;
    bool toast = false;           // a Windows toast (no tray icon behind it): a click opens the application
    std::wstring aumid;
};
static HWND balloon = nullptr;
static std::vector<Notice> notices;
static bool noticeVisible = false;
static void callback(Icon& i, UINT event);
static void showNotice();
// The card's life: it slides in (noticeT), waits (the display timer stops while the pointer is over the card), then slides out
// (noticeOut) before the next one comes. cardHover/cardDown ease the pointer feedback.
static bool noticeLeaving = false, cardHover = false, cardDown = false;
static float noticeOut = 0.f, cardHoverAmt = 0.f, cardPressAmt = 0.f, closeHoverAmt = 0.f;
static LONGLONG noticeRemain = 10000; // ms of display left; stops while the pointer is over the card
static ULONGLONG noticeStarted = 0;
constexpr float NoticeLeave = .2f; // seconds
// The card for a screen reader: an alert named by the title, the text as its description, and a Close button (the card itself never
// takes the keyboard focus, so Narrator's own action is the way to close it without the mouse).
static a11y::Bridge balloonAccess;
static void balloonAccessSync();
static void finishNotice() { // the card has left: the window goes, the next card may come
    noticeLeaving = false;
    noticeVisible = false;
    noticeOut = 0.f;
    ShowWindow(balloon, SW_HIDE);
    if (!notices.empty()) notices.erase(notices.begin());
    balloonAccessSync();
    showNotice();
}
// What the dismissal means happens at once (the application is told, the toast's application opens); the card then leaves
// with an animation unless `instant` or reduced motion asks for no motion.
static void dismissNotice(UINT reason, bool instant = false) {
    if (notices.empty() || noticeLeaving) return;
    auto source = notices.front().source;
    bool shown = noticeVisible, isToast = notices.front().toast;
    auto aumid = notices.front().aumid;
    if (shown && !isToast) callback(source, reason);
    if (isToast && reason == NIN_BALLOONUSERCLICK && !aumid.empty()) {
        // The application of the toast. Some toasts carry an id that is no start-menu app (Phone Link's "NewPhotoToast_<guid>"): Windows
        // would answer with an error box (0x80070057), so only an id the Apps folder knows is started (the id itself, or its package's
        // main app); otherwise the click only closes the card (owner, 20.11.2026).
        std::wstring target;
        std::vector<std::wstring> tries{aumid};
        if (auto bang = aumid.find(L'!'); bang != std::wstring::npos && aumid.substr(bang) != L"!App") tries.push_back(aumid.substr(0, bang) + L"!App");
        for (auto& candidate : tries) {
            IShellItem* item = nullptr;
            bool known = SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + candidate).c_str(), nullptr, IID_PPV_ARGS(&item))) && item;
            if (item) item->Release();
            if (known) {
                target = L"shell:AppsFolder\\" + candidate;
                break;
            }
        }
        if (!target.empty()) run(balloon, target);
    }
    KillTimer(balloon, 1);
    if (shown && !instant && !ui::reducedMotion() && IsWindowVisible(balloon)) {
        noticeLeaving = true;
        noticeOut = 0.f;
        kick();
        return;
    }
    finishNotice();
}
static void showNotice() {
    if (noticeVisible || !balloon) return;
    while (!notices.empty() && !notices.front().toast && !IsWindow(notices.front().source.owner)) notices.erase(notices.begin());
    if (notices.empty()) return;
    // Keep notifications queued while a fullscreen game or video is in front.
    if (coveringForeground(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY))) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(tray, MONITOR_DEFAULTTOPRIMARY), &mi);
    // The window is the card plus a transparent margin that holds its shadow.
    UINT dpi = GetDpiForWindow(tray);
    int m = MulDiv(10, dpi, 96);
    int width = std::min(MulDiv(380, dpi, 96), (int)(mi.rcWork.right - mi.rcWork.left) - 24), height = MulDiv(140, dpi, 96);
    int x = mi.rcWork.right - width - 12, y = mi.rcWork.bottom - height - cell - 24;
    noticeDirection = 1;
    if (panelEnabled) {
        int band = MulDiv(panelHeight + 2 * panelMargin, dpi, 96);
        // Beside a left/right panel the card stands at the bottom, next to the tray.
        if (panelEdge == panel::Edge::Left) {
            x = mi.rcMonitor.left + band + 12;
            y = mi.rcMonitor.bottom - height - 12;
            noticeDirection = -1;
        } else if (panelEdge == panel::Edge::Right) {
            x = mi.rcMonitor.right - band - width - 12;
            y = mi.rcMonitor.bottom - height - 12;
        } else
            y = panelEdge == panel::Edge::Bottom ? mi.rcMonitor.bottom - band - height - 12 : mi.rcMonitor.top + band + 12;
    }
    SetWindowPos(balloon, HWND_TOPMOST, x - m, y - m, width + 2 * m, height + 2 * m, SWP_NOACTIVATE);
    SetWindowTextW(balloon, notices.front().title.c_str());
    noticeVisible = true;
    balloonAccessSync();
    closeHover = cardHover = cardDown = false;
    cardHoverAmt = cardPressAmt = closeHoverAmt = 0.f;
    noticeLeaving = false;
    noticeOut = 0.f;
    noticeT = 0.f;
    UINT seconds = 10;
    SystemParametersInfoW(SPI_GETMESSAGEDURATION, 0, &seconds, 0);
    noticeRemain = (LONGLONG)std::max(10u, std::min(60u, seconds)) * 1000;
    if (notices.size() > 1) noticeRemain = std::min<LONGLONG>(noticeRemain, 4500); // a queue behind it: do not hold a stale card for ten seconds
    noticeStarted = GetTickCount64();
    SetTimer(balloon, 1, (UINT)noticeRemain, nullptr);
    kick();
    ShowWindow(balloon, SW_SHOWNOACTIVATE);
    InvalidateRect(balloon, nullptr, TRUE);
    if (!notices.front().toast) callback(notices.front().source, NIN_BALLOONSHOW);
}
static void cancelNotices(const Icon& icon) {
    auto matches = [&](const Notice& n) {
        return icon.byGuid ? n.source.byGuid && IsEqualGUID(icon.guid, n.source.guid)
                           : icon.owner == n.source.owner && icon.id == n.source.id;
    };
    bool active = noticeVisible && !notices.empty() && matches(notices.front());
    Icon source{};
    if (active) source = notices.front().source;
    notices.erase(std::remove_if(notices.begin(), notices.end(), matches), notices.end());
    if (active) {
        noticeVisible = false;
        noticeLeaving = false;
        KillTimer(balloon, 1);
        ShowWindow(balloon, SW_HIDE);
        callback(source, NIN_BALLOONHIDE);
    }
    showNotice();
}
// History for the notification centre: every balloon is written to `<ini>.notifications.log` (quick_model.hpp), also
// while "do not disturb" keeps its card off the screen.
static bool keepNoticeHistory() { return GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, host.config) != 0; } // off: nothing is written to disk
static void recordNotice(const Icon& icon, const WireIcon& n) {
    if (!keepNoticeHistory()) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto line = quick::formatLine(((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime, icon.exe,
                                  std::wstring(n.infoTitle, wcsnlen(n.infoTitle, 64)), std::wstring(n.info, wcsnlen(n.info, 256)),
                                  noticeapp::forWindow(icon.owner)); // the program, so a click in the centre can open it (notice_app.hpp)
    quick::appendHistory(std::wstring(host.config) + L".notifications.log", line);
}
static void receiveNotice(const Icon& icon, const WireIcon& n) {
    if (!n.info[0]) {
        cancelNotices(icon);
        return;
    }
    recordNotice(icon, n);
    // Do not disturb, or a focus session started from quick settings (`[quick] focusUntil` = end time, seconds since 1970): kept in the centre only.
    bool quiet = GetPrivateProfileIntW(L"notifications", L"dnd", 0, host.config) != 0 ||
                 (unsigned long long)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, host.config) > (unsigned long long)time(nullptr);
    if (quiet) {
        auto copy = icon;
        callback(copy, NIN_BALLOONHIDE);
        return;
    }
    if (n.infoFlags & NIIF_RESPECT_QUIET_TIME) {
        QUERY_USER_NOTIFICATION_STATE state{};
        if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state != QUNS_ACCEPTS_NOTIFICATIONS) {
            auto copy = icon;
            callback(copy, NIN_BALLOONHIDE);
            return;
        }
    }
    if ((n.flags & NIF_REALTIME) && noticeVisible) return;
    if (notices.size() >= 32) return;
    notices.push_back(
        {icon, std::wstring(n.infoTitle, wcsnlen(n.infoTitle, 64)), std::wstring(n.info, wcsnlen(n.info, 256))});
    showNotice();
}
// ---- Windows toasts: shown in our card, taken back from Windows --------------------------------------------------------------
// A worker thread watches the notification platform (toast_source.hpp). A toast of an application is parsed, written to the
// notification history, shown in the card and, with `[notifications] hideSystem=1` (default), removed from Windows so its own
// banner goes away. Calls and alarms stay with Windows. `[notifications] systemToasts=0` turns the bridge off.
constexpr UINT ToastMsg = WM_APP + 31;
struct IncomingToast {
    std::wstring app, aumid, title, text;
};
static std::thread toastThread;
static HANDLE toastStop = nullptr;
static bool quietNow() { // do not disturb, or a focus session started from quick settings (`[quick] focusUntil`, seconds since 1970)
    return GetPrivateProfileIntW(L"notifications", L"dnd", 0, host.config) != 0 ||
           (unsigned long long)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, host.config) > (unsigned long long)time(nullptr);
}
static void receiveToast(IncomingToast* in) {
    std::unique_ptr<IncomingToast> toast(in);
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    if (keepNoticeHistory())
        quick::appendHistory(std::wstring(host.config) + L".notifications.log",
                         quick::formatLine(((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime, toast->app, toast->title, toast->text,
                                             noticeapp::forAumid(toast->aumid)));
    if (quietNow() || notices.size() >= 32) return;
    QUERY_USER_NOTIFICATION_STATE state{};
    // A game in front: the toast waits in the queue (the newest few) and appears when the game leaves. Any other full-screen
    // application that asked for quiet gets none.
    bool waiting = gameFront;
    if (!waiting && SUCCEEDED(SHQueryUserNotificationState(&state)) && (state == QUNS_BUSY || state == QUNS_PRESENTATION_MODE)) return;
    Notice notice{};
    notice.toast = true;
    notice.aumid = toast->aumid;
    notice.title = toast->title;
    notice.text = toast->text;
    notices.push_back(std::move(notice));
    if (waiting) {
        constexpr size_t Kept = 5;
        size_t toasts = std::count_if(notices.begin(), notices.end(), [](const Notice& n) { return n.toast; });
        for (auto it = notices.begin(); toasts > Kept && it != notices.end();) {
            if (it->toast && !(noticeVisible && it == notices.begin())) {
                it = notices.erase(it);
                --toasts;
            } else
                ++it;
        }
    }
    showNotice();
}
static std::wstring toastAppName(const std::wstring& aumid) {
    IShellItem* item = nullptr;
    std::wstring name;
    if (SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + aumid).c_str(), nullptr, IID_PPV_ARGS(&item))) && item) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text)) && text) {
            name = text;
            CoTaskMemFree(text);
        }
        item->Release();
    }
    return name.empty() ? toast::guessApp(aumid) : name;
}
static void toastWorker(HWND target, std::wstring config) {
    radios::combase().initialize(1); // RO_INIT_MULTITHREADED
    toastsrc::Source source;
    if (!source.open()) return; // no platform database or no access: Windows keeps showing its own banners
    if (GetPrivateProfileIntW(L"notifications", L"hideSystem", 1, config.c_str())) toastbanner::start(); // its banner no longer flashes before our card
    std::map<std::wstring, std::wstring> names;
    std::wstring lastKey;
    unsigned lastId = 0;
    ULONGLONG lastAt = 0;
    // The database folder is watched: Windows writing a toast wakes the worker at once, otherwise it looks every 1.5 s as a safety net
    // (every 2 s while a game is in front, the toasts then wait in the queue). The switch is read from the INI every 2 s.
    ULONGLONG checkedAt = 0;
    bool enabled = true;
    wchar_t base[MAX_PATH]{};
    HANDLE change = INVALID_HANDLE_VALUE;
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH))
        change = FindFirstChangeNotificationW((std::wstring(base) + L"\\Microsoft\\Windows\\Notifications").c_str(), FALSE,
                                              FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
    HANDLE waits[2] = {toastStop, change};
    ULONGLONG lastPoll = 0;
    for (;;) {
        DWORD woke = WaitForMultipleObjects(change != INVALID_HANDLE_VALUE ? 2 : 1, waits, FALSE, gameFront ? 2000 : (change != INVALID_HANDLE_VALUE ? 1500 : 100));
        if (woke != WAIT_TIMEOUT && woke != WAIT_OBJECT_0 + 1) break;
        if (woke == WAIT_OBJECT_0 + 1) {
            FindNextChangeNotification(change);
            // A toast is several writes: let them finish. Reading the database may touch its files too, so wakes are at least 250 ms apart.
            ULONGLONG since = GetTickCount64() - lastPoll;
            Sleep(since >= 250 ? 40 : (DWORD)(250 - since));
        }
        lastPoll = GetTickCount64();
        if (auto tick = GetTickCount64(); !checkedAt || tick - checkedAt >= 2000) {
            enabled = GetPrivateProfileIntW(L"notifications", L"systemToasts", 1, config.c_str()) != 0;
            checkedAt = tick;
        }
        if (!enabled) continue;
        for (auto& item : source.poll()) {
            auto parsed = toast::parse(item.payload);
            if (!parsed.valid || toast::leaveToWindows(parsed)) {
                toastbanner::release(); // Windows keeps this one: its banner must show
                continue;
            }
            // Windows loses the toast only when it is kept somewhere else: written to the history, or shown as our card.
            // Otherwise (do not disturb or a busy screen with the history off) it stays in the Action Center.
            if (GetPrivateProfileIntW(L"notifications", L"hideSystem", 1, config.c_str())) {
                bool kept = GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, config.c_str()) != 0;
                if (!kept) {
                    QUERY_USER_NOTIFICATION_STATE busy{};
                    bool quiet = GetPrivateProfileIntW(L"notifications", L"dnd", 0, config.c_str()) != 0 ||
                                 (unsigned long long)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, config.c_str()) > (unsigned long long)time(nullptr);
                    bool hidden = !gameFront && SUCCEEDED(SHQueryUserNotificationState(&busy)) && (busy == QUNS_BUSY || busy == QUNS_PRESENTATION_MODE);
                    kept = !quiet && !hidden;
                }
                if (kept) source.remove(item.id);
            }
            auto key = item.aumid + L"\n" + parsed.title + L"\n" + parsed.text;
            // The same notification written twice in a row (an update) is one; two separate toasts with the same words are two.
            if (key == lastKey && item.id == lastId && GetTickCount64() - lastAt < 3000) continue;
            lastKey = key;
            lastId = item.id;
            lastAt = GetTickCount64();
            auto& name = names[item.aumid];
            if (name.empty()) name = toastAppName(item.aumid);
            auto* in = new IncomingToast{name, item.aumid, parsed.title, parsed.text};
            if (parsed.text.empty()) { // a single line: the application's name is the title
                in->text = parsed.title;
                in->title = name;
            }
            if (!PostMessageW(target, ToastMsg, 0, (LPARAM)in)) delete in;
        }
    }
    if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
    source.close();
}
static bool realDesktop() { // tests run cores on private desktops or with fake stores: they must never take the user's toasts
    if (GetEnvironmentVariableW(L"NOTNOW_FAKE_WORKAREA", nullptr, 0) || GetEnvironmentVariableW(L"NOTNOW_FAKE_TASKBAR", nullptr, 0)) return false;
    wchar_t name[64]{};
    DWORD n = 0;
    return GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof(name), &n) && !_wcsicmp(name, L"Default");
}
static void startToasts() {
    if (toastThread.joinable() || !GetPrivateProfileIntW(L"notifications", L"systemToasts", 1, host.config) || safemode::active() || !realDesktop()) return;
    toastStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    toastThread = std::thread(toastWorker, tray, std::wstring(host.config));
}
static void stopToasts() {
    toastbanner::stop();
    if (toastStop) SetEvent(toastStop);
    if (toastThread.joinable()) toastThread.join();
    if (toastStop) CloseHandle(toastStop);
    toastStop = nullptr;
}
// "Focus" from quick settings runs out silently otherwise: when a session we saw running has expired (not cancelled: cancelling writes 0),
// a short card says so and counts what the centre kept meanwhile.
static unsigned long long focusSeenUntil = 0;
static void checkFocusEnd() {
    unsigned long long until = GetPrivateProfileIntW(L"quick", L"focusUntil", 0, host.config), now = (unsigned long long)time(nullptr);
    if (until > now) {
        focusSeenUntil = until;
        return;
    }
    if (!focusSeenUntil || until != focusSeenUntil) {
        focusSeenUntil = 0;
        return;
    }
    focusSeenUntil = 0;
    Notice notice{};
    notice.toast = true;
    notice.title = tr::pick(L"Focus is over", L"Фокус закончился");
    notice.text = tr::pick(L"Notifications are back on.", L"Уведомления снова показываются.");
    if (keepNoticeHistory()) {
        constexpr unsigned long long Epoch = 11644473600ull; // 1601 -> 1970
        unsigned long long length = GetPrivateProfileIntW(L"quick", L"focusSeconds", 25 * 60, host.config); // the length of the session the Focus page started (quick_focus.hpp)
        if (length == 0 || length > until) length = 25 * 60;
        unsigned long long from = (until - length + Epoch) * 10000000ull;
        size_t missed = 0;
        for (auto& e : quick::parseAll(quick::readHistory(std::wstring(host.config) + L".notifications.log"), 150))
            if (e.time >= from) ++missed;
        notice.text += L" " + (missed ? std::wstring(tr::pick(L"Missed: ", L"Пропущено: ")) + std::to_wstring(missed) : std::wstring(tr::pick(L"Nothing missed.", L"Ничего не пропущено.")));
    }
    if (notices.size() < 32) notices.push_back(std::move(notice));
    showNotice();
}
static RECT closeZone(HWND w);
static void balloonAccessSync() {
    if (!balloon) return;
    static std::wstring title, text;
    title = notices.empty() ? L"" : notices.front().title;
    text = notices.empty() ? L"" : notices.front().text;
    const wchar_t* closeName = tr::pick(L"Close", L"Закрыть");
    a11y::Item close{1, ROLE_SYSTEM_PUSHBUTTON, STATE_SYSTEM_FOCUSABLE, a11y::Focus | a11y::Activate, closeZone(balloon), closeName, L"", L"", L"", L""};
    a11y::View view;
    view.active = noticeVisible;
    view.role = ROLE_SYSTEM_ALERT;
    view.name = title.c_str();
    view.description = text.c_str();
    view.items = &close;
    view.count = noticeVisible ? 1 : 0;
    balloonAccess.update(view);
}
static RECT closeZone(HWND w) {
    RECT r;
    GetClientRect(w, &r);
    int dpi = (int)GetDpiForWindow(w), margin = MulDiv(10, dpi, 96), size = MulDiv(44, dpi, 96);
    return {r.right - margin - size, 0, r.right, margin + size};
}
static bool drawBalloon() {
    if (!balloonDirect || notices.empty()) return false;
    auto dc = acquire(balloonSurface, balloon);
    if (!dc) return false;
    RECT r;
    GetClientRect(balloon, &r);
    float s = GetDpiForWindow(balloon) / 96.f, margin = 10 * s, radius = ui::radius::Card * s;
    auto write = device.write;
    auto face = fontFace.c_str();
    auto card = D2D1::RectF(margin, margin, r.right - margin, r.bottom - margin);
    // Entrance: the card grows from a slightly smaller size while it glides in from the screen edge and fades in; the text and
    // the accent bar follow a moment later. Leaving is the same motion backwards, shorter. A press sinks the card a little.
    float shown = ui::ease(std::min(1.f, noticeT)), out = ui::ease(noticeOut), visible = shown * (1.f - out);
    float slide = noticeDirection * ((1.f - shown) * 36 * s + out * 22 * s);
    float pressShrink = 2.f * motion::pressInset(card.right - card.left, card.bottom - card.top, cardPressAmt, s) / std::min(card.right - card.left, card.bottom - card.top);
    float scale = (.965f + .035f * visible) * (1.f - pressShrink); // a press: the shared ui::press rule
    auto middle = D2D1::Point2F((card.left + card.right) / 2, (card.top + card.bottom) / 2);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, middle) * D2D1::Matrix3x2F::Translation(slide, 0));
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), visible),
                  nullptr);
    auto stage = [&](float from) { return ui::ease(std::clamp((shown - from) / (1.f - from), 0.f, 1.f)) * (1.f - out); };
    // No shadow under the card (owner, 23.10.2026): a flat card with a hairline edge, like the menus.
    render::fillRound(dc, card, radius, render::color(theme.bg, skin::cardAlpha(popupOpacity)));
    render::strokeRound(dc, D2D1::RectF(card.left + .5f, card.top + .5f, card.right - .5f, card.bottom - .5f), radius,
                        render::color(theme.fg, .10f), 1.f);
    if (cardHoverAmt > .01f) render::fillRound(dc, card, radius, render::color(theme.fg, .045f * cardHoverAmt)); // the pointer rests on it: it waits
    if (cardPressAmt > .001f) render::fillRound(dc, card, radius, render::color(RGB(0, 0, 0), motion::pressDark(cardPressAmt)));
    float bar = 20 * s * stage(.1f); // the accent bar grows from its middle
    render::fillRound(dc, D2D1::RectF(card.left + 14 * s, card.top + 26 * s - bar / 2, card.left + 17 * s, card.top + 26 * s + bar / 2), 1.5f * s,
                      render::color(theme.accent));
    size_t more = notices.size() > 1 ? notices.size() - 1 : 0; // cards waiting behind this one
    RECT title{(LONG)(card.left + 26 * s), (LONG)(card.top + 12 * s), (LONG)(card.right - (more ? 100 : 44) * s), (LONG)(card.top + 40 * s)};
    RECT body{(LONG)(card.left + 16 * s), (LONG)(card.top + 46 * s), (LONG)(card.right - 16 * s), (LONG)(card.bottom - 12 * s)};
    render::text(dc, write, notices.front().title, title, face, ui::font::Title * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(theme.fg, stage(.12f)));
    render::paragraph(dc, write, notices.front().text, body, face, ui::font::Paragraph * s, DWRITE_FONT_WEIGHT_NORMAL,
                      render::color(theme.fg, .8f * stage(.28f)));
    if (more) {
        RECT label{(LONG)(card.right - 100 * s), (LONG)(card.top + 12 * s), (LONG)(card.right - 44 * s), (LONG)(card.top + 40 * s)};
        render::text(dc, write, L"+" + std::to_wstring(more) + tr::pick(L" more", L" ещё"), label, face, ui::font::Caption * s,
                     DWRITE_FONT_WEIGHT_NORMAL, render::color(theme.fg, .6f * stage(.28f)), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    // Close glyph, highlighted under the cursor.
    float cx = card.right - 24 * s, cy = card.top + 24 * s, arm = 5 * s;
    if (closeHoverAmt > .01f) render::fillRound(dc, D2D1::RectF(cx - 13 * s, cy - 13 * s, cx + 13 * s, cy + 13 * s), ui::radius::Base * s,
                                                render::color(theme.fg, ui::alpha::Hover * closeHoverAmt));
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(render::color(theme.fg, .6f + .35f * closeHoverAmt), &brush);
    if (brush) {
        dc->DrawLine(D2D1::Point2F(cx - arm, cy - arm), D2D1::Point2F(cx + arm, cy + arm), brush, 1.5f * s);
        dc->DrawLine(D2D1::Point2F(cx - arm, cy + arm), D2D1::Point2F(cx + arm, cy - arm), brush, 1.5f * s);
    }
    render::release(brush);
    dc->PopLayer();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    balloonSurface.end();
    if (!balloonSurface.ok()) dropBitmaps();
    return true;
}
static LRESULT CALLBACK balloonProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    Activity active(host);
    if (m == WM_GETOBJECT)
        if (auto object = balloonAccess.object(a, b)) return object;
    if (m == a11y::ActionMessage) {
        a11y::Request request;
        if (!balloonAccess.request(a, b, request) || request.child != 1) return FALSE;
        if (request.action == a11y::Activate) dismissNotice(NIN_BALLOONHIDE);
        return TRUE;
    }
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(w, &ps);
            if (drawBalloon()) {
                EndPaint(w, &ps);
                return 0;
            }
            RECT r;
            GetClientRect(w, &r);
            FillRect(dc, &r, theme.brush);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, theme.fg);
            auto old = SelectObject(dc, theme.font);
            if (!notices.empty()) {
                RECT title{16, 12, r.right - 42, 42}, body{16, 48, r.right - 16, r.bottom - 12};
                DrawTextW(dc, notices.front().title.c_str(), -1, &title, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                DrawTextW(dc, notices.front().text.c_str(), -1, &body, DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            RECT close{r.right - 36, 8, r.right - 8, 36};
            DrawTextW(dc, L"×", 1, &close, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, old);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
            cardDown = true;
            if (!noticeLeaving) kick();
            return 0;
        case WM_LBUTTONUP: {
            RECT zone = closeZone(w);
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            cardDown = false;
            dismissNotice(PtInRect(&zone, pt) ? NIN_BALLOONHIDE : NIN_BALLOONUSERCLICK);
            return 0;
        }
        case WM_RBUTTONUP: { // a click with the right button sends the whole queue away (the centre keeps them)
            if (notices.size() > 1 && !noticeLeaving) notices.erase(notices.begin() + 1, notices.end());
            dismissNotice(NIN_BALLOONHIDE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            RECT zone = closeZone(w);
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            bool over = PtInRect(&zone, pt) != 0;
            if (over != closeHover) {
                closeHover = over;
                kick();
            }
            if (!cardHover && !noticeLeaving) { // the display time stops while the pointer rests on the card
                cardHover = true;
                noticeRemain = std::max<LONGLONG>(1500, noticeRemain - (LONGLONG)(GetTickCount64() - noticeStarted));
                KillTimer(w, 1);
                kick();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (closeHover) {
                closeHover = false;
                kick();
            }
            cardDown = false;
            if (cardHover) {
                cardHover = false;
                if (!noticeLeaving) { // and runs on, for at least a short while, when it leaves
                    noticeStarted = GetTickCount64();
                    SetTimer(w, 1, (UINT)noticeRemain, nullptr);
                    kick();
                }
            }
            return 0;
        case WM_ERASEBKGND: return balloonDirect ? 1 : DefWindowProcW(w, m, a, b);
        case WM_TIMER:
            if (a == 1) {
                dismissNotice(NIN_BALLOONTIMEOUT);
                return 0;
            }
            if (a == 2) {
                checkFocusEnd();
                // A card that had to wait for a fullscreen game or video on this screen (showNotice holds it back) has no event to wake it
                // when the game goes: with two monitors the core never enters game mode, so EV_GAME(0) does not come (owner, 20.11.2026).
                if (!noticeVisible && !notices.empty()) showNotice();
                return 0;
            }
            break;
        case WM_CLOSE: dismissNotice(NIN_BALLOONHIDE); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(w, m, a, b);
}
