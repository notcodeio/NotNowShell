#pragma once
// Part of peek.cpp: drawing: icons, player controls, body, content and the frame tick
// ---- Drawing -------------------------------------------------------------------------------------------------------------
static bool iconFontPresent(IDWriteFactory* write) {
    static int state = -1;
    if (state < 0) {
        state = 0;
        IDWriteFontCollection* fonts = nullptr;
        BOOL found = FALSE;
        UINT32 index = 0;
        if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
            if (SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &found)) && found) state = 1;
            fonts->Release();
        }
    }
    return state == 1;
}
static void icon(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    if (!iconFontPresent(c.write)) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, L"Segoe Fluent Icons", size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static wchar_t glyphOf(Kind kind) {
    switch (kind) {
        case Kind::Image: return 0xEB9F;
        case Kind::Text: return 0xE943;
        case Kind::Pdf: return 0xEA90;
        case Kind::Folder: return 0xE8B7;
        case Kind::Document: return 0xE8A5;
        case Kind::Media: return 0xE714;
        case Kind::Archive: return 0xF012;
        default: return 0xE8A5;
    }
}
static COLORREF warm() { return style.warning; } // the theme's warning colour (readable on its background, high contrast too)
static COLORREF tokenColor(peek::Token t) {
    switch (t) {
        case peek::Token::Keyword: return style.accent;
        case peek::Token::String: return warm();
        case peek::Token::Number: return ui::blend(warm(), style.fg, 25);
        case peek::Token::Comment: return ui::blend(style.bg, style.fg, 45);
        default: return style.fg;
    }
}
static const wchar_t* monoFace(IDWriteFactory* write) {
    static std::wstring chosen; // `[appearance] monoFont=` when installed, else Cascadia Mono, else Consolas
    if (!chosen.empty()) return chosen.c_str();
    chosen = L"Consolas";
    IDWriteFontCollection* fonts = nullptr;
    if (SUCCEEDED(write->GetSystemFontCollection(&fonts, FALSE))) {
        auto installed = [&](const std::wstring& name) {
            BOOL found = FALSE;
            UINT32 index = 0;
            return !name.empty() && SUCCEEDED(fonts->FindFamilyName(name.c_str(), &index, &found)) && found;
        };
        auto wanted = ini(configPath.c_str(), L"appearance", L"monoFont", L"");
        if (installed(wanted)) chosen = wanted;
        else if (installed(L"Cascadia Mono")) chosen = L"Cascadia Mono";
        fonts->Release();
    }
    return chosen.c_str();
}
static int visibleLines() {
    float s = style.s;
    return std::max(1, (int)((bodyRect().bottom - bodyRect().top - 16 * s) / (19 * s)));
}
static int visibleRows() { return std::max<int>(1, (int)(bodyRect().bottom - bodyRect().top - px(16)) / px(34)); }
static void saveAudio() {
    writeConfigValue(configPath.c_str(), L"peek", L"volume", std::to_wstring((int)lround(player.volume() * 100)).c_str());
    writeConfigValue(configPath.c_str(), L"peek", L"muted", player.muted() ? L"1" : L"0");
}
static void changeVolume(double delta) {
    player.setVolume(player.volume() + delta);
    if (player.muted() && delta > 0) player.setMuted(false);
    saveAudio();
    InvalidateRect(window, nullptr, FALSE);
}
// ---- Player controls ----------------------------------------------------------------------------------------------------
enum class Part { None, Play, Seek, Mute, Volume };
static bool showControls() { return content.kind == Kind::Media && player.active() && !mediaFailed; }
struct Bar {
    RECT whole, play, seek, mute, volume;
};
static Bar mediaBar() {
    auto body = bodyRect();
    Bar b{};
    int h = px(44), margin = px((int)ui::space::Medium), side = px((int)ui::space::Medium);
    b.whole = RECT{body.left + side, body.bottom - h - margin, body.right - side, body.bottom - margin};
    int wholeW = b.whole.right - b.whole.left;
    int mid = (b.whole.top + b.whole.bottom) / 2, pad = px(8);
    b.play = RECT{b.whole.left + pad, mid - px(16), b.whole.left + pad + px(32), mid + px(16)};
    int volW = wholeW < px(380) ? px(52) : px(70);
    b.volume = RECT{b.whole.right - pad - volW, mid - px(10), b.whole.right - pad, mid + px(10)};
    b.mute = RECT{b.volume.left - px(30), mid - px(14), b.volume.left - px(6), mid + px(14)};
    b.seek = RECT{b.play.right + px(60), mid - px(10), b.mute.left - px(50), mid + px(10)};
    return b;
}
static Part partAt(POINT p) {
    if (!showControls()) return Part::None;
    auto b = mediaBar();
    if (PtInRect(&b.play, p)) return Part::Play;
    if (PtInRect(&b.mute, p)) return Part::Mute;
    RECT seekZone{b.seek.left - px(4), b.seek.top - px(6), b.seek.right + px(4), b.seek.bottom + px(6)};
    RECT volumeZone{b.volume.left - px(4), b.volume.top - px(6), b.volume.right + px(4), b.volume.bottom + px(6)};
    if (PtInRect(&seekZone, p)) return Part::Seek;
    if (PtInRect(&volumeZone, p)) return Part::Volume;
    return Part::None;
}
static std::wstring clock(double seconds) {
    int total = (int)(seconds + .5), h = total / 3600, m = total / 60 % 60, s = total % 60;
    wchar_t text[24];
    if (h) swprintf(text, 24, L"%d:%02d:%02d", h, m, s);
    else swprintf(text, 24, L"%d:%02d", m, s);
    return text;
}
static void seekTo(int x) {
    auto b = mediaBar();
    double fraction = std::clamp((double)(x - b.seek.left) / std::max<long>(1, b.seek.right - b.seek.left), 0.0, 1.0);
    player.seek(fraction * player.duration());
    wake();
}
static void volumeTo(int x) {
    auto b = mediaBar();
    player.setVolume((double)(x - b.volume.left) / std::max<long>(1, b.volume.right - b.volume.left));
    if (player.muted()) player.setMuted(false);
    wake();
    InvalidateRect(window, nullptr, FALSE);
}
static void drawControls(const ui::Canvas& c) {
    float s = style.s;
    auto b = mediaBar();
    c.fill(render::rect(b.whole), ui::radius::Card, render::color(style.bg, .90f)); // floating card over video
    c.stroke(render::rect(b.whole), ui::radius::Card, c.fg(ui::alpha::Border));
    float cy = (b.whole.top + b.whole.bottom) / 2.f;
    auto play = ui::pressedBox(render::rect(b.play), press.of(3), s);
    c.fill(play, ui::radius::Button, c.accent(.9f + .1f * playAmount));
    ui::pressShade(c, play, ui::radius::Button, press.of(3));
    if (player.playing()) {
        float barW = 3.2f * s;
        float barH = 12.0f * s;
        float gap = 3.5f * s;
        float pcx = (play.left + play.right) / 2.f;
        float pcy = cy;
        D2D1_RECT_F bar1 = {pcx - gap / 2.f - barW, pcy - barH / 2.f, pcx - gap / 2.f, pcy + barH / 2.f};
        D2D1_RECT_F bar2 = {pcx + gap / 2.f, pcy - barH / 2.f, pcx + gap / 2.f + barW, pcy + barH / 2.f};
        c.fill(bar1, 1.2f * s, c.onAccent());
        c.fill(bar2, 1.2f * s, c.onAccent());
    } else {
        icon(c, 0xE768, (play.left + play.right) / 2.f, cy, 14 * s, c.onAccent());
    }
    double total = player.duration(), now = player.position();
    RECT time{(LONG)(b.play.right + px(8)), (LONG)(cy - px(10)), (LONG)(b.seek.left - px(4)), (LONG)(cy + px(10))};
    c.text(clock(now), time, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.8f));
    if (b.seek.right > b.seek.left) {
        auto track = D2D1::RectF((float)b.seek.left, cy - 2 * s, (float)b.seek.right, cy + 2 * s);
        float done = total > 0 ? (float)std::clamp(now / total, 0.0, 1.0) : 0.f;
        seekState.disabled = total <= 0;
        ui::slider(c, track, done, seekState);
    }
    if (total > 0 && b.mute.left - px(4) > b.seek.right + px(8)) {
        RECT length{(LONG)(b.seek.right + px(8)), (LONG)(cy - px(10)), (LONG)(b.mute.left - px(4)), (LONG)(cy + px(10))};
        c.text(clock(total), length, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    }
    float level = player.muted() ? 0.f : (float)player.volume();
    auto mute = ui::pressedBox(render::rect(b.mute), press.of(4), s);
    c.fill(mute, ui::radius::Button, c.fg(ui::alpha::Hover * muteAmount));
    ui::pressShade(c, mute, ui::radius::Button, press.of(4));
    icon(c, level <= 0.f ? 0xE74F : level < .4f ? 0xE993 : 0xE767, (b.mute.left + b.mute.right) / 2.f, cy, 15 * s, c.fg(.85f));
    auto vt = D2D1::RectF((float)b.volume.left, cy - 2 * s, (float)b.volume.right, cy + 2 * s);
    volumeState.muted = player.muted() ? 1.f : 0.f;
    ui::slider(c, vt, level, volumeState);
}
static void drawBody(const ui::Canvas& c, ID2D1RenderTarget* rt) {
    float s = style.s;
    auto body = bodyRect();
    auto box = D2D1::RectF((float)body.left, (float)body.top, (float)body.right, (float)body.bottom);
    rt->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (content.failed && content.pixels.empty()) {
        icon(c, glyphOf(content.kind), (box.left + box.right) / 2, (box.top + box.bottom) / 2 - 18 * s, 30 * s, c.fg(.45f));
        RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 + 6 * s), (LONG)box.right, (LONG)box.bottom};
        c.text(content.note, note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
    } else if (!content.pixels.empty()) {
        if (!pictureOwner.is(rt)) {
            render::release(picture);
            pictureOwner.take(rt);
        }
        if (!picture)
            rt->CreateBitmap(D2D1::SizeU((UINT)content.width, (UINT)content.height), content.pixels.data(), (UINT)content.width * 4,
                             D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f), &picture);
        if (picture) {
            float boxW = box.right - box.left, boxH = box.bottom - box.top;
            int effW = (rotationAngle % 180 == 0) ? content.width : content.height;
            int effH = (rotationAngle % 180 == 0) ? content.height : content.width;
            double scale = content.thumbnail ? std::min((double)boxW / effW, (double)boxH / effH) * (zoom > 1 ? zoom : 1.0)
                                             : peek::fitScale(effW, effH, (int)boxW, (int)boxH, zoom);
            if (content.kind != Kind::Media && content.thumbnail && scale > 1.0 && zoom <= 1.0) scale = std::min(scale, 1.0);
            float rawW = (float)(content.width * scale), rawH = (float)(content.height * scale);
            float cx = (box.left + box.right) / 2.f + panX, cy = (box.top + box.bottom) / 2.f + panY;
            auto mode = scale < 1.0 ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
            if (rotationAngle != 0) {
                D2D1_MATRIX_3X2_F oldXf;
                rt->GetTransform(&oldXf);
                auto localDest = D2D1::RectF(-rawW / 2.f, -rawH / 2.f, rawW / 2.f, rawH / 2.f);
                auto xf = D2D1::Matrix3x2F::Rotation((float)rotationAngle, D2D1::Point2F(0.f, 0.f)) *
                          D2D1::Matrix3x2F::Translation(cx, cy);
                rt->SetTransform(xf * oldXf);
                rt->DrawBitmap(picture, localDest, std::clamp(contentAmount, 0.f, 1.f), mode);
                rt->SetTransform(oldXf);
            } else {
                auto dest = D2D1::RectF(cx - rawW / 2.f, cy - rawH / 2.f, cx + rawW / 2.f, cy + rawH / 2.f);
                if (content.kind == Kind::Pdf && !content.thumbnail) c.fill(dest, 2, D2D1::ColorF(1.f, 1.f, 1.f, std::clamp(contentAmount, 0.f, 1.f)));
                rt->DrawBitmap(picture, dest, std::clamp(contentAmount, 0.f, 1.f), mode);
            }
        }
    } else if (content.kind == Kind::Media) {
        icon(c, audioFile() ? 0xE8D6 : 0xE714, (box.left + box.right) / 2, (box.top + box.bottom) / 2 - 40 * s, 42 * s, c.fg(.4f));
        if (mediaFailed) {
            RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 + 4 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"Windows can't play this file here. Enter opens it in your player.", L"Windows не может проиграть этот файл здесь. Enter откроет его в вашем проигрывателе."), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    } else if (!content.lines.empty()) {
        auto face = monoFace(c.write);
        float size = 12.5f * s, lineH = 19 * s, charW = ui::measure(c.write, L"0", face, size);
        int digits = (int)std::to_wstring(content.lines.size()).size();
        float gutter = (digits + 1) * charW + 18 * s, y = box.top + 6 * s;
        int total = (int)content.lines.size(), first = std::clamp(scrollLine, 0, std::max(0, total - 1));
        for (int i = first; i < total && y < box.bottom; ++i, y += lineH) {
            RECT number{(LONG)(box.left + 8 * s), (LONG)y, (LONG)(box.left + gutter - 8 * s), (LONG)(y + lineH)};
            render::text(rt, c.write, std::to_wstring(i + 1), number, face, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(ui::blend(style.bg, style.fg, 35)), DWRITE_TEXT_ALIGNMENT_TRAILING);
            const auto& line = content.lines[i];
            for (auto& span : content.spans[i]) {
                if (span.start >= line.size()) continue;
                auto part = line.substr(span.start, span.length);
                RECT r{(LONG)(box.left + gutter + span.start * charW), (LONG)y, (LONG)box.right, (LONG)(y + lineH)};
                if (r.left > box.right) break;
                render::text(rt, c.write, part, r, face, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(tokenColor(span.token), std::clamp(contentAmount, 0.f, 1.f)));
            }
        }
        if (content.truncated && first + visibleLines() >= total) {
            RECT note{(LONG)(box.left + gutter), (LONG)(box.bottom - 26 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"… the first 64 KB are shown", L"… показаны первые 64 КБ"), note, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f));
        }
    } else if (content.kind == Kind::Folder || content.kind == Kind::Archive) {
        int rows = (int)content.entries.size();
        if (rows == 0) {
            RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 - 12 * s), (LONG)box.right, (LONG)box.bottom};
            c.text(either(L"The folder is empty.", L"Папка пуста."), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        float y = box.top + 6 * s;
        for (int i = std::clamp(scrollRow, 0, std::max(0, rows - 1)); i < rows && y < box.bottom; ++i, y += px(34)) {
            auto r = D2D1::RectF(box.left + 8 * s, y, box.right - 8 * s, y + px(34));
            ui::State state;
            const auto& e = content.entries[i];
            std::wstring detail = e.dir ? L"" : peek::sizeText(e.size, russian());
            ui::row(c, r, e.name, detail, nullptr, false, state, false, (float)px(26));
            icon(c, e.dir ? 0xE8B7 : glyphOf(peek::classify(e.name, false)), r.left + px(12) + px(8), (r.top + r.bottom) / 2, 14 * s, c.fg(.65f));
        }
    } else {
        RECT note{(LONG)box.left, (LONG)((box.top + box.bottom) / 2 - 12 * s), (LONG)box.right, (LONG)box.bottom};
        c.text(either(L"Loading…", L"Загрузка…"), note, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    rt->PopAxisAlignedClip();
    if (showControls()) drawControls(c);
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    (void)r;
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    float cy = px(HeaderH) / 2.f;

    // Header buttons (QuickLook layout: Pin on Left; Title in Center; Open, Maximize, Close on Right)
    auto pin = pinRect();
    auto open = openRect();
    auto maxBox = maxRect();
    auto close = closeRect();

    // 1. Pin button (Left: "Stay on Top" / "Prevent Closing")
    auto pinPressed = ui::pressedBox(render::rect(pin), press.of(2), s);
    c.fill(pinPressed, ui::radius::Button, pinned ? c.accent(0.22f + 0.08f * pinAmount) : c.fg(ui::alpha::Hover * pinAmount));
    ui::pressShade(c, pinPressed, ui::radius::Button, press.of(2));
    icon(c, pinned ? (wchar_t)0xE77A : (wchar_t)0xE718, (pin.left + pin.right) / 2.f, cy, 12.f * s, pinned ? c.accent() : c.fg(0.75f));

    // 2. Rotate button (Left: next to Pin, for images and media)
    auto rot = rotateRect();
    if (rot.right > rot.left) {
        auto rotPressed = ui::pressedBox(render::rect(rot), press.of(7), s);
        c.fill(rotPressed, ui::radius::Button, c.fg(ui::alpha::Hover * rotateAmount));
        ui::pressShade(c, rotPressed, ui::radius::Button, press.of(7));
        icon(c, 0xE7AD, (rot.left + rot.right) / 2.f, cy, 12.f * s, c.fg(0.85f));
    }

    // 3. Title (Center: clean filename, with natural dimensions for images)
    std::wstring name = content.name.empty() ? peek::leaf(currentPath) : content.name;
    std::wstring titleText;
    int effW = (rotationAngle % 180 == 0) ? content.width : content.height;
    int effH = (rotationAngle % 180 == 0) ? content.height : content.width;
    if ((content.kind == Kind::Image || content.kind == Kind::Media) && effW > 0 && effH > 0 && !(content.kind == Kind::Media && audioFile())) {
        titleText = std::to_wstring(effW) + L"×" + std::to_wstring(effH) + L": " + name;
    } else {
        titleText = name;
    }
    auto tRect = titleRect();
    if (tRect.right > tRect.left) {
        c.text(titleText, tRect, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(0.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    // 4. Open button ("Open with [App]")
    auto openPressed = ui::pressedBox(render::rect(open), press.of(1), s);
    c.fill(openPressed, ui::radius::Button, c.fg(ui::alpha::Hover * openAmount));
    c.stroke(openPressed, ui::radius::Button, c.fg(ui::alpha::Border));
    ui::pressShade(c, openPressed, ui::radius::Button, press.of(1));

    std::wstring appName = defaultAppName(currentPath);
    if (open.right - open.left > px(42) && !appName.empty()) {
        icon(c, 0xE8E5, (float)open.left + px(12), cy, 11.f * s, c.fg(0.85f));
        RECT openTextRect{open.left + px(22), open.top, open.right - px(6), open.bottom};
        c.text(appName, openTextRect, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(0.85f), DWRITE_TEXT_ALIGNMENT_LEADING);
    } else {
        icon(c, 0xE8E5, (open.left + open.right) / 2.f, cy, 12.f * s, c.fg(0.85f));
    }

    // 5. Maximize / Restore button
    auto maxPressed = ui::pressedBox(render::rect(maxBox), press.of(5), s);
    c.fill(maxPressed, ui::radius::Button, c.fg(ui::alpha::Hover * maxAmount));
    ui::pressShade(c, maxPressed, ui::radius::Button, press.of(5));
    icon(c, maximized ? (wchar_t)0xE923 : (wchar_t)0xE922, (maxBox.left + maxBox.right) / 2.f, cy, 10.f * s, c.fg(0.85f));

    // 6. Close button ('✕')
    auto closeBox = ui::pressedBox(render::rect(close), press.of(6), s);
    if (closeAmount > 0.f) {
        c.fill(closeBox, ui::radius::Button, render::color(style.danger, 0.92f * closeAmount));
    }
    ui::pressShade(c, closeBox, ui::radius::Button, press.of(6));
    icon(c, 0xE8BB, (close.left + close.right) / 2.f, cy, 10.f * s, closeAmount > 0.5f ? c.onAccent() : c.fg(0.85f));

    drawBody(c, rt);
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    drawContent(rt, r);
    target.end();
}
// Adapts the window size to match the natural aspect ratio and dimensions of the content (like QuickLook).
static std::wstring fittedPath;
static void fitToContent(bool force) {
    if (sizing || maximized || !IsWindow(window)) return;
    if (!force && fittedPath == currentPath) return;
    fittedPath = currentPath;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
    int workW = (int)(mi.rcWork.right - mi.rcWork.left);
    int workH = (int)(mi.rcWork.bottom - mi.rcWork.top);
    int maxW = std::max(px(400), (int)(workW * 0.82));
    int maxH = std::max(px(240), (int)(workH * 0.82));
    int minW = px(360);
    int minH = px(220);
    int titleH = px(HeaderH);

    int targetW = panelWidth;
    int targetH = panelHeight;

    int effW = (rotationAngle % 180 == 0) ? content.width : content.height;
    int effH = (rotationAngle % 180 == 0) ? content.height : content.width;

    if ((content.kind == Kind::Image || content.kind == Kind::Media) && effW > 0 && effH > 0 && !(content.kind == Kind::Media && audioFile())) {
        double availW = maxW;
        double availH = maxH - titleH;
        double scale = std::min({1.0, availW / effW, availH / effH});
        int fitW = std::max(1, (int)std::round(effW * scale));
        int fitH = std::max(1, (int)std::round(effH * scale));
        if (fitW < minW) {
            fitW = minW;
            fitH = std::min((int)std::round(minW * ((double)effH / effW)), (int)availH);
        }
        if (fitH < minH - titleH) {
            fitH = minH - titleH;
            fitW = std::min((int)std::round((minH - titleH) * ((double)effW / effH)), (int)availW);
        }
        targetW = std::clamp(fitW, minW, maxW);
        targetH = std::clamp(fitH + titleH, minH, maxH);
    } else if (content.kind == Kind::Media && audioFile()) {
        targetW = std::clamp(px(560), minW, maxW);
        targetH = std::clamp(px(260), minH, maxH);
    } else if (content.kind == Kind::Pdf) {
        targetW = std::clamp(px(720), minW, maxW);
        targetH = std::clamp(px(800), minH, maxH);
    } else if (content.kind == Kind::Document) {
        targetW = std::clamp(px(760), minW, maxW);
        targetH = std::clamp(px(600), minH, maxH);
    } else if (content.kind == Kind::Text) {
        targetW = std::clamp(px(760), minW, maxW);
        targetH = std::clamp(px(520), minH, maxH);
    } else if (content.kind == Kind::Folder || content.kind == Kind::Archive) {
        targetW = std::clamp(px(640), minW, maxW);
        targetH = std::clamp(px(460), minH, maxH);
    } else {
        targetW = std::clamp(px(600), minW, maxW);
        targetH = std::clamp(px(420), minH, maxH);
    }

    if (!force && targetW == panelWidth && targetH == panelHeight) return;

    int cx = placement.x + panelWidth / 2;
    int cy = placement.y + panelHeight / 2;
    int newX = cx - targetW / 2;
    int newY = cy - targetH / 2;
    newX = std::clamp(newX, (int)mi.rcWork.left + px(12), (int)mi.rcWork.right - targetW - px(12));
    newY = std::clamp(newY, (int)mi.rcWork.top + px(12), (int)mi.rcWork.bottom - targetH - px(12));

    panelWidth = targetW;
    panelHeight = targetH;
    placement.x = newX;
    placement.y = newY;
    frameShown = flyouts::Shown{};
    applyGeometry();
}
static void tick() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    if (player.active()) {
        std::vector<uint32_t> pixels;
        int w = 0, h = 0;
        if (player.frame(pixels, w, h)) {
            bool firstFrame = content.pixels.empty() || content.thumbnail;
            content.pixels = std::move(pixels);
            content.width = w;
            content.height = h;
            content.thumbnail = false;
            render::release(picture);
            if (firstFrame) fitToContent(true);
        }
        busy |= player.playing() || seekDrag;
    }
    busy |= ui::approach(openAmount, openHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(pinAmount, pinHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(maxAmount, maxHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(closeAmount, closeHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(rotateAmount, rotateHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(playAmount, playHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= ui::approach(muteAmount, muteHot ? 1.f : 0.f, dt, ui::time::Hover);
    busy |= seekState.animate(dt, seekHot, seekDrag);
    busy |= volumeState.animate(dt, volumeHot, volumeDrag);
    busy |= ui::approach(contentAmount, 1.f, dt, ui::time::Base);
    busy |= press.step(dt, ui::reducedMotion());
    if (!sizing) applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}