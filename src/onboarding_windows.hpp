#pragma once
// Part of onboarding.cpp: window procedures, search box, buttons and arrow keys (included inside the anonymous namespace)
// ---- windows ----------------------------------------------------------------------------------------------------------
LRESULT drawItem(LPARAM b) {
    auto draw = (DRAWITEMSTRUCT*)b;
    auto& buttonTarget = buttonTargets[draw->CtlID];
    buttonTarget.software = true;
    auto rt = buttonTarget.begin(device, draw->hwndItem);
    if (!rt) return TRUE;
    rt->PushAxisAlignedClip(render::rect(draw->rcItem), D2D1_ANTIALIAS_MODE_ALIASED);
    drawButton(rt, (int)draw->CtlID, draw->rcItem, (draw->itemState & ODS_FOCUS) != 0);
    rt->PopAxisAlignedClip();
    buttonTarget.end();
    return TRUE;
}
// Both child views forward what their buttons send to the same handlers.
LRESULT common(UINT m, WPARAM a, LPARAM b, bool& handled) {
    handled = true;
    switch (m) {
        case WM_DRAWITEM: return drawItem(b);
        case WM_COMMAND:
            if (HIWORD(a) == BN_CLICKED) {
                command(LOWORD(a));
                return 0;
            }
            if (HIWORD(a) == BN_SETFOCUS && isSetting(LOWORD(a))) ensureVisible((HWND)b);
            return 0;
        case WM_ERASEBKGND: return 1;
    }
    handled = false;
    return 0;
}
// The wheel moves the goal; the frame pump glides the view to it (at once with reduced motion).
void scrollBy(float& goal, int& scroll, int content, HWND view, int delta, void (*place)()) {
    RECT r{};
    GetClientRect(view, &r);
    goal = (float)clampScroll((int)lroundf(goal) + delta, content, r.bottom);
    if (ui::reducedMotion()) {
        if ((int)goal != scroll) {
            scroll = (int)goal;
            place();
        }
    } else
        wake();
}
LRESULT CALLBACK navProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    bool handled = false;
    auto result = common(m, a, b, handled);
    if (handled) return result;
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = navTarget.begin(device, w)) {
                paintNav(rt);
                navTarget.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: scrollBy(navGoal, navScroll, navContent, w, -GET_WHEEL_DELTA_WPARAM(a) * px(60) / WHEEL_DELTA, placeNav); return 0;
        case WM_SIZE: InvalidateRect(w, nullptr, FALSE); break;
    }
    return DefWindowProcW(w, m, a, b);
}
LRESULT CALLBACK bodyProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    bool handled = false;
    auto result = common(m, a, b, handled);
    if (handled) return result;
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = bodyTarget.begin(device, w)) {
                paintBody(rt);
                bodyTarget.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: scrollBy(bodyGoal, bodyScroll, bodyContent, w, -GET_WHEEL_DELTA_WPARAM(a) * px(60) / WHEEL_DELTA, placeBody); return 0;
        case WM_SIZE:
            if (window) layoutBody();
            break;
        // The section tiles of the welcome page: highlight under the mouse, open the section on release (press rule).
        case WM_MOUSEMOVE: {
            POINT at{(short)LOWORD(b), (short)HIWORD(b) + bodyScroll};
            int hot = -1;
            if (page == WelcomePage)
                for (auto& [box, target] : tiles)
                    if (PtInRect(&box, at)) hot = target;
            if (hot != tileHot) {
                tileHot = hot;
                wake();
            }
            if (tileDown >= 0) { // held: the tile is pressed only while the pointer is over it
                if (hot == tileDown && !tilePress.held) tilePress.down(tileDown);
                else if (hot != tileDown && tilePress.held) tilePress.up();
                wake();
            }
            if (hot >= 0) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
                TrackMouseEvent(&track);
            }
            break;
        }
        case WM_MOUSELEAVE:
            if (tileHot >= 0) {
                tileHot = -1;
                wake();
            }
            break;
        case WM_LBUTTONDOWN:
            if (tileHot >= 0 && page == WelcomePage) {
                tileDown = tileHot;
                tilePress.down(tileDown);
                SetCapture(w);
                wake();
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            if (tileDown >= 0) {
                tileDown = -1;
                tilePress.up();
                wake();
            }
            break;
        case WM_SETCURSOR:
            if (tileHot >= 0 && LOWORD(b) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONUP:
            if (tileDown >= 0) {
                int target = tileHot == tileDown && page == WelcomePage ? tileDown : -1;
                tileDown = -1;
                tilePress.up();
                ReleaseCapture();
                if (target >= 0) {
                    tileHot = -1;
                    showPage(target);
                } else
                    wake();
                return 0;
            }
            break;
    }
    return DefWindowProcW(w, m, a, b);
}
LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    bool handled = false;
    if (m == WM_COMMAND && LOWORD(a) == Search) {
        if (HIWORD(a) == EN_CHANGE) {
            wchar_t value[128]{};
            GetWindowTextW(searchBox, value, 128);
            query = value;
            navScroll = 0;
            rebuildNav();
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    if (m != WM_ERASEBKGND) {
        auto result = common(m, a, b, handled);
        if (handled) return result;
    }
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            if (auto rt = mainTarget.begin(device, w)) {
                paintMain(rt);
                mainTarget.end();
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case CaptureMessage: return captureUi();
        case SettingMessage: activate((int)a, (int)b); return 0;
        case FrameMessage: {
            frames.ack();
            double now = vsync::nowMs();
            float dt = (float)std::clamp((now - (lastFrame ? lastFrame : now)) / 1000.0, 0.0, .05);
            lastFrame = now;
            bool red = ui::reducedMotion(), moving = false, redraw = false;
            if (fade < 1.f) {
                moving |= ui::approach(fade, 1.f, dt, ui::time::Slow);
                redraw = true;
                if (buttonsHeld && fade >= .25f) { // the old page is mostly gone: the setting controls come in with the new one
                    buttonsHeld = false;
                    placeBody();
                }
                if (fade >= 1.f) {
                    buttonsHeld = false;
                    releaseOld();
                    placeBody();
                }
                for (int j = 0; j < (int)fields.size(); ++j) InvalidateRect(buttons[SettingBase + j], nullptr, FALSE);
            }
            for (int p = 0; p < pageCount() && p < 64; ++p) { // the chosen row of the list, the hover of the tiles
                float before = navAmount[p];
                moving |= ui::approach(navAmount[p], p == page ? 1.f : 0.f, dt, ui::time::Hover);
                if (navAmount[p] != before) InvalidateRect(buttons[NavBase + p], nullptr, FALSE);
                before = tileAmount[p];
                moving |= ui::approach(tileAmount[p], tileHot == p ? 1.f : 0.f, dt, ui::time::Hover);
                redraw |= tileAmount[p] != before;
            }
            if (tilePress.active()) {
                moving |= tilePress.step(dt, red);
                redraw = true;
            }
            auto glide = [&](float goal, int& pos, void (*place)()) {
                float diff = goal - pos;
                if (std::fabs(diff) < 1.f) return false;
                int step = red ? (int)diff : (int)lroundf(diff * (1.f - expf(-dt / .06f)));
                if (!step) step = diff > 0 ? 1 : -1;
                pos += step;
                place();
                return true;
            };
            if (glide(bodyGoal, bodyScroll, placeBody)) moving = true;
            if (glide(navGoal, navScroll, placeNav)) moving = true;
            if (redraw) InvalidateRect(bodyView, nullptr, FALSE);
            if (!moving) {
                frames.enable(false);
                lastFrame = 0;
            }
            return 0;
        }
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)a, style.fg);
            SetBkColor((HDC)a, style.field);
            return (LRESULT)controlBrush;
        case WM_SIZE: {
            // A resize arrives in bursts (a tiling glide, a drag of the border) and each full layout measures the whole page: at most one in 50 ms,
            // the last size is always laid out by the timer. The picture the fade-in was drawn from is of the old size.
            static ULONGLONG lastLayout = 0;
            render::release(revealBitmap);
            ULONGLONG now = GetTickCount64();
            if (!lastLayout || now - lastLayout >= 50) {
                lastLayout = now;
                KillTimer(w, 3);
                arrange();
            } else
                SetTimer(w, 3, 50, nullptr);
            return 0;
        }
        case WM_THEMECHANGED:
            retheme();
            arrange();
            return 0;
        case WM_DPICHANGED: {
            style.init(config.c_str(), HIWORD(a));
            if (controlFont) DeleteObject(controlFont);
            controlFont = CreateFontW(-px(ui::font::Text), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
            SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
            auto rect = (RECT*)b;
            SetWindowPos(w, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
            arrange();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto limits = (MINMAXINFO*)b;
            MONITORINFO work{sizeof(work)};
            GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &work), workarea::trimPanels(work); // never taller than the screen: the buttons stay reachable (R2)
            limits->ptMinTrackSize = {std::min((LONG)px(900), (work.rcWork.right - work.rcWork.left) - (LONG)px(24)),
                                      std::min((LONG)px(600), (work.rcWork.bottom - work.rcWork.top) - (LONG)px(24))};
            return 0;
        }
        case WM_TIMER:
            if (a == 1) {
                if (parent && WaitForSingleObject(parent, 0) != WAIT_TIMEOUT) DestroyWindow(w);
                checkConfigChanged();
            } else if (a == 3) {
                KillTimer(w, 3);
                arrange();
            }
            return 0;
        case WM_CLOSE: DestroyWindow(w); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// A BUTTON erases itself white before WM_DRAWITEM; moved while scrolling that shows as a flash.
LRESULT CALLBACK noErase(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    return m == WM_ERASEBKGND ? 1 : DefSubclassProc(w, m, a, b);
}
// The cue text of the search box: the system one (EM_SETCUEBANNER) needs a manifest this exe does not have.
LRESULT CALLBACK searchProc(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    LRESULT result = DefSubclassProc(w, m, a, b);
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(w, nullptr, TRUE);
    if (m == WM_PAINT && !GetWindowTextLengthW(w) && GetFocus() != w) {
        HDC dc = GetDC(w);
        RECT r{};
        GetClientRect(w, &r);
        SelectObject(dc, controlFont);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ui::blend(style.field, style.fg, 50));
        auto cue = pick(L"Find a feature", L"Найти возможность");
        DrawTextW(dc, cue.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        ReleaseDC(w, dc);
    }
    return result;
}
HWND makeButton(HWND owner, int id, HINSTANCE instance) {
    auto h = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW | BS_NOTIFY, 0, 0, 1, 1, owner, (HMENU)(INT_PTR)id, instance, nullptr);
    ui::NativeButton::attach(h);
    SetWindowSubclass(h, noErase, 2, 0);
    buttons[id] = h;
    return h;
}
// Arrow keys: up and down walk the page list, left and right change a number.
bool arrowKey(const MSG& msg) {
    int id = GetDlgCtrlID(msg.hwnd);
    auto it = buttons.find(id);
    if (it == buttons.end() || it->second != msg.hwnd) return false;
    if (id >= NavBase && id < NavBase + pageCount() && (msg.wParam == VK_UP || msg.wParam == VK_DOWN)) {
        std::vector<int> order;
        for (auto& e : nav)
            if (e.page >= 0) order.push_back(NavBase + e.page);
        auto at = std::find(order.begin(), order.end(), id);
        if (at == order.end()) return true;
        int target = msg.wParam == VK_UP ? (at == order.begin() ? *at : *(at - 1)) : (at + 1 == order.end() ? *at : *(at + 1));
        SetFocus(buttons[target]);
        return true;
    }
    if (isSetting(id) && (size_t)(id - SettingBase) < fields.size()) {
        auto& f = *fields[id - SettingBase];
        if (f.kind == preferences::Kind::Number && (msg.wParam == VK_LEFT || msg.wParam == VK_DOWN || msg.wParam == VK_RIGHT || msg.wParam == VK_UP)) {
            activate(id, msg.wParam == VK_LEFT || msg.wParam == VK_DOWN ? -1 : 1);
            return true;
        }
        if (f.kind == preferences::Kind::Choice && msg.wParam == VK_DOWN) {
            activate(id, 0);
            return true;
        }
    }
    return false;
}