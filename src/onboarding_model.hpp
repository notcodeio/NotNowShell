#pragma once
// Pure data of the guide window: its pages, the keys and settings each page shows, the setting writes and the
// "what's new" file. No drawing here; onboarding.cpp draws, tests/onboarding.cpp checks this.
#include "config_transaction.hpp"
#include "ui_settings_labels.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace onboarding {
// Pages: 0 = welcome, 1 = what's new, 2.. = the sections below (in the order of the list).
constexpr int WelcomePage = 0, NewsPage = 1, FirstSection = 2;
enum class Art { Tiling, Spaces, Pin, Drag, Overview, Panel, Launcher, Quick, Files, Keyboard, Snip, Terminal, Clipboard, Welcome, News };
struct Key {
    const wchar_t *en, *ru;       // what the key does
    const wchar_t *key, *fallback; // [keys] name and its default, as the settings page has them
    const wchar_t *key2 = nullptr, *fallback2 = nullptr; // a second chord shown after " / "
};
struct Line {
    const wchar_t *en, *ru;
};
struct Setting {
    const wchar_t *section, *key;
    const wchar_t *hintEn, *hintRu; // the grey line under the name
};
struct Section {
    const wchar_t *id;
    int group;     // 0 windows, 1 panel and launch, 2 tools
    int settings;  // the page of the settings window that holds the rest of this section ("All settings of the section")
    const wchar_t* glyph; // Segoe Fluent Icons code point
    Art art;
    Line name, gives, what;
    std::vector<Line> gestures;
    std::vector<Key> keys;
    std::vector<Setting> fields;
};
inline const wchar_t* groupName(int group) {
    static const wchar_t* en[] = {L"WINDOWS", L"PANEL AND LAUNCH", L"TOOLS"};
    static const wchar_t* ru[] = {L"ОКНА", L"ПАНЕЛЬ И ЗАПУСК", L"ИНСТРУМЕНТЫ"};
    return tr::pick(en[std::clamp(group, 0, 2)], ru[std::clamp(group, 0, 2)]);
}
inline const std::vector<Section>& sections() {
    static const std::vector<Section> all = {
        {L"tiling", 0, 1, L"\uE80A", Art::Tiling,
         {L"Tiling", L"Тайлинг"},
         {L"Windows arrange themselves and never cover each other.", L"Окна сами занимают свои места и не перекрывают друг друга."},
         {L"Normally every window has to be dragged and resized by hand. With tiling a new window takes a free spot and the others make room, so everything stays in view. Close a window and the rest grow back.",
          L"Обычно каждое окно приходится двигать и растягивать руками. При тайлинге новое окно само занимает место, а остальные подвигаются, и всё остаётся на виду. Закрыли окно — остальные снова разрастаются."},
         {{L"Open a program: its window takes its place by itself.", L"Откройте программу: её окно само займёт своё место."}},
         {{L"Turn tiling on or off", L"Включить или выключить тайлинг", L"tile", L"Mod+T"},
          {L"Next layout", L"Следующая раскладка", L"layout", L"Mod+L"},
          {L"Focus the next or previous window", L"Следующее или предыдущее окно", L"next", L"Mod+J", L"previous", L"Mod+K"},
          {L"Make the main window wider or narrower", L"Основное окно шире или уже", L"growMaster", L"Mod+O", L"shrinkMaster", L"Mod+I"}},
         {{L"windows", L"tiling", L"Arrange windows automatically.", L"Окна сами занимают свои места."}, {L"windows", L"layout", L"How windows share the screen: a main window and a stack, a grid, columns and more.", L"Как окна делят экран: основное окно и колонка, сетка, колонки и другие."}, {L"windows", L"gap", L"Space between windows, in pixels.", L"Расстояние между окнами в пикселях."}, {L"windows", L"activeBorder", L"A coloured frame around the window you work in.", L"Цветная рамка вокруг окна, с которым вы работаете."}, {L"windows", L"motion", L"Windows glide to their places or jump.", L"Окна плавно скользят на места или прыгают."}}},
        {L"spaces", 0, 1, L"\uE7F4", Art::Spaces,
         {L"Workspaces", L"Рабочие столы"},
         {L"A separate set of windows for every task.", L"Для каждого дела — свой набор окон."},
         {L"Workspaces are separate groups of windows on the same screen. Keep mail and chat on one, work on another, and switch with one key press. Nothing is closed: windows wait on their workspace until you come back. The same keys work with the numbers 1 to 9.",
          L"Рабочие столы — это отдельные группы окон на одном экране. На одном держите почту и чат, на другом работу, а переключайтесь одной клавишей. Ничего не закрывается: окна ждут на своём столе, пока вы не вернётесь. Те же клавиши работают с цифрами от 1 до 9."},
         {{L"Click a number on the panel, or scroll the wheel over it.", L"Нажмите на цифру на панели или покрутите над ней колесо мыши."}},
         {{L"Go to workspace 2", L"Перейти на стол 2", L"workspace2", L"Mod+2"},
          {L"Send the window to workspace 2", L"Отправить окно на стол 2", L"move2", L"Mod+Shift+2"}},
         {{L"windows", L"workspaces", L"How many workspaces there are, 1 to 9.", L"Сколько рабочих столов, от 1 до 9."}, {L"mouse", L"workspaceWheel", L"Scrolling the wheel over the panel switches workspaces.", L"Колесо мыши над панелью переключает столы."}}},
        {L"pin", 0, 2, L"\uE718", Art::Pin,
         {L"Keep on top", L"Закрепить поверх"},
         {L"A window that never hides behind the others.", L"Окно, которое не прячется за другими."},
         {L"Pin a small window, such as a video, notes or a calculator, and it stays above everything on every workspace. A floating window moves and resizes freely, and tiling leaves it alone. Press the key again to let it go.",
          L"Закрепите небольшое окно, например видео, заметки или калькулятор, и оно останется поверх всего на каждом столе. Плавающее окно можно свободно двигать и растягивать, тайлинг его не трогает. Нажмите клавишу ещё раз, чтобы отпустить окно."},
         {},
         {{L"Keep the window on top", L"Закрепить окно поверх всех", L"pin", L"Mod+P"},
          {L"Make the window float", L"Сделать окно плавающим", L"float", L"Mod+F"},
          {L"Show or hide the scratchpad", L"Показать или спрятать плавающую консоль", L"scratchpad", L"Mod+Grave"}},
         {{L"windows", L"gameFloat", L"Games and fullscreen programs stay out of tiling.", L"Игры и полноэкранные программы не попадают в тайлинг."}}},
        {L"drag", 0, 1, L"\uE7C2", Art::Drag,
         {L"Dragging windows", L"Перетаскивание окон"},
         {L"Move a window with the mouse and it finds its place.", L"Двигайте окно мышью, и оно найдёт своё место."},
         {L"Take a tiled window by its title bar and carry it: a highlight shows where it would land, and letting go swaps it with that window. A floating window carried to a screen edge joins the layout there.",
          L"Возьмите окно в тайлинге за заголовок и несите: подсветка покажет, куда оно встанет, а если отпустить, оно поменяется местами с тем окном. Плавающее окно, поднесённое к краю экрана, встаёт в раскладку на этом месте."},
         {{L"Drag a tiled window onto another one: they swap places.", L"Перетащите окно на другое окно: они поменяются местами."},
          {L"Drag a floating window to a screen edge: it joins the layout.", L"Перетащите плавающее окно к краю экрана: оно встанет в раскладку."}},
         {{L"Make the window float", L"Сделать окно плавающим", L"float", L"Mod+F"}},
         {{L"windows", L"dragPreview", L"Highlight the place a dragged window would take.", L"Подсвечивать место, куда встанет перетаскиваемое окно."}, {L"windows", L"disableSnap", L"Switches off the snap layouts of Windows while NotNow Shell runs.", L"Отключает привязку окон Windows, пока работает NotNow Shell."}}},
        {L"overview", 0, 2, L"\uE8A9", Art::Overview,
         {L"Overview", L"\u041E\u0431\u0437\u043E\u0440 \u043E\u043A\u043E\u043D"},
         {L"Every workspace and window on one screen.", L"\u0412\u0441\u0435 \u0440\u0430\u0431\u043E\u0447\u0438\u0435 \u0441\u0442\u043E\u043B\u044B \u0438 \u043E\u043A\u043D\u0430 \u043D\u0430 \u043E\u0434\u043D\u043E\u043C \u044D\u043A\u0440\u0430\u043D\u0435."},
         {L"Press the overview key and every workspace appears as a panel with live pictures of its windows, even those hidden on other workspaces. Click a window to go straight to it, or drag it onto another panel to move it there. Esc closes the overview.",
          L"\u041D\u0430\u0436\u043C\u0438\u0442\u0435 \u043A\u043B\u0430\u0432\u0438\u0448\u0443 \u043E\u0431\u0437\u043E\u0440\u0430, \u0438 \u043A\u0430\u0436\u0434\u044B\u0439 \u0440\u0430\u0431\u043E\u0447\u0438\u0439 \u0441\u0442\u043E\u043B \u043F\u043E\u044F\u0432\u0438\u0442\u0441\u044F \u043F\u0430\u043D\u0435\u043B\u044C\u044E \u0441 \u0436\u0438\u0432\u044B\u043C\u0438 \u043A\u0430\u0440\u0442\u0438\u043D\u043A\u0430\u043C\u0438 \u0435\u0433\u043E \u043E\u043A\u043E\u043D, \u0432 \u0442\u043E\u043C \u0447\u0438\u0441\u043B\u0435 \u0441\u043F\u0440\u044F\u0442\u0430\u043D\u043D\u044B\u0445 \u043D\u0430 \u0434\u0440\u0443\u0433\u0438\u0445 \u0441\u0442\u043E\u043B\u0430\u0445. \u041D\u0430\u0436\u043C\u0438\u0442\u0435 \u043D\u0430 \u043E\u043A\u043D\u043E, \u0447\u0442\u043E\u0431\u044B \u0441\u0440\u0430\u0437\u0443 \u043F\u0435\u0440\u0435\u0439\u0442\u0438 \u043A \u043D\u0435\u043C\u0443, \u0438\u043B\u0438 \u043F\u0435\u0440\u0435\u0442\u0430\u0449\u0438\u0442\u0435 \u0435\u0433\u043E \u043D\u0430 \u0434\u0440\u0443\u0433\u0443\u044E \u043F\u0430\u043D\u0435\u043B\u044C, \u0447\u0442\u043E\u0431\u044B \u043F\u0435\u0440\u0435\u043C\u0435\u0441\u0442\u0438\u0442\u044C. Esc \u0437\u0430\u043A\u0440\u044B\u0432\u0430\u0435\u0442 \u043E\u0431\u0437\u043E\u0440."},
         {{L"Click a window to go to it; middle click closes it.", L"\u041D\u0430\u0436\u043C\u0438\u0442\u0435 \u043D\u0430 \u043E\u043A\u043D\u043E, \u0447\u0442\u043E\u0431\u044B \u043F\u0435\u0440\u0435\u0439\u0442\u0438 \u043A \u043D\u0435\u043C\u0443; \u0441\u0440\u0435\u0434\u043D\u044F\u044F \u043A\u043D\u043E\u043F\u043A\u0430 \u043C\u044B\u0448\u0438 \u0437\u0430\u043A\u0440\u044B\u0432\u0430\u0435\u0442 \u0435\u0433\u043E."},
          {L"Drag a window onto another panel to move it there.", L"\u041F\u0435\u0440\u0435\u0442\u0430\u0449\u0438\u0442\u0435 \u043E\u043A\u043D\u043E \u043D\u0430 \u0434\u0440\u0443\u0433\u0443\u044E \u043F\u0430\u043D\u0435\u043B\u044C, \u0447\u0442\u043E\u0431\u044B \u043F\u0435\u0440\u0435\u043C\u0435\u0441\u0442\u0438\u0442\u044C \u0435\u0433\u043E \u0442\u0443\u0434\u0430."}},
         {{L"Show all windows at once", L"\u041F\u043E\u043A\u0430\u0437\u0430\u0442\u044C \u0432\u0441\u0435 \u043E\u043A\u043D\u0430 \u0441\u0440\u0430\u0437\u0443", L"overview", L"Mod+Tab"}},
         {}},
        // Looks (7.11.2026, market plan stage 2 item 8): theme packs with wallpaper NotNow draws (wallpaper_art.hpp); the
        // "All settings" button opens the theme gallery (ThemesGroup 7).
        {L"looks", 1, 7, L"\uE790", Art::Panel,
         {L"Looks", L"\u041E\u0431\u0440\u0430\u0437\u044B"},
         {L"A whole new desktop in one click: colours, wallpaper, panel and windows.", L"\u041D\u043E\u0432\u044B\u0439 \u0440\u0430\u0431\u043E\u0447\u0438\u0439 \u0441\u0442\u043E\u043B \u0432 \u043E\u0434\u0438\u043D \u0449\u0435\u043B\u0447\u043E\u043A: \u0446\u0432\u0435\u0442\u0430, \u043E\u0431\u043E\u0438, \u043F\u0430\u043D\u0435\u043B\u044C \u0438 \u043E\u043A\u043D\u0430."},
         {L"A look is a ready set: a colour theme, wallpaper NotNow draws for your screen in those colours, the shape of the panel and of the windows. Pick one in the theme gallery; the look you had comes back with one click. NotNow also draws new wallpaper in any style, or turns your own picture into ASCII art (Settings, Appearance).",
          L"\u041E\u0431\u0440\u0430\u0437 \u2014 \u044D\u0442\u043E \u0433\u043E\u0442\u043E\u0432\u044B\u0439 \u043D\u0430\u0431\u043E\u0440: \u0446\u0432\u0435\u0442\u043E\u0432\u0430\u044F \u0442\u0435\u043C\u0430, \u043E\u0431\u043E\u0438, \u043A\u043E\u0442\u043E\u0440\u044B\u0435 NotNow \u0440\u0438\u0441\u0443\u0435\u0442 \u043F\u043E\u0434 \u0432\u0430\u0448 \u044D\u043A\u0440\u0430\u043D \u0432 \u044D\u0442\u0438\u0445 \u0446\u0432\u0435\u0442\u0430\u0445, \u0432\u0438\u0434 \u043F\u0430\u043D\u0435\u043B\u0438 \u0438 \u043E\u043A\u043E\u043D. \u0412\u044B\u0431\u0435\u0440\u0438\u0442\u0435 \u0435\u0433\u043E \u0432 \u0433\u0430\u043B\u0435\u0440\u0435\u0435 \u0442\u0435\u043C; \u043F\u0440\u0435\u0436\u043D\u0435\u0435 \u043E\u0444\u043E\u0440\u043C\u043B\u0435\u043D\u0438\u0435 \u0432\u043E\u0437\u0432\u0440\u0430\u0449\u0430\u0435\u0442\u0441\u044F \u043E\u0434\u043D\u0438\u043C \u0449\u0435\u043B\u0447\u043A\u043E\u043C. \u0410 \u0435\u0449\u0451 NotNow \u0440\u0438\u0441\u0443\u0435\u0442 \u043D\u043E\u0432\u044B\u0435 \u043E\u0431\u043E\u0438 \u0432 \u043B\u044E\u0431\u043E\u043C \u0441\u0442\u0438\u043B\u0435 \u0438\u043B\u0438 \u043F\u0440\u0435\u0432\u0440\u0430\u0449\u0430\u0435\u0442 \u0432\u0430\u0448\u0443 \u043A\u0430\u0440\u0442\u0438\u043D\u043A\u0443 \u0432 ASCII-\u0440\u0438\u0441\u0443\u043D\u043E\u043A (\u041D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438, \u041E\u0444\u043E\u0440\u043C\u043B\u0435\u043D\u0438\u0435)."},
         {{L"Press \"All settings of the section\" and click a look.", L"\u041D\u0430\u0436\u043C\u0438\u0442\u0435 \u00AB\u0412\u0441\u0435 \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438 \u0440\u0430\u0437\u0434\u0435\u043B\u0430\u00BB \u0438 \u0432\u044B\u0431\u0435\u0440\u0438\u0442\u0435 \u043E\u0431\u0440\u0430\u0437."}},
         {{L"Open the settings", L"\u041E\u0442\u043A\u0440\u044B\u0442\u044C \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438", L"settings", L"Mod+S"}},
         {{L"wallart", L"style", L"New wallpaper in this style: Settings, Appearance, \"Draw new wallpaper\".", L"\u041D\u043E\u0432\u044B\u0435 \u043E\u0431\u043E\u0438 \u0432 \u044D\u0442\u043E\u043C \u0441\u0442\u0438\u043B\u0435: \u041D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438, \u041E\u0444\u043E\u0440\u043C\u043B\u0435\u043D\u0438\u0435, \u00AB\u041D\u0430\u0440\u0438\u0441\u043E\u0432\u0430\u0442\u044C \u043D\u043E\u0432\u044B\u0435 \u043E\u0431\u043E\u0438\u00BB."},
          {L"windows", L"corners", L"Round, slightly round or square corners of windows.", L"\u0421\u043A\u0440\u0443\u0433\u043B\u0451\u043D\u043D\u044B\u0435, \u0441\u043B\u0435\u0433\u043A\u0430 \u0441\u043A\u0440\u0443\u0433\u043B\u0451\u043D\u043D\u044B\u0435 \u0438\u043B\u0438 \u043F\u0440\u044F\u043C\u044B\u0435 \u0443\u0433\u043B\u044B \u043E\u043A\u043E\u043D."},
          {L"windows", L"inactiveOpacity", L"Windows not in front let the wallpaper through (100 = solid).", L"\u041E\u043A\u043D\u0430 \u043D\u0435 \u0432 \u0444\u043E\u043A\u0443\u0441\u0435 \u043F\u0440\u043E\u043F\u0443\u0441\u043A\u0430\u044E\u0442 \u043E\u0431\u043E\u0438 (100 \u2014 \u0441\u043F\u043B\u043E\u0448\u043D\u044B\u0435)."}}},
        {L"panel", 1, 3, L"\uE90E", Art::Panel,
         {L"Panel", L"Панель"},
         {L"Programs, workspaces, tray and clock in one bar.", L"Программы, столы, трей и часы в одной полосе."},
         {L"The panel shows your running and pinned programs, the workspaces and the tray. Point at a program button to see a live preview of its window; several windows of one program can share a button. A thin bar under a button means the program is busy. The panel is yours to shape: its size, corners, transparency, the side of the screen and every part on it can be changed.",
          L"Панель показывает запущенные и закреплённые программы, рабочие столы и трей. Наведите курсор на кнопку программы, и появится живой предпросмотр её окна. Несколько окон одной программы могут делить одну кнопку. Полоска под кнопкой значит, что программа занята. Панель можно настроить под себя: размер, углы, прозрачность, край экрана и каждую часть на ней."},
         {{L"Point at a button: a preview of the window opens above it.", L"Наведите курсор на кнопку: над ней откроется предпросмотр окна."},
          {L"Click the button of the active window to minimize it.", L"Нажмите кнопку активного окна, чтобы свернуть его."},
          {L"Right-click an empty place on the panel and choose Edit panel: drag its parts, change the look, the side and what it shows.",
           L"Нажмите правой кнопкой на пустое место панели и выберите «Редактировать панель»: перетаскивайте части, меняйте вид, край экрана и что на ней видно."}},
         {{L"Open the settings", L"Открыть настройки", L"settings", L"Mod+S"},
          {L"Show all windows at once", L"Показать все окна сразу", L"overview", L"Mod+Tab"}},
         {{L"mouse", L"taskPreview", L"Point at a button to see the window.", L"Наведите курсор на кнопку, чтобы увидеть окно."}, {L"mouse", L"taskGroup", L"Windows of one program share a single button.", L"Окна одной программы делят одну кнопку."}, {L"mouse", L"taskClickMinimize", L"A click on the button of the active window minimizes it.", L"Нажатие на кнопку активного окна сворачивает его."}, {L"mouse", L"taskAllSpaces", L"Show the windows of every workspace on the panel.", L"Показывать на панели окна всех рабочих столов."}, {L"keys", L"winNumbersTasks", L"Win+1…9 press the first nine buttons of the panel.", L"Win+1…9 нажимают первые девять кнопок панели."}}},
        {L"launcher", 1, 5, L"\uE721", Art::Launcher,
         {L"Launcher", L"Лаунчер"},
         {L"One search box for programs, files and sums.", L"Одно поле для программ, файлов и вычислений."},
         {L"Press the launcher key, type a few letters and press Enter. It finds programs, files and settings, and it does arithmetic too. No more hunting through menus.",
          L"Нажмите клавишу лаунчера, введите пару букв и нажмите Enter. Он находит программы, файлы и настройки, а ещё считает. Больше не нужно искать нужное по меню."},
         {},
         {{L"Open the launcher", L"Открыть лаунчер", L"launcher", L"Mod+Space"},
          {L"Run a command from the launcher", L"Выполнить команду в лаунчере", L"run", L"Mod+R"},
          {L"Open the clipboard history", L"Открыть историю буфера обмена", L"clipboard", L"Mod+V"}},
         {{L"launcher", L"fileIndex", L"Find files on your disks by name.", L"Искать файлы на дисках по имени."}, {L"launcher", L"calculator", L"Type a sum and the launcher gives the answer.", L"Введите пример, и лаунчер даст ответ."}, {L"launcher", L"storeApps", L"Find apps from the Microsoft Store too.", L"Находить и приложения из Microsoft Store."}, {L"launcher", L"history", L"Remember what you start and offer it first.", L"Запоминать, что вы запускаете, и предлагать это первым."}, {L"launcher", L"maxResults", L"How many results the list shows.", L"Сколько результатов показывает список."}}},
        {L"quick", 1, 4, L"\uE9E9", Art::Quick,
         {L"Quick settings", L"Быстрые настройки"},
         {L"Wi-Fi, sound, night light and notifications at hand.", L"Wi-Fi, звук, ночной свет и уведомления под рукой."},
         {L"A small card with the switches you need often: Wi-Fi, Bluetooth, night light, do not disturb and the on-screen keyboard. The notification center keeps what your programs told you, so nothing is lost.",
          L"Небольшая карточка с переключателями, которые нужны часто: Wi-Fi, Bluetooth, ночной свет, «Не беспокоить» и экранная клавиатура. Центр уведомлений хранит то, что сообщили программы, и ничего не теряется."},
         {},
         {{L"Open quick settings", L"Открыть быстрые настройки", L"quick", L"Mod+A"},
          {L"Open the notification center", L"Открыть центр уведомлений", L"center", L"Mod+N"}},
         {{L"notifications", L"systemToasts", L"Notifications of programs appear as a card near the panel.", L"Уведомления программ появляются карточкой у панели."}, {L"notifications", L"hideSystem", L"The standard Windows banner is not shown.", L"Стандартный баннер Windows не показывается."}, {L"media", L"mode", L"A player card with the track that is playing.", L"Карточка плеера с играющим треком."}}},
        {L"files", 2, 9, L"\uE838", Art::Files,
         {L"Files", L"Файлы"},
         {L"Browse folders and glance into a file with Space.", L"Смотрите папки и заглядывайте в файл по клавише Space."},
         {L"Press the files key to open your file manager. Select a file and press Space: a quick preview opens for pictures, video and documents, and no program has to start.",
          L"Нажмите клавишу файлов, и откроется файловый менеджер. Выберите файл и нажмите Space: откроется быстрый предпросмотр картинки, видео или документа, и запускать программу не нужно."},
         {},
         {{L"Open the file manager", L"Открыть файловый менеджер", L"files", L"Mod+E"},
          {L"Quick preview of the selected file", L"Быстрый предпросмотр выбранного файла", L"peek", L"Space"}},
         {{L"peek", L"enabled", L"Space opens a preview of the selected file.", L"Space открывает предпросмотр выбранного файла."}, {L"peek", L"explorer", L"Works in Windows Explorer and on the desktop too.", L"Работает также в Проводнике и на рабочем столе."}}},
        // Windows' own tool stays the default (3.11.2026, owner); this page says what NotNow's does better and switches it on.
        {L"snip", 2, 12, L"\uE722", Art::Snip,
         {L"Screenshots and recording", L"\u0421\u043D\u0438\u043C\u043A\u0438 \u0438 \u0437\u0430\u043F\u0438\u0441\u044C \u044D\u043A\u0440\u0430\u043D\u0430"},
         {L"A picture, a GIF or a video of any part of the screen.", L"\u041A\u0430\u0440\u0442\u0438\u043D\u043A\u0430, GIF \u0438\u043B\u0438 \u0432\u0438\u0434\u0435\u043E \u043B\u044E\u0431\u043E\u0439 \u0447\u0430\u0441\u0442\u0438 \u044D\u043A\u0440\u0430\u043D\u0430."},
         {L"NotNow's screenshot tool does more than the Windows one: mark the shot with an arrow, a frame, a pen or blur right on the screen, copy it, save it or pin it on top of the windows. The GIF and Video buttons record the chosen area: a GIF for a chat in one click, a video with the computer sound and, if you like, the microphone. The second key, PrintScreen, works in games too. By default the keys belong to the Windows tool; switch NotNow's on below.",
          L"\u0421\u043D\u0438\u043C\u043A\u0438 NotNow \u0443\u043C\u0435\u044E\u0442 \u0431\u043E\u043B\u044C\u0448\u0435, \u0447\u0435\u043C \u0441\u0440\u0435\u0434\u0441\u0442\u0432\u043E Windows: \u043E\u0442\u043C\u0435\u0442\u044C\u0442\u0435 \u043D\u0443\u0436\u043D\u043E\u0435 \u0441\u0442\u0440\u0435\u043B\u043A\u043E\u0439, \u0440\u0430\u043C\u043A\u043E\u0439, \u043F\u0435\u0440\u043E\u043C \u0438\u043B\u0438 \u0440\u0430\u0437\u043C\u044B\u0442\u0438\u0435\u043C \u043F\u0440\u044F\u043C\u043E \u043D\u0430 \u044D\u043A\u0440\u0430\u043D\u0435, \u0441\u043A\u043E\u043F\u0438\u0440\u0443\u0439\u0442\u0435, \u0441\u043E\u0445\u0440\u0430\u043D\u0438\u0442\u0435 \u0438\u043B\u0438 \u0437\u0430\u043A\u0440\u0435\u043F\u0438\u0442\u0435 \u043F\u043E\u0432\u0435\u0440\u0445 \u043E\u043A\u043E\u043D. \u041A\u043D\u043E\u043F\u043A\u0438 GIF \u0438 \u00AB\u0412\u0438\u0434\u0435\u043E\u00BB \u0437\u0430\u043F\u0438\u0441\u044B\u0432\u0430\u044E\u0442 \u0432\u044B\u0431\u0440\u0430\u043D\u043D\u0443\u044E \u043E\u0431\u043B\u0430\u0441\u0442\u044C: GIF \u0434\u043B\u044F \u0447\u0430\u0442\u0430 \u0432 \u043E\u0434\u0438\u043D \u043A\u043B\u0438\u043A, \u0432\u0438\u0434\u0435\u043E \u0441\u043E \u0437\u0432\u0443\u043A\u043E\u043C \u043A\u043E\u043C\u043F\u044C\u044E\u0442\u0435\u0440\u0430 \u0438, \u0435\u0441\u043B\u0438 \u0445\u043E\u0442\u0438\u0442\u0435, \u0441 \u043C\u0438\u043A\u0440\u043E\u0444\u043E\u043D\u043E\u043C. \u0412\u0442\u043E\u0440\u0430\u044F \u043A\u043B\u0430\u0432\u0438\u0448\u0430, PrintScreen, \u0440\u0430\u0431\u043E\u0442\u0430\u0435\u0442 \u0438 \u0432 \u0438\u0433\u0440\u0430\u0445. \u041F\u043E \u0443\u043C\u043E\u043B\u0447\u0430\u043D\u0438\u044E \u043A\u043B\u0430\u0432\u0438\u0448\u0438 \u043E\u0442\u0434\u0430\u043D\u044B \u0441\u0440\u0435\u0434\u0441\u0442\u0432\u0443 Windows; \u0432\u043A\u043B\u044E\u0447\u0438\u0442\u0435 \u0441\u043D\u0438\u043C\u043A\u0438 NotNow \u043F\u0435\u0440\u0435\u043A\u043B\u044E\u0447\u0430\u0442\u0435\u043B\u0435\u043C \u043D\u0438\u0436\u0435."},
         {{L"Select an area with the mouse, then pick a tool on the bar under it.", L"\u0412\u044B\u0434\u0435\u043B\u0438\u0442\u0435 \u043E\u0431\u043B\u0430\u0441\u0442\u044C \u043C\u044B\u0448\u044C\u044E, \u0437\u0430\u0442\u0435\u043C \u0432\u044B\u0431\u0435\u0440\u0438\u0442\u0435 \u0438\u043D\u0441\u0442\u0440\u0443\u043C\u0435\u043D\u0442 \u043D\u0430 \u043F\u0430\u043D\u0435\u043B\u0438 \u043F\u043E\u0434 \u043D\u0435\u0439."},
          {L"Press GIF or Video: recording starts in 3 seconds. Click the timer to stop; the file goes to Videos, folder Recordings.", L"\u041D\u0430\u0436\u043C\u0438\u0442\u0435 GIF \u0438\u043B\u0438 \u00AB\u0412\u0438\u0434\u0435\u043E\u00BB: \u0437\u0430\u043F\u0438\u0441\u044C \u043D\u0430\u0447\u043D\u0451\u0442\u0441\u044F \u0447\u0435\u0440\u0435\u0437 3 \u0441\u0435\u043A\u0443\u043D\u0434\u044B. \u041D\u0430\u0436\u043C\u0438\u0442\u0435 \u043D\u0430 \u0442\u0430\u0439\u043C\u0435\u0440, \u0447\u0442\u043E\u0431\u044B \u043E\u0441\u0442\u0430\u043D\u043E\u0432\u0438\u0442\u044C; \u0444\u0430\u0439\u043B \u043F\u043E\u043F\u0430\u0434\u0451\u0442 \u0432 \u00AB\u0412\u0438\u0434\u0435\u043E\u00BB, \u043F\u0430\u043F\u043A\u0443 Recordings."}},
         {{L"Screenshot (once switched on below)", L"\u0421\u043D\u0438\u043C\u043E\u043A \u044D\u043A\u0440\u0430\u043D\u0430 (\u043A\u043E\u0433\u0434\u0430 \u0432\u043A\u043B\u044E\u0447\u0435\u043D\u043E \u043D\u0438\u0436\u0435)", L"snip", L"Mod+Shift+S", L"snipKey", L"PrintScreen"}},
         {{L"snip", L"hotkeys", L"Win+Shift+S and PrintScreen open NotNow's tool instead of the Windows one.", L"Win+Shift+S \u0438 PrintScreen \u043E\u0442\u043A\u0440\u044B\u0432\u0430\u044E\u0442 \u0438\u043D\u0441\u0442\u0440\u0443\u043C\u0435\u043D\u0442 NotNow \u0432\u043C\u0435\u0441\u0442\u043E \u0441\u0440\u0435\u0434\u0441\u0442\u0432\u0430 Windows."},
          {L"snip", L"recordSound", L"What plays on the computer is recorded with the video.", L"\u0422\u043E, \u0447\u0442\u043E \u0438\u0433\u0440\u0430\u0435\u0442 \u043D\u0430 \u043A\u043E\u043C\u043F\u044C\u044E\u0442\u0435\u0440\u0435, \u0437\u0430\u043F\u0438\u0441\u044B\u0432\u0430\u0435\u0442\u0441\u044F \u0432\u043C\u0435\u0441\u0442\u0435 \u0441 \u0432\u0438\u0434\u0435\u043E."},
          {L"snip", L"recordMic", L"Your voice is recorded with the video too.", L"\u0412\u0430\u0448 \u0433\u043E\u043B\u043E\u0441 \u0442\u043E\u0436\u0435 \u0437\u0430\u043F\u0438\u0441\u044B\u0432\u0430\u0435\u0442\u0441\u044F \u0432 \u0432\u0438\u0434\u0435\u043E."}}},
        {L"keyboard", 2, 4, L"\uE765", Art::Keyboard,
         {L"On-screen keyboard", L"Экранная клавиатура"},
         {L"Type with the mouse or a touch screen.", L"Печатайте мышью или пальцем на сенсорном экране."},
         {L"A small keyboard with English and Russian layouts stays on the screen and never takes the focus from the program you type in. Open it from quick settings, drag it anywhere and resize it by its edges.",
          L"Небольшая клавиатура с английской и русской раскладками остаётся на экране и не забирает фокус у программы, в которую вы печатаете. Откройте её в быстрых настройках, перетащите куда угодно и меняйте размер за края."},
         {},
         {{L"Open quick settings", L"Открыть быстрые настройки", L"quick", L"Mod+A"}},
         {}},
        {L"terminal", 2, 2, L"", Art::Terminal,
         {L"Terminal", L"Терминал"},
         {L"A command line one key away.", L"Командная строка в одно нажатие."},
         {L"Press the terminal key and a command window opens at once, in the colours of your theme. It has tabs, runs PowerShell, the classic command prompt or any other shell you have, and takes very little memory. In Files, the same window opens right in the current folder.",
          L"Нажмите клавишу терминала, и сразу откроется окно командной строки в цветах вашей темы. В нём есть вкладки, работает PowerShell, классическая командная строка и любая другая оболочка, а памяти он занимает совсем немного. В «Файлах» такое же окно открывается сразу в текущей папке."},
         {},
         {{L"Open the terminal", L"Открыть терминал", L"terminal", L"Mod+Enter"}},
         {}},
        {L"clipboard", 2, 8, L"", Art::Clipboard,
         {L"Clipboard", L"Буфер обмена"},
         {L"Paste something you copied a while ago.", L"Вставьте то, что копировали некоторое время назад."},
         {L"Everything you copy is remembered, so you can open the list, pick an older text or picture and paste it. Passwords copied from a password manager are never kept. By default the history lives only in memory and disappears when you quit; you can let it stay on the disk or switch it off.",
          L"Всё, что вы копируете, запоминается, и можно открыть список, выбрать старый текст или картинку и вставить. Пароли, скопированные из менеджера паролей, не сохраняются. По умолчанию история живёт только в памяти и пропадает при выходе; её можно оставить на диске или выключить."},
         {},
         {{L"Open the clipboard history", L"Открыть историю буфера обмена", L"clipboard", L"Mod+V"}},
         {{L"clipboard", L"enabled", L"NotNow keeps the history and opens it with Win+V.", L"NotNow хранит историю и открывает её по Win+V."}, {L"clipboard", L"persist", L"Keep the history on the disk after you quit.", L"Оставлять историю на диске после выхода."}, {L"clipboard", L"limit", L"How many entries are kept.", L"Сколько записей хранится."}, {L"clipboard", L"days", L"Entries older than this many days are deleted.", L"Записи старше этого числа дней удаляются."}}}};
    return all;
}
inline int pageCount() { return FirstSection + (int)sections().size(); }
inline const Section* sectionOf(int page) {
    return page >= FirstSection && page < pageCount() ? &sections()[page - FirstSection] : nullptr;
}
inline int pageOfId(const std::wstring& id) {
    if (id == L"welcome") return WelcomePage;
    if (id == L"news") return NewsPage;
    for (size_t i = 0; i < sections().size(); ++i)
        if (sections()[i].id == id) return FirstSection + (int)i;
    return -1;
}
inline std::wstring pick(const Line& line) { return tr::pick(line.en, line.ru); }
inline std::wstring pageName(int page) {
    if (page == WelcomePage) return tr::pick(L"Welcome", L"Добро пожаловать");
    if (page == NewsPage) return tr::pick(L"What's new", L"Что нового");
    auto s = sectionOf(page);
    return s ? pick(s->name) : std::wstring();
}
// Both languages are searched, so "tiling" finds the page for a Russian reader too.
inline bool matches(const Section& s, std::wstring query) {
    auto lower = [](std::wstring v) {
        if (!v.empty()) CharLowerBuffW(v.data(), (DWORD)v.size());
        return v;
    };
    query = lower(query);
    while (!query.empty() && iswspace(query.back())) query.pop_back();
    size_t first = 0;
    while (first < query.size() && iswspace(query[first])) ++first;
    query.erase(0, first);
    if (query.empty()) return true;
    for (auto text : {s.name.en, s.name.ru, s.gives.en, s.gives.ru, s.id})
        if (lower(text).find(query) != std::wstring::npos) return true;
    return false;
}
// What the key really is: Windows keeps Win+L for itself (it locks the PC), so the core binds Ctrl+Alt+L instead (bind() in common.hpp).
inline std::wstring effectiveKey(std::wstring text) {
    std::wstring plain;
    for (auto c : text)
        if (!iswspace(c)) plain += (wchar_t)towlower(c);
    return plain == L"win+l" ? std::wstring(L"Ctrl+Alt+L") : text;
}
inline std::wstring keyText(const wchar_t* config, const Key& key, BOOL shell) {
    auto text = effectiveKey(hotkeyText(config, key.key, key.fallback, shell));
    if (key.key2) {
        auto second = effectiveKey(hotkeyText(config, key.key2, key.fallback2, shell));
        auto last = text.rfind(L'+');
        // "Win+J / Win+K" reads better as "Win+J / K"
        if (last != std::wstring::npos && second.compare(0, last + 1, text, 0, last + 1) == 0) second.erase(0, last + 1);
        text += L" / " + second;
    }
    return text;
}

// ---- settings ---------------------------------------------------------------------------------------------------------
inline const preferences::Field* fieldOf(const Setting& setting) {
    for (auto& field : preferences::fields())
        if (field.section == setting.section && field.key == setting.key) return &field;
    return nullptr;
}
inline std::wstring valueOf(const wchar_t* config, const preferences::Field& field) {
    return ini(config, field.section.c_str(), field.key.c_str(), field.fallback.c_str());
}
// The same write the settings page makes: validated by the shared model, one key, atomic. False when refused or unwritable.
inline bool apply(const wchar_t* config, const preferences::Field& field, const std::wstring& value) {
    return preferences::valid(field, value) && writeConfigValue(config, field.section.c_str(), field.key.c_str(), value.c_str());
}
inline int step(const preferences::Field& field) { return field.high - field.low <= 30 ? 1 : 5; }
// The value one step up (+1) or down (-1), kept inside the field's range.
inline std::wstring stepped(const preferences::Field& field, const std::wstring& current, int direction) {
    int value = _wtoi(current.c_str());
    if (!preferences::integer(current, field.low, field.high)) value = _wtoi(field.fallback.c_str());
    value = std::clamp(value + direction * step(field), field.low, field.high);
    return std::to_wstring(value);
}

// ---- what's new -------------------------------------------------------------------------------------------------------
struct NewsItem {
    std::wstring titleEn, textEn, titleRu, textRu;
};
struct Release {
    int id = 0;
    std::wstring version;
    std::vector<NewsItem> items;
};
inline std::wstring trimmed(std::wstring v) {
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    size_t first = 0;
    while (first < v.size() && iswspace(v[first])) ++first;
    return v.substr(first);
}
// Text file next to the sources (assets/onboarding/whatsnew.txt): "release <number> <version>" starts a release, then
// pairs of lines "en Title | text" and "ru Заголовок | текст". Lines starting with # are comments.
inline std::vector<Release> parseNews(const std::wstring& text) {
    std::vector<Release> releases;
    size_t from = 0;
    while (from <= text.size()) {
        size_t to = text.find(L'\n', from);
        auto line = trimmed(text.substr(from, to == std::wstring::npos ? std::wstring::npos : to - from));
        from = to == std::wstring::npos ? text.size() + 1 : to + 1;
        if (line.empty() || line[0] == L'#') continue;
        if (line.rfind(L"release ", 0) == 0) {
            Release r;
            r.id = _wtoi(line.c_str() + 8);
            auto space = line.find(L' ', 8);
            if (space != std::wstring::npos) r.version = trimmed(line.substr(space));
            if (r.id > 0) releases.push_back(r);
            continue;
        }
        bool en = line.rfind(L"en ", 0) == 0, ru = line.rfind(L"ru ", 0) == 0;
        if ((!en && !ru) || releases.empty()) continue;
        auto body = trimmed(line.substr(3));
        auto bar = body.find(L'|');
        auto title = trimmed(bar == std::wstring::npos ? body : body.substr(0, bar));
        auto detail = bar == std::wstring::npos ? std::wstring() : trimmed(body.substr(bar + 1));
        auto& items = releases.back().items;
        if (en) {
            items.push_back({});
            items.back().titleEn = title;
            items.back().textEn = detail;
        } else {
            if (items.empty() || !items.back().titleRu.empty()) items.push_back({});
            items.back().titleRu = title;
            items.back().textRu = detail;
        }
    }
    return releases;
}
inline int latestRelease(const std::vector<Release>& releases) {
    int id = 0;
    for (auto& r : releases) id = std::max(id, r.id);
    return id;
}
} // namespace onboarding
