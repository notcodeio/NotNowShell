#pragma once
// Part of quick.cpp: calendar, the player card and drawing of the notification centre
// The calendar speaks the Windows region, like the date on the panel (both used to differ when the interface language and the region did).
static std::wstring monthName(int month, bool abbreviated = false) {
    wchar_t text[64]{};
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, (abbreviated ? LOCALE_SABBREVMONTHNAME1 : LOCALE_SMONTHNAME1) + month - 1, text, 64);
    return text;
}
static std::wstring weekdayName(int mondayBased) { // 0 = Monday
    wchar_t text[64]{};
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SABBREVDAYNAME1 + mondayBased, text, 64);
    return text;
}
static int firstDayOfWeek() {
    DWORD value = 0;
    if (!GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, (LPWSTR)&value, sizeof(value) / sizeof(wchar_t)))
        return 0;
    return (int)value; // 0 = Monday
}
// Media buttons: the system icon font when present (previous, play or pause, next), else plain symbols.
static void drawMediaGlyph(const ui::Canvas& c, int id, float cx, float cy, float r, D2D1_COLOR_F ink, bool playing) {
    wchar_t fluent = id == MediaPrevious ? 0xE892 : id == MediaNext ? 0xE893 : playing ? 0xE769 : 0xE768;
    const wchar_t* plain = id == MediaPrevious ? L"⏮" : id == MediaNext ? L"⏭" : playing ? L"⏸" : L"▶";
    bool fluentFont = iconFontPresent(c.write);
    RECT box{(LONG)lroundf(cx - r * 1.6f), (LONG)lroundf(cy - r * 1.6f), (LONG)lroundf(cx + r * 1.6f), (LONG)lroundf(cy + r * 1.6f)};
    render::text(c.rt, c.write, fluentFont ? std::wstring(1, fluent) : std::wstring(plain), box, fluentFont ? L"Segoe Fluent Icons" : L"Segoe UI Symbol",
                 r * 1.9f, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
// The previous cover and captions, kept only while they dissolve into the new ones. The bitmap is a device object:
// a new render target and EV_GAME let it go at once, and the pixels go with it.
struct PreviousCover {
    std::wstring title, artist;
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
    ID2D1Bitmap* bitmap = nullptr;
    render::BitmapOwner owner;
    void releaseBitmap() {
        render::release(bitmap);
        owner = {};
    }
    void clear() {
        releaseBitmap();
        pixels.clear();
        pixels.shrink_to_fit();
        width = height = 0;
        title.clear();
        artist.clear();
    }
};
static PreviousCover mediaPrev;
static ID2D1Bitmap* mediaBitmap = nullptr; // the cover on screen now; rebuilt when the picture or the device changes
static render::BitmapOwner mediaBitmapOwner;
static media::CoverCrossfade mediaFade;
// NOTNOW_MEDIA_FADE_SPEED (0.01..1, read once) slows the 180 ms dissolve so a shot can catch the middle. Unset = 1.
static float mediaFadeSpeed() {
    static float speed = [] {
        wchar_t text[32]{};
        DWORD n = GetEnvironmentVariableW(L"NOTNOW_MEDIA_FADE_SPEED", text, 32);
        if (!n || n >= 32) return 1.f;
        float v = (float)_wtof(text);
        return v >= 0.01f && v <= 1.f ? v : 1.f;
    }();
    return speed;
}
static void releaseMediaCovers() {
    mediaPrev.clear();
    render::release(mediaBitmap);
    mediaBitmapOwner = {};
    mediaFade.progress = 1.f;
}
// The render target was recreated (device reset): the held previous picture is stale and goes at once.
static void dropStaleCovers(ID2D1RenderTarget* rt) {
    bool stale = (mediaBitmap && !mediaBitmapOwner.is(rt)) || (mediaPrev.bitmap && !mediaPrev.owner.is(rt));
    if (stale) releaseMediaCovers();
}
static bool stepMediaFade(float dt) {
    if (!mediaFade.moving()) return false;
    if (mediaFade.step(dt * mediaFadeSpeed(), ui::reducedMotion(), ui::time::Open)) return true;
    mediaPrev.clear(); // the dissolve is over: the previous picture is no longer drawn
    return false;
}
static std::wstring mediaLine(const media::Snapshot& s) {
    if (!s.present()) return mediaRead ? std::wstring(tr::pick(L"Nothing is playing", L"Ничего не играет")) : std::wstring();
    return media::coverTitle(s);
}
// A new reading. The seek bar keeps `mediaNow` after adopt(), so a new picture of the same track does not rewind it.
// The first reading is instant. The island on the bar draws neither a cover nor these captions, so it has nothing to dissolve.
static void noteMedia(media::Snapshot next) {
    next = media::adopt(mediaNow, std::move(next));
    if (mediaRead && media::coverChanged(mediaNow, next)) {
        if (ui::reducedMotion()) {
            mediaPrev.clear();
            mediaFade.progress = 1.f;
        } else {
            mediaPrev.clear();
            mediaPrev.title = mediaLine(mediaNow);
            mediaPrev.artist = mediaNow.artist;
            mediaPrev.width = mediaNow.artWidth;
            mediaPrev.height = mediaNow.artHeight;
            mediaPrev.pixels = mediaNow.art;
            mediaFade.begin(false);
            wake();
        }
    }
    if (mediaNow.art != next.art || mediaNow.artWidth != next.artWidth || mediaNow.artHeight != next.artHeight) {
        render::release(mediaBitmap);
        mediaBitmapOwner = {};
    }
    mediaNow = std::move(next);
    mediaRead = true;
}
static ID2D1Bitmap* ensureCover(ID2D1RenderTarget* rt, ID2D1Bitmap*& bitmap, render::BitmapOwner& owner, const std::vector<uint32_t>& pixels, int w, int h) {
    if (w <= 0 || h <= 0 || (int)pixels.size() != w * h) {
        render::release(bitmap);
        owner = {};
        return nullptr;
    }
    if (bitmap && owner.is(rt)) return bitmap;
    render::release(bitmap);
    owner = {};
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (SUCCEEDED(rt->CreateBitmap(D2D1::SizeU((UINT32)w, (UINT32)h), pixels.data(), (UINT32)w * 4, props, &bitmap)) && bitmap)
        owner.take(rt);
    else
        render::release(bitmap);
    return bitmap;
}
// `bitmap` null: the note placeholder already used when a track has no picture.
static void paintCover(const ui::Canvas& c, const D2D1_RECT_F& cover, ID2D1Bitmap* bitmap, int w, int h, float opacity) {
    if (opacity <= .01f) return;
    if (bitmap) {
        float side = cover.bottom - cover.top, pw = (float)w, ph = (float)h, k = std::min(side / pw, side / ph);
        auto fit = D2D1::RectF((cover.left + cover.right - pw * k) / 2.f, (cover.top + cover.bottom - ph * k) / 2.f,
                               (cover.left + cover.right + pw * k) / 2.f, (cover.top + cover.bottom + ph * k) / 2.f);
        c.rt->DrawBitmap(bitmap, fit, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return;
    }
    auto note = [&] {
        c.fill(cover, ui::radius::Card, c.fg(.08f));
        RECT box{(LONG)cover.left, (LONG)cover.top, (LONG)cover.right, (LONG)cover.bottom};
        render::text(c.rt, c.write, L"♪", box, L"Segoe UI Symbol", 30 * c.st.s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.45f), DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    if (opacity >= .999f) {
        note();
        return;
    }
    ui::FadeLayers layer(c.rt);
    layer.row(opacity, 0, 0, cover);
    note();
}
static void paintCaptions(const ui::Canvas& c, const RECT& title, const RECT& artist, const std::wstring& titleText, const std::wstring& artistText, float opacity) {
    if (opacity <= .01f || (titleText.empty() && artistText.empty())) return;
    ui::FadeLayers layer(c.rt);
    layer.row(opacity, 0, 0, D2D1::RectF((float)title.left, (float)title.top, (float)title.right, (float)artist.bottom));
    c.text(titleText, title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    c.text(artistText, artist, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
}
// The player: cover, title, artist (no card behind them: the window is the card). On a track change the old cover and
// captions dissolve into the new ones; the seek bar is a separate item and keeps the live position.
static void drawMediaCard(const ui::Canvas& c, const D2D1_RECT_F& box) {
    dropStaleCovers(c.rt);
    float s = style.s, side = box.bottom - box.top;
    auto cover = D2D1::RectF(box.left, box.top, box.left + side, box.top + side);
    float neu = mediaFade.shown(), old = 1.f - neu;
    bool fading = mediaFade.moving() && old > .01f;
    if (fading) {
        auto* bmp = ensureCover(c.rt, mediaPrev.bitmap, mediaPrev.owner, mediaPrev.pixels, mediaPrev.width, mediaPrev.height);
        paintCover(c, cover, bmp, mediaPrev.width, mediaPrev.height, old);
    }
    auto* nowBmp = ensureCover(c.rt, mediaBitmap, mediaBitmapOwner, mediaNow.art, mediaNow.artWidth, mediaNow.artHeight);
    paintCover(c, cover, nowBmp, mediaNow.artWidth, mediaNow.artHeight, fading ? neu : 1.f);
    float textLeft = cover.right + ui::space::Medium * s, textRight = box.right - 3 * 34 * s - 8 * s, top = box.top;
    RECT title{(LONG)textLeft, (LONG)(top + 4 * s), (LONG)textRight, (LONG)(top + 28 * s)};
    RECT artist{(LONG)textLeft, (LONG)(top + 28 * s), (LONG)textRight, (LONG)(top + 48 * s)};
    std::wstring titleNow = mediaLine(mediaNow);
    if (fading && (mediaPrev.title != titleNow || mediaPrev.artist != mediaNow.artist)) {
        paintCaptions(c, title, artist, mediaPrev.title, mediaPrev.artist, old);
        paintCaptions(c, title, artist, titleNow, mediaNow.artist, neu);
    } else
        paintCaptions(c, title, artist, titleNow, mediaNow.artist, 1.f);
}
static uint64_t nowStamp() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
// The seek bar: a track with the played part and a knob (grows under the pointer and while dragged), the times under its ends.
static void drawMediaSeek(const ui::Canvas& c, const D2D1_RECT_F& box, float amount) {
    float s = style.s, cy = (box.top + box.bottom) / 2, grow = std::max(amount, seekDragging ? 1.f : 0.f);
    float done = seekDragging ? seekFraction : media::progress(mediaNow, nowStamp());
    float h = (3.f + 2.f * grow) * s;
    auto track = D2D1::RectF(box.left, cy - h / 2, box.right, cy + h / 2);
    c.fill(track, 2, c.fg(.12f));
    if (mediaNow.duration > 0) {
        float x = track.left + (track.right - track.left) * done;
        c.fill(D2D1::RectF(track.left, track.top, x, track.bottom), 2, c.accent());
        float r = (3.f + 3.f * grow) * s;
        c.fill(D2D1::RectF(x - r, cy - r, x + r, cy + r), r / s, c.accent());
    }
    double shown = seekDragging ? seekFraction * mediaNow.duration : media::positionAt(mediaNow, nowStamp());
    RECT left{(LONG)box.left, (LONG)(box.bottom - 2 * s), (LONG)(box.left + 80 * s), (LONG)(box.bottom + 16 * s)};
    RECT right{(LONG)(box.right - 80 * s), left.top, (LONG)box.right, left.bottom};
    if (mediaNow.duration > 0) {
        c.text(media::timeText(shown), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
        c.text(media::timeText(mediaNow.duration), right, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
}
static void drawCenter(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    SYSTEMTIME today;
    GetLocalTime(&today);
    int first = firstDayOfWeek();
    auto cells = quick::cal::grid(calendarYear, calendarMonth, first);
    ui::FadeLayers fades(rt);
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        rowFade(fades, groupAmount(item), 8 * s, leaveAmount(item), (float)(item.box.right - item.box.left));
        float held = press.of(item.id);
        auto box = ui::pressedBox(render::rect(item.box), held, s);
        float amount = i < hot.size() ? hot[i] : 0.f;
        float cy = (box.top + box.bottom) / 2;
        if (item.id == MediaSeek) {
            drawMediaSeek(c, render::rect(item.box), amount);
        } else if (item.id == MediaCard) {
            drawMediaCard(c, box);
        } else if (item.id == MediaPrevious || item.id == MediaPlay || item.id == MediaNext) {
            bool usable = item.id == MediaPlay ? mediaNow.canPlayPause : item.id == MediaPrevious ? mediaNow.canPrevious : mediaNow.canNext;
            auto pill = D2D1::RectF(box.left + 3 * s, box.top, box.right - 3 * s, box.bottom); // a gap between neighbours, or their pills run together
            if (usable) c.fill(pill, ui::radius::Base, c.fg(.06f + (ui::alpha::Selection - .06f) * amount)); // a resting pill, so the press shows
            if (usable) ui::pressShade(c, pill, ui::radius::Base, held);
            drawMediaGlyph(c, item.id, (box.left + box.right) / 2, cy, 9 * s * (box.right - box.left) / (float)(item.box.right - item.box.left), c.fg(usable ? .95f : .3f), mediaNow.playing());
        } else if (item.id == Prev || item.id == Next) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            ui::chevron(c, (box.left + box.right) / 2, cy, item.id == Next, c.fg(.85f));
        } else if (item.id == MonthTitle) {
            std::wstring title = monthName(calendarMonth) + L" " + std::to_wstring(calendarYear);
            if (!title.empty()) title[0] = (wchar_t)towupper(title[0]);
            c.text(title, item.box, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.7f + .3f * amount), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id >= DayBase && item.id < DayBase + 42) {
            int index = item.id - DayBase;
            const auto& cell = cells[index];
            if (index < 7) { // weekday names above the first row
                RECT head{item.box.left, item.box.top - px(24), item.box.right, item.box.top};
                c.text(weekdayName((first + index) % 7), head, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            bool isToday = cell.year == today.wYear && cell.month == today.wMonth && cell.day == today.wDay;
            float d = std::min((float)(item.box.right - item.box.left), (float)(item.box.bottom - item.box.top)) - 4 * s, cx = (box.left + box.right) / 2;
            auto dot = ui::pressedBox(D2D1::RectF(cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2), held, s);
            if (isToday) c.fill(dot, d / 2 / s, c.accent(.95f)); // the days only show the month: no hover, no selection
            auto ink = isToday ? (style.clarity ? c.onAccent() : render::color(style.bg)) : cell.inMonth ? c.fg(.95f) : c.fg(.3f);
            c.text(std::to_wstring(cell.day), item.box, ui::font::Text, isToday ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == ClearAll) {
            ui::State state;
            state.hot = amount;
            state.disabled = notices.empty();
            state.pressed = held;
            ui::button(c, box, tr::pick(L"Clear all", L"Очистить"), ui::Kind::Normal, state);
        } else if (item.id == DndToggle) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT label{item.box.left + px(10), item.box.top, item.box.right - px(50), item.box.bottom};
            c.text(tr::pick(L"Do not disturb", L"Не беспокоить"), label, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f));
            float th = 18 * s, tw = 32 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(8) - tw, cy - th / 2, box.right - px(8), cy + th / 2), dndOn, state);
        } else if (item.id >= NoticeBase && item.id < NoticeClose) {
            int index = scrollFirst + item.id - NoticeBase;
            if (index >= (int)notices.size()) continue;
            const auto& n = notices[index];
            // A record with a program behind it (R62) reacts like a button: hover tint and press; one without is no button, only its cross reacts.
            bool openable = !n.launch.empty();
            auto rest = render::rect(item.box);
            auto card = openable ? D2D1::RectF(box.left, box.top + px(3), box.right, box.bottom - px(3))
                                 : D2D1::RectF(rest.left, rest.top + px(3), rest.right, rest.bottom - px(3));
            c.fill(card, ui::radius::Base, c.fg(.05f + (openable ? (ui::alpha::Selection - .05f) * amount : 0.f)));
            if (openable) ui::pressShade(c, card, ui::radius::Base, held);
            RECT appLine{(LONG)card.left + px(12), (LONG)card.top + px(8), (LONG)card.right - px(90), (LONG)card.top + px(26)};
            c.text(quick::prettyApp(n.app), appLine, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(.9f));
            RECT age{(LONG)card.right - px(100), (LONG)card.top + px(8), (LONG)card.right - px(36), (LONG)card.top + px(26)};
            c.text(quick::ageText(fileTimeNow(), n.time, tr::russian()), age, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            RECT titleLine{(LONG)card.left + px(12), (LONG)card.top + px(25), (LONG)card.right - px(12), (LONG)card.top + px(44)};
            c.text(n.title, titleLine, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
            RECT body{(LONG)card.left + px(12), (LONG)card.top + px(44), (LONG)card.right - px(12), (LONG)card.bottom - px(4)};
            rt->PushAxisAlignedClip(render::rect(body), D2D1_ANTIALIAS_MODE_ALIASED);
            c.paragraph(n.text, body, ui::font::Caption, c.fg(.7f));
            rt->PopAxisAlignedClip();
        } else if (item.id >= NoticeClose) {
            int index = item.id - NoticeClose;
            int row = indexOfId(NoticeBase + index);
            float rowHot = row >= 0 && row < (int)hot.size() ? hot[row] : 0.f;
            float visible = std::max(rowHot, amount);
            if (visible > .02f) {
                if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(.12f * amount));
                ui::pressShade(c, box, ui::radius::Base, held);
                float h = 4 * s, cx = (box.left + box.right) / 2;
                c.line(Pt{cx - h, cy - h}, Pt{cx + h, cy + h}, c.fg(.8f * visible), 1.5f * s);
                c.line(Pt{cx + h, cy - h}, Pt{cx - h, cy + h}, c.fg(.8f * visible), 1.5f * s);
            }
        }
    }
    fades.end();
    if (mode == 3) return;
    if (notices.empty() && !items.empty()) {
        int top = items.back().box.bottom + px(4);
        RECT line{px(16), top, r.right - px(16), top + px(64)};
        bool historyOff = GetPrivateProfileIntW(L"notifications", L"keepHistory", 1, configPath.c_str()) == 0;
        ui::icons::emptyState(c, line, 0xE7ED,
                              historyOff ? tr::pick(L"History is off in Privacy", L"История выключена в «Приватности»") : tr::pick(L"No notifications", L"Нет уведомлений"));
    }
    int listTop = 0;
    for (auto& item : items)
        if (item.id == DndToggle) listTop = item.box.top - px(4);
    ui::divider(c, 0, (float)r.right, (float)listTop);
    if (!notices.empty() && scrollFirst + visibleNotices < (int)notices.size()) { // more below
        RECT more{px(16), r.bottom - px(22), r.right - px(16), r.bottom - px(4)};
        // "N more below": a chevron icon before the number (no text triangle)
        auto count = std::to_wstring((int)notices.size() - scrollFirst - visibleNotices);
        float wide = ui::measure(c.write, count, style.face, ui::font::Caption * style.s), mid = (more.left + more.right) / 2.f, cy = (more.top + more.bottom) / 2.f;
        float s = style.s;
        ui::icons::draw(c, ui::icons::ChevronDown, D2D1::RectF(mid - wide / 2 - 16 * s, cy - 6 * s, mid - wide / 2 - 4 * s, cy + 6 * s), c.fg(.5f), L"▾", 10.f);
        RECT number{(LONG)(mid - wide / 2), more.top, (LONG)(mid + wide / 2 + 2 * s), more.bottom};
        c.text(count, number, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
