#pragma once
#include "ui_kit.hpp"
#include "strings.hpp"
#include "onboarding_model.hpp"

namespace onboarding {
inline const wchar_t* lessonName(int page) {
    static const wchar_t* en[] = {L"Welcome",    L"The launcher", L"Automatic tiling", L"Floating windows",
                                  L"Workspaces", L"Your style",   L"A safe way out",   L"Ready to go"};
    static const wchar_t* ru[] = {L"Добро пожаловать", L"Лаунчер",   L"Тайлинг",          L"Плавающие окна",
                                  L"Пространства",     L"Ваш стиль", L"Безопасный выход", L"Можно начинать"};
    return tr::pick(en[std::clamp(page, 0, FinishPage)], ru[std::clamp(page, 0, FinishPage)]);
}
inline const wchar_t* heading(int page) {
    static const wchar_t* en[] = {L"A calmer place to work",          L"Find it. Open it. Keep going.",
                                  L"Let the windows make room",       L"Some windows need freedom",
                                  L"A separate place for every task", L"Make Shellarchy feel like yours",
                                  L"You can always go back",          L"Your desktop, your rhythm"};
    static const wchar_t* ru[] = {L"Больше порядка. Меньше суеты.",  L"Найти. Открыть. Продолжить.",
                                  L"Окна сами найдут своё место",    L"Иногда окну нужна свобода",
                                  L"Для каждой задачи — своё место", L"Пусть Shellarchy станет вашим",
                                  L"Вы всегда можете вернуться",     L"Ваш рабочий стол. Ваш ритм."};
    return tr::pick(en[std::clamp(page, 0, FinishPage)], ru[std::clamp(page, 0, FinishPage)]);
}
inline const wchar_t* explanation(int page) {
    static const wchar_t* en[] = {L"Six short lessons. Watch a demonstration, then try it on a teaching desktop. Your "
                                  L"own windows and settings stay where they are.",
                                  L"The launcher brings applications into one search box. In Practice, open the "
                                  L"teaching launcher, type Notes, then open the result.",
                                  L"Tiling arranges windows without overlap. Add a second window, then drag the "
                                  L"divider or use the resize buttons. Both windows stay visible.",
                                  L"Tiled windows share the screen. Floating windows move freely above them. Float "
                                  L"Notes, move it, then return it to the layout.",
                                  L"Workspaces are separate groups of windows, not extra monitors. Move Notes to space "
                                  L"2, visit it, then return to space 1. The window is still there.",
                                  L"Appearance, panel position and shortcuts live in Preferences. Try a light or dark "
                                  L"teaching theme below. It changes only this preview.",
                                  L"Exit Shellarchy from the panel menu to return to Windows. Rehearse the exit below. "
                                  L"This is a simulation: Shellarchy will keep running.",
                                  L"Keep the shortcuts you need and learn the rest as you go. You can reopen these "
                                  L"lessons from the panel menu or Preferences → Panel and modules."};
    static const wchar_t* ru[] = {
        L"Шесть коротких уроков. Посмотрите пример, затем попробуйте на учебном рабочем столе. Ваши окна и настройки "
        L"останутся на своих местах.",
        L"Лаунчер собирает приложения в одном поиске. В практике откройте учебный лаунчер, введите «Заметки» и "
        L"откройте результат.",
        L"Тайлинг размещает окна без наложений. Добавьте второе окно, затем потяните разделитель или нажмите кнопки "
        L"изменения ширины. Оба окна останутся видимыми.",
        L"Плиточные окна делят экран, а плавающие можно свободно перемещать. Сделайте «Заметки» плавающими, "
        L"переместите и верните в раскладку.",
        L"Пространства — это отдельные группы окон, а не дополнительные мониторы. Перенесите «Заметки» в пространство "
        L"2, перейдите туда и вернитесь в 1. Окно никуда не пропало.",
        L"Оформление, положение панели и сочетания клавиш находятся в настройках. Попробуйте светлую или тёмную тему "
        L"ниже: изменится только учебный пример.",
        L"Чтобы вернуться к Windows, выберите выход из Shellarchy в меню панели. Потренируйтесь ниже: это имитация, "
        L"сама оболочка продолжит работать.",
        L"Запомните нужные сочетания, а остальное осваивайте постепенно. Уроки всегда доступны в меню панели и в "
        L"настройках → «Панель и модули»."};
    return tr::pick(en[std::clamp(page, 0, FinishPage)], ru[std::clamp(page, 0, FinishPage)]);
}
inline const wchar_t* mediaStem(int lesson) {
    static const wchar_t* names[] = {L"welcome",    L"launcher",   L"tiling",   L"floating",
                                     L"workspaces", L"appearance", L"recovery", L"finish"};
    return names[std::clamp(lesson, 0, FinishPage)];
}
// ---- demonstration direction: camera and cursor
// ---------------------------------------------------------------------------- Keyframes are interpolated with
// smoothstep, so the camera glides and the cursor travels instead of jumping.
struct Keyframe {
    double t;
    float a, b, c; // camera: zoom, focus x, focus y; cursor: x, y, pressed (0..1)
};
inline double smooth(double x) {
    x = std::clamp(x, 0., 1.);
    return x * x * (3 - 2 * x);
}
inline void along(const Keyframe* k, int n, double f, float& a, float& b, float& c) {
    if (f <= k[0].t) {
        a = k[0].a;
        b = k[0].b;
        c = k[0].c;
        return;
    }
    for (int i = 1; i < n; ++i)
        if (f <= k[i].t) {
            float u = (float)smooth((f - k[i - 1].t) / std::max(1e-6, k[i].t - k[i - 1].t));
            a = k[i - 1].a + (k[i].a - k[i - 1].a) * u;
            b = k[i - 1].b + (k[i].b - k[i - 1].b) * u;
            c = k[i - 1].c + (k[i].c - k[i - 1].c) * u;
            return;
        }
    a = k[n - 1].a;
    b = k[n - 1].b;
    c = k[n - 1].c;
}
struct Direction {
    const Keyframe* camera;
    int cameras;
    const Keyframe* cursor;
    int cursors;
    const double* clicks;
    int clickCount;
};
inline Direction direction(int lesson, const Desktop& d, Keyframe* scratch) {
    static const Keyframe cam1[] = {{0, 1, 480, 240},    {.12, 1, 480, 240},    {.22, 1.9, 120, 50},
                                    {.34, 1.9, 120, 50}, {.44, 1.3f, 480, 232}, {.84, 1.3f, 480, 232},
                                    {.95, 1, 480, 240}};
    static const Keyframe cur1[] = {{0, 300, 300, 0},   {.12, 300, 300, 0}, {.19, 78, 34, 0},  {.30, 440, 160, 0},
                                    {.56, 440, 160, 0}, {.66, 390, 212, 0}, {.92, 390, 212, 0}};
    static const double clk1[] = {.19, .68};
    static const Keyframe cam2[] = {{0, 1, 480, 240},      {.14, 1, 480, 240},   {.26, 1.45, 700, 250},
                                    {.38, 1.45, 700, 250}, {.50, 1.7, 470, 254}, {.80, 1.7, 470, 254},
                                    {.94, 1, 480, 240}};
    static const Keyframe cur2[] = {{0, 640, 400, 0},   {.20, 640, 400, 0}, {.30, 700, 180, 0}, {.40, 556, 254, 0},
                                    {.44, 556, 254, 1}, {.76, 392, 254, 1}, {.80, 392, 254, 0}, {.95, 700, 330, 0}};
    static const double clk2[] = {};
    static const Keyframe cam4[] = {
        {0, 1, 480, 240}, {.12, 1, 480, 240}, {.24, 1.5, 270, 110}, {.88, 1.5, 270, 110}, {.97, 1, 480, 240}};
    static const Keyframe cur4[] = {{0, 420, 220, 0},  {.30, 420, 220, 0}, {.40, 218, 34, 0},
                                    {.72, 218, 34, 0}, {.78, 176, 34, 0},  {.92, 176, 34, 0}};
    static const double clk4[] = {.45, .80};
    switch (lesson) {
        case 1: return {cam1, 7, cur1, 7, clk1, 2};
        case 2: return {cam2, 7, cur2, 8, clk2, 0};
        case 3: { // the camera and the cursor follow the floating window
            float fx = (float)d.floatX + 206, fy = (float)d.floatY + 134;
            scratch[0] = {0, 1, 480, 240};
            scratch[1] = {.12, 1, 480, 240};
            scratch[2] = {.22, 1.4f, fx, fy};
            scratch[3] = {.80, 1.4f, fx, fy};
            scratch[4] = {.92, 1, 480, 240};
            scratch[5] = {0, 520, 400, 0};
            scratch[6] = {.14, 520, 400, 0};
            scratch[7] = {.24, (float)d.floatX + 94, (float)d.floatY + 20, 0};
            scratch[8] = {.40, (float)d.floatX + 94, (float)d.floatY + 20, 1};
            scratch[9] = {.72, (float)d.floatX + 94, (float)d.floatY + 20, 1};
            scratch[10] = {.76, (float)d.floatX + 94, (float)d.floatY + 20, 0};
            scratch[11] = {.95, 700, 380, 0};
            return {scratch, 5, scratch + 5, 7, nullptr, 0};
        }
        case 4: return {cam4, 5, cur4, 6, clk4, 2};
    }
    return {nullptr, 0, nullptr, 0, nullptr, 0};
}
// This is the actual Practice canvas. The media exporter renders it too, so shipped lessons and exercises cannot drift.
inline void scene(ID2D1RenderTarget* rt, IDWriteFactory* write, const Desktop& d, int lesson, double fraction = 1.) {
    ui::Style st;
    st.s = 1;
    st.bg = d.light ? RGB(243, 245, 248) : RGB(20, 25, 34);
    st.fg = d.light ? RGB(32, 43, 57) : RGB(232, 239, 249);
    st.accent = d.light ? RGB(55, 96, 172) : RGB(143, 181, 244);
    st.muted = d.light ? RGB(80, 96, 117) : RGB(166, 182, 204);
    st.chrome = d.light ? RGB(226, 232, 242) : RGB(12, 17, 25);
    ui::Canvas c{rt, write, st};
    auto box = [](float x, float y, float w, float h) {
        return D2D1::RectF(x, y, x + w, y + h);
    };
    auto text = [&](const std::wstring& value, int x, int y, int w, int h, float size, COLORREF ink) {
        c.text(value, {x, y, x + w, y + h}, size, DWRITE_FONT_WEIGHT_NORMAL, render::color(ink));
    };
    rt->Clear(render::color(st.chrome));
    if (lesson >= 1 && lesson <= 4 &&
        fraction < 1.) { // the camera: zoom into the part of the desktop the lesson is about
        Keyframe cameraScratch[12];
        auto dir = direction(lesson, d, cameraScratch);
        float zoom = 1, fx = 480, fy = 240, unused = 0;
        if (dir.camera) along(dir.camera, dir.cameras, fraction, zoom, fx, fy);
        (void)unused;
        float tx = std::clamp(480 - fx * zoom, 960 - 960 * zoom, 0.f),
              ty = std::clamp(240 - fy * zoom, 480 - 480 * zoom, 0.f);
        rt->SetTransform(D2D1::Matrix3x2F::Scale(zoom, zoom) * D2D1::Matrix3x2F::Translation(tx, ty));
    }
    c.fill(box(0, 0, 960, 480), 0, render::color(st.chrome));
    c.fill(box(14, 12, 932, 42), 8, render::color(st.bg));
    text(L"◇ SHELLARCHY", 28, 18, 126, 28, 13, st.accent);
    for (int i = 1; i <= 2; ++i) {
        if (d.workspace == i) c.fill(box(160 + (i - 1) * 42, 18, 34, 28), 6, render::color(st.accent, .16f));
        text(std::to_wstring(i), 171 + (i - 1) * 42, 18, 26, 28, 13, st.fg);
    }
    text(tr::pick(L"TEACHING DESKTOP", L"УЧЕБНЫЙ РАБОЧИЙ СТОЛ"), 636, 18, 240, 28, 11, st.muted);
    text(L"10:24", 886, 18, 52, 28, 12, st.fg);
    auto window = [&](layout::Rect r, bool notes) {
        auto body = box((float)r.x, (float)r.y, (float)r.w, (float)r.h);
        c.fill(body, 8, render::color(st.bg));
        c.stroke(body, 8, render::color(st.accent, notes ? .65f : .18f));
        text(notes ? tr::pick(L"Notes", L"Заметки") : tr::pick(L"Browser", L"Браузер"), r.x + 18, r.y + 6, r.w - 78, 30,
             14, st.fg);
        text(L"—  □  ×", r.x + r.w - 72, r.y + 6, 62, 30, 12, st.muted);
        c.line({(float)r.x + 1, (float)r.y + 42}, {(float)(r.x + r.w - 1), (float)r.y + 42}, render::color(st.fg, .10f),
               1.f);
        int padding = 20;
        text(notes ? tr::pick(L"A little room for ideas", L"Немного места для идей")
                   : tr::pick(L"A place to focus", L"Место для главного"),
             r.x + padding, r.y + 60, r.w - 40, 30, 17, st.fg);
        for (int row = 0; row < 4 && 120 + row * 35 < r.h; ++row)
            c.fill(box((float)r.x + padding, (float)r.y + 116 + row * 35,
                       (float)(r.w - 2 * padding) * (row == 3 ? .45f : .78f), 7),
                   3, render::color(st.fg, .10f));
        if (notes && d.floating)
            text(tr::pick(L"FLOATING", L"ПЛАВАЮЩЕЕ"), r.x + padding, r.y + r.h - 38, r.w - 40, 25, 11, st.accent);
    };
    if (d.restored) {
        c.fill(box(0, 432, 960, 48), 0, render::color(st.bg));
        text(tr::pick(L"Windows taskbar", L"Панель задач Windows"), 356, 440, 300, 28, 15, st.fg);
        text(tr::pick(L"Practice complete — nothing on your PC was changed",
                      L"Готово — на вашем компьютере ничего не изменилось"),
             180, 206, 650, 42, 20, st.accent);
    } else {
        bool showNotes = d.workspace == d.notesWorkspace;
        int count = d.windows == 2 && showNotes && !d.floating ? 2 : 1;
        auto rects = layout::tile({14, 68, 932, 392}, count, 10, d.ratio);
        if (d.workspace == 1) window(rects[0], false);
        if (showNotes && (d.windows == 2 || lesson == 4)) {
            auto r = d.floating         ? layout::Rect{d.floatX, d.floatY, 412, 268}
                     : d.workspace == 2 ? layout::Rect{116, 90, 728, 342}
                     : rects.size() > 1 ? rects[1]
                                        : layout::Rect{500, 86, 420, 352};
            window(r, true);
        }
        if (lesson == 2 && count == 2) {
            float x = (float)(rects[0].x + rects[0].w + 5);
            c.fill(box(x - 2, 210, 4, 86), 2, render::color(st.accent));
        }
        if (d.launcher) {
            c.fill(box(248, 100, 464, 258), 10, render::color(st.bg));
            c.stroke(box(248, 100, 464, 258), 10, render::color(st.accent, .5f));
            std::wstring query = tr::pick(L"Notes", L"Заметки");
            if (fraction > .25)
                query.resize(
                    std::max<size_t>(1, std::min(query.size(), (size_t)((fraction - .25) / .25 * query.size()))));
            else
                query = tr::pick(L"Search applications…", L"Поиск приложений…");
            text(query, 272, 118, 410, 38, 18, st.muted);
            if (fraction > .38) {
                c.fill(box(264, 181, 430, 58), 8, render::color(st.accent, .16f));
                text(tr::pick(L"Notes", L"Заметки"), 284, 188, 300, 36, 18, st.fg);
                text(tr::pick(L"Enter to open", L"Enter — открыть"), 284, 254, 310, 28, 12, st.muted);
            }
        }
        if (lesson == 5) {
            c.fill(box(234, 100, 492, 286), 10, render::color(st.bg));
            c.stroke(box(234, 100, 492, 286), 10, render::color(st.accent, .4f));
            text(tr::pick(L"Appearance", L"Внешний вид"), 260, 118, 430, 36, 21, st.fg);
            text(tr::pick(L"Dark", L"Тёмная"), 282, 194, 150, 40, 18, st.fg);
            text(tr::pick(L"Light", L"Светлая"), 510, 194, 150, 40, 18, st.fg);
            c.stroke(box(d.light ? 494 : 266, 182, 190, 80), 8, render::color(st.accent), 2);
            text(tr::pick(L"Preview only — your theme is unchanged", L"Только пример — ваша тема не изменится"), 260,
                 298, 440, 36, 14, st.muted);
        }
        if (d.exitMenu) {
            c.fill(box(20, 62, 330, 168), 8, render::color(st.bg));
            c.stroke(box(20, 62, 330, 168), 8, render::color(st.accent, .5f));
            text(tr::pick(L"Preferences", L"Настройки"), 40, 76, 286, 32, 16, st.fg);
            text(tr::pick(L"Learning Shellarchy", L"Знакомство с Shellarchy"), 40, 120, 286, 32, 16, st.fg);
            c.fill(box(30, 166, 310, 46), 6, render::color(st.accent, .15f));
            text(tr::pick(L"Exit Shellarchy", L"Выйти из Shellarchy"), 40, 172, 286, 32, 16, st.accent);
        }
    }
    // Recorded demonstrations include the cursor, click rings and a silent caption. Practice is unannotated and
    // user-driven.
    if (lesson >= 1 && lesson <= 4 && fraction < 1.) {
        const wchar_t* caption = L"";
        if (lesson == 1)
            caption = fraction < .20   ? tr::pick(L"Open the launcher", L"Откройте лаунчер")
                      : fraction < .55 ? tr::pick(L"Type the application name", L"Введите название приложения")
                                       : tr::pick(L"Open the matching result", L"Откройте найденное приложение");
        if (lesson == 2)
            caption = fraction < .30 ? tr::pick(L"Add a second window", L"Добавьте второе окно")
                                     : tr::pick(L"Drag the divider to change the split",
                                                L"Потяните разделитель — изменится ширина окон");
        if (lesson == 3)
            caption = fraction < .40   ? tr::pick(L"Switch Notes to floating mode", L"Включите плавающий режим")
                      : fraction < .80 ? tr::pick(L"Move it by its title bar", L"Переместите окно за заголовок")
                                       : tr::pick(L"Return the window to tiling", L"Верните окно в тайлинг");
        if (lesson == 4)
            caption = fraction < .45   ? tr::pick(L"Move Notes to space 2", L"Перенесите окно в пространство 2")
                      : fraction < .80 ? tr::pick(L"Visit space 2 — Notes is here", L"Перейдите в 2 — окно на месте")
                                       : tr::pick(L"Return to space 1", L"Вернитесь в пространство 1");
        Keyframe scratch[12];
        auto dir = direction(lesson, d, scratch);
        float cx = 80, cy = 34, press = 0, unused = 0;
        if (dir.cursor) along(dir.cursor, dir.cursors, fraction, cx, cy, press);
        (void)unused;
        ID2D1SolidColorBrush* brush = nullptr;
        rt->CreateSolidColorBrush(render::color(st.accent), &brush);
        if (brush) {
            for (int i = 0; i < dir.clickCount; ++i) { // a ring grows and fades over 0.07 of the clip
                double age = (fraction - dir.clicks[i]) / .07;
                if (age < 0 || age > 1) continue;
                float k = (float)smooth(age);
                brush->SetOpacity(1.f - k);
                rt->DrawEllipse(D2D1::Ellipse({cx, cy}, 10 + 26 * k, 10 + 26 * k), brush, 2);
            }
            brush->SetOpacity(1.f);
            float radius = 12 - 3 * press; // the ring closes while the button is held
            rt->DrawEllipse(D2D1::Ellipse({cx, cy}, radius, radius), brush, 2);
            rt->FillEllipse(D2D1::Ellipse({cx, cy}, 3 + 3 * press, 3 + 3 * press), brush);
            brush->Release();
        }
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        float captionWidth = std::min(900.f, ui::measure(write, caption, st.face, 13) + 44);
        c.fill(box(480 - captionWidth / 2, 436, captionWidth, 32), 16, D2D1::ColorF(0, 0, 0, .72f));
        c.text(caption, {(int)(480 - captionWidth / 2), 436, (int)(480 + captionWidth / 2), 468}, 13,
               DWRITE_FONT_WEIGHT_NORMAL, D2D1::ColorF(1, 1, 1, .95f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
} // namespace onboarding
