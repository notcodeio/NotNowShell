#pragma once
// Names of the settings fields, groups and choices (EN/RU). One place, shared by the settings page (launcher.dll) and the
// learning window (NotNowOnboarding.exe), so a setting reads the same wherever it is shown.
#include "ui_settings_model.hpp"
#include "strings.hpp"
#include "safe_mode.hpp"
#include <map>

namespace preferences {
// Sections of the settings page. Language (a single choice) lives in Appearance.
inline constexpr int GroupCount = 14; // group ids 0..13
// The themes are not a page of their own any more (8.11.2026, owner): the gallery is at the top of Appearance. ThemesGroup stays an id (the
// rows of the gallery and the guide still name it) but is not on the root list.
// The root list (block K of the 11.11.2026 review, owner R8): six everyday sections, then "Give Windows back" and "More"
// (window rules, privacy, the laboratory, advanced, the guide, about). Group ids stay as they were (the guide and tests use them).
inline constexpr int RootCount = 8;
inline constexpr int RootSections = 6; // a divider is drawn between the everyday sections and the last two rows
inline constexpr int RootOrder[RootCount] = {0, 3, 1, 2, 5, 4, RestoreGroup, MoreGroup};
inline int rootGroup(int row) { return row >= 0 && row < RootCount ? RootOrder[row] : -1; }
// The root row that leads to `group`: a page behind "More" answers with the row of "More".
inline int rootRow(int group) {
    if (underMore(group)) group = MoreGroup;
    for (int row = 0; row < RootCount; ++row)
        if (RootOrder[row] == group) return row;
    return 0; // (the themes gallery belongs to Appearance, row 0)
}
// The settings window lists every section beside the page (no "More"): the everyday ones first, then the rarer ones.
inline constexpr int WideCount = 13;
inline constexpr int WideOrder[WideCount] = {0, 3, 1, 2, 5, 4, RulesGroup, PrivacyGroup,
                                             ExperimentalGroup, AdvancedGroup, DiagnosticsGroup, RestoreGroup, AboutGroup};
// The row of `group` in WideOrder (the theme gallery belongs to Appearance), -1 when the window has no such section.
inline int wideRow(int group) {
    if (group == ThemesGroup) group = 0;
    for (int row = 0; row < WideCount; ++row)
        if (WideOrder[row] == group) return row;
    return -1;
}
inline tr::Id groupLabel(int group) {
    const tr::Id labels[] = {tr::SettingsAppearance, tr::PrefWindows, tr::PrefKeys, tr::PrefPanelModules,
                            tr::PrefTray, tr::PrefLauncher};
    return group >= 0 && group < RulesGroup ? labels[group] : tr::ActSettings;
}
inline std::wstring groupName(int group) {
    if (group == RestoreGroup) return tr::pick(L"Give Windows back", L"Вернуть Windows как было");
    if (group == MoreGroup) return tr::pick(L"More", L"Ещё");
    if (group == FilesGroup) return tr::pick(L"Files", L"Файлы");
    if (group == PrivacyGroup) return tr::pick(L"Privacy", L"Приватность");
    if (group == AboutGroup) return tr::pick(L"About", L"О программе");
    if (group == ThemesGroup) return tr::pick(L"Themes", L"Темы");
    if (group == ExperimentalGroup) return tr::pick(L"Laboratory (beta)", L"Лаборатория (бета)");
    if (group == SnipGroup) return tr::pick(L"Screenshots and recording", L"Снимки и запись экрана");
    if (group == AdvancedGroup) return tr::pick(L"Advanced", L"Дополнительно");
    if (group == DiagnosticsGroup) return tr::pick(L"Diagnostics", L"Диагностика");
    if (group == 3) return tr::pick(L"Panel", L"Панель");
    if (group == 4) return tr::pick(L"Tray icons & notifications", L"Значки и уведомления");
    return group == RulesGroup ? std::wstring(tr::pick(L"Window rules", L"Правила программ")) : std::wstring(tr::get(groupLabel(group)));
}
// Labels that exist in one place only (shortcuts of pin/scratchpad and the rule editor) are written with both languages
// side by side, like the rest of the one-off texts; everything else comes from the string table.
inline std::wstring fieldName(const Field& field);
inline tr::Id fieldLabel(const Field& field) {
    static const std::map<std::wstring, tr::Id> labels = {
        {L"appearance/palette", tr::SettingsTheme}, {L"appearance/background", tr::PrefBackground},
        {L"appearance/foreground", tr::PrefForeground}, {L"appearance/accent", tr::PrefAccent},
        {L"appearance/muted", tr::PrefMuted}, {L"appearance/font", tr::PrefFont},
        {L"appearance/panelOpacity", tr::PrefPanelOpacity}, {L"appearance/popupOpacity", tr::PrefPopupOpacity},
        {L"appearance/settingsOpacity", tr::PrefLauncherOpacity}, {L"windows/tiling", tr::PrefTiling},
        {L"windows/gap", tr::SettingsGap}, {L"windows/masterPercent", tr::SettingsMasterRatio},
        {L"windows/workspaces", tr::SettingsWorkspaces}, {L"windows/layout", tr::MenuLayout},
        {L"windows/gameFloat", tr::PrefGameFloat}, {L"windows/autoMinimizeGames", tr::PrefAutoMinimizeGames}, {L"keys/modifier", tr::PrefModifier},
        {L"windows/smartMinWidth", tr::SmartMinWidth}, {L"windows/smartMinHeight", tr::SmartMinHeight},
        {L"windows/preset", tr::SmartPreset}, {L"windows/smartInsertion", tr::SmartInsertion},
        {L"windows/includeProcesses", tr::SmartInclude}, {L"windows/excludeProcesses", tr::SmartExclude},
        {L"windows/activeBorder", tr::SmartActiveBorder}, {L"windows/borderWidth", tr::SmartBorderWidth},
        {L"windows/motion", tr::SmartMotion},
        {L"windows/layoutMemory", tr::LayoutMemory},
        {L"windows/ribbonPercent", tr::RibbonWidth},
        {L"keys/launcher", tr::SettingsOpenLauncher}, {L"keys/settings", tr::ActSettings},
        {L"keys/tile", tr::SettingsToggleTiling}, {L"keys/float", tr::SettingsFloating},
        {L"keys/layout", tr::SettingsNextLayout}, {L"keys/next", tr::PrefNext},
        {L"keys/previous", tr::PrefPrevious}, {L"keys/growMaster", tr::PrefGrow},
        {L"keys/shrinkMaster", tr::PrefShrink}, {L"keys/emergency", tr::PrefEmergency},
        {L"keys/focusLeft", tr::SmartFocusLeft}, {L"keys/focusRight", tr::SmartFocusRight},
        {L"keys/focusUp", tr::SmartFocusUp}, {L"keys/focusDown", tr::SmartFocusDown},
        {L"keys/swapLeft", tr::SmartSwapLeft}, {L"keys/swapRight", tr::SmartSwapRight},
        {L"keys/swapUp", tr::SmartSwapUp}, {L"keys/swapDown", tr::SmartSwapDown}, {L"keys/undoTiling", tr::SmartUndo},
        {L"appearance/panelPosition", tr::SettingsPanelPosition}, {L"appearance/panelHeight", tr::SettingsPanelHeight},
        {L"appearance/panelMargin", tr::PrefMargin}, {L"appearance/panelRadius", tr::PrefRadius},
        {L"modules/windows", tr::SettingsWindowsModule}, {L"modules/panel", tr::SettingsPanelModule},
        {L"modules/launcher", tr::SettingsLauncherModule}, {L"modules/tray", tr::SettingsTrayModule},
        {L"mouse/workspaceWheel", tr::SettingsWheel}, {L"mouse/taskMiddleClose", tr::SettingsMiddle}, {L"mouse/taskClickMinimize", tr::TaskClickMinimize}, {L"mouse/taskPreview", tr::TaskPreview}, {L"mouse/taskGroup", tr::TaskGroup}, {L"windows/dragPreview", tr::DragPreview}, {L"mouse/taskAllSpaces", tr::TaskAllSpaces}, {L"keys/winNumbersTasks", tr::TaskWinNumbers},
        {L"tray/collapse", tr::PrefCollapse},
        {L"tray/pinned", tr::PrefPinned}, {L"tray/layout", tr::PrefKeyboard},
        {L"tray/network", tr::MenuNetwork}, {L"tray/sound", tr::MenuSound},
        {L"tray/battery", tr::PrefBattery}, {L"quick/devices", tr::QuickDevices}, {L"tray/files", tr::MenuFiles}, {L"tray/quick", tr::PrefQuickSettings},
        {L"keys/quick", tr::PrefQuickHotkey}, {L"keys/center", tr::PrefCenterHotkey}, {L"keys/overview", tr::PrefOverviewHotkey},
        {L"launcher/ai", tr::PrefAi}, {L"launcher/games", tr::PrefGames},
        {L"launcher/history", tr::SettingsHistory}, {L"launcher/storeApps", tr::PrefStoreApps},
        {L"launcher/width", tr::PrefWidth}, {L"launcher/maxResults", tr::PrefMaxResults},
        {L"launcher/refreshSeconds", tr::PrefRefreshSeconds},
        {L"launcher/fileIndex", tr::PrefFileSearch}, {L"launcher/fileIndexDrives", tr::PrefFileDrives},
        {L"launcher/fileIndexExclude", tr::PrefFileExclude}, {L"launcher/calculator", tr::PrefCalculator},
        {L"launcher/fileIndexMft", tr::PrefFileMft}, {L"launcher/fileContentFolders", tr::PrefFileContent},
        {L"launcher/webSearch", tr::PrefWebSearch}, {L"applications/File Manager", tr::SettingsFileManager},
        {L"ui/language", tr::PrefLanguage}
    };
    auto found = labels.find(field.section + L"/" + field.key);
    return found == labels.end() ? tr::ActSettings : found->second;
}
inline std::wstring fieldName(const Field& field) {
    using Pair = std::pair<const wchar_t*, const wchar_t*>;
    static const std::map<std::wstring, Pair> names = {
        // Plain words for an ordinary user (4.11.2026 review): desktops, not workspaces; no "hex", "px" or "; between".
        {L"appearance/background", {L"Background", L"Фон"}},
        {L"appearance/foreground", {L"Text", L"Текст"}},
        {L"appearance/accent", {L"Accent", L"Акцент"}},
        {L"appearance/muted", {L"Muted text", L"Приглушённый текст"}},
        {L"windows/workspaces", {L"Desktops", L"Рабочих столов"}},
        {L"windows/borderWidth", {L"Frame thickness", L"Толщина рамки"}},
        {L"windows/borderStyle", {L"Active frame mode", L"Режим активной рамки"}},
        {L"appearance/accentFrom", {L"Accent colour", L"Цвет акцента"}},
        {L"appearance/cornerRadius", {L"Corner rounding of menus, buttons and cards (0 = square)", L"Скругление меню, кнопок и карточек (0 — острые)"}},
        {L"appearance/motionSpeed", {L"Animation speed", L"Скорость анимаций"}},
        {L"clock/dateFormat", {L"Date on the clock", L"Дата на часах"}},
        {L"appearance/panelFont", {L"Panel font (empty = as in every window)", L"Шрифт панели (пусто — как во всех окнах)"}},
        {L"appearance/panelBackground", {L"Panel colour (empty = the theme's)", L"Цвет панели (пусто — из темы)"}},
        {L"appearance/panelText", {L"Panel text colour (empty = the theme's)", L"Цвет текста панели (пусто — из темы)"}},
        {L"appearance/panelBorder", {L"Panel edge, px (0 = a thin line)", L"Обводка панели, px (0 — тонкая линия)"}},
        {L"appearance/panelBorderColor", {L"Panel edge colour (empty = accent)", L"Цвет обводки панели (пусто — акцент)"}},
        {L"appearance/panelShadow", {L"Panel shadow, %", L"Тень панели, %"}},
        {L"appearance/panelSpaces", {L"Desktops on the panel", L"Рабочие столы на панели"}},
        {L"appearance/panelSpaceLabels", {L"Desktop labels, comma separated (up to 2 characters each)", L"Подписи столов через запятую (до 2 знаков)"}},
        {L"windows/borderColor", {L"Frame colour (empty = accent)", L"Цвет рамки (пусто — акцент)"}},
        {L"windows/borderColor2", {L"Second frame colour for a gradient (empty = one colour)", L"Второй цвет рамки, переход (пусто — один цвет)"}},
        {L"windows/borderAngle", {L"Direction of the frame gradient, degrees", L"Направление перехода рамки, градусы"}},
        {L"windows/corners", {L"Window corners", L"Углы окон"}},
        {L"windows/inactiveOpacity", {L"Opacity of windows not in front, % (100 = solid)", L"Непрозрачность окон не в фокусе, % (100 — сплошные)"}},
        {L"windows/smartMinWidth", {L"Comfortable window width", L"Удобная ширина окна"}},
        {L"windows/smartMinHeight", {L"Comfortable window height", L"Удобная высота окна"}},
        {L"mouse/workspaceWheel", {L"The mouse wheel over the panel switches desktops", L"Колесо мыши над панелью переключает рабочие столы"}},
        {L"modules/windows", {L"Window management (tiling)", L"Управление окнами (авто-раскладка)"}},
        {L"modules/tray", {L"Tray icons in the panel", L"Значки в панели"}},
        {L"launcher/webEngine", {L"Web search engine", L"Поисковая система для веба"}},
        {L"launcher/games", {L"More games for the Games tab", L"Дополнительные игры для вкладки «Игры»"}},
        {L"launcher/fileIndexDrives", {L"Drives to search for files (empty = all)", L"Диски для поиска файлов (пусто — все)"}},
        {L"launcher/fileIndexExclude", {L"Folders left out of the file search", L"Папки, которые не искать"}},
        {L"launcher/fileContentFolders", {L"Folders to search inside files (empty = your user folder)", L"Папки для поиска по тексту внутри файлов (пусто — ваша папка)"}},
        {L"launcher/refreshSeconds", {L"Refresh the program list, seconds", L"Обновлять список программ, секунд"}},
        {L"appearance/panelAutoHide", {L"Hide the panel", L"Скрывать панель"}},
        {L"appearance/panelLength", {L"Panel length", L"Длина панели"}},
        {L"appearance/panelLengthPercent", {L"Panel length, % of the edge (for the percent mode)", L"Длина панели, % края экрана (для режима «процент»)"}},
        {L"appearance/panelAlign", {L"Where a shorter panel sits", L"Где стоит короткая панель"}},
        {L"notifications/systemToasts", {L"Show Windows notifications in NotNow Shell's card", L"Показывать уведомления Windows в нашей карточке"}},
        {L"notifications/hideSystem", {L"Hide the Windows banner of those notifications", L"Скрывать при этом системный баннер Windows"}},
        {L"media/mode", {L"Now playing player", L"Плеер «Сейчас играет»"}},
        {L"keys/clipboard", {L"Clipboard history (turn it on in Laboratory)", L"История буфера обмена (включается в «Лаборатории»)"}},
        {L"keys/snipKey", {L"Second screenshot key (works in games too)", L"Вторая клавиша снимка (работает и в играх)"}},
        {L"keys/run", {L"Run a command (opens search)", L"Выполнить команду (открывает поиск)"}},
        {L"keys/terminal", {L"Terminal (Windows Terminal)", L"Терминал (Windows Terminal)"}},
        {L"keys/trayDrawer", {L"Hidden tray icons (arrows, Enter, Esc)", L"Скрытые значки трея (стрелки, Enter, Esc)"}},
        {L"keys/micMute", {L"Microphone off / on", L"Выключить / включить микрофон"}},
        {L"tray/micIcon", {L"Show an icon while the microphone is off", L"Значок на панели, пока микрофон выключен"}},
        {L"peek/enabled", {L"Quick preview on Space", L"Быстрый предпросмотр по Space"}},
        {L"keys/peek", {L"Quick preview key", L"Клавиша быстрого предпросмотра"}},
        {L"peek/explorer", {L"Quick preview on Space in Windows Explorer and on the desktop", L"Быстрый предпросмотр по Space в Проводнике и на рабочем столе"}},
        {L"game/keepHooks", {L"Programs whose full screen is no game (NotNow shortcuts keep working there)", L"Программы, у которых полный экран — не игра (там работают сочетания NotNow)"}},
        {L"snip/hotkeys", {L"NotNow screenshots instead of the Windows tool (Win+Shift+S and PrintScreen)", L"Снимки NotNow вместо средства Windows (Win+Shift+S и PrintScreen)"}},
        {L"keys/snip", {L"Screenshot", L"Снимок экрана"}},
        {L"snip/recordSound", {L"Computer sound in screen videos", L"Звук компьютера в видео"}},
        {L"snip/recordMic", {L"Microphone in screen videos", L"Микрофон в видео"}},
        {L"keys/record", {L"Screen recording (needs the screenshot switch above)", L"Запись экрана (работает вместе с переключателем снимков выше)"}},
        {L"snip/recordQuality", {L"Quality of screen videos", L"Качество видео с экрана"}},
        {L"snip/recordFps", {L"Frames per second of screen videos", L"Кадров в секунду в видео с экрана"}},
        {L"snip/recordHighlight", {L"Highlight the pointer and clicks in screen videos", L"Подсвечивать курсор и клики в видео"}},
        {L"snip/recordFolder", {L"Folder for screen videos (empty: Videos\\Recordings)", L"Папка для видео с экрана (пусто: Видео\\Recordings)"}},
        {L"keys/files", {L"File manager", L"Файловый менеджер"}},
        {L"tray/system", {L"System load (processor, memory, graphics card)", L"Нагрузка системы (процессор, память, видеокарта)"}},
        {L"tray/speed", {L"Network speed (download and upload)", L"Скорость сети (загрузка и отдача)"}},
        {L"explorer/startMenu", {L"Keep the Windows Start menu (Win key) with the taskbar hidden", L"Оставить меню «Пуск» Windows (клавиша Win) при скрытой панели задач"}},
        {L"notifications/keepHistory", {L"Keep the notification history on disk", L"Хранить историю уведомлений на диске"}},
        {L"clipboard/enabled", {L"Keep a clipboard history", L"Вести историю буфера обмена"}},
        {L"clipboard/limit", {L"Clipboard entries kept", L"Записей в истории буфера"}},
        {L"clipboard/days", {L"Clipboard history age, days (0 = no limit)", L"Хранить историю буфера, дней (0 — без ограничения)"}},
        {L"clipboard/persist", {L"Keep the clipboard history after a restart", L"Сохранять историю буфера после перезапуска"}},
        {L"clipboard/encrypt", {L"Encrypt the saved clipboard history for this Windows account", L"Шифровать сохранённую историю буфера под эту учётную запись Windows"}},
        {L"launcher/iconShape", {L"Application icon shape", L"Форма значков приложений"}},
        {L"launcher/iconRadius", {L"Corner radius for custom icons, % of the size (0 square, 50 circle)", L"Скругление «настраиваемых» значков, % размера (0 — квадрат, 50 — круг)"}},
        {L"clock/seconds", {L"Seconds on the panel clock", L"Секунды в часах панели"}},
        {L"clock/date", {L"Date under the panel clock", L"Дата под часами панели"}},
        {L"clock/hour12", {L"12-hour panel clock (AM / PM)", L"12-часовые часы панели (AM / PM)"}},
        {L"keys/blocked", {L"Windows shortcuts NotNow switches off", L"Сочетания Windows, которые NotNow отключает"}},
        {L"keys/pin", {L"Pin window on top", L"Закрепить окно поверх всех"}},
        {L"keys/scratchpad", {L"Floating console (show or hide)", L"Плавающая консоль (показать или спрятать)"}},
        {L"keys/scratchpad2", {L"Scratchpad 2", L"Плавающая консоль 2"}},
        {L"keys/scratchpad3", {L"Scratchpad 3", L"Плавающая консоль 3"}},
        {L"windows/autoMinimizeGames", {L"Minimize borderless games on focus loss", L"Сворачивать игры без рамки при потере фокуса"}},
        {L"windows/motionStyle", {L"How windows glide into place", L"Как окна скользят на место"}},
        {L"windows/appearMotion", {L"A new window appears", L"Появление нового окна"}},
        {L"windows/switchMotion", {L"Switching workspaces", L"Смена рабочего стола"}},
        {L"windows/layoutRules", {L"Layout by number of windows (for example 4:grid;7:columns)", L"Раскладка по числу окон (например 4:grid;7:columns)"}},
        {L"windows/mouseFollowsFocus", {L"Pointer follows focus shortcuts", L"Курсор следует за переключением фокуса"}},
        {L"windows/focusFollowsMouse", {L"Focus follows mouse pointer", L"Фокус следует за курсором мыши"}},
        {L"windows/ribbonCenter", {L"Center focused column in Ribbon layout", L"Центрировать активную колонку в ленте (Ribbon)"}},
        {L"windows/mouseDrag", {L"Move/resize with Mod + mouse drag anywhere in a window", L"Двигать и менять размер по Mod + мышь в любой точке окна"}},
        {L"windows/motionLimit", {L"How many windows glide at once (0 = none)", L"Сколько окон скользит одновременно (0 — ни одно)"}},
        {L"wallpapers/livePause", {L"Live wallpaper behind windows", L"Живые обои под окнами"}},
        {L"appearance/monoFont", {L"Monospace font for code (empty = automatic)", L"Моноширинный шрифт для кода (пусто — сам)"}},
        {L"appearance/textScale", {L"Text size, %", L"Размер текста, %"}},
        {L"appearance/themeWindowsMode", {L"Change the Windows mode too (dark / light)", L"Менять и режим Windows (тёмный/светлый)"}},
        {L"appearance/themeKeepPanel", {L"Themes keep my panel", L"Темы не меняют мою панель"}},
        {L"appearance/themeKeepFont", {L"Themes keep my fonts", L"Темы не меняют мои шрифты"}},
        {L"appearance/density", {L"Row density", L"Плотность строк"}},
        {L"appearance/danger", {L"Danger colour", L"Цвет опасности"}},
        {L"appearance/warning", {L"Warning colour", L"Цвет предупреждения"}},
        {L"quick/wifi", {L"Quick settings tile: Wi-Fi", L"Плитка быстрых настроек: Wi-Fi"}},
        {L"quick/bluetooth", {L"Quick settings tile: Bluetooth", L"Плитка быстрых настроек: Bluetooth"}},
        {L"quick/airplane", {L"Quick settings tile: Airplane mode", L"Плитка быстрых настроек: В самолёте"}},
        {L"quick/dnd", {L"Quick settings tile: Do not disturb", L"Плитка быстрых настроек: Не беспокоить"}},
        {L"quick/power", {L"Quick settings tile: Power mode", L"Плитка быстрых настроек: Режим питания"}},
        {L"quick/project", {L"Quick settings tile: Project", L"Плитка быстрых настроек: Проецировать"}},
        {L"quick/focus", {L"Quick settings tile: Focus", L"Плитка быстрых настроек: Фокус"}},
        {L"quick/keyboard", {L"Quick settings tile: Keyboard", L"Плитка быстрых настроек: Клавиатура"}},
        {L"quick/display", {L"Quick settings tile: Display", L"Плитка быстрых настроек: Экран"}},
        {L"quick/theme", {L"Quick settings tile: Theme (Windows dark / light)", L"Плитка быстрых настроек: Тема (тёмный/светлый Windows)"}},
        {L"@rule/name", {L"Rule name", L"Название правила"}},
        {L"@rule/process", {L"Program (process name, * and ? allowed)", L"Программа (имя процесса, можно * и ?)"}},
        {L"@rule/class", {L"Window class", L"Класс окна"}},
        {L"@rule/title", {L"Window title", L"Заголовок окна"}},
        {L"@rule/capture", {L"Capture window: hold here and drag onto it", L"Захватить окно: зажмите здесь и перетащите на него"}},
        {L"@rule/floating", {L"Window mode", L"Режим окна"}},
        {L"@rule/workspace", {L"Desktop (0 = leave as is)", L"Рабочий стол (0 — не менять)"}},
        {L"@rule/monitor", {L"Monitor (0 = leave as is)", L"Монитор (0 — не менять)"}},
        {L"@rule/width", {L"Width, % of the screen (0 = leave as is)", L"Ширина, % экрана (0 — не менять)"}},
        {L"@rule/height", {L"Height, % of the screen (0 = leave as is)", L"Высота, % экрана (0 — не менять)"}},
        {L"@rule/pin", {L"Pin on top of all windows", L"Закрепить поверх всех окон"}},
        {L"@rule/ignore", {L"Ignore: never manage this window", L"Пропускать: не управлять окном"}},
        {L"@rule/save", {L"Save rule", L"Сохранить правило"}},
        {L"@rule/cancel", {L"Cancel", L"Отмена"}},
        {L"@rule/delete", {L"Delete rule", L"Удалить правило"}},
        {L"@rulesaction/add", {L"Add rule", L"Добавить правило"}},
        {L"@rulesaction/test", {L"Check rules: hold here and drag onto a window", L"Проверка правил: зажмите здесь и перетащите на окно"}}};
    if (field.section == L"@about") {
        if (field.key == L"version") return tr::pick(L"Version", L"Версия");
        if (field.key == L"config") return tr::pick(L"Settings file", L"Файл настроек");
        if (field.key == L"emergency") return tr::pick(L"Emergency exit, at any moment", L"Аварийный выход — в любой момент");
        if (field.key == L"licence") return tr::pick(L"Licence", L"Лицензия");
        if (field.key == L"trial") return tr::pick(L"Free trial", L"Пробный период");
        if (field.key == L"buy") return tr::pick(L"Buy NotNow Shell", L"Купить NotNow Shell");
        if (field.key == L"privacy") return tr::pick(L"Privacy policy (opens the web page)", L"Политика конфиденциальности (откроется страница)");
        if (field.key == L"h-help") return tr::pick(L"Help", L"Справка");
        if (field.key == L"h-mine") return tr::pick(L"Your settings", L"Ваши настройки");
        if (field.key == L"licenses") return tr::pick(L"Third-party licenses (opens the folder)", L"Лицензии сторонних библиотек (откроется папка)");
        if (field.key == L"save") return tr::pick(L"Save settings to a file…", L"Сохранить настройки в файл…");
        if (field.key == L"load") return tr::pick(L"Load settings from a file…", L"Загрузить настройки из файла…");
        return tr::pick(L"Open the data folder (settings and logs)", L"Открыть папку данных (настройки и журналы)");
    }
    if (field.section == L"@diag") // an information row is named in `fallback` (built with the data); the button is fixed
        return field.key == L"collect" ? std::wstring(tr::pick(L"Collect report (a zip on the desktop)", L"Собрать отчёт (zip на рабочий стол)")) : field.fallback;
    if (field.section == L"@theme") return field.fallback; // a theme row is named after the pack (its name sits in `fallback`)
    if (field.section == L"@edit") {
        if (field.key == L"name") return tr::pick(L"Theme name", L"Название темы");
        if (field.key == L"author") return tr::pick(L"Author (optional)", L"Автор (по желанию)");
        if (field.key == L"description") return tr::pick(L"Description, one line (optional)", L"Описание, одна строка (по желанию)");
        if (field.key == L"replace") return tr::pick(L"A theme with this name exists: replace it", L"Тема с таким названием есть: заменить её");
        if (field.key == L"keep") return tr::pick(L"A theme with this name exists: keep both (the new one gets a number)", L"Тема с таким названием есть: оставить обе (новой добавится номер)");
        return field.key == L"save" ? tr::pick(L"Save as a theme pack", L"Сохранить как пакет темы") : tr::pick(L"Cancel", L"Отмена");
    }
    if (field.section == L"@themes") {
        if (field.key == L"new") return tr::pick(L"Create your own theme from the current look…", L"Создать свою тему из текущего оформления…");
        if (field.key == L"undo") return tr::pick(L"Go back to the look before the themes", L"Вернуть оформление, что было до тем");
        if (field.key == L"default") return tr::pick(L"Default look", L"Оформление по умолчанию");
        return tr::pick(L"Open the themes folder (your own themes go there)", L"Открыть папку тем (сюда класть свои темы)");
    }
    if (field.section == L"@rules") return field.key; // a rule row is named after the rule
    if (field.section == L"@learning") return tr::pick(L"Show the guide", L"Показать обучение");
    if (field.section == L"@go") return field.key == L"guide" ? std::wstring(tr::pick(L"Guide", L"Справочник")) : groupName(_wtoi(field.key.c_str()));
    if (field.section == L"@more") // the folded part of a page; `fallback` carries how many rows it holds
        return field.key == L"open" ? std::wstring(tr::pick(L"Fewer settings", L"Свернуть"))
                                    : std::wstring(tr::pick(L"More settings (", L"Ещё настройки (")) + field.fallback + L")";
    if (field.section == L"@paneledit") return tr::pick(L"Edit the panel…", L"Изменить панель…");
    if (field.section == L"@give") {
        if (field.key == L"keys") return tr::pick(L"Give the Win key back to Windows", L"Отдать клавишу Win обратно Windows"); // NotNow keys become Win+Ctrl+Alt
        if (field.key == L"winmode") return tr::pick(L"Give Windows its dark/light mode back", L"Вернуть Windows прежний режим (тёмный/светлый)");
        return tr::pick(L"Give Windows its dark/light mode back", L"Вернуть Windows прежний режим (тёмный/светлый)");
    }
    if (field.section == L"@sys") {
        if (field.key == L"taskbar") return tr::pick(L"Windows taskbar", L"Панель задач Windows");
        if (field.key == L"snap") return tr::pick(L"Windows Snap (window snapping)", L"Прилипание окон Windows (Snap)");
        if (field.key == L"elevatedAutostart")
            return tr::pick(L"Start with administrator rights (manage admin windows)", L"Запускать от администратора (управлять окнами администратора)");
        return tr::pick(L"Start NotNow together with Windows", L"Запускать NotNow вместе с Windows");
    }
    if (field.section == L"@safe")
        return std::wstring(safemode::active() ? tr::pick(L"Exit safe mode (restart)", L"Выйти из безопасного режима (перезапуск)")
                                               : tr::pick(L"Restart in safe mode", L"Перезапустить в безопасном режиме"));
    if (field.section == L"@restore")
        return tr::pick(L"Give everything back and exit (taskbar, Snap, Explorer)", L"Вернуть всё и выйти (панель задач, Snap, Проводник)");
    auto found = names.find(field.section + L"/" + field.key);
    return found != names.end() ? std::wstring(tr::pick(found->second.first, found->second.second)) : std::wstring(tr::get(fieldLabel(field)));
}
inline std::wstring choiceLabel(const std::wstring& value) {
    if (value == L"keep") return tr::pick(L"Leave as is", L"Не менять");
    if (value == L"tile") return tr::pick(L"Tiled", L"В авто-раскладке");
    if (value == L"float") return tr::pick(L"Floating", L"Плавающее");
    if (value == L"custom") return tr::pick(L"Custom", L"Пользовательская");
    if (tr::knownCode(value)) return tr::nativeName(value); // a language is always shown in its own words
    static const std::map<std::wstring, tr::Id> labels = {
        {L"master", tr::MenuLayoutMaster}, {L"grid", tr::MenuLayoutGrid},
        {L"smart", tr::MenuLayoutSmart},
        {L"ribbon", tr::RibbonLayout},
        {L"groups",tr::GroupsLayout},
        {L"manual", tr::SmartManual}, {L"comfortable", tr::SmartComfortable}, {L"compact", tr::SmartCompact},
        {L"spacious", tr::SmartSpacious}, {L"horizontal", tr::SmartHorizontal}, {L"vertical", tr::SmartVertical},
        {L"columns", tr::MenuLayoutColumns}, {L"monocle", tr::MenuLayoutMonocle}, {L"top", tr::SettingsTop},
        {L"bottom", tr::SettingsBottom}, {L"left", tr::SettingsLeft}, {L"right", tr::SettingsRight},
        {L"auto", tr::PrefAuto}
    };
    auto found = labels.find(value);
    if (found != labels.end()) return tr::get(found->second);
    if (value == L"google") return L"Google";
    if (value == L"bing") return L"Bing";
    if (value == L"duckduckgo") return L"DuckDuckGo";
    if (value == L"yandex") return L"Yandex";
    if (value == L"aether") return L"NotNow Shell Dark";
    if (value == L"light") return L"NotNow Shell Light";
    if (value == L"material") return tr::pick(L"Material (wallpaper)", L"Material (по обоям)");
    if (value == L"ctrlalt") return L"Ctrl+Alt";
    if (value == L"clarity") return L"Liquid";
    if (value == L"winctrlalt") return L"Win+Ctrl+Alt";
    if (value == L"win") return tr::pick(L"Win (recommended)", L"Win (рекомендуется)");
    return value;
}
inline std::wstring choiceLabel(const Field& field, const std::wstring& value) {
    if (field.section == L"media" && field.key == L"mode")
        return value == L"off" ? tr::pick(L"Hidden", L"Скрыт") : tr::pick(L"Icon with a player window", L"Значок среди иконок и окно плеера");
    if (field.section == L"appearance" && field.key == L"panelLength")
        return value == L"content" ? tr::pick(L"Just what is on it", L"По содержимому")
               : value == L"percent" ? tr::pick(L"A share of the edge", L"Процент края экрана") : tr::pick(L"The whole edge", L"Весь край экрана");
    if (field.section == L"appearance" && field.key == L"panelAlign")
        return value == L"start" ? tr::pick(L"At the start of the edge", L"В начале края")
               : value == L"end" ? tr::pick(L"At the end of the edge", L"В конце края") : tr::pick(L"In the middle", L"По центру");
    if (field.section == L"clock" && field.key == L"dateFormat") { // clock_format.hpp: today's date in that picture
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t text[64]{};
        return GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, value.c_str(), text, 64, nullptr) ? std::wstring(text) : value;
    }
    if (field.section == L"appearance" && field.key == L"accentFrom") // skin::wallpaperAccent
        return value == L"wallpaper" ? tr::pick(L"From the wallpaper", L"Из обоев") : tr::pick(L"From the theme", L"Из темы");
    if (field.section == L"appearance" && field.key == L"motionSpeed") // motion::useSpeed
        return value == L"calm" ? tr::pick(L"Calm", L"Спокойно") : value == L"snappy" ? tr::pick(L"Snappy", L"Быстро") : tr::pick(L"Normal", L"Обычно");
    if (field.section == L"appearance" && field.key == L"panelSpaces") // panel_spaces.hpp
        return value == L"dots" ? tr::pick(L"Dots", L"Точки") : value == L"pills" ? tr::pick(L"Dots, the current one long", L"Точки, текущий — длинный")
               : value == L"labels" ? tr::pick(L"My labels", L"Свои подписи") : tr::pick(L"Numbers", L"Цифры");
    if (field.section == L"appearance" && field.key == L"panelAutoHide") // panel_autohide.hpp
        return value == L"maximized" ? tr::pick(L"While a window is maximized", L"Когда окно развёрнуто")
               : value == L"always"  ? tr::pick(L"Always (shows at the edge or while Win is held)", L"Всегда (появляется у края или по Win)")
                                     : tr::pick(L"Never", L"Никогда");
    if (field.section == L"windows" && field.key == L"motion")
        return tr::get(value == L"off" ? tr::SmartMotionOff : tr::SmartMotionSystem);
    if (field.section == L"windows" && field.key == L"borderStyle")
        return value == L"native" ? tr::pick(L"Windows 11 border (0 ms)", L"Нативная рамка Windows 11 (без задержек)")
               : value == L"frame" ? tr::pick(L"Overlay frame (thickness / gradient)", L"Оверлей-рамка (толщина и градиент)")
                                   : tr::pick(L"Automatic (native + overlay)", L"Автоматически (нативная и оверлей)");
    if (field.section == L"snip" && field.key == L"recordQuality")
        return value == L"normal" ? tr::pick(L"Normal (smaller files)", L"Обычное (файлы меньше)") : tr::pick(L"High (sharp text)", L"Высокое (чёткий текст)");
    if (field.section == L"snip" && field.key == L"recordFps")
        return value == L"60" ? tr::pick(L"60 (smooth, bigger files)", L"60 (плавно, файлы больше)") : std::wstring(L"30");
    if (field.section == L"windows" && field.key == L"motionStyle") // motion::parseTileStyle
        return value == L"spring" ? tr::pick(L"Springy (a little overshoot)", L"Упруго (лёгкий отскок)")
               : value == L"snap" ? tr::pick(L"Quick and sharp", L"Быстро и резко") : tr::pick(L"Smooth", L"Плавно");
    if (field.section == L"windows" && field.key == L"appearMotion")
        return value == L"none" ? tr::pick(L"Just there", L"Сразу на месте") : tr::pick(L"Grows out of its tile", L"Вырастает на своём месте");
    if (field.section == L"windows" && field.key == L"switchMotion")
        return value == L"slide" ? tr::pick(L"Slides away and fades", L"Уезжает в сторону и тает") : tr::pick(L"Fades", L"Тает");
    if (field.section == L"windows" && field.key == L"corners") // window_effects.hpp
        return value == L"round" ? tr::pick(L"Round", L"Скруглённые") : value == L"small" ? tr::pick(L"Slightly round", L"Слегка скруглённые")
               : value == L"square" ? tr::pick(L"Square", L"Прямые") : tr::pick(L"As Windows draws them", L"Как в Windows");
    if (field.section == L"launcher" && field.key == L"iconShape")
        return value == L"round" ? tr::pick(L"Round", L"Круглые") : value == L"square" ? tr::pick(L"Square", L"Квадратные")
               : value == L"custom" ? tr::pick(L"Custom", L"Настраиваемые") : tr::pick(L"As they are", L"Как есть");
    if (field.section == L"appearance" && field.key == L"density")
        return value == L"compact" ? tr::pick(L"Compact", L"Плотные") : value == L"roomy" ? tr::pick(L"Roomy", L"Просторные") : tr::pick(L"Normal", L"Обычные");
    if (field.section == L"wallpapers" && field.key == L"livePause")
        return value == L"off" ? tr::pick(L"Never pause it", L"Не ставить на паузу")
                               : tr::pick(L"Pause while windows cover the desktop", L"Пауза, пока окна закрывают рабочий стол");
    return field.section == L"windows" && field.key == L"smartInsertion" && value == L"auto"
               ? tr::get(tr::SmartAdaptive) : choiceLabel(value);
}
}
