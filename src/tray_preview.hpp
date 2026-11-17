#pragma once
// Part of tray.cpp: the tray's own drawing for the panel editor. The tray window is hidden while a bar is edited (its icons would
// take the pointer from the bar), so the panel asks for the same pictures here and draws them on its own surface: the same icons,
// text and widths as on the live bar (owner, 14.11.2026: the editor must show the bar as it looks). Called on the panel's thread;
// the figures come from the copy `previewData`, taken under `previewLock`.
struct PreviewCell {
    int kept;
    explicit PreviewCell(float s) : kept(cell) { cell = MulDiv(30, (int)lroundf(s * 96.f), 96); }
    ~PreviewCell() { cell = kept; }
};
// The tray module is loaded but did not start (next to Explorer without `[tray] takeover=1`, Start returns early): no DirectWrite
// factory, theme or font were made, and drawIndicator dereferenced the null `device.write` (17.11.2026: Edit panel crashed at once,
// tray.dll render::text). Then the pictures get them here, on the panel's thread (no tray thread draws), again after EV_CONFIG.
static bool previewStale = true;
static bool previewReady() {
    if (!tray && previewStale) {
        previewStale = false;
        theme.free();
        theme.init(host.config, 96, 14, true);
        panelEnabled = GetPrivateProfileIntW(L"modules", L"panel", 1, host.config) != 0; // vertical(), as loadLayout() reads them
        panelEdge = panel::parseEdge(ini(host.config, L"appearance", L"panelPosition", L"top"));
        fontFace = panelFontName(host.config);
    }
    return device.factories();
}
static bool previewKind(const wchar_t* name, Indicator::Kind& kind) {
    static const std::pair<const wchar_t*, Indicator::Kind> names[] = {
        {L"layout", Indicator::Layout}, {L"network", Indicator::Network}, {L"speed", Indicator::Speed}, {L"sound", Indicator::Sound},
        {L"battery", Indicator::Battery}, {L"quick", Indicator::Quick}, {L"system", Indicator::System}, {L"agents", Indicator::Agents},
        {L"media", Indicator::Media}, {L"mic", Indicator::Mic}, {L"devices", Indicator::Devices}, {L"shelf", Indicator::Shelf}};
    for (auto& n : names)
        if (!wcscmp(n.first, name)) {
            kind = n.second;
            return true;
        }
    return false;
}
// The figures of a module that is not on the live bar (switched off, or no battery here): plain ones, so that the editor can show it.
static Indicator previewFallback(Indicator::Kind kind) {
    Indicator i{kind};
    switch (kind) {
        case Indicator::Layout: {
            std::wstring name;
            i.text = layoutCode(&name);
            break;
        }
        case Indicator::Network: i.link = 2; break;
        case Indicator::Sound: i.level = 80; break;
        case Indicator::Battery: i.level = 80; break;
        case Indicator::Speed:
            i.text = L"↓" + sysmon::rateShort(0, tr::russian());
            i.text2 = L"↑" + sysmon::rateShort(0, tr::russian());
            break;
        case Indicator::System: i.cpu = 12; i.memory = 40; i.gpu = 8; i.gpuKnown = true; break;
        case Indicator::Media: i.idle = true; break; // the modules that show up only now and then: quiet, as an island on the bar shows them
        case Indicator::Mic: i.idle = true; break;
        case Indicator::Devices: i.idle = true; i.level = 80; break;
        default: break;
    }
    return i;
}
static std::vector<Indicator> previewItems(Indicator::Kind kind, bool* live) {
    std::vector<Indicator> items;
    {
        std::lock_guard<std::mutex> hold(previewLock);
        for (auto& i : previewData)
            if (i.kind == kind || (kind == Indicator::Agents && i.kind == Indicator::AgentPin)) items.push_back(i);
    }
    if (live) *live = !items.empty();
    if (items.empty()) items.push_back(previewFallback(kind));
    return items;
}
// Draws one module as the tray row and the widget windows do: centred on `at`, icon and percentage a cell apart but drawn closer.
static void previewDraw(ID2D1DeviceContext* dc, const Indicator& i, const RECT& at, float s) {
    float cx = (at.left + at.right) / 2.f, cy = (at.top + at.bottom) / 2.f, half = cell / 2.f;
    auto icon = D2D1::Point2F(cx, cy), text = icon;
    if (i.cells() > 1) {
        float pull = 4 * s;
        if (vertical()) {
            icon.y = cy - half + pull;
            text.y = cy + half - pull;
        } else {
            icon.x = cx - half + pull;
            text.x = cx + half - pull;
        }
    }
    float slotHalf = (cell - 4 * s) / 2, along = i.cells() * cell / 2.f - 2 * s;
    auto pill = vertical() ? D2D1::RectF(cx - slotHalf, cy - along, cx + slotHalf, cy + along) : D2D1::RectF(cx - along, cy - slotHalf, cx + along, cy + slotHalf);
    drawIndicator(dc, i, icon, text, pill, s, 0.f);
}
// The `cells`-th cell strip of `at` along the bar.
static RECT previewStrip(const RECT& at, int from, int cells) {
    RECT one = at;
    if (vertical()) {
        one.top = at.top + from * cell;
        one.bottom = one.top + cells * cell;
    } else {
        one.left = at.left + from * cell;
        one.right = one.left + cells * cell;
    }
    return one;
}
// Is the module on the live bar (else the editor shows it veiled)? 1 yes, 0 no, -1 unknown name.
extern "C" __declspec(dllexport) int WidgetLive(const wchar_t* name) {
    Indicator::Kind kind;
    if (!name || !previewKind(name, kind)) return -1;
    bool live = false;
    previewItems(kind, &live);
    return live ? 1 : 0;
}
// Paints the module `name` from the start of `at` at the scale `s` (the agents island: its icons side by side); `opacity` < 1 for
// a module that is not live. Returns its cells.
extern "C" __declspec(dllexport) int PaintWidget(ID2D1DeviceContext* dc, const wchar_t* name, const RECT* at, float s, float opacity) {
    Indicator::Kind kind;
    if (!dc || !at || !name || !previewKind(name, kind) || !previewReady()) return 0;
    auto items = previewItems(kind, nullptr);
    PreviewCell own(s);
    if (opacity < .99f)
        dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
    int cells = 0;
    for (auto& i : items) {
        previewDraw(dc, i, previewStrip(*at, cells, i.cells()), s);
        cells += i.cells();
        if (kind != Indicator::Agents) break;
    }
    if (opacity < .99f) dc->PopLayer();
    return cells;
}
// The rest of the live tray after the widgets: the drawer button. `at` starts where the widgets end. Returns the cells painted.
// (Device charge, muted microphone, player and shelf are widgets of their own now, 18.11.2026: chips like the others.)
extern "C" __declspec(dllexport) int PaintTrayRest(ID2D1DeviceContext* dc, const RECT* at, float s) {
    if (!dc || !at || !previewReady()) return 0;
    PreviewCell own(s);
    int cells = 0;
    if (previewChevron) { // the drawer button, closed: four rounded tiles
        RECT one = previewStrip(*at, cells, 1);
        float cx = (one.left + one.right) / 2.f, cy = (one.top + one.bottom) / 2.f;
        ID2D1SolidColorBrush* brush = nullptr;
        dc->CreateSolidColorBrush(render::color(theme.fg, .65f), &brush);
        if (brush) {
            float tile = 3.6f * s, gap = 1.8f * s, half = tile + gap / 2;
            for (int k = 0; k < 4; ++k) {
                float x = cx + ((k & 1) ? gap / 2 : -half), y = cy + ((k & 2) ? gap / 2 : -half);
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + tile, y + tile), 1.3f * s, 1.3f * s), brush);
            }
        }
        render::release(brush);
        ++cells;
    }
    return cells;
}
