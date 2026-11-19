#pragma once
// Part of quick.cpp: the Focus page (R56). The Focus tile opens it: two wheels, hours and minutes, that scroll like Apple's timer
// (drag, mouse wheel, Up/Down, a click on a number), and a Start button. What was chosen is kept (`[quick] focusMinutes`) and is
// what the tile offers next time. Starting writes `focusUntil` (when it ends) and `focusSeconds` (how long it is): the tray module
// ends it with a card, the panel shows the minutes that are left next to the clock, the tile shows them too.
static void writeSetting(const wchar_t* section, const wchar_t* key, const wchar_t* value); // quick_actions.hpp
namespace quickfocus {
constexpr int RowDip = 40, Rows = 5;
constexpr int Counts[2] = {24, 60}; // hours 0..23, minutes 0..59; both wheels go round
static float pos[2] = {0.f, 25.f};  // where a wheel is drawn, in rows (fractional while it moves)
static float goal[2] = {0.f, 25.f}; // where it comes to rest (a whole row)
static float vel[2] = {0.f, 0.f};
static int held = -1;               // the wheel under the pointer: 0 hours, 1 minutes
static float heldFrom = 0.f, heldY = 0.f, heldCenter = 0.f, lastPos = 0.f;
static bool moved = false;
static double lastMoveMs = 0;
static int wrap(int value, int count) { return ((value % count) + count) % count; }
static int valueOf(int wheel) { return wrap((int)lroundf(goal[wheel]), Counts[wheel]); }
static int totalMinutes() { return valueOf(0) * 60 + valueOf(1); }
static void setTotal(int minutes) {
    minutes = std::clamp(minutes, 0, 24 * 60 - 1);
    pos[0] = goal[0] = (float)(minutes / 60);
    pos[1] = goal[1] = (float)(minutes % 60);
    vel[0] = vel[1] = 0.f;
    held = -1;
}
// The page is about to open: the wheels rest on what was chosen last time.
static void open() { setTotal(rememberedFocusMinutes()); }
// One row further (or back), as the mouse wheel and the arrow keys do; steps in a row add up.
static void stepBy(int wheel, int rows) {
    goal[wheel] = lroundf(goal[wheel]) + (float)rows;
    if (held == wheel) held = -1;
}
// ---- Pointer: the wheel follows the finger, lets go with a little momentum and settles on a row ---------------------------
static void press(int wheel, int y, int centerY) {
    held = wheel;
    heldFrom = pos[wheel];
    heldY = (float)y;
    heldCenter = (float)centerY;
    lastPos = pos[wheel];
    lastMoveMs = nowMs();
    vel[wheel] = 0.f;
    moved = false;
    goal[wheel] = pos[wheel];
}
static void drag(int y) {
    if (held < 0) return;
    float row = (float)px(RowDip);
    pos[held] = heldFrom + (heldY - (float)y) / row;
    if (fabsf((float)y - heldY) > (float)px(4)) moved = true;
    double now = nowMs(), dt = (now - lastMoveMs) / 1000.0;
    if (dt > .001) {
        vel[held] = vel[held] * .6f + .4f * (pos[held] - lastPos) / (float)dt;
        lastPos = pos[held];
        lastMoveMs = now;
    }
    goal[held] = pos[held];
}
static void release() {
    if (held < 0) return;
    int wheel = held;
    held = -1;
    float row = (float)px(RowDip);
    if (!moved) { // a click on a number: that number comes to the middle
        goal[wheel] = lroundf(pos[wheel] + (heldY - heldCenter) / row);
        return;
    }
    float v = (nowMs() - lastMoveMs > 90.0) ? 0.f : std::clamp(vel[wheel], -14.f, 14.f); // a pause before letting go: no momentum
    goal[wheel] = lroundf(pos[wheel] + v * .22f);
}
// Each frame: wheels that are not held ease to their rest row; true while something still moves.
static bool step(float dt) {
    if (page != PageFocus) return false;
    bool busy = held >= 0;
    for (int w = 0; w < 2; ++w) {
        if (held == w) continue;
        if (ui::reducedMotion()) pos[w] = goal[w];
        else pos[w] += (goal[w] - pos[w]) * (1.f - expf(-15.f * dt));
        if (fabsf(goal[w] - pos[w]) < .003f) {
            int v = valueOf(w); // settled: back to 0..count-1 so the numbers never grow
            pos[w] = goal[w] = (float)v;
        } else
            busy = true;
    }
    return busy;
}
// ---- Layout and drawing --------------------------------------------------------------------------------------------------------
static void layout() {
    items.clear();
    int w = panelWidth, y = px(52) + px(10), left = px(16), right = w - px(16);
    items.push_back({RECT{px(8), px(8), px(8) + px(36), px(44)}, PageBack});
    int gap = px(12), column = (right - left - gap) / 2, wheelHeight = px(RowDip) * Rows;
    items.push_back({RECT{left, y, left + column, y + wheelHeight}, FocusWheelHours});
    items.push_back({RECT{right - column, y, right, y + wheelHeight}, FocusWheelMinutes});
    y += wheelHeight + px(8);
    items.push_back({RECT{left, y, right, y + px(30)}, FocusNote});
    y += px(36);
    items.push_back({RECT{left, y, right, y + px(44)}, FocusStart});
    y += px(44) + px(14);
    finishPage(y);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
}
static void drawWheel(const ui::Canvas& c, const Item& item, float amount) {
    int wheel = item.id - FocusWheelHours, count = Counts[wheel];
    float row = (float)px(RowDip);
    auto box = render::rect(item.box);
    float cy = (box.top + box.bottom) / 2, cx = (box.left + box.right) / 2;
    // the band under the number in the middle (the "glass" a drum is read through)
    c.fill(D2D1::RectF(box.left, cy - row / 2 + px(2), box.right, cy + row / 2 - px(2)), ui::radius::Base, c.fg(.08f + .04f * amount + (held == wheel ? .04f : 0.f)));
    c.rt->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float p = pos[wheel];
    int first = (int)floorf(p) - 3;
    for (int j = first; j <= first + 7; ++j) {
        float d = (float)j - p, ad = fabsf(d);
        if (ad > 2.6f) continue;
        float nearness = std::clamp(1.f - ad, 0.f, 1.f);
        float y = cy + d * row;
        RECT r{(LONG)box.left, (LONG)(y - row / 2), (LONG)(cx + px(10)), (LONG)(y + row / 2)};
        c.text(std::to_wstring(wrap(j, count)), r, 15.f + 9.f * nearness, nearness > .5f ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
               c.fg(std::clamp(1.f - ad * .36f, .1f, 1.f)), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    RECT unit{(LONG)(cx + px(16)), (LONG)(cy - row / 2), (LONG)box.right, (LONG)(cy + row / 2)};
    c.text(wheel == 0 ? tr::pick(L"h", L"ч") : tr::pick(L"min", L"мин"), unit, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.75f));
    c.rt->PopAxisAlignedClip();
}
static void drawItem(const ui::Canvas& c, const Item& item, const D2D1_RECT_F& box, float held_, float amount) {
    int minutes = totalMinutes();
    if (isFocusWheel(item.id)) drawWheel(c, item, amount);
    else if (item.id == FocusNote) {
        c.text(minutes > 0 ? tr::pick(L"Notifications pause until it ends.", L"Уведомления приостановлены до конца.") : tr::pick(L"Choose how long.", L"Выберите, на сколько."),
               item.box, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.6f), DWRITE_TEXT_ALIGNMENT_CENTER);
    } else if (item.id == FocusStart) {
        ui::State st;
        st.hot = amount;
        st.down = held_ > .01f;
        st.disabled = minutes <= 0;
        ui::button(c, box, std::wstring(tr::pick(L"Start", L"Начать")) + (minutes > 0 ? L" · " + focusLengthText(minutes) : std::wstring()), ui::Kind::Primary, st);
    }
}
// Starts the session: it ends `minutes` from now, and the choice is remembered for the next time.
static void start() {
    int minutes = totalMinutes();
    if (minutes <= 0) return; // nothing chosen: the button is dimmed and does nothing
    long long now = (long long)time(nullptr);
    writeSetting(L"quick", L"focusMinutes", std::to_wstring(minutes).c_str());
    writeSetting(L"quick", L"focusSeconds", std::to_wstring(minutes * 60).c_str()); // before focusUntil: whoever sees the end knows the length
    writeSetting(L"quick", L"focusUntil", std::to_wstring(now + minutes * 60).c_str());
    startClose();
}
} // namespace quickfocus
static void layoutFocus() { quickfocus::layout(); }
static void drawFocusItem(const ui::Canvas& c, const Item& item, const D2D1_RECT_F& box, float held, float amount) { quickfocus::drawItem(c, item, box, held, amount); }
