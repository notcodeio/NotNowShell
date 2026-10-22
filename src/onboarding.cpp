// First-run learning centre: shipped local media + an isolated teaching desktop.
// Practice uses the production layout solver. It does not move/hide/launch real user windows or write shell settings.
#include "onboarding_scene.hpp"
#include "onboarding_look.hpp"
#include "onboarding_state.hpp"
#include "onboarding_media.hpp"
#include "paths.hpp"
#include <commctrl.h>
#include <uxtheme.h>
#include <map>

namespace {
using onboarding::Action;
enum Button {
    Previous = 10,
    Next,
    Skip,
    Later,
    Demo,
    Practice,
    Play,
    Repeat,
    FirstAction,
    SecondAction,
    ThirdAction,
    OpenPreferences,
    Restart,
    LessonBase = 100,
    Search = 200
};
HWND window = nullptr, videoWindow = nullptr, searchBox = nullptr;
WNDPROC oldEdit = nullptr;
std::map<int, HWND> buttons;
std::map<int, render::HwndTarget> buttonTargets;
std::wstring config, root;
std::wstring captureDirectory; // explicit QA option; never captures the user's screen
BOOL shell = FALSE;
HANDLE parent = nullptr;
onboarding::Progress progress;
onboarding::Desktop desktop;
onboarding::Video video;
ui::Style style;
render::Device device;
render::HwndTarget target;
ID2D1Bitmap* poster = nullptr;
render::BitmapOwner posterOwner;
HFONT controlFont = nullptr;
RECT preview{};
bool practice = false, saveFailed = false, dragging = false, playing = false, loading = false;
bool videoStarted = false;
int dragKind = 0;
POINT dragOffset{};
ULONGLONG playRequested = 0, keyFlashAt = 0;
onboarding::look::Frame frame;
// The window has its own palette (light or dark like the theme), see onboarding_look.hpp.
ui::Style paintStyle() {
    ui::Style a = style;
    bool light = skin::isLight(style.bg);
    a.bg = a.chrome = light ? RGB(245, 245, 247) : RGB(0, 0, 0);
    a.fg = light ? RGB(29, 29, 31) : RGB(245, 245, 247);
    a.accent = light ? RGB(0, 113, 227) : RGB(41, 151, 255);
    a.muted = light ? RGB(110, 110, 115) : RGB(161, 161, 166);
    a.field = light ? RGB(255, 255, 255) : RGB(28, 28, 30);
    return a;
}
int page() {
    return progress.page;
}
int px(float value) {
    return (int)lroundf(value * style.s);
}
void arrange();
void centerActions();
void refresh();
void choosePage(int);
void action(Action, int = 0, bool = false);
const wchar_t* pick(const wchar_t* en, const wchar_t* ru) {
    return tr::pick(en, ru);
}
void save() {
    saveFailed = !onboarding::store(config, progress);
}
bool lesson() {
    return page() >= 1 && page() <= (int)onboarding::Lessons;
}
bool hasVideo() {
    return page() >= 1 && page() <= 4;
}
bool russian() {
    return std::wstring(tr::pick(L"en", L"ru")) == L"ru";
}
void applyChrome() { // title bar in the page colours (dark mode, caption/text/border colours: Windows 11)
    auto ps = paintStyle();
    BOOL dark = !skin::isLight(ps.bg);
    COLORREF caption = ps.bg, ink = ps.fg, border = ps.bg;
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(window, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(window, 36, &ink, sizeof(ink));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
}
std::wstring asset(const wchar_t* extension) {
    return root + L"\\onboarding\\" + (russian() ? L"ru" : L"en") + L"\\" + onboarding::mediaStem(page()) + extension;
}
void invalidatePoster() {
    render::release(poster);
    posterOwner = {};
}
void stopVideo() {
    KillTimer(window, 2);
    video.close();
    playing = false;
    if (videoWindow) ShowWindow(videoWindow, SW_HIDE);
}
void text(int id, const wchar_t* value) {
    SetWindowTextW(buttons[id], value);
}
void show(int id, bool visible) {
    ShowWindow(buttons[id], visible ? SW_SHOWNA : SW_HIDE);
}
void enabled(int id, bool on) {
    EnableWindow(buttons[id], on);
}
void place(int id, int x, int y, int w, int h) {
    SetWindowPos(buttons[id], nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
bool notesMatch() {
    wchar_t value[128]{};
    GetWindowTextW(searchBox, value, 128);
    std::wstring q = value;
    if (!q.empty()) CharLowerBuffW(q.data(), (DWORD)q.size());
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    return !q.empty() && (std::wstring(L"notes").find(q) != std::wstring::npos ||
                          std::wstring(L"заметки").find(q) != std::wstring::npos);
}
std::wstring shortcut() {
    if (page() == 1) return hotkeyText(config.c_str(), L"launcher", L"Mod+Space", shell);
    if (page() == 2)
        return hotkeyText(config.c_str(), L"growMaster", L"Mod+O", shell) + L" / " +
               hotkeyText(config.c_str(), L"shrinkMaster", L"Mod+I", shell);
    if (page() == 3) return hotkeyText(config.c_str(), L"float", L"Mod+F", shell);
    if (page() == 4)
        return hotkeyText(config.c_str(), L"move2", L"Mod+Shift+2", shell) + L" → " +
               hotkeyText(config.c_str(), L"workspace2", L"Mod+2", shell);
    if (page() == 5) return hotkeyText(config.c_str(), L"settings", L"Mod+S", shell);
    if (page() == 6) return hotkeyText(config.c_str(), L"emergency", L"Ctrl+Alt+Shift+Escape", shell);
    return L"";
}
std::wstring task() {
    if (!practice)
        return hasVideo()
                   ? pick(L"Watch the clip, then select Practice. The clip is a recording of this teaching desktop.",
                          L"Посмотрите ролик и перейдите к практике. На видео — запись этого учебного рабочего стола.")
                   : pick(L"Look at the example, then try the action in Practice.",
                          L"Рассмотрите пример, затем попробуйте действие в практике.");
    if (progress.done(page()))
        return pick(L"Done! You can repeat the exercise or continue to the next lesson.",
                    L"Получилось! Можно повторить упражнение или перейти к следующему уроку.");
    switch (page()) {
        case 1:
            return !desktop.launcher
                       ? pick(L"Open the teaching launcher using the button or the Shellarchy logo in the preview.",
                              L"Откройте учебный лаунчер кнопкой или нажмите логотип Shellarchy в примере.")
                       : pick(L"Type Notes in the search field, then press Enter or Open Notes.",
                              L"Введите «Заметки» в поле поиска, затем нажмите Enter или «Открыть заметки».");
        case 2:
            return desktop.windows < 2
                       ? pick(L"Add a second window. Shellarchy will share the available space between them.",
                              L"Добавьте второе окно. Shellarchy разделит между ними доступное место.")
                       : pick(L"Drag the bright divider between the windows, or use Narrower / Wider.",
                              L"Потяните яркий разделитель между окнами или нажмите «Уже» / «Шире».");
        case 3:
            return !desktop.floating ? pick(L"Make Notes a floating window.", L"Сделайте «Заметки» плавающим окном.")
                   : !desktop.moved
                       ? pick(
                             L"Drag the Notes title bar, or use Move. Then return it to tiling.",
                             L"Перетащите заголовок «Заметок» или нажмите «Переместить». Затем верните окно в тайлинг.")
                       : pick(L"Return Notes to tiling. A floating window can always rejoin the layout.",
                              L"Верните «Заметки» в тайлинг. Плавающее окно всегда можно вернуть в раскладку.");
        case 4:
            return desktop.notesWorkspace == 1
                       ? pick(L"Move Notes to space 2. Moving a window does not delete or close it.",
                              L"Перенесите «Заметки» в пространство 2. Перенос не удаляет и не закрывает окно.")
                   : desktop.workspace == 1 && !(desktop.tasks & 2)
                       ? pick(L"Select space 2 in the preview or press Go to 2.",
                              L"Выберите пространство 2 в примере или нажмите «Перейти в 2».")
                       : pick(L"Return to space 1. Your browser is waiting there.",
                              L"Вернитесь в пространство 1. Там вас ждёт браузер.");
        case 5:
            return pick(L"Choose a teaching theme. Your real appearance settings will not change.",
                        L"Выберите учебную тему. Настоящее оформление не изменится.");
        case 6:
            return !desktop.exitMenu
                       ? pick(
                             L"Open the teaching panel menu. Do not press the emergency shortcut during this exercise.",
                             L"Откройте учебное меню панели. Аварийное сочетание во время упражнения нажимать не "
                             L"нужно.")
                       : pick(L"Choose Exit Shellarchy in the preview or use Rehearse exit. Only the preview will "
                              L"change.",
                              L"Выберите «Выйти из Shellarchy» в примере или «Проверить выход». Изменится только "
                              L"учебный пример.");
    }
    return L"";
}
void refresh() {
    bool learn = lesson();
    text(Previous, pick(L"Back", L"Назад"));
    enabled(Previous, page() > 0);
    text(Next, page() == 0                        ? pick(L"Let's try it", L"Попробовать")
               : page() == onboarding::FinishPage ? pick(L"Start using Shellarchy", L"Начать работу")
                                                  : pick(L"Next lesson", L"Следующий урок"));
    enabled(Next, !learn || progress.covered(page()));
    text(Skip, pick(L"Skip this lesson", L"Пропустить урок"));
    show(Skip, learn);
    text(Later, pick(L"Continue later", L"Продолжить позже"));
    text(Demo, pick(L"Demonstration", L"Демонстрация"));
    text(Practice, pick(L"Practice", L"Практика"));
    show(Demo, learn);
    show(Practice, learn);
    show(Play, learn && !practice && hasVideo());
    show(Repeat, learn && (practice || hasVideo()));
    text(Play, playing ? pick(L"Pause", L"Пауза") : pick(L"Play video", L"Смотреть видео"));
    text(Repeat, practice ? pick(L"Try again", L"Заново") : pick(L"Replay", L"Сначала"));
    show(OpenPreferences, page() == onboarding::FinishPage);
    text(OpenPreferences, pick(L"Open Preferences", L"Открыть настройки"));
    show(Restart, page() == onboarding::FinishPage);
    text(Restart, pick(L"Repeat the course", L"Пройти ещё раз"));
    for (int i = 1; i <= (int)onboarding::Lessons; ++i) {
        std::wstring label = progress.done(i) ? L"✓ " : progress.covered(i) ? L"– " : std::to_wstring(i) + L"  ";
        label += onboarding::lessonName(i);
        SetWindowTextW(buttons[LessonBase + i], label.c_str());
        show(LessonBase + i, false);
    }
    for (int id : {FirstAction, SecondAction, ThirdAction}) show(id, false);
    if (learn && practice) {
        show(FirstAction, true);
        enabled(FirstAction, true);
        enabled(SecondAction, true);
        enabled(ThirdAction, true);
        switch (page()) {
            case 1:
                text(FirstAction, desktop.launcher ? pick(L"Open Notes", L"Открыть заметки")
                                                   : pick(L"Open launcher", L"Открыть лаунчер"));
                enabled(FirstAction, !desktop.launcher || notesMatch());
                break;
            case 2:
                text(FirstAction, pick(L"Add second window", L"Добавить второе окно"));
                enabled(FirstAction, desktop.windows < 2);
                show(SecondAction, true);
                text(SecondAction, pick(L"Narrower", L"Уже"));
                enabled(SecondAction, desktop.windows == 2);
                show(ThirdAction, true);
                text(ThirdAction, pick(L"Wider", L"Шире"));
                enabled(ThirdAction, desktop.windows == 2);
                break;
            case 3:
                text(FirstAction, pick(L"Float Notes", L"Плавающее окно"));
                enabled(FirstAction, !desktop.floating);
                show(SecondAction, true);
                text(SecondAction, pick(L"Move", L"Переместить"));
                enabled(SecondAction, desktop.floating);
                show(ThirdAction, true);
                text(ThirdAction, pick(L"Return to tiling", L"Вернуть в тайлинг"));
                enabled(ThirdAction, desktop.floating && desktop.moved);
                break;
            case 4:
                text(FirstAction, pick(L"Move Notes to 2", L"Перенести в 2"));
                enabled(FirstAction, desktop.notesWorkspace == 1);
                show(SecondAction, true);
                text(SecondAction, pick(L"Go to 2", L"Перейти в 2"));
                show(ThirdAction, true);
                text(ThirdAction, pick(L"Back to 1", L"Вернуться в 1"));
                break;
            case 5:
                text(FirstAction, pick(L"Dark preview", L"Тёмный пример"));
                show(SecondAction, true);
                text(SecondAction, pick(L"Light preview", L"Светлый пример"));
                break;
            case 6:
                text(FirstAction, pick(L"Open panel menu", L"Меню панели"));
                enabled(FirstAction, !desktop.restored);
                show(SecondAction, true);
                text(SecondAction, pick(L"Rehearse exit", L"Проверить выход"));
                enabled(SecondAction, desktop.exitMenu);
                break;
        }
    }
    centerActions();
    ShowWindow(searchBox, practice && page() == 1 && desktop.launcher ? SW_SHOWNA : SW_HIDE);
    SetPropW(window, L"Shellarchy.Onboarding.Page", (HANDLE)(UINT_PTR)(page() + 1));
    SetPropW(window, L"Shellarchy.Onboarding.Completed", (HANDLE)(UINT_PTR)progress.completed);
    SetPropW(window, L"Shellarchy.Onboarding.Practice", (HANDLE)(UINT_PTR)practice);
    SetPropW(window, L"Shellarchy.Onboarding.VideoState", (HANDLE)(UINT_PTR)video.state());
    SetPropW(window, L"Shellarchy.Onboarding.VideoFailed", (HANDLE)(UINT_PTR)video.failed);
    SetPropW(window, L"Shellarchy.Onboarding.VideoError", (HANDLE)(INT_PTR)video.lastError);
    InvalidateRect(window, nullptr, FALSE);
    for (auto& button : buttons) InvalidateRect(button.second, nullptr, FALSE);
}
void choosePage(int next) {
    stopVideo();
    practice = false;
    dragging = false;
    ReleaseCapture();
    video.failed = false;
    video.lastError = S_OK;
    progress.page = std::clamp(next, 0, onboarding::FinishPage);
    desktop = {};
    if (page() == 3) desktop.windows = 2;
    SetWindowTextW(searchBox, L"");
    invalidatePoster();
    save();
    arrange();
    refresh();
    SetFocus(buttons[!lesson() ? Next : hasVideo() ? Play : Practice]);
}
void action(Action a, int value,
            bool quiet) { // quiet: a drag in progress, only the stage is redrawn (no flicker of the buttons)
    if (!practice || !lesson()) return;
    if (!quiet) {
        keyFlashAt = GetTickCount64();
        SetTimer(window, 3, 40, nullptr);
    }
    auto tasks = desktop.tasks;
    bool finished = desktop.perform(page(), a, value);
    if (finished) {
        progress.complete(page());
        save();
    }
    if (!quiet || finished || desktop.tasks != tasks)
        refresh();
    else
        InvalidateRect(window, &frame.stageFrame, FALSE);
    if (a == Action::OpenLauncher && desktop.launcher) SetFocus(searchBox);
}
void performButton(int id) {
    switch (id) {
        case FirstAction:
            if (page() == 1) {
                if (!desktop.launcher)
                    action(Action::OpenLauncher);
                else if (notesMatch())
                    action(Action::LaunchNotes);
            }
            if (page() == 2) action(Action::AddWindow);
            if (page() == 3) action(Action::FloatWindow);
            if (page() == 4) action(Action::MoveToSecond);
            if (page() == 5) action(Action::ChooseTheme, 0);
            if (page() == 6) action(Action::OpenExitMenu);
            break;
        case SecondAction:
            if (page() == 2) action(Action::ResizeSplit, desktop.ratio - 6);
            if (page() == 3) action(Action::MoveWindow);
            if (page() == 4) action(Action::VisitSecond);
            if (page() == 5) action(Action::ChooseTheme, 1);
            if (page() == 6) action(Action::RestoreDesktop);
            break;
        case ThirdAction:
            if (page() == 2) action(Action::ResizeSplit, desktop.ratio + 6);
            if (page() == 3) action(Action::TileWindow);
            if (page() == 4) action(Action::ReturnFirst);
            break;
    }
}
void playVideo(bool rewind = false) {
    if (!hasVideo() || practice) return;
    bool fresh = !video.exists();
    if (fresh) videoStarted = false;
    if (fresh && !video.open(asset(L".mp4"), videoWindow)) {
        refresh();
        return;
    }
    if (rewind || video.fraction() > .98) video.seek(0);
    if (playing && !rewind) {
        video.pause();
        playing = false;
        playRequested = 0;
    } else {
        playing = fresh || video.play();
        playRequested = GetTickCount64();
        if (playing) ShowWindow(videoWindow, SW_SHOWNA);
    }
    SetTimer(window, 2, 200, nullptr);
    refresh();
}
void command(int id) {
    if (loading) return;
    if (id > LessonBase && id <= LessonBase + (int)onboarding::Lessons) {
        choosePage(id - LessonBase);
        return;
    }
    switch (id) {
        case Previous: choosePage(page() - 1); break;
        case Next:
            if (page() == onboarding::FinishPage) {
                if ((progress.completed | progress.skipped) != onboarding::AllLessons) {
                    for (int i = 1; i <= (int)onboarding::Lessons; ++i)
                        if (!progress.covered(i)) {
                            choosePage(i);
                            return;
                        }
                }
                progress.finished = true;
                save();
                DestroyWindow(window);
            } else if (progress.advance())
                choosePage(page());
            break;
        case Skip:
            progress.skip();
            save();
            if (progress.advance()) choosePage(page());
            break;
        case Later:
            save();
            DestroyWindow(window);
            break;
        case Demo:
            practice = false;
            stopVideo();
            arrange();
            refresh();
            break;
        case Practice:
            practice = true;
            stopVideo();
            arrange();
            refresh();
            SetFocus(buttons[FirstAction]);
            break;
        case Play: playVideo(); break;
        case Repeat:
            if (practice) {
                desktop = {};
                if (page() == 3) desktop.windows = 2;
                SetWindowTextW(searchBox, L"");
                refresh();
            } else
                playVideo(true);
            break;
        case Restart:
            progress = {};
            progress.seen = true;
            choosePage(0);
            break;
        case OpenPreferences:
            if (auto core = FindWindowW(L"Shellarchy.Controller", nullptr))
                PostMessageW(core, EV_COMMAND, ShowSettings, 0);
            break;
        case FirstAction:
        case SecondAction:
        case ThirdAction: performButton(id); break;
    }
}
void centerActions() { // centre the visible buttons of the modes row and of the exercise row (their number differs per
                       // lesson)
    auto row = [&](std::vector<std::pair<int, RECT>> items) {
        std::vector<std::pair<int, RECT>> shown;
        for (auto& item : items)
            if (IsWindowVisible(buttons[item.first])) shown.push_back(item);
        if (shown.empty()) return;
        int gap = px(8), total = -gap;
        for (auto& item : shown) total += item.second.right - item.second.left + gap;
        int x = (frame.stageFrame.left + frame.stageFrame.right) / 2 - total / 2;
        for (auto& item : shown) {
            int w = item.second.right - item.second.left;
            place(item.first, x, item.second.top, w, item.second.bottom - item.second.top);
            x += w + gap;
        }
    };
    row({{Demo, frame.demo}, {Practice, frame.practice}, {Play, frame.play}, {Repeat, frame.repeat}});
    row({{FirstAction, frame.act[0]}, {SecondAction, frame.act[1]}, {ThirdAction, frame.act[2]}});
}
onboarding::look::Flow measureFlow(const RECT& client) {
    onboarding::look::Flow flow;
    if (!device.factories() || !device.write) return flow;
    int headingW = 0, bodyW = 0;
    onboarding::look::columnWidths(client, style.s, headingW, bodyW);
    flow.headingH = onboarding::look::textHeight(device.write, style.face, onboarding::heading(page()), headingW,
                                                 onboarding::look::headingSize(client.right, style.s) * style.s,
                                                 DWRITE_FONT_WEIGHT_SEMI_BOLD);
    flow.bodyH = onboarding::look::textHeight(device.write, style.face, onboarding::explanation(page()), bodyW,
                                              16.f * style.s, DWRITE_FONT_WEIGHT_NORMAL);
    return flow;
}
void arrange() {
    if (!window) return;
    RECT client{};
    GetClientRect(window, &client);
    frame = onboarding::look::arrange(client, style.s, lesson(), page() == onboarding::FinishPage, measureFlow(client));
    preview = frame.stage;
    auto put = [&](int id, const RECT& r) {
        place(id, r.left, r.top, r.right - r.left, r.bottom - r.top);
    };
    for (int i = 1; i <= (int)onboarding::Lessons; ++i)
        place(LessonBase + i, 0, 0, 1, 1); // the steps in the header/footer replace the list
    put(Demo, frame.demo);
    put(Practice, frame.practice);
    put(Play, frame.play);
    put(Repeat, frame.repeat);
    put(FirstAction, frame.act[0]);
    put(SecondAction, frame.act[1]);
    put(ThirdAction, frame.act[2]);
    put(Later, frame.later);
    put(Previous, frame.back);
    put(Skip, frame.skip);
    put(Next, frame.next);
    put(OpenPreferences, frame.prefs);
    put(Restart, frame.restart);
    centerActions();
    // Native EDIT for real IME, selection, accessibility and keyboard behavior in the teaching launcher.
    float sx = (preview.right - preview.left) / 960.f, sy = (preview.bottom - preview.top) / 480.f;
    SetWindowPos(searchBox, nullptr, preview.left + (int)(272 * sx), preview.top + (int)(118 * sy), (int)(410 * sx),
                 (int)(40 * sy), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(videoWindow, nullptr, preview.left, preview.top, preview.right - preview.left,
                 preview.bottom - preview.top, SWP_NOZORDER | SWP_NOACTIVATE);
    video.update();
}
void drawPreview(ID2D1RenderTarget* rt) {
    if (!posterOwner.is(rt)) {
        invalidatePoster();
        poster = onboarding::loadPoster(rt, asset(L".png"));
        posterOwner.take(rt);
    }
    if (practice || !poster) {
        auto transform =
            D2D1::Matrix3x2F::Scale((preview.right - preview.left) / 960.f, (preview.bottom - preview.top) / 480.f) *
            D2D1::Matrix3x2F::Translation((float)preview.left, (float)preview.top);
        rt->SetTransform(transform);
        // scene clears the whole target only for an off-screen export. Clip and a compatible target keep chrome intact.
        ID2D1BitmapRenderTarget* canvas = nullptr;
        if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1::SizeF(960, 480), &canvas))) {
            canvas->BeginDraw();
            onboarding::scene(canvas, device.write, practice ? desktop : onboarding::demonstration(page(), .6), page());
            if (SUCCEEDED(canvas->EndDraw())) {
                ID2D1Bitmap* b = nullptr;
                canvas->GetBitmap(&b);
                if (b) {
                    rt->DrawBitmap(b, D2D1::RectF(0, 0, 960, 480));
                    b->Release();
                }
            }
            canvas->Release();
        }
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    } else
        rt->DrawBitmap(poster, render::rect(preview));
}
void paintTo(ID2D1RenderTarget* rt) {
    using namespace onboarding::look;
    RECT r{};
    GetClientRect(window, &r);
    ui::Style ps = paintStyle();
    ui::Canvas c{rt, device.write, ps};
    rt->Clear(render::color(ps.bg));
    auto align = DWRITE_TEXT_ALIGNMENT_CENTER;
    COLORREF keyFill = ps.field, keyLine = ui::blend(ps.bg, ps.fg, 22);
    // stage: a dark device frame; the teaching desktop is cut to the same rounded shape (no square corners inside the
    // frame)
    COLORREF frameInk = skin::isLight(ps.bg) ? RGB(29, 29, 31) : RGB(28, 28, 30);
    c.fill(render::rect(frame.stageFrame), 18, render::color(frameInk));
    ID2D1RoundedRectangleGeometry* mask = nullptr;
    ID2D1Layer* layer = nullptr;
    if (device.d2dFactory &&
        SUCCEEDED(device.d2dFactory->CreateRoundedRectangleGeometry(
            D2D1::RoundedRect(render::rect(preview), (float)px(10), (float)px(10)), &mask)) &&
        SUCCEEDED(rt->CreateLayer(nullptr, &layer)))
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), mask, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                            D2D1::IdentityMatrix(), 1.f, nullptr,
                                            D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE),
                      layer);
    else {
        render::release(mask);
        render::release(layer);
        mask = nullptr;
        layer = nullptr;
    }
    drawPreview(rt);
    if (layer) {
        rt->PopLayer();
        render::release(layer);
        render::release(mask);
    }
    bool inLesson = lesson();
    // steps: dots at the bottom
    for (int i = 0; i < 6; ++i) {
        bool current = page() == i + 1, done = progress.done(i + 1);
        const RECT& s = frame.steps[i];
        float cx = (s.left + s.right) / 2.f, cy = (s.top + s.bottom) / 2.f, rad = (s.right - s.left) / 2.f;
        ID2D1SolidColorBrush* b = nullptr;
        rt->CreateSolidColorBrush(render::color(ps.fg, current ? .95f : done ? .45f : .2f), &b);
        if (b) {
            rt->FillEllipse(D2D1::Ellipse({cx, cy}, rad, rad), b);
            b->Release();
        }
    }
    // words
    std::wstring eyebrow =
        inLesson ? pick(L"Lesson ", L"Урок ") + std::to_wstring(page()) : onboarding::lessonName(page());
    wrap(c, eyebrow, frame.eyebrow, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(ps.accent), align, true);
    wrap(c, onboarding::heading(page()), frame.heading, headingSize(r.right, style.s), DWRITE_FONT_WEIGHT_SEMI_BOLD,
         render::color(ps.fg), align, true);
    wrap(c, onboarding::explanation(page()), frame.body, 16, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f), align);
    if (inLesson) {
        std::wstring line = std::wstring(onboarding::look::before(page())) + L"  →  " + onboarding::look::after(page());
        wrap(c, line, frame.relate, 13, DWRITE_FONT_WEIGHT_NORMAL, render::color(ps.muted), align, true);
        auto key = shortcut();
        bool flash = GetTickCount64() - keyFlashAt < 160;
        if (!key.empty()) drawKeys(c, frame.keys, key, !progress.done(page()), flash, keyFill, ps.fg, keyLine);
        wrap(c, task(), frame.task, 14, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f), align);
        std::wstring status;
        COLORREF ink = ps.muted;
        bool bold = false;
        if (saveFailed) {
            status = pick(L"Progress could not be saved. Check access to the settings folder.",
                          L"Не удалось сохранить прогресс. Проверьте доступ к папке настроек.");
            ink = ps.danger;
        } else if (progress.done(page())) {
            status = pick(L"✓ Exercise complete", L"✓ Упражнение выполнено");
            ink = RGB(36, 138, 61);
            bold = true;
        } else if (!practice && ui::reducedMotion())
            status = pick(L"Animations are off. Use the still image or start the video yourself.",
                          L"Анимации отключены. Используйте изображение или включите видео сами.");
        else if (video.failed && !practice)
            status = pick(L"Video unavailable — the image and Practice are still available.",
                          L"Видео недоступно — изображение и практика продолжают работать.");
        else if (page() == 6)
            status = pick(L"Emergency exit (reference only, no need to press it)",
                          L"Аварийный выход (памятка, нажимать не нужно)");
        if (!status.empty())
            wrap(c, status, frame.status, 13, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                 render::color(ink), align, true);
    } else if (page() == 0) {
        wrap(c, pick(L"Watch → Try → Keep the skill", L"Посмотреть → Попробовать → Запомнить"), frame.keys, 18,
             DWRITE_FONT_WEIGHT_SEMI_BOLD, render::color(ps.fg), align, true);
        wrap(c,
             pick(L"No setup required. Pause whenever you like.",
                  L"Никакой подготовки. Можно остановиться в любой момент."),
             frame.task, 14, DWRITE_FONT_WEIGHT_NORMAL, render::color(ps.muted), align);
    } else {
        unsigned count = 0;
        for (int i = 1; i <= (int)onboarding::Lessons; ++i)
            if (progress.done(i)) ++count;
        wrap(c,
             std::to_wstring(count) + pick(L" of 6 exercises completed. Skipped lessons stay available.",
                                           L" из 6 упражнений выполнено. Пропущенные уроки остаются доступны."),
             frame.keys, 14, DWRITE_FONT_WEIGHT_NORMAL, render::color(ps.muted), align, true);
    }
    if (saveFailed && !inLesson)
        wrap(c,
             pick(L"Progress could not be saved. Check access to the settings folder.",
                  L"Не удалось сохранить прогресс. Проверьте доступ к папке настроек."),
             frame.status, 13, DWRITE_FONT_WEIGHT_NORMAL, render::color(ps.danger), align, true);
}
void paint() {
    auto rt = target.begin(device, window);
    if (!rt) return;
    paintTo(rt);
    target.end();
}
void drawButton(ID2D1RenderTarget* rt, int id, RECT bounds, bool focus = false, bool down = false) {
    ui::Style ps = paintStyle();
    ui::Canvas c{rt, device.write, ps};
    c.fill(render::rect(bounds), 0, render::color(ps.bg));
    ui::State state;
    state.down = down;
    state.focus = focus;
    state.disabled = !IsWindowEnabled(buttons[id]);
    bool selected = (id == Demo && !practice) || (id == Practice && practice);
    // one filled pill (the way forward), quiet pills for exercise actions, text links for everything else
    auto box = render::rect(bounds);
    float h = box.bottom - box.top, rad = h / 2 / ps.s;
    bool primary = id == Next,
         pill = id == FirstAction || id == SecondAction || id == ThirdAction || id == OpenPreferences || id == Restart,
         segment = id == Demo || id == Practice;
    float fade = state.disabled ? .4f : 1.f;
    D2D1_COLOR_F ink = render::color(ps.accent, fade);
    if (primary) {
        c.fill(box, rad,
               render::color(state.down ? ui::blend(ps.accent, RGB(0, 0, 0), 20) : ps.accent,
                             state.disabled ? .35f : 1.f));
        ink = render::color(RGB(255, 255, 255), state.disabled ? .8f : 1.f);
    } else if (pill) {
        c.fill(box, rad, render::color(ui::blend(ps.bg, ps.fg, state.down ? 22 : 14), fade));
        ink = render::color(ps.fg, fade);
    } else if (segment) {
        if (selected) c.fill(box, rad, render::color(ui::blend(ps.bg, ps.fg, 13)));
        ink = render::color(selected ? ps.fg : ps.muted);
    } else if (state.down)
        ink = render::color(ui::blend(ps.accent, ps.bg, 40), fade);
    if (state.focus)
        c.stroke(D2D1::RectF(box.left + 1, box.top + 1, box.right - 1, box.bottom - 1), rad,
                 render::color(ps.accent, .9f), 1.5f);
    RECT t{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
    c.text(title(buttons[id]), t, 14,
           primary || (segment && selected) ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, ink,
           DWRITE_TEXT_ALIGNMENT_CENTER);
}
bool captureUi() {
    if (captureDirectory.empty()) return false;
    RECT client{};
    GetClientRect(window, &client);
    IWICImagingFactory* factory = nullptr;
    IWICBitmap* bitmap = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    bool ok = device.factories() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                                               IID_PPV_ARGS(&factory)));
    if (ok)
        ok = SUCCEEDED(factory->CreateBitmap(client.right, client.bottom, GUID_WICPixelFormat32bppPBGRA,
                                             WICBitmapCacheOnLoad, &bitmap));
    auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96, 96);
    if (ok) ok = SUCCEEDED(device.d2dFactory->CreateWicBitmapRenderTarget(bitmap, props, &rt));
    if (ok) {
        invalidatePoster();
        rt->BeginDraw();
        paintTo(rt);
        for (const auto& button : buttons)
            if (IsWindowVisible(button.second)) {
                RECT at{};
                GetWindowRect(button.second, &at);
                MapWindowPoints(nullptr, window, (POINT*)&at, 2);
                drawButton(rt, button.first, at);
            }
        ok = SUCCEEDED(rt->EndDraw());
        invalidatePoster();
        if (ok)
            ok = onboarding::png(factory, bitmap,
                                 captureDirectory + L"\\onboarding-" + (russian() ? L"ru-" : L"en-") +
                                     std::to_wstring(page()) + (practice ? L"-practice" : L"-demo") + L".png");
    }
    render::release(rt);
    render::release(bitmap);
    render::release(factory);
    return ok;
}
LRESULT CALLBACK editProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_KEYDOWN && a == VK_RETURN) {
        command(FirstAction);
        return 0;
    }
    if (m == WM_CHAR && a == VK_RETURN) return 0;
    return CallWindowProcW(oldEdit, w, m, a, b);
}
LRESULT CALLBACK videoProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(w, &ps);
        video.update();
        EndPaint(w, &ps);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_SIZE) {
        video.update();
        return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
bool teachingCommand(int c) {
    if (!practice) return false;
    if (page() == 1 && c == Launch) {
        action(Action::OpenLauncher);
        return true;
    }
    if (page() == 2 && (c == GrowMaster || c == ShrinkMaster)) {
        action(Action::ResizeSplit, desktop.ratio + (c == GrowMaster ? 6 : -6));
        return true;
    }
    if (page() == 3 && c == ToggleFloat) {
        action(desktop.floating ? Action::TileWindow : Action::FloatWindow);
        return true;
    }
    if (page() == 4 && c == MoveWorkspace + 1) {
        action(Action::MoveToSecond);
        return true;
    }
    if (page() == 4 && c == Workspace + 1) {
        action(Action::VisitSecond);
        return true;
    }
    if (page() == 4 && c == Workspace) {
        action(Action::ReturnFirst);
        return true;
    }
    return false;
}
// The drawn keys can be clicked as well: a click does what pressing the chord does in the teaching desktop.
RECT keysHit() {
    int cx = (frame.keys.left + frame.keys.right) / 2;
    return RECT{cx - px(260), frame.keys.top, cx + px(260), frame.keys.bottom};
}
bool pressKeys(int x) {
    if (!practice || !lesson()) return false;
    bool right = x > (frame.keys.left + frame.keys.right) / 2;
    switch (page()) {
        case 1: return teachingCommand(Launch);
        case 2: return teachingCommand(right ? ShrinkMaster : GrowMaster);
        case 3: return teachingCommand(ToggleFloat);
        case 4:
            return right ? teachingCommand(desktop.workspace == 1 ? Workspace + 1 : Workspace)
                         : teachingCommand(MoveWorkspace + 1);
    }
    return false;
}
LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_COMMAND:
            if (LOWORD(a) == Search && HIWORD(a) == EN_CHANGE) {
                refresh();
                return 0;
            }
            if (HIWORD(a) == BN_CLICKED) {
                command(LOWORD(a));
                return 0;
            }
            break;
        case onboarding::TutorialAction: teachingCommand((int)a); return 0;
        case WM_APP + 92: return captureUi();
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            paint();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_SETCURSOR: {
            POINT at{};
            GetCursorPos(&at);
            ScreenToClient(w, &at);
            RECT keysRect = keysHit();
            if (LOWORD(b) == HTCLIENT && practice && lesson() && page() <= 4 && PtInRect(&keysRect, at)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        }
        case WM_ERASEBKGND: return 1;
        case WM_DRAWITEM: {
            auto draw = (DRAWITEMSTRUCT*)b;
            auto& buttonTarget = buttonTargets[draw->CtlID];
            buttonTarget.software = true;
            auto rt = buttonTarget.begin(device, draw->hwndItem);
            if (!rt) return TRUE;
            rt->PushAxisAlignedClip(render::rect(draw->rcItem), D2D1_ANTIALIAS_MODE_ALIASED);
            drawButton(rt, (int)draw->CtlID, draw->rcItem, (draw->itemState & ODS_FOCUS) != 0,
                       (draw->itemState & ODS_SELECTED) != 0);
            rt->PopAxisAlignedClip();
            buttonTarget.end();
            return TRUE;
        }
        case WM_SIZE:
            arrange();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED: {
            style.init(config.c_str(), HIWORD(a));
            if (controlFont) DeleteObject(controlFont);
            controlFont =
                CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
            SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
            auto rect = (RECT*)b;
            SetWindowPos(w, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            invalidatePoster();
            arrange();
            refresh();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto limits = (MINMAXINFO*)b;
            limits->ptMinTrackSize = {px(800), px(650)};
            return 0;
        }
        case WM_TIMER:
            if (a == 1 && parent && WaitForSingleObject(parent, 0) != WAIT_TIMEOUT) {
                DestroyWindow(w);
                return 0;
            }
            if (a == 3) {
                InvalidateRect(w, nullptr, FALSE);
                if (GetTickCount64() - keyFlashAt > 200) KillTimer(w, 3);
                return 0;
            }
            if (a == 2) {
                auto current = video.state();
                SetPropW(w, L"Shellarchy.Onboarding.VideoState", (HANDLE)(UINT_PTR)current);
                SetPropW(w, L"Shellarchy.Onboarding.VideoPosition", (HANDLE)(UINT_PTR)(video.fraction() * 1000));
                if (current == MFP_MEDIAPLAYER_STATE_PLAYING) videoStarted = true;
                if (current != MFP_MEDIAPLAYER_STATE_PLAYING && GetTickCount64() - playRequested > 2500) {
                    if (!videoStarted && playing) {
                        video.failed = true;
                        video.lastError = E_FAIL;
                        stopVideo();
                    }
                    playing = false;
                    KillTimer(w, 2);
                    refresh();
                }
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE && playing) {
                video.pause();
                playing = false;
                KillTimer(w, 2);
                refresh();
            }
            return 0;
        case WM_SHOWWINDOW:
            if (!a) stopVideo();
            break;
        case WM_LBUTTONDOWN: {
            {
                RECT keysRect = keysHit();
                POINT at{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                if (practice && lesson() && page() <= 4 && PtInRect(&keysRect, at)) {
                    pressKeys(at.x);
                    return 0;
                }
            }
            for (int i = 0; i < 6; ++i) {
                RECT hit = frame.steps[i];
                InflateRect(&hit, px(5), px(7));
                if (PtInRect(&hit, {GET_X_LPARAM(b), GET_Y_LPARAM(b)})) {
                    choosePage(i + 1);
                    return 0;
                }
            }
            if (!practice || !PtInRect(&preview, {GET_X_LPARAM(b), GET_Y_LPARAM(b)})) break;
            float x = (GET_X_LPARAM(b) - preview.left) * 960.f / (preview.right - preview.left),
                  y = (GET_Y_LPARAM(b) - preview.top) * 480.f / (preview.bottom - preview.top);
            if (page() == 1 && y < 58 && x < 150) action(Action::OpenLauncher);
            if (page() == 4 && y < 58 && x >= 158 && x < 242)
                action(x < 200 ? Action::ReturnFirst : Action::VisitSecond);
            if (page() == 6 && y < 58 && x < 150)
                action(Action::OpenExitMenu);
            else if (page() == 6 && desktop.exitMenu && x < 350 && y > 166 && y < 214)
                action(Action::RestoreDesktop);
            if (page() == 2 && desktop.windows == 2) {
                auto tiles = layout::tile({14, 68, 932, 392}, 2, 10, desktop.ratio);
                if (std::abs(x - (tiles[0].x + tiles[0].w + 5)) <= 16 && y >= 78 && y <= 450) {
                    dragKind = 2;
                    dragging = true;
                    SetCapture(w);
                }
            }
            if (page() == 3 && desktop.floating && x >= desktop.floatX && x < desktop.floatX + 412 &&
                y >= desktop.floatY && y < desktop.floatY + 38) {
                dragOffset = {(LONG)(x - desktop.floatX), (LONG)(y - desktop.floatY)};
                dragKind = 3;
                dragging = true;
                SetCapture(w);
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (dragging && dragKind == 2)
                action(
                    Action::ResizeSplit,
                    (int)(((GET_X_LPARAM(b) - preview.left) * 960. / (preview.right - preview.left) - 29) * 100 / 902),
                    true);
            if (dragging && dragKind == 3) {
                bool wasMoved = desktop.moved;
                desktop.moveFloating(
                    (int)((GET_X_LPARAM(b) - preview.left) * 960. / (preview.right - preview.left)) - dragOffset.x,
                    (int)((GET_Y_LPARAM(b) - preview.top) * 480. / (preview.bottom - preview.top)) - dragOffset.y);
                if (desktop.moved != wasMoved)
                    refresh();
                else
                    InvalidateRect(window, &frame.stageFrame, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (dragging) {
                dragging = false;
                ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED: dragging = false; return 0;
        case WM_CLOSE:
            save();
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            stopVideo();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
// Deterministic native render export, used only by dev/build-onboarding-media.ps1. No screen capture/user content.
int exportLessons(const std::wstring& directory) {
    CreateDirectoryW(directory.c_str(), nullptr);
    IWICImagingFactory* factory = nullptr;
    IWICBitmap* bitmap = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    bool ok = device.factories() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                                               IID_PPV_ARGS(&factory)));
    if (ok)
        ok = SUCCEEDED(factory->CreateBitmap(960, 480, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96, 96);
    if (ok) ok = SUCCEEDED(device.d2dFactory->CreateWicBitmapRenderTarget(bitmap, props, &rt));
    for (int step = 0; ok && step <= onboarding::FinishPage; ++step) {
        rt->BeginDraw();
        onboarding::scene(rt, device.write, onboarding::demonstration(step, .65), step, .65);
        ok = SUCCEEDED(rt->EndDraw());
        if (ok) ok = onboarding::png(factory, bitmap, directory + L"\\" + onboarding::mediaStem(step) + L".png");
        if (step < 1 || step > 4) continue;
        auto frames = directory + L"\\" + onboarding::mediaStem(step);
        CreateDirectoryW(frames.c_str(), nullptr);
        for (int frame = 0; ok && frame < 144; ++frame) {
            double fraction = frame / 143.;
            wchar_t name[32];
            swprintf(name, 32, L"\\%04d.png", frame);
            rt->BeginDraw();
            onboarding::scene(rt, device.write, onboarding::demonstration(step, fraction), step, fraction);
            ok = SUCCEEDED(rt->EndDraw());
            if (ok) ok = onboarding::png(factory, bitmap, frames + name);
        }
    }
    render::release(rt);
    render::release(bitmap);
    render::release(factory);
    device.reset();
    return ok ? 0 : 4;
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 2;
    wchar_t self[32768]{};
    GetModuleFileNameW(nullptr, self, 32768);
    root = self;
    root.resize(root.find_last_of(L"\\/"));
    config = root + L"\\shellarchy.ini";
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring exportDirectory, language;
    DWORD parentId = 0;
    for (int i = 1; argv && i < argc; ++i) {
        if (!wcscmp(argv[i], L"--config") && i + 1 < argc)
            config = argv[++i];
        else if (!wcscmp(argv[i], L"--export-lessons") && i + 1 < argc)
            exportDirectory = argv[++i];
        else if (!wcscmp(argv[i], L"--language") && i + 1 < argc)
            language = argv[++i];
        else if (!wcscmp(argv[i], L"--capture-directory") && i + 1 < argc)
            captureDirectory = argv[++i];
        else if (!wcscmp(argv[i], L"--parent") && i + 1 < argc)
            parentId = (DWORD)wcstoul(argv[++i], nullptr, 10);
        else if (!wcscmp(argv[i], L"--shell-mode"))
            shell = TRUE;
    }
    if (argv) LocalFree(argv);
    tr::setLanguage(language.empty() ? ini(config.c_str(), L"ui", L"language", L"auto") : language);
    if (!exportDirectory.empty()) {
        int result = exportLessons(exportDirectory);
        CoUninitialize();
        return result;
    }
    if (!paths::prepareStandalone(config)) {
        CoUninitialize();
        return 15;
    }
    if (parentId) {
        parent = OpenProcess(SYNCHRONIZE, FALSE, parentId);
        if (!parent) {
            CoUninitialize();
            return 3;
        }
    }
    // One guide per desktop. A second invocation resumes/focuses it instead of launching a competing state writer.
    wchar_t desktopName[256]{};
    DWORD desktopBytes = 0;
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desktopName, sizeof(desktopName),
                              &desktopBytes);
    auto mutexName = L"Local\\Shellarchy.Onboarding." + std::wstring(desktopName);
    HANDLE mutex = CreateMutexW(nullptr, FALSE, mutexName.c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (auto existing = FindWindowW(onboarding::WindowClass, nullptr)) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        if (mutex) CloseHandle(mutex);
        if (parent) CloseHandle(parent);
        CoUninitialize();
        return 0;
    }
    auto legacyName = std::wstring(brandmigration::LegacyOnboardingMutex) + desktopName;
    auto legacyHandle = CreateMutexW(nullptr, FALSE, legacyName.c_str());
    bool legacyBusy = !legacyHandle || GetLastError() == ERROR_ALREADY_EXISTS;
    struct LegacyLease {
        HANDLE handle;
        ~LegacyLease() {
            if (handle) CloseHandle(handle);
        }
    } legacyLease{legacyHandle};
    if (legacyBusy) {
        CloseHandle(mutex);
        if (parent) CloseHandle(parent);
        CoUninitialize();
        return 14;
    }
    onboarding::load(config, progress);
    progress.seen = true;
    style.init(config.c_str(), 96);
    target.software = true;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = onboarding::WindowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    wc.lpfnWndProc = videoProc;
    wc.lpszClassName = L"Shellarchy.Onboarding.Video";
    RegisterClassW(&wc);
    // Native caption/system menu keep the learning window familiar, movable and resizable for Windows newcomers.
    window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_TOOLWINDOW, onboarding::WindowClass,
                             pick(L"Shellarchy — getting started", L"Shellarchy — первые шаги"),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1040, 820, nullptr,
                             nullptr, instance, nullptr);
    if (!window) {
        CloseHandle(mutex);
        if (parent) CloseHandle(parent);
        CoUninitialize();
        return 4;
    }
    style.init(config.c_str(), GetDpiForWindow(window));
    applyChrome();
    videoWindow = CreateWindowExW(0, L"Shellarchy.Onboarding.Video", L"", WS_CHILD, 0, 0, 1, 1, window, nullptr,
                                  instance, nullptr);
    searchBox = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 1, 1,
                                window, (HMENU)Search, instance, nullptr);
    SendMessageW(searchBox, EM_SETLIMITTEXT, 100, 0);
    SendMessageW(searchBox, EM_SETCUEBANNER, TRUE, (LPARAM)pick(L"Type Notes…", L"Введите «Заметки»…"));
    oldEdit = (WNDPROC)SetWindowLongPtrW(searchBox, GWLP_WNDPROC, (LONG_PTR)editProc);
    controlFont = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, style.face.c_str());
    SendMessageW(searchBox, WM_SETFONT, (WPARAM)controlFont, TRUE);
    loading = true;
    std::vector<int> ids = {Previous,    Next,         Skip,        Later,           Demo,   Practice, Play, Repeat,
                            FirstAction, SecondAction, ThirdAction, OpenPreferences, Restart};
    for (int i = 1; i <= (int)onboarding::Lessons; ++i) ids.push_back(LessonBase + i);
    for (int id : ids)
        buttons[id] = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1,
                                      window, (HMENU)(INT_PTR)id, instance, nullptr);
    loading = false;
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &monitor);
    RECT bounds{0, 0, px(1180), px(960)};
    AdjustWindowRectEx(&bounds, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW);
    int width = std::min(bounds.right - bounds.left, monitor.rcWork.right - monitor.rcWork.left - px(24));
    int height = std::min(bounds.bottom - bounds.top, monitor.rcWork.bottom - monitor.rcWork.top - px(24));
    SetWindowPos(window, nullptr, monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
                 monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    choosePage(progress.finished ? onboarding::FinishPage : progress.page);
    if (parent) SetTimer(window, 1, 1000, nullptr);
    ShowWindow(window, SW_SHOWNORMAL);
    UpdateWindow(window);
    SetPropW(window, L"Shellarchy.Onboarding.Ready", (HANDLE)1);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            if (msg.hwnd == searchBox) {
                command(FirstAction);
                continue;
            }
            bool clicked = false;
            for (const auto& button : buttons)
                if (msg.hwnd == button.second && IsWindowEnabled(button.second)) {
                    command(button.first);
                    clicked = true;
                    break;
                }
            if (clicked) continue;
        }
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    stopVideo();
    invalidatePoster();
    render::release(target.target);
    for (auto& entry : buttonTargets) render::release(entry.second.target);
    device.reset();
    if (controlFont) DeleteObject(controlFont);
    if (parent) CloseHandle(parent);
    CloseHandle(mutex);
    CoUninitialize();
    return 0;
}
