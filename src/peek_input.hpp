#pragma once
// Part of peek.cpp: actions, scrolling, zoom and the window procedure
// ---- Actions and input ----------------------------------------------------------------------------------------------------
static void openCurrent() {
    if (currentPath.empty()) return;
    // through Explorer when it runs, so the opened program is not our child (explorer_launch.hpp)
    if (!launchNow(nullptr, currentPath)) ShellExecuteW(nullptr, L"open", currentPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    startClose();
}
static void copyPath() {
    if (currentPath.empty() || !OpenClipboard(window)) return;
    EmptyClipboard();
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (currentPath.size() + 1) * sizeof(wchar_t))) {
        if (auto p = (wchar_t*)GlobalLock(h)) {
            memcpy(p, currentPath.c_str(), (currentPath.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(h);
            if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
        } else
            GlobalFree(h);
    }
    CloseClipboard();
}
static void scrollBy(int lines) {
    if (content.kind == Kind::Pdf && content.pages > 1) { // arrows turn the pages
        UINT32 target = (UINT32)std::clamp<long long>((long long)content.page + (lines > 0 ? 1 : -1) * std::max(1, std::abs(lines) > 50 ? 1000000 : 1), 0, (long long)content.pages - 1);
        if (target != content.page) {
            pdfPage = target;
            zoom = 1.0;
            panX = panY = 0.f;
            requestLoad(currentPath);
        }
        return;
    }
    if (!content.lines.empty()) scrollLine = std::clamp(scrollLine + lines, 0, std::max(0, (int)content.lines.size() - 1));
    else if (content.kind == Kind::Folder || content.kind == Kind::Archive) scrollRow = std::clamp(scrollRow + lines, 0, std::max(0, (int)content.entries.size() - 1));
    InvalidateRect(window, nullptr, FALSE);
}
static void zoomBy(double factor) {
    if (content.pixels.empty()) return;
    zoom = std::clamp(zoom * factor, 0.25, 8.0);
    if (zoom <= 1.0) panX = panY = 0.f;
    InvalidateRect(window, nullptr, FALSE);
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
                tick();
            }
            return 0;
        case WM_LOADED: {
            auto& state = loadState();
            std::lock_guard<std::mutex> guard(state.lock);
            if (state.haveReady) {
                content = std::move(state.ready);
                state.haveReady = false;
                render::release(picture);
                pictureOwner = {};
                if (content.kind == Kind::Media && !content.failed) {
                    mediaPending = player.open(currentPath, w, WM_MEDIA, !audioFile());
                    mediaFailed = !mediaPending;
                }
                contentAmount = ui::reducedMotion() ? 1.f : 0.f;
                fitToContent(true);
                wake();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MEDIA: {
            if (a == MF_MEDIA_ENGINE_EVENT_CANPLAY && mediaPending) {
                mediaPending = false;
                player.play();
            } else if (a == MF_MEDIA_ENGINE_EVENT_ERROR)
                mediaFailed = true;
            wake();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_COPYDATA: { // a second start: the same file closes the window, another one switches to it
            auto data = (COPYDATASTRUCT*)b;
            if (data && data->lpData && data->cbData >= sizeof(wchar_t)) {
                std::wstring path((const wchar_t*)data->lpData, data->cbData / sizeof(wchar_t));
                while (!path.empty() && path.back() == L'\0') path.pop_back();
                if (!_wcsicmp(path.c_str(), currentPath.c_str())) startClose();
                else if (!path.empty()) show(path);
            }
            return TRUE;
        }
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pinBox = pinRect();
            auto rotBox = rotateRect();
            auto open = openRect();
            bool overClose = PtInRect(&close, p) != 0;
            bool overMax = PtInRect(&maxBox, p) != 0;
            bool overPin = PtInRect(&pinBox, p) != 0;
            bool overRot = (rotBox.right > rotBox.left) && (PtInRect(&rotBox, p) != 0);
            bool overOpen = PtInRect(&open, p) != 0;
            if (overClose != closeHot || overMax != maxHot || overPin != pinHot || overRot != rotateHot || overOpen != openHot) {
                closeHot = overClose; maxHot = overMax; pinHot = overPin; rotateHot = overRot; openHot = overOpen;
                wake();
            }
            bool overPlay = partAt(p) == Part::Play;
            if (overPlay != playHot) {
                playHot = overPlay;
                wake();
            }
            bool overMute = partAt(p) == Part::Mute, overSeek = partAt(p) == Part::Seek, overVolume = partAt(p) == Part::Volume;
            if (muteHot != overMute || seekHot != overSeek || volumeHot != overVolume) {
                muteHot = overMute; seekHot = overSeek; volumeHot = overVolume;
                wake();
            }
            if (seekDrag) seekTo(p.x);
            if (volumeDrag) volumeTo(p.x);
            if (dragging && (a & MK_LBUTTON)) {
                panX += (float)(p.x - dragFrom.x);
                panY += (float)(p.y - dragFrom.y);
                dragFrom = p;
                InvalidateRect(w, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            closeHot = maxHot = pinHot = rotateHot = openHot = playHot = false;
            muteHot = seekHot = volumeHot = false;
            press.up();
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pinBox = pinRect();
            auto rotBox = rotateRect();
            auto open = openRect();
            auto part = partAt(p);
            if (PtInRect(&close, p)) {
                press.down(6);
                SetCapture(w);
                wake();
            } else if (PtInRect(&maxBox, p)) {
                press.down(5);
                SetCapture(w);
                wake();
            } else if (PtInRect(&pinBox, p)) {
                press.down(2);
                SetCapture(w);
                wake();
            } else if (rotBox.right > rotBox.left && PtInRect(&rotBox, p)) {
                press.down(7);
                SetCapture(w);
                wake();
            } else if (PtInRect(&open, p)) {
                press.down(1);
                SetCapture(w);
                wake();
            } else if (part == Part::Play) {
                press.down(3);
                SetCapture(w);
                wake();
            } else if (part == Part::Mute) {
                press.down(4);
                SetCapture(w);
                wake();
            } else if (part == Part::Seek) {
                seekDrag = true;
                SetCapture(w);
                seekTo(p.x);
            } else if (part == Part::Volume) {
                volumeDrag = true;
                SetCapture(w);
                volumeTo(p.x);
            } else if (RECT barRect = mediaBar().whole; showControls() && content.pixels.size() && !PtInRect(&barRect, p) && p.y > px(HeaderH) && p.y < panelHeight) {
                player.toggle(); // a click on the picture
                wake();
            } else if (zoom > 1.0 && !content.pixels.empty()) {
                dragging = true;
                dragFrom = p;
                SetCapture(w);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            bool held = press.held; // ReleaseCapture lets go of the press at once: read it first
            int key = press.key;
            press.up();
            if (volumeDrag) saveAudio(); // the level is kept for the next preview
            dragging = seekDrag = volumeDrag = false;
            if (GetCapture() == w) ReleaseCapture();
            wake();
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pin = pinRect();
            auto rot = rotateRect();
            auto open = openRect();
            if (held && key == 6 && PtInRect(&close, p)) startClose();
            if (held && key == 5 && PtInRect(&maxBox, p)) toggleMaximize();
            if (held && key == 2 && PtInRect(&pin, p)) setPinned(!pinned);
            if (held && key == 7 && rot.right > rot.left && PtInRect(&rot, p)) rotateBy(90);
            if (held && key == 1 && PtInRect(&open, p)) openCurrent();
            if (held && key == 3 && partAt(p) == Part::Play) player.toggle();
            if (held && key == 4 && partAt(p) == Part::Mute) { player.setMuted(!player.muted()); saveAudio(); }
            return 0;
        }
        case WM_CAPTURECHANGED:
            press.up();
            if (volumeDrag) saveAudio();
            dragging = seekDrag = volumeDrag = false;
            wake();
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(a);
            if (showControls() && !(GET_KEYSTATE_WPARAM(a) & MK_CONTROL)) {
                changeVolume(delta > 0 ? 0.05 : -0.05);
            } else if ((GET_KEYSTATE_WPARAM(a) & MK_CONTROL) && !content.pixels.empty()) {
                zoomBy(delta > 0 ? 1.15 : 1 / 1.15);
            } else {
                scrollBy(delta > 0 ? -3 : 3);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            switch (a) {
                case VK_ESCAPE:
                case VK_SPACE: startClose(); break;
                case 'P':
                    if (a == closeKey) startClose();
                    else setPinned(!pinned);
                    InvalidateRect(w, nullptr, FALSE);
                    break;
                case 'R':
                    if (GetKeyState(VK_SHIFT) < 0) rotateBy(-90);
                    else rotateBy(90);
                    break;
                case 'F':
                case VK_F11:
                    toggleMaximize();
                    break;
                case VK_RETURN: openCurrent(); break;
                case VK_LEFT: step(-1); break;
                case VK_RIGHT: step(1); break;
                case VK_UP:
                    if (ctrl && showControls()) changeVolume(.05);
                    else step(-1);
                    break;
                case VK_DOWN:
                    if (ctrl && showControls()) changeVolume(-.05);
                    else step(1);
                    break;
                case 'K':
                    if (showControls()) player.toggle(), wake();
                    break;
                case 'J':
                    if (showControls()) player.seek(player.position() - (GetKeyState(VK_SHIFT) < 0 ? 30 : 5)), wake();
                    break;
                case 'L':
                    if (showControls()) player.seek(player.position() + (GetKeyState(VK_SHIFT) < 0 ? 30 : 5)), wake();
                    break;
                case 'M':
                    if (showControls()) player.setMuted(!player.muted()), saveAudio(), InvalidateRect(w, nullptr, FALSE);
                    break;
                case VK_PRIOR: scrollBy(-(content.lines.empty() ? visibleRows() : visibleLines()) + 1); break;
                case VK_NEXT: scrollBy((content.lines.empty() ? visibleRows() : visibleLines()) - 1); break;
                case VK_HOME: scrollBy(-100000); break;
                case VK_END: scrollBy(100000); break;
                case VK_ADD:
                case VK_OEM_PLUS: zoomBy(1.25); break;
                case VK_SUBTRACT:
                case VK_OEM_MINUS: zoomBy(0.8); break;
                case '0': zoom = 1.0; panX = panY = 0.f; InvalidateRect(w, nullptr, FALSE); break;
                case 'C':
                    if (ctrl) copyPath();
                    break;
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated && !pinned) startClose(); // a pinned preview stays where it is
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_NCCALCSIZE:
            if (a) return 0; // no frame: the whole window is the client area, the thick frame only gives the resize borders
            break;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT r;
            GetWindowRect(w, &r);
            if (!maximized) {
                int edge = px(6);
                bool left = p.x < r.left + edge, right = p.x >= r.right - edge, top = p.y < r.top + edge, bottom = p.y >= r.bottom - edge;
                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }
            POINT inside{p.x - r.left, p.y - r.top};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pin = pinRect();
            auto open = openRect();
            if (inside.y < px(HeaderH) && !PtInRect(&close, inside) && !PtInRect(&maxBox, inside) && !PtInRect(&pin, inside) && !PtInRect(&open, inside)) {
                return HTCAPTION; // the header drags the window
            }
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            RECT r;
            GetWindowRect(w, &r);
            POINT inside{p.x - r.left, p.y - r.top};
            auto close = closeRect();
            auto maxBox = maxRect();
            auto pin = pinRect();
            auto open = openRect();
            if (inside.y < px(HeaderH) && !PtInRect(&close, inside) && !PtInRect(&maxBox, inside) && !PtInRect(&pin, inside) && !PtInRect(&open, inside)) {
                toggleMaximize();
            }
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto info = (MINMAXINFO*)b;
            info->ptMinTrackSize.x = px(400);
            info->ptMinTrackSize.y = px(220);
            return 0;
        }
        case WM_SIZE:
            if (a != SIZE_MINIMIZED) {
                panelWidth = LOWORD(b);
                panelHeight = HIWORD(b);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_ENTERSIZEMOVE:
            sizing = true;
            return 0;
        case WM_EXITSIZEMOVE: {
            sizing = false;
            RECT r;
            GetWindowRect(w, &r);
            placement.x = r.left;
            placement.y = r.top;
            panelWidth = r.right - r.left;
            panelHeight = r.bottom - r.top;
            frameShown = flyouts::Shown{}; // what was given to Windows is stale now
            writeConfigValue(configPath.c_str(), L"peek", L"width", std::to_wstring(MulDiv(panelWidth, 96, dpi)).c_str());
            writeConfigValue(configPath.c_str(), L"peek", L"height", std::to_wstring(MulDiv(panelHeight, 96, dpi)).c_str());
            return 0;
        }
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            player.close();
            frames.stop();
            render::release(picture);
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}