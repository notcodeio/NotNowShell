#pragma once
// Part of quick.cpp: glyphs, tiles and drawing of quick settings
// ---- Glyphs (strokes only, drawn at (cx, cy) with `r` as half size) ------------------------------------------------------------
using Pt = D2D1_POINT_2F;
static void poly(const ui::Canvas& c, std::initializer_list<Pt> points, D2D1_COLOR_F ink, float width) {
    const Pt* previous = nullptr;
    for (auto& p : points) {
        if (previous) c.line(*previous, p, ink, width);
        previous = &p;
    }
}
static void arc(const ui::Canvas& c, Pt center, float radius, float from, float to, D2D1_COLOR_F ink, float width) {
    const int steps = 16;
    Pt last{};
    for (int i = 0; i <= steps; ++i) {
        float a = (from + (to - from) * i / steps) * 3.14159265f / 180.f;
        Pt p{center.x + radius * cosf(a), center.y + radius * sinf(a)};
        if (i) c.line(last, p, ink, width);
        last = p;
    }
}
static void ring(const ui::Canvas& c, Pt center, float radius, D2D1_COLOR_F ink, float width) {
    arc(c, center, radius, 0, 360, ink, width);
}
// Windows 11 ships "Segoe Fluent Icons": the same drawn icons as the system's own quick settings, all on one grid. The hand-drawn
// strokes below are the fallback for a system without that font.
static wchar_t iconCode(int kind) {
    switch (kind) {
        case TileWifi: return 0xE701;
        case TileBluetooth: return 0xE702;
        case TileAirplane: return 0xE709;
        case TileNight: return 0xF08C;
        case TileDnd: return 0xE7ED;
        case TilePower: return 0xE945;
        case TileProject: return 0xEBC6;
        case TileFocus: return 0xF182;
        case TileKeys: return 0xE765;
        case TileDisplay: return 0xE7F4; // TVMonitor
        case TilePhone: return 0xE8EA; // MobileTablet
        case TileTheme: return windowsLight ? 0xE706 : 0xE708; // Brightness (a sun) / QuietHours (a moon)
        case VolumeSlider: return 0xE767;
        case VolumeMute: return 0xE74F;
        case BrightnessSlider: return 0xE706;
        case Customize: return 0xE712;
    }
    return 0;
}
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
static void glyph(const ui::Canvas& c, int kind, float cx, float cy, float r, D2D1_COLOR_F ink) {
    if (wchar_t code = iconCode(kind); code && iconFontPresent(c.write)) {
        float half = r * 1.6f;
        RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
        render::text(c.rt, c.write, std::wstring(1, code), box, L"Segoe Fluent Icons", r * 1.9f, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    float s = style.s, w = 1.7f * s;
    switch (kind) {
        case TileWifi:
            for (int i = 1; i <= 3; ++i) arc(c, Pt{cx, cy + r * .55f}, r * .42f * i, 225, 315, ink, w);
            c.fill(D2D1::RectF(cx - 1.6f * s, cy + r * .55f - 1.6f * s, cx + 1.6f * s, cy + r * .55f + 1.6f * s), 2, ink);
            break;
        case TileBluetooth:
            poly(c, {Pt{cx - r * .55f, cy - r * .5f}, Pt{cx + r * .5f, cy + r * .45f}, Pt{cx, cy + r * .95f}, Pt{cx, cy - r * .95f},
                     Pt{cx + r * .5f, cy - r * .45f}, Pt{cx - r * .55f, cy + r * .5f}}, ink, w);
            break;
        case TileAirplane:
            poly(c, {Pt{cx - r * .9f, cy + r * .15f}, Pt{cx + r * .9f, cy - r * .15f}}, ink, w * 1.2f);
            poly(c, {Pt{cx - r * .1f, cy - r * .08f}, Pt{cx - r * .45f, cy - r * .85f}, Pt{cx - r * .15f, cy - r * .9f}, Pt{cx + r * .45f, cy - r * .12f}}, ink, w);
            poly(c, {Pt{cx - r * .1f, cy + r * .02f}, Pt{cx - r * .45f, cy + r * .8f}, Pt{cx - r * .15f, cy + r * .85f}, Pt{cx + r * .4f, cy + r * .08f}}, ink, w);
            poly(c, {Pt{cx - r * .9f, cy + r * .15f}, Pt{cx - r * .95f, cy - r * .3f}, Pt{cx - r * .7f, cy + r * .1f}}, ink, w);
            break;
        case TileNight: // crescent
            arc(c, Pt{cx, cy}, r * .8f, 60, 300, ink, w);
            arc(c, Pt{cx + r * .45f, cy - r * .1f}, r * .62f, 285, 75 + 360, ink, w);
            break;
        case TileDnd:
            ring(c, Pt{cx, cy}, r * .85f, ink, w);
            c.line(Pt{cx - r * .45f, cy}, Pt{cx + r * .45f, cy}, ink, w * 1.3f);
            break;
        case TileDisplay: // a screen on a foot
            c.stroke(D2D1::RectF(cx - r * .9f, cy - r * .7f, cx + r * .9f, cy + r * .45f), 2, ink, w);
            c.line(Pt{cx, cy + r * .45f}, Pt{cx, cy + r * .8f}, ink, w);
            c.line(Pt{cx - r * .4f, cy + r * .85f}, Pt{cx + r * .4f, cy + r * .85f}, ink, w);
            break;
        case TilePhone: // an upright phone
            c.stroke(D2D1::RectF(cx - r * .45f, cy - r * .9f, cx + r * .45f, cy + r * .9f), 3, ink, w);
            c.line(Pt{cx - r * .15f, cy - r * .62f}, Pt{cx + r * .15f, cy - r * .62f}, ink, w);
            break;
        case TilePower: // lightning bolt
            poly(c, {Pt{cx + r * .25f, cy - r * .95f}, Pt{cx - r * .5f, cy + r * .1f}, Pt{cx + r * .05f, cy + r * .1f}, Pt{cx - r * .25f, cy + r * .95f},
                     Pt{cx + r * .5f, cy - r * .15f}, Pt{cx - r * .05f, cy - r * .15f}, Pt{cx + r * .25f, cy - r * .95f}}, ink, w);
            break;
        case VolumeSlider:
            poly(c, {Pt{cx - r * .75f, cy - r * .3f}, Pt{cx - r * .35f, cy - r * .3f}, Pt{cx + r * .1f, cy - r * .75f}, Pt{cx + r * .1f, cy + r * .75f},
                     Pt{cx - r * .35f, cy + r * .3f}, Pt{cx - r * .75f, cy + r * .3f}, Pt{cx - r * .75f, cy - r * .3f}}, ink, w);
            arc(c, Pt{cx + r * .1f, cy}, r * .55f, -40, 40, ink, w);
            arc(c, Pt{cx + r * .1f, cy}, r * .95f, -40, 40, ink, w);
            break;
        case VolumeMute:
            poly(c, {Pt{cx - r * .75f, cy - r * .3f}, Pt{cx - r * .35f, cy - r * .3f}, Pt{cx + r * .1f, cy - r * .75f}, Pt{cx + r * .1f, cy + r * .75f},
                     Pt{cx - r * .35f, cy + r * .3f}, Pt{cx - r * .75f, cy + r * .3f}, Pt{cx - r * .75f, cy - r * .3f}}, ink, w);
            c.line(Pt{cx + r * .35f, cy - r * .35f}, Pt{cx + r * .95f, cy + r * .35f}, ink, w);
            c.line(Pt{cx + r * .95f, cy - r * .35f}, Pt{cx + r * .35f, cy + r * .35f}, ink, w);
            break;
        case BrightnessSlider:
            ring(c, Pt{cx, cy}, r * .38f, ink, w);
            for (int i = 0; i < 8; ++i) {
                float a = i * 45 * 3.14159265f / 180.f;
                c.line(Pt{cx + r * .6f * cosf(a), cy + r * .6f * sinf(a)}, Pt{cx + r * .9f * cosf(a), cy + r * .9f * sinf(a)}, ink, w);
            }
            break;
    }
}
// ---- Drawing ---------------------------------------------------------------------------------------------------------------------
// The phone link (NotNowPhone.exe --serve) publishes how many phones are connected as a property of its window (count + 1, so that
// "running, nobody connected" differs from "not running"). -1: the link is off or not running, 0: running, nobody connected, n: n phones.
static int phoneOnline() {
    if (!GetPrivateProfileIntW(L"phone", L"enabled", 0, configPath.c_str())) return -1; // the link is switched off (a process that only serves QR shares may still run)
    HWND serve = FindWindowExW(HWND_MESSAGE, nullptr, L"NotNow.PhoneServe", nullptr);
    if (!serve) return -1;
    auto count = (INT_PTR)GetPropW(serve, L"NotNow.Phone.Online");
    return count <= 0 ? 0 : (int)count - 1;
}
// The charge of the connected phone, as the serving window publishes it (level + 1, + 1000 while charging; 0: unknown). Text for the tile.
static std::wstring phoneChargeText() {
    HWND serve = FindWindowExW(HWND_MESSAGE, nullptr, L"NotNow.PhoneServe", nullptr);
    int value = serve ? (int)(INT_PTR)GetPropW(serve, L"NotNow.Phone.Charge") : 0;
    if (value <= 0) return {};
    return std::to_wstring((value % 1000) - 1) + L"%"; // charging is told on the Phone page
}
struct TileInfo {
    std::wstring label, state;
    bool on = false, available = true;
};
// What the Display tile says under its name.
static std::wstring screenSizeText(quick::screens::Size size) { return std::to_wstring(size.width) + L" × " + std::to_wstring(size.height); }
static std::wstring turnName(int turn) {
    static const wchar_t* en[] = {L"Landscape", L"Portrait", L"Landscape (flipped)", L"Portrait (flipped)"};
    static const wchar_t* ru[] = {L"Альбомная", L"Книжная", L"Альбомная (перевёрнутая)", L"Книжная (перевёрнутая)"};
    return tr::pick(en[turn & 3], ru[turn & 3]);
}
static std::wstring filterLabel(int filter) {
    return filter == quick::FilterGray ? tr::pick(L"Grey", L"Серый") : filter == quick::FilterInvert ? tr::pick(L"Invert", L"Инверсия") : tr::pick(L"None", L"Нет");
}
// The night light and a colour filter change the whole screen, so the tile names what is on (the night light has no tile of its own).
static std::wstring displayTileState() {
    bool filter = colorFilter != quick::FilterNone;
    if (nightAny && filter) return tr::pick(L"Night, filter", L"Ночной, фильтр");
    if (nightAny) return tr::pick(L"Night light on", L"Ночной свет");
    if (filter) return tr::pick(L"Filter: ", L"Фильтр: ") + filterLabel(colorFilter);
    return tr::pick(L"Monitors, colour", L"Мониторы и цвет");
}
constexpr int FocusMinutes = 25; // what the Focus page offers the first time
// The length chosen last time on the Focus page ([quick] focusMinutes); the tile and the wheels start from it.
static int rememberedFocusMinutes() { return std::clamp((int)GetPrivateProfileIntW(L"quick", L"focusMinutes", FocusMinutes, configPath.c_str()), 1, 24 * 60 - 1); }
static std::wstring focusLengthText(int minutes) {
    if (minutes < 60) return std::to_wstring(minutes) + std::wstring(tr::pick(L" min", L" мин"));
    if (minutes % 60 == 0) return std::to_wstring(minutes / 60) + std::wstring(tr::pick(L" h", L" ч"));
    return std::to_wstring(minutes / 60) + std::wstring(tr::pick(L" h ", L" ч ")) + std::to_wstring(minutes % 60) + std::wstring(tr::pick(L" min", L" мин"));
}
static long long focusEnd() { return (long long)(unsigned)GetPrivateProfileIntW(L"quick", L"focusUntil", 0, configPath.c_str()); }
static TileInfo tileInfo(int id) {
    TileInfo t;
    std::lock_guard<std::mutex> lock(lockData);
    switch (id) {
        case TileWifi:
            t.label = L"Wi-Fi";
            t.available = wifiPresent || !wifiLoaded;
            t.on = wifiPresent && wifiOn;
            t.state = !wifiLoaded ? L"…" : !wifiPresent ? tr::pick(L"No adapter", L"Нет адаптера") : wifiOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TileBluetooth:
            t.label = L"Bluetooth";
            t.available = bluetoothPresent || !radiosLoaded;
            t.on = bluetoothPresent && bluetoothOn;
            t.state = !radiosLoaded ? L"…" : !bluetoothPresent ? tr::pick(L"No adapter", L"Нет адаптера") : bluetoothOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TileAirplane:
            t.label = tr::pick(L"Airplane mode", L"В самолёте");
            t.available = airplaneKnown || !radiosLoaded;
            t.on = airplaneKnown && airplaneOn;
            t.state = !radiosLoaded ? L"…" : !airplaneKnown ? tr::pick(L"Unavailable", L"Недоступно") : airplaneOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TileNight:
            t.label = tr::pick(L"Night light", L"Ночной свет");
            t.on = nightOn;
            t.state = nightOn ? std::to_wstring(nightTemp) + L" K" : tr::pick(L"Off", L"Выключен");
            break;
        case TileDnd:
            t.label = tr::pick(L"Do not disturb", L"Не беспокоить");
            t.on = dndOn;
            t.state = dndOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен");
            break;
        case TilePower:
            t.label = tr::pick(L"Power mode", L"Режим питания");
            t.available = powerMode >= 0;
            t.on = powerMode >= 2;
            t.state = powerMode >= 0 ? powerModeName(powerMode) : tr::pick(L"Unavailable", L"Недоступно");
            break;
        case TileProject: {
            t.label = tr::pick(L"Project", L"Проецировать");
            int screens = GetSystemMetrics(SM_CMONITORS);
            t.state = std::to_wstring(screens) + (screens == 1 ? tr::pick(L" display", L" экран")
                                                               : tr::pick(L" displays", screens < 5 ? L" экрана" : L" экранов"));
            break;
        }
        case TileFocus: {
            t.label = tr::pick(L"Focus", L"Фокус");
            long long left = focusEnd() - (long long)time(nullptr);
            t.on = left > 0;
            t.state = t.on ? std::to_wstring((left + 59) / 60) + tr::pick(L" min left", L" мин осталось") : focusLengthText(rememberedFocusMinutes());
            break;
        }
        case TileKeys:
            t.label = tr::pick(L"Keyboard", L"Клавиатура");
            t.state = tr::pick(L"Open", L"Открыть");
            break;
        case TilePhone: {
            t.label = tr::pick(L"Phone", L"Телефон");
            int online = phoneOnline();
            t.on = online > 0;
            t.state = online < 0 ? tr::pick(L"Off", L"Выключено") : online > 0 ? tr::pick(L"Connected", L"Подключён") : tr::pick(L"Connect", L"Подключить");
            if (online > 0)
                if (auto charge = phoneChargeText(); !charge.empty()) t.state += L" · " + charge;
            break;
        }
        case TileTheme:
            t.label = tr::pick(L"Theme", L"Тема");
            t.state = windowsLight ? tr::pick(L"Light", L"Светлая") : tr::pick(L"Dark", L"Тёмная");
            break;
        case TileDisplay:
            t.label = tr::pick(L"Display", L"Экран");
            t.state = displayTileState();
            t.on = nightAny || colorFilter != quick::FilterNone;
            break;
    }
    return t;
}
static void drawTile(const ui::Canvas& c, int id, const D2D1_RECT_F& slot, float amount, float held = 0.f) {
    auto t = tileInfo(id);
    float s = style.s;
    if (!t.available) held = 0.f;
    auto box = ui::pressedBox(slot, held, s);
    float cy = (box.top + box.bottom) / 2;
    auto shade = [&] { ui::pressShade(c, box, ui::radius::Base, held); }; // over the backing, under the glyph and text
    if (style.clarity) { // a neutral tile; the state lives in a round badge: accent when on, as in Control Center
        c.fill(box, ui::radius::Base, c.fg((t.available ? .07f : .03f) + .05f * amount));
        shade();
        float cx = box.left + px(26), d = 14 * s;
        c.fill(D2D1::RectF(cx - d, cy - d, cx + d, cy + d), d / s, t.on ? c.accent() : c.fg(t.available ? .12f : .05f));
        glyph(c, id, cx, cy, 10 * s, t.available ? (t.on ? c.onAccent() : c.fg(.9f)) : c.fg(.35f));
    } else {
        c.fill(box, ui::radius::Base, t.on ? c.accent(.20f + .10f * amount) : c.fg((t.available ? .06f : .03f) + .06f * amount));
        if (t.on) c.stroke(box, ui::radius::Base, c.accent(.55f), 1.f);
        shade();
        glyph(c, id, box.left + px(26), cy, 10 * s, t.available ? (t.on ? c.accent() : c.fg(.9f)) : c.fg(.35f));
    }
    float arrow = 0.f; // the Bluetooth tile is split: the arrow at its right opens the Bluetooth page
    if (int at = id == TileBluetooth ? indexOfId(TileBluetoothMore) : -1; at >= 0) {
        arrow = (float)px(BtArrowWidth);
        float more = at >= 0 && at < (int)hot.size() && tileDragging != id ? hot[at] : 0.f;
        float x = box.right - arrow;
        if (more > .01f) c.fill(D2D1::RectF(x, box.top, box.right, box.bottom), ui::radius::Base, c.fg(ui::alpha::Selection * more));
        c.line(D2D1::Point2F(x, box.top + 14 * s), D2D1::Point2F(x, box.bottom - 14 * s), t.on && !style.clarity ? c.accent(.45f) : c.fg(.14f), 1.f);
        ui::chevron(c, x + arrow / 2, cy, true, c.fg(.55f + .4f * more));
    }
    RECT label{(LONG)box.left + px(48), (LONG)box.top + px(10), (LONG)(box.right - arrow) - px(8), (LONG)cy + px(2)};
    RECT state{(LONG)box.left + px(48), (LONG)cy, (LONG)(box.right - arrow) - px(8), (LONG)box.bottom - px(8)};
    c.text(t.label, label, ui::font::Paragraph, DWRITE_FONT_WEIGHT_MEDIUM, t.available ? c.fg(.95f) : c.fg(.4f));
    c.text(t.state, state, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL,
           t.on && !style.clarity ? c.accent(.9f) : c.fg(t.available ? ui::alpha::TextDim : .3f));
}
static void drawFocusItem(const ui::Canvas& c, const Item& item, const D2D1_RECT_F& box, float held, float amount); // quick_focus.hpp
static void drawQuick(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    bool displayPage = page != PageQuick; // a page with a back arrow in its header
    RECT title{displayPage ? px(52) : px(16), 0, r.right - px(16) - px(70), px(52)};
    c.text(page == PageFocus ? std::wstring(tr::pick(L"Focus", L"Фокус")) : page == PagePhoneApps ? std::wstring(tr::pick(L"Programs on the phone", L"Программы на телефоне")) : page == PagePhone ? std::wstring(tr::pick(L"Phone", L"Телефон")) : page == PageBluetooth ? std::wstring(L"Bluetooth") : displayPage ? tr::pick(L"Display", L"Экран") : tr::pick(L"Quick settings", L"Быстрые настройки"), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg()); // the header of every tray popup
    if (batteryPercent >= 0 && !displayPage) {
        RECT battery{r.right - px(16) - px(70), 0, r.right - px(16), px(52)};
        c.text(std::to_wstring(batteryPercent) + L" %", battery, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    ui::divider(c, 0, (float)r.right, (float)px(52));
    ui::FadeLayers fades(rt);
    bool clipped = false; // a scrolled page: its rows stay under the header
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (clipped) rt->PopAxisAlignedClip();
        clipped = false;
        rowFade(fades, groupAmount(item), 8 * s);
        if (pageScrollMax > 0 && item.id != PageBack) {
            rt->PushAxisAlignedClip(D2D1::RectF(0, (float)px(52) + 1, (float)r.right, (float)r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
            clipped = true;
        }
        float held = press.of(item.id);
        auto box = ui::pressedBox(render::rect(item.box), held, s);
        float amount = i < hot.size() ? hot[i] : 0.f;
        float cy = (box.top + box.bottom) / 2;
        if (item.id == VolumeMute) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            glyph(c, muted ? VolumeMute : VolumeSlider, (box.left + box.right) / 2, cy, 9 * s, muted ? c.fg(.5f) : c.fg(.9f));
        } else if (item.id == VolumeSlider || item.id == BrightnessSlider) {
            bool isVolume = item.id == VolumeSlider;
            float value = isVolume ? volume : brightness.load() / 100.f;
            RECT row = item.box;
            auto track = sliderTrack(row);
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            state.muted = isVolume && muted ? 1.f : 0.f;
            state.disabled = isVolume && !volumeLoaded; // the worker has not read the level yet
            if (!isVolume) { // the brightness row has no mute button: its glyph sits where the button is
                glyph(c, BrightnessSlider, (float)px(12) + px(18), cy, 9 * s, c.fg(.9f));
            }
            ui::slider(c, render::rect(track), value, state);
            RECT percent{row.right - px(88), row.top, row.right - px(42), row.bottom};
            c.text(state.disabled ? std::wstring(L"…") : std::to_wstring((int)lroundf(value * 100)) + L" %", percent, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (item.id >= TileWifi && item.id < TileWifi + TileCount) {
            if (item.id != tileDragging) {
                auto glide = slide.find(item.id);
                auto slot = render::rect(item.box);
                auto shifted = glide == slide.end() ? slot : D2D1::RectF(slot.left + glide->second.x, slot.top + glide->second.y, slot.right + glide->second.x, slot.bottom + glide->second.y);
                drawTile(c, item.id, shifted, amount, held);
            } // the dragged one is drawn last, over the others
        } else if (item.id >= DeviceBase && item.id < DeviceBase + MaxDevices) {
            int index = item.id - DeviceBase;
            battery::Device d;
            {
                std::lock_guard<std::mutex> lock(deviceMutex);
                if (index < (int)deviceList.size()) d = deviceList[index];
            }
            if (index == 0) { // the card behind every row, as quiet as the tiles
                auto card = D2D1::RectF((float)item.box.left, (float)item.box.top - px(6), (float)item.box.right, (float)item.box.top + deviceRows * px(DeviceRowHeight) + px(6));
                c.fill(card, ui::radius::Button, c.fg(.06f));
                c.stroke(card, ui::radius::Button, c.fg(.07f));
            }
            bool stale = d.ageSeconds > 0;
            float fade = stale ? .55f : 1.f;
            bool low = d.percent >= 0 && d.percent <= 20 && d.charging != 1;
            auto tone = low ? render::color(style.warning, fade) : c.accent(fade);
            if (iconFontPresent(c.write)) {
                wchar_t code = d.kind == battery::Kind::Keyboard ? 0xE765 : d.kind == battery::Kind::Mouse ? 0xE962 : d.kind == battery::Kind::Gamepad ? 0xE7FC : d.kind == battery::Kind::Headset ? 0xE95B : 0xE772;
                RECT iconBox{item.box.left + px(10), item.box.top, item.box.left + px(38), item.box.bottom};
                render::text(c.rt, c.write, std::wstring(1, code), iconBox, L"Segoe Fluent Icons", 16 * s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.8f * fade), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            RECT percentBox{item.box.right - px(56), item.box.top, item.box.right - px(12), item.box.bottom};
            c.text(d.percent >= 0 ? std::to_wstring(d.percent) + L" %" : std::wstring(L"?"), percentBox, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, low ? tone : c.fg(.85f * fade), DWRITE_TEXT_ALIGNMENT_TRAILING);
            float barRight = (float)item.box.right - px(58), barLeft = barRight - 40 * s, mid = cy; // a short bar: the name gets the room
            c.fill(D2D1::RectF(barLeft, mid - 3 * s, barRight, mid + 3 * s), 3, c.fg(.14f * fade));
            if (d.percent > 0) c.fill(D2D1::RectF(barLeft, mid - 3 * s, barLeft + (barRight - barLeft) * std::min(100, d.percent) / 100.f, mid + 3 * s), 3, tone);
            if (d.charging == 1 && iconFontPresent(c.write)) {
                RECT boltBox{(LONG)barLeft - px(18), item.box.top, (LONG)barLeft - px(2), item.box.bottom};
                render::text(c.rt, c.write, std::wstring(1, (wchar_t)0xE945), boltBox, L"Segoe Fluent Icons", 11 * s, DWRITE_FONT_WEIGHT_NORMAL, tone, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            std::wstring label = d.name;
            for (const wchar_t* tail : {L" Hands-Free AG Audio", L" Hands-Free AG", L" Hands-Free"}) { // the profile Windows appends: it only crowds the name out
                size_t n = wcslen(tail);
                if (label.size() > n && !_wcsicmp(label.c_str() + label.size() - n, tail)) {
                    label.resize(label.size() - n);
                    break;
                }
            }
            if (stale) { // the device sleeps: its last value, and how old it is
                long long minutes = d.ageSeconds / 60;
                std::wstring age = minutes < 60 ? std::to_wstring(std::max(1LL, minutes)) + tr::pick(L" min", L" мин")
                                   : minutes < 24 * 60 ? std::to_wstring(minutes / 60) + tr::pick(L" h", L" ч")
                                                       : std::to_wstring(minutes / (24 * 60)) + tr::pick(L" d", L" дн");
                label += L"  ·  " + age;
            }
            RECT nameBox{item.box.left + px(44), item.box.top, (LONG)barLeft - px(d.charging == 1 ? 22 : 8), item.box.bottom};
            c.text(label, nameBox, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.9f * fade));
        } else if (item.id == VolumeDevice) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));

            ui::pressShade(c, box, ui::radius::Base, held);
            ui::chevron(c, (box.left + box.right) / 2, cy, true, c.fg(.55f + .4f * amount));
        } else if (item.id >= SectionTitle && item.id < SectionTitle + 8) {
            static const wchar_t* en[] = {L"Monitors", L"Night light", L"Colour filter"};
            static const wchar_t* ru[] = {L"Мониторы", L"Ночной свет", L"Цветовой фильтр"};
            int block = std::min(item.id - SectionTitle, 2);
            c.text(tr::pick(en[block], ru[block]), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(ui::alpha::TextDim));
        } else if (isFilterChoice(item.id)) {
            bool chosen = colorFilter == item.id - FilterChoice;
            c.fill(box, ui::radius::Base, chosen ? c.accent(.20f + .10f * amount) : c.fg(.06f + .06f * amount));
            if (chosen) c.stroke(box, ui::radius::Base, c.accent(.55f), 1.f);
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT label{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
            c.text(filterLabel(item.id - FilterChoice), label, ui::font::Text, chosen ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                   chosen ? c.accent() : c.fg(.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == NightCard) {
            c.fill(render::rect(item.box), ui::radius::Card, c.fg(.06f));
            c.stroke(render::rect(item.box), ui::radius::Card, c.fg(.07f));
        } else if (item.id == NightSwitch) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT label{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
            c.text(nightOn ? tr::pick(L"On", L"Включён") : tr::pick(L"Off", L"Выключен"), label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            float th = 20 * s, tw = 36 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), nightOn, state);
        } else if (item.id == NightWarmth) {
            RECT row = item.box;
            glyph(c, TileNight, (float)row.left + px(26), cy, 8 * s, nightOn ? c.accent() : c.fg(.9f)); // the warmth of the light
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            state.muted = nightOn ? 0.f : .6f; // off: the warmth is kept for the next time, drawn quieter
            ui::slider(c, render::rect(sliderTrack(row)), quick::warmthOfKelvin(nightTemp), state);
            RECT value{row.right - px(84), row.top, row.right - px(16), row.bottom};
            c.text(std::to_wstring(nightTemp) + L" K", value, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (isScreenCard(item.id)) {
            Screen one;
            {
                std::lock_guard<std::mutex> lock(screenMutex);
                int index = item.id - ScreenCard;
                if (index >= (int)screens.size()) continue;
                one = screens[index];
            }
            auto card = render::rect(item.box);
            c.fill(card, ui::radius::Card, c.fg(.06f));
            c.stroke(card, ui::radius::Card, c.fg(.07f));
            float d = 24 * s, bx = card.left + px(12), by = card.top + px(10); // the number in a small round badge
            auto badge = D2D1::RectF(bx, by, bx + d, by + d);
            c.fill(badge, d / 2 / s, one.primary ? c.accent(.22f) : c.fg(.10f));
            RECT digits{(LONG)badge.left, (LONG)badge.top, (LONG)badge.right, (LONG)badge.bottom};
            c.text(one.number ? std::to_wstring(one.number) : std::wstring(L"·"), digits, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, one.primary ? c.accent() : c.fg(.9f),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
            std::wstring mark = one.primary ? tr::pick(L"Primary", L"Основной") : L"";
            float markWidth = mark.empty() ? 0.f : ui::measure(c.write, mark, style.face, ui::font::Caption * s) + px(4);
            RECT name{(LONG)badge.right + px(8), (LONG)badge.top - px(2), (LONG)(card.right - px(12) - markWidth - px(8)), (LONG)badge.bottom + px(2)};
            c.text(one.name, name, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.95f));
            if (!mark.empty()) {
                RECT where{(LONG)(card.right - px(12) - markWidth), name.top, (LONG)card.right - px(12), name.bottom};
                c.text(mark, where, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.accent(.95f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        } else if (isScreenOption(item.id)) {
            int kind = item.id - item.id % 20, index = item.id - kind; // ScreenResolution / ScreenScale / ScreenTurn, and the screen
            Screen one;
            if (!screenAt(index, one)) continue;
            bool usable = kind == ScreenResolution ? one.sizes.size() > 1 : kind == ScreenRate ? quick::screens::ratesAt(one.modes, one.size).size() > 1 : true;
            if (usable && amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            if (usable) ui::pressShade(c, box, ui::radius::Base, held);
            std::wstring label = kind == ScreenResolution ? tr::pick(L"Resolution", L"Разрешение") : kind == ScreenRate ? tr::pick(L"Refresh rate", L"Частота") : kind == ScreenScale ? tr::pick(L"Scale", L"Масштаб") : tr::pick(L"Orientation", L"Ориентация");
            std::wstring value = kind == ScreenResolution ? screenSizeText(quick::screens::rotatedSize(one.size, 0, one.orientation))
                                 : kind == ScreenRate     ? (one.hz > 1 ? std::to_wstring(one.hz) + tr::pick(L" Hz", L" Гц") : std::wstring(L"—"))
                                 : kind == ScreenScale    ? (one.scaleKnown ? std::to_wstring(quick::screens::scalePercent(one.scaleMin, one.scaleNow)) + L" %" : tr::pick(L"In Windows settings", L"В настройках Windows"))
                                                          : turnName(one.orientation);
            RECT left{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(32), (LONG)box.bottom};
            c.text(label, left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            c.text(value, left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(usable ? .95f : .6f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            if (usable) ui::chevron(c, box.right - px(16), cy, true, c.fg(.55f + .4f * amount));
        } else if (isScreenHdr(item.id)) {
            Screen one;
            if (!screenAt(item.id - ScreenHdr, one)) continue;
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT left{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
            c.text(L"HDR", left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            float th = 18 * s, tw = 32 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), one.hdrOn, state);
        } else if (isScreenSdr(item.id)) {
            int value = screenSdr(item.id - ScreenSdr);
            RECT row = item.box;
            RECT left{row.left + px(12), row.top, row.left + px(128), row.bottom};
            c.text(tr::pick(L"SDR brightness", L"Яркость SDR"), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            ui::slider(c, render::rect(pageTrack(item.id, row)), std::max(0, value) / 100.f, state);
            RECT percent{row.right - px(68), row.top, row.right - px(16), row.bottom};
            c.text(std::to_wstring(std::max(0, value)) + L" %", percent, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (isScreenNight(item.id)) {
            bool canWarm = false;
            auto night = screenNight(item.id - ScreenNight, &canWarm);
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            RECT left{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
            c.text(tr::pick(L"Night light", L"Ночной свет"), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            if (night.on && nightlight::wholeDesktop()) // a monitor's own ramp cannot be used (HDR, refused): Windows' effect over every screen
                c.text(tr::pick(L"all screens", L"на всех экранах"), left, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_TRAILING);
            float th = 18 * s, tw = 32 * s;
            ui::State state;
            state.hot = amount;
            ui::toggle(c, D2D1::RectF(box.right - px(12) - tw, cy - th / 2, box.right - px(12), cy + th / 2), night.on, state);
        } else if (isScreenWarm(item.id)) {
            auto night = screenNight(item.id - ScreenWarm);
            RECT row = item.box;
            glyph(c, TileNight, (float)row.left + px(26), cy, 8 * s, c.accent());
            ui::SliderState state;
            state.hot = amount;
            state.pressed = dragging == item.id ? 1.f : 0.f;
            ui::slider(c, render::rect(pageTrack(item.id, row)), quick::warmthOfKelvin(night.kelvin), state);
            RECT value{row.right - px(84), row.top, row.right - px(16), row.bottom};
            c.text(std::to_wstring(night.kelvin) + L" K", value, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (item.id == FilterHint) {
            c.paragraph(tr::pick(L"With HDR on, Windows may apply a filter to some screens only.", L"При включённом HDR Windows может применить фильтр не ко всем экранам."), item.box,
                        ui::font::Caption, c.fg(ui::alpha::TextDim));
        } else if (item.id == ConfirmCard) {
            auto card = render::rect(item.box);
            c.fill(card, ui::radius::Card, c.accent(.14f));
            c.stroke(card, ui::radius::Card, c.accent(.55f));
            int left = std::max(0, (int)std::ceil((pendingMode.deadline - nowMs()) / 1000.0));
            RECT line{item.box.left + px(12), item.box.top + px(8), item.box.right - px(12), item.box.top + px(36)};
            c.text(tr::pick(L"Keep these display settings?", L"Оставить эти параметры экрана?"), line, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
            c.text(std::to_wstring(left) + tr::pick(L" s", L" с"), line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim), DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else if (item.id == ConfirmKeep || item.id == ConfirmRevert) {
            ui::State state;
            state.hot = amount;
            state.pressed = held;
            ui::button(c, box, item.id == ConfirmKeep ? tr::pick(L"Keep", L"Оставить") : tr::pick(L"Revert", L"Вернуть"), item.id == ConfirmKeep ? ui::Kind::Primary : ui::Kind::Normal, state);
        } else if (isScreenSlider(item.id)) {
            int value = screenBrightness(item.id - ScreenSlider);
            RECT row = item.box;
            if (value == BrightnessNone) { // nothing answers for this monitor: a quiet line instead of a slider
                RECT line{row.left + px(16), row.top, row.right - px(16), row.bottom};
                c.text(tr::pick(L"Brightness unavailable", L"Яркость недоступна"), line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim));
            } else {
                glyph(c, BrightnessSlider, (float)row.left + px(26), cy, 8 * s, c.fg(value < 0 ? ui::alpha::TextDim : .9f));
                if (value < 0) { // still reading (DDC/CI takes up to a few hundred ms): the bare track, no knob that would
                                 // stand at 0 and then jump to the real value
                    auto track = render::rect(sliderTrack(row));
                    c.fill(track, (track.bottom - track.top) / 2.f / s, c.fg(ui::alpha::Selection * ui::alpha::TextDim));
                } else {
                    ui::SliderState state;
                    state.hot = amount;
                    state.pressed = dragging == item.id ? 1.f : 0.f;
                    ui::slider(c, render::rect(sliderTrack(row)), value / 100.f, state);
                }
                RECT percent{row.right - px(84), row.top, row.right - px(16), row.bottom};
                c.text(value < 0 ? std::wstring(L"…") : std::to_wstring(value) + L" %", percent, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::TextDim),
                       DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        } else if (item.id == PageBack) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            ui::icons::draw(c, ui::icons::Back, box, c.fg(.9f), L"←");
        } else if (item.id == Customize) {
            if (amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            ui::pressShade(c, box, ui::radius::Base, held);
            glyph(c, Customize, (box.left + box.right) / 2, cy, 9 * s, c.fg(.55f + .4f * amount));
        } else if (isFocusId(item.id)) {
            drawFocusItem(c, item, box, held, amount);
        } else if (isPhoneId(item.id)) {
            drawPhoneItem(c, item, box, held, amount);
        } else if (isBtDevice(item.id)) {
            size_t index = (size_t)(item.id - BtDevice);
            if (index >= btNow.devices.size()) continue;
            const auto& d = btNow.devices[index];
            bool pressable = bt::canToggle(d), russian = tr::russian();
            if (pressable && amount > .01f) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Selection * amount));
            if (pressable) ui::pressShade(c, box, ui::radius::Base, held);
            wchar_t code = d.kind == bt::Kind::Headphones ? 0xE7F6 : d.kind == bt::Kind::Speaker ? 0xE7F5 : d.kind == bt::Kind::Mouse ? 0xE962
                         : d.kind == bt::Kind::Keyboard ? 0xE765 : d.kind == bt::Kind::Gamepad ? 0xE7FC : d.kind == bt::Kind::Phone ? 0xE8EA
                         : d.kind == bt::Kind::Computer ? 0xE7F8 : 0xE702;
            ui::icons::draw(c, code, D2D1::RectF(box.left, box.top, box.left + px(44), box.bottom), c.fg(.85f), L"•");
            std::wstring action = bt::actionText(d, russian);
            float actionWidth = action.empty() ? 0.f : ui::measure(c.write, action, style.face, ui::font::Caption * s) + px(8);
            RECT name{(LONG)box.left + px(44), (LONG)box.top + px(7), (LONG)(box.right - px(12) - actionWidth), (LONG)cy + px(2)};
            RECT state{(LONG)box.left + px(44), (LONG)cy, (LONG)(box.right - px(12) - actionWidth), (LONG)box.bottom - px(7)};
            c.text(d.name, name, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            auto tone = d.attempt == bt::Attempt::Failed ? render::color(style.danger) : d.connected && d.attempt == bt::Attempt::None ? c.accent(.95f) : c.fg(ui::alpha::TextDim);
            c.text(bt::stateText(d, russian), state, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, tone);
            if (!action.empty()) {
                RECT where{(LONG)box.left, (LONG)box.top, (LONG)box.right - px(12), (LONG)box.bottom};
                c.text(action, where, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(lerp(.85f, 1.f, amount)), DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        } else if (item.id == BtEmpty) {
            auto empty = bt::emptyOf(btNow.loaded, btNow.adapter, btNow.radioOn, btNow.devices.size());
            if (empty != bt::Empty::Loading) ui::icons::emptyState(c, item.box, 0xE702, bt::emptyText(empty, tr::russian())); // E702: Bluetooth
        } else if (item.id == BtAdd) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, box, ui::radius::Base, held);
            c.text(tr::pick(L"Add device", L"Добавить устройство"), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(lerp(ui::alpha::TextDim, 1.f, amount)),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == DisplaySettings) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, box, ui::radius::Base, held);
            c.text(tr::pick(L"Windows display settings", L"Настройки экрана Windows"), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM,
                   c.accent(lerp(ui::alpha::TextDim, 1.f, amount)), DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (item.id == OpenSettings) {
            ui::divider(c, 0, (float)r.right, (float)item.box.top);
            ui::pressShade(c, box, ui::radius::Base, held);
            c.text(tr::get(tr::OpenWindowsSettings), item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(lerp(ui::alpha::TextDim, 1.f, amount)),
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    if (clipped) rt->PopAxisAlignedClip();
    fades.end();
    if (keyed && selected >= 0 && selected < (int)items.size()) ui::focusRing(c, render::rect(items[selected].box), ui::radius::Base);
    if (int at = tileDragging ? indexOfId(tileDragging) : -1; at >= 0) { // the tile follows the pointer, a little lifted
        auto slot = render::rect(items[at].box);
        float dx = dragAt.x - pressAt.x - slot.left, dy = dragAt.y - pressAt.y - slot.top; // pressAt: where the tile was grabbed, relative to it
        rt->SetTransform(D2D1::Matrix3x2F::Translation(dx, dy));
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .92f, nullptr,
                                            D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE), nullptr);
        drawTile(c, tileDragging, slot, 1.f);
        rt->PopLayer();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
}
