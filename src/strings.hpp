#pragma once
// EN/RU string table for NotNow Shell's own UI. The language follows Windows (`[ui] language=auto`) unless the
// config forces `en` or `ru`. Names that users search for (launcher actions) are also searchable in the
// other language, see `get(id, russian)`.
#include <string>
#include <unordered_map>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace tr {
enum Id {
    TabAll, TabApps, TabGames, TabAi, TabSystem, KindAction, KindStore, KindLink, KindApp, KindGame, ActFiles, ActSound,
    ActNetwork, ActPower, ActSettings, WinSettings, KindWinSettings, NothingHere, Indexing, TypeToSearch, RunQuoted, // contains %s for the typed text
    Hints, MixerEmpty, MixerSystem, MixerSettings, MixerNoDevice, MixerTitle, MenuLaunch, MenuTilingPause, MenuTilingEnable,
    MenuLayout, MenuLayoutMaster, MenuLayoutGrid, MenuLayoutColumns, MenuLayoutMonocle, MenuFiles, MenuSound, MenuNetwork,
    MenuPower, MenuSettings, MenuRestoreExplorer, MenuQuit, TaskActivate, TaskMinimize, TaskClose, TaskMoveTo, TaskWorkspace, // contains %s for the number
    CtlNetworkTitle, CtlPowerTitle, CtlNetworkCard, CtlPowerCard, CtlActionsCard, PowerAc, PowerBattery, PowerUnknown,
    PowerUnavailable, PowerCharge, // contains %s for the percentage
    PowerLock, PowerSleep, PowerRestart, PowerShutdown, PowerSignOut, AskLock, AskSleep, AskRestart, AskShutdown, AskSignOut,
    PowerDenied, Confirm, Cancel, Refresh, OpenWindowsSettings, NetUnreadable, NetAdapter, NetUp, NetDown, NetNone,
    ConfirmRestart, ConfirmShutdown, ConfirmSignOut, TipSound, // contains %s for the level, e.g. 42%
    TipSoundMuted, TipSoundOff, TipHiddenIcons, SettingsTitle, SettingsDialogTitle, SettingsCheckValues, SettingsValueRanges,
    SettingsHotkeysError, SettingsWriteError, SettingsBackupError, SettingsStageError, SettingsCommitError, SettingsAppearance,
    SettingsTheme, SettingsKeepTheme, SettingsPanelPosition, SettingsTop, SettingsBottom, SettingsLeft, SettingsRight,
    SettingsPanelHeight, SettingsWindows, SettingsGap, SettingsMasterRatio, SettingsWorkspaces, SettingsKeysApps,
    SettingsOpenLauncher, SettingsToggleTiling, SettingsFloating, SettingsNextLayout, SettingsFileManager, SettingsBehavior,
    SettingsWheel, SettingsMiddle, SettingsHistory, SettingsModules, SettingsWindowsModule, SettingsPanelModule,
    SettingsLauncherModule, SettingsTrayModule, SettingsNote, SettingsModuleWarning, SettingsApply, PrefWindows, PrefKeys,
    PrefPanelModules, PrefTray, PrefLauncher, PrefLanguage, PrefBackground, PrefForeground, PrefAccent, PrefMuted, PrefFont,
    PrefPanelOpacity, PrefPopupOpacity, PrefLauncherOpacity, PrefTiling, PrefGameFloat, PrefAutoMinimizeGames, PrefModifier,
    PrefNext, PrefPrevious, PrefGrow, PrefShrink, PrefEmergency, PrefMargin, PrefRadius, PrefCollapse, PrefTakeover, PrefPinned,
    PrefKeyboard, PrefBattery, PrefAi, PrefGames, PrefStoreApps, PrefWidth, PrefMaxResults, PrefRefreshSeconds, PrefFileSearch,
    PrefFileDrives, PrefFileExclude, PrefWebSearch, PrefCalculator, PrefFileMft, PrefFileContent, PrefQuickSettings,
    PrefQuickHotkey, PrefCenterHotkey, PrefOverviewHotkey, PrefAuto, PrefEnglish, PrefRussian, PrefEnabled, PrefDisabled,
    PrefEmpty, PrefEditing, PrefCapture, PrefInvalid, PrefSaving, PrefSaveFailed, PrefHints, PrefRootHint, PrefOrderHint,
    PrefLauncherRequired, FilesBack, FilesForward, FilesOpen, MenuLayoutSmart, SmartMinWidth, SmartMinHeight, SmartUndo,
    SmartReturn, SmartFocus, SmartSwap, SmartNoSpace, SmartRefused, SmartMoveRejected, SmartRetry, SmartCannotFit, SmartDropHint,
    SmartFill, SmartPreset, SmartManual, SmartComfortable, SmartCompact, SmartSpacious, SmartInsertion, SmartHorizontal,
    SmartVertical, SmartInclude, SmartExclude, SmartReset, SmartResetHint, SmartFocusLeft, SmartFocusRight, SmartFocusUp,
    SmartFocusDown, SmartSwapLeft, SmartSwapRight, SmartSwapUp, SmartSwapDown, SmartOptionalCapture, SmartKeysUnavailable,
    SmartPageHints, SmartAdaptive, SmartActiveBorder, SmartBorderWidth, SmartMotion, SmartMotionSystem, SmartMotionOff,
    SmartUndoConflict, SmartAcknowledge, PrefAccessChange, LayoutMemory, LayoutSave, LayoutRestore, LayoutMemoryHint,
    LayoutSaved, LayoutRestored, LayoutWriteFailed, LayoutMatchFailed, LayoutFitFailed, LayoutUnavailable, RibbonLayout,
    RibbonWidth, RibbonPrevious, RibbonNext, RibbonUndo, RibbonHint, RibbonUnavailable, GroupsLayout, GroupUnavailable,
    GroupRejected, GroupPreviousTab, GroupNextTab, GroupAllTabs, GroupDetach, GroupUngroup, GroupTabHint, GroupJoinWith,
    GroupsHint, GroupUntitled, GroupPickSource, GroupPickTarget, DrawerHint, SearchPlaceholder, NoMatchTitle, NoMatchRun,
    TaskClickMinimize, TaskPreview, TaskGroup, TaskAllSpaces, TaskWinNumbers, DragPreview, TileHere, QuickDevices,
    Count
};
inline const wchar_t* get(Id id, bool russian) {
    static const wchar_t* en[Count] = {L"All",
                                       L"Apps",
                                       L"Games",
                                       L"AI",
                                       L"System",
                                       L"NotNow Shell action",
                                       L"Store app",
                                       L"Link",
                                       L"Application",
                                       L"Game",
                                       L"Files",
                                       L"Sound",
                                       L"Network",
                                       L"Power",
                                       L"NotNow Shell Settings",
                                       L"Windows Settings",
                                       L"Windows setting",
                                       L"Nothing here",
                                       L"Indexing Start menu…",
                                       L"Type to search",
                                       L"Run “%s”  —  Enter",
                                       L"↑ ↓ select   Enter open   Tab category   F5 refresh   Esc close",
                                       L"No app is playing sound",
                                       L"System sounds",
                                       L"Sound settings",
                                       L"Output device unavailable",
                                       L"NotNow Shell — sound",
                                       L"Launch application",
                                       L"Pause tiling",
                                       L"Enable tiling",
                                       L"Layout",
                                       L"Master / stack",
                                       L"Grid",
                                       L"Columns",
                                       L"Monocle",
                                       L"File manager",
                                       L"Sound",
                                       L"Network",
                                       L"Power settings",
                                       L"NotNow Shell settings",
                                       L"Restore Windows Explorer & Exit",
                                       L"Exit NotNow",
                                       L"Activate",
                                       L"Minimize",
                                       L"Close",
                                       L"Move to workspace",
                                       L"Workspace %s",
                                       L"NotNow Shell — network",
                                       L"NotNow Shell — power",
                                       L"Network",
                                       L"Power",
                                       L"Actions",
                                       L"Running on mains power",
                                       L"Running on battery",
                                       L"Power source unknown",
                                       L"Power information unavailable.",
                                       L"Battery charge: %s %",
                                       L"Lock",
                                       L"Sleep",
                                       L"Restart",
                                       L"Shut down",
                                       L"Sign out",
                                       L"Lock this computer?",
                                       L"Put the computer to sleep?",
                                       L"Restart the computer? Save your open documents.",
                                       L"Shut down the computer? Save your open documents.",
                                       L"Sign out? Save your open documents.",
                                       L"Windows did not allow the action. Applications are not closed by force.",
                                       L"Confirm",
                                       L"Cancel",
                                       L"Refresh",
                                       L"Windows settings",
                                       L"Could not read the network interfaces.",
                                       L"Network adapter",
                                       L"Connected",
                                       L"No connection",
                                       L"No network interfaces found.",
                                       L"Restart now?",
                                       L"Shut down now?",
                                       L"Sign out now?",
                                       L"Sound: %s",
                                       L"Sound muted",
                                       L"Sound device unavailable",
                                       L"Hidden icons",
                                       L"NotNow Shell — settings",
                                       L"Settings",
                                       L"Check the values",
                                       L"Height: 28–90; gaps: 0–100; master: 20–80%; workspaces: 1–9.",
                                       L"Check shortcuts, for example Mod+Space or Ctrl+Alt+F2. Mod follows the modifier "
                                       L"selected in the configuration. Shortcuts must not conflict with one another, "
                                       L"the emergency shortcut, settings, window switching or workspaces.",
                                       L"Could not write the configuration. The original INI is unchanged.",
                                       L"Could not back up the INI. Settings are unchanged.",
                                       L"Could not prepare a temporary INI. Settings are unchanged.",
                                       L"Could not replace the INI. Original settings are unchanged; check file access.",
                                       L"Appearance",
                                       L"Colour theme",
                                       L"Keep current theme",
                                       L"Panel position",
                                       L"Top",
                                       L"Bottom",
                                       L"Left",
                                       L"Right",
                                       L"Panel height",
                                       L"WINDOWS",
                                       L"Window gaps",
                                       L"Master window, %",
                                       L"Workspaces",
                                       L"SHORTCUTS AND APPS",
                                       L"Open search",
                                       L"Toggle tiling",
                                       L"Floating window",
                                       L"Next layout",
                                       L"File manager",
                                       L"BEHAVIOUR",
                                       L"Wheel switches workspaces",
                                       L"Middle click closes a task (off: opens a new window)",
                                       L"Launch history",
                                       L"LOADABLE MODULES",
                                       L"Windows",
                                       L"Panel",
                                       L"Search",
                                       L"Tray icons",
                                       L"NOTE",
                                       (L"Disabling the Settings module also removes this window. Re-enable it in the INI. "
                                        L"Explorer is unchanged."),
                                       L"Apply",
                                       L"Windows and tiling",
                                       L"Shortcuts",
                                       L"Panel and modules",
                                       L"Tray icons & notifications",
                                       L"Search",
                                       L"Language",
                                       L"Background (hex)",
                                       L"Foreground (hex)",
                                       L"Accent (hex)",
                                       L"Muted text (hex)",
                                       L"Font",
                                       L"Panel opacity, %",
                                       L"Popup opacity, %",
                                       L"Search window opacity, %",
                                       L"Automatic tiling",
                                       L"Float games",
                                       L"Minimize borderless games on focus loss",
                                       L"Main modifier",
                                       L"Next window",
                                       L"Previous window",
                                       L"Grow master",
                                       L"Shrink master",
                                       L"Emergency exit",
                                       L"Panel margin",
                                       L"Panel radius",
                                       L"Collapse icons",
                                       L"Take over Explorer notification area",
                                       L"Pinned icons (comma-separated)",
                                       L"Keyboard layout",
                                       L"Battery",
                                       L"AI programs (semicolon-separated)",
                                       L"Games (semicolon-separated)",
                                       L"Include Store apps",
                                       L"Window width",
                                       L"Visible results",
                                       L"Refresh interval, seconds",
                                       L"Search files and folders",
                                       L"Indexed drives, e.g. C:;D: (empty = all)",
                                       L"Folders left out of the file index (names, semicolon-separated)",
                                       L"Web search address (%s = the query)",
                                       L"Calculator and unit converter",
                                       L"Read the NTFS file table for a fast file index (asks for administrator rights)",
                                       L"Folders for content search (semicolon-separated; empty = your user folder)",
                                       L"Quick settings",
                                       L"Quick settings",
                                       L"Notifications and calendar",
                                       L"Window overview",
                                       L"Follow Windows",
                                       L"English",
                                       L"Russian",
                                       L"Enabled",
                                       L"Disabled",
                                       L"Not set",
                                       L"Type a value · Enter finishes editing",
                                       L"Press a shortcut · Esc cancels",
                                       L"Invalid value — not saved. Check range, hex or shortcut conflicts.",
                                       L"Saving…",
                                       L"Could not save. Changes were rolled back; check file access.",
                                       L"Changes save automatically · Esc returns to apps",
                                       L"↑ ↓ select · Enter open · Tab section · Ctrl+1…7",
                                       L"Enter toggles a module · ← → changes its order · right-side arrows move it",
                                       L"The panel and search must stay enabled: they hold the settings and every control.",
                                       L"Back",
                                       L"Forward",
                                       L"Open",
                                       L"Smart tiling",
                                       L"Comfortable width, px",
                                       L"Comfortable height, px",
                                       L"Undo layout change",
                                       L"Return to tiling",
                                       L"Focus window",
                                       L"Swap window",
                                       L"There is not enough room for this window. It remains floating. Close another window or adjust the comfortable minimum in Settings.",
                                       L"This application did not accept its tiled size. The window remains floating and usable.",
                                       L"This arrangement cannot fit the windows. Your previous layout has been kept.",
                                       L"Retry tiling",
                                       L"Not enough room",
                                       L"Edge: insert  ·  Center: swap",
                                       L"Move to this display",
                                       L"Tiling preset",
                                       L"Custom settings",
                                       L"Comfortable",
                                       L"Compact",
                                       L"Spacious",
                                       L"New window split",
                                       L"Side by side",
                                       L"Top and bottom",
                                       L"Only these apps (.exe; .exe)",
                                       L"Excluded apps (.exe; .exe)",
                                       L"Reset section",
                                       L"Only this section will return to its defaults.",
                                       L"Focus left",
                                       L"Focus right",
                                       L"Focus above",
                                       L"Focus below",
                                       L"Swap left",
                                       L"Swap right",
                                       L"Swap above",
                                       L"Swap below",
                                       L"Press a shortcut · Delete disables · Esc cancels",
                                       L"Some optional shortcuts are unavailable or unsafe. Choose another combination in Settings. Normal typing keys are never registered on their own.",
                                       L"Arrows: edit · Enter: open · Ctrl+R: reset section · Esc: back",
                                       L"Adapt to window shape",
                                       L"Active window border",
                                       L"Border width, px",
                                       L"Motion",
                                       L"Follow system",
                                       L"Off",
                                       L"This undo also affects another workspace. Undo its newer changes first. If its history has expired, this transfer can no longer be undone.",
                                       L"Got it",
                                       L"Change",
                                       L"Smart layout templates (experimental)",
                                       L"Save this workspace layout",
                                       L"Restore this workspace layout",
                                       L"Panel menu / search · apps only, no documents",
                                       L"Workspace layout saved. The template contains app identities and splits, not document names.",
                                       L"Workspace layout restored. Undo is available from the panel menu.",
                                       L"Could not save the layout file. The live layout is unchanged; the previous template remains in the file or its .bak backup.",
                                       L"The layout cannot be matched safely. Open the saved apps, avoid duplicate windows of the same app/class, and connect the saved monitors. No windows were moved.",
                                       L"The saved layout does not fit current window limits or monitors. The live layout was not changed.",
                                       L"No valid layout is saved for this workspace. Save a new template first.",
                                       L"Ribbon (experimental)",
                                       L"Ribbon column width, %",
                                       L"Previous ribbon window",
                                       L"Next ribbon window",
                                       L"Undo ribbon change",
                                       L"Off-view windows are minimized, not moved off-screen. Select one on the panel to bring it back.",
                                       L"This window could not be minimized or restored safely. It remains available outside the ribbon. Use its task menu to try again.",
                                       L"Window groups (experimental)",
                                       L"This window could not be minimized or restored safely. It remains available outside its group.",
                                       L"These windows cannot be grouped here. Check their workspace, monitor and minimum sizes. The layout was not changed.",
                                       L"Previous tab",
                                       L"Next tab",
                                       L"All tabs",
                                       L"Detach tab",
                                       L"Ungroup windows",
                                       L"Arrow keys select tabs. Right-click for detach and Undo. Manually minimized windows can be restored from the task panel.",
                                       L"Group windows…",
                                       L"Group windows on one screen as tabs. Inactive tabs are minimized and remain on the task panel. Grouping is always explicit.",
                                       L"Untitled window",
                                       L"Choose a window to group",
                                       L"Choose its destination",
                                       L"Middle click pins to the panel",
                                       L"Search apps, files and commands",
                                       L"Nothing found",
                                       L"Enter runs the text as a command",
                                       L"Click on the active task minimizes it",
                                       L"Window previews on hover",
                                       L"One button per program",
                                       L"Panel shows the windows of every workspace",
                                       L"Shortcuts with digits 1…9 press the panel buttons (off: workspaces)",
                                       L"Show where a dragged window will land",
                                       L"Tile here",
                                       L"Show the charge of keyboard, mouse and gamepad"};
    static const wchar_t* ru[Count] = {L"Все",
                                       L"Программы",
                                       L"Игры",
                                       L"ИИ",
                                       L"Система",
                                       L"Действие NotNow Shell",
                                       L"Приложение Store",
                                       L"Ссылка",
                                       L"Приложение",
                                       L"Игра",
                                       L"Файлы",
                                       L"Звук",
                                       L"Сеть Wi-Fi",
                                       L"Питание",
                                       L"Настройки NotNow Shell",
                                       L"Параметры Windows",
                                       L"Настройки Windows",
                                       L"Здесь пусто",
                                       L"Индексирую меню «Пуск»…",
                                       L"Начните вводить",
                                       L"Запустить «%s»  —  Enter",
                                       L"↑ ↓ выбор   Enter открыть   Tab категория   F5 обновить   Esc закрыть",
                                       L"Сейчас ничего не играет",
                                       L"Системные звуки",
                                       L"Параметры звука",
                                       L"Устройство вывода недоступно",
                                       L"NotNow Shell — звук",
                                       L"Запустить приложение",
                                       L"Приостановить авто-раскладку",
                                       L"Включить авто-раскладку",
                                       L"Раскладка",
                                       L"Главное окно и стопка",
                                       L"Сетка",
                                       L"Колонки",
                                       L"Одно окно",
                                       L"Файловый менеджер",
                                       L"Звук",
                                       L"Сеть",
                                       L"Питание",
                                       L"Настройки NotNow Shell",
                                       L"Вернуть стандартный Explorer и выйти",
                                       L"Выйти из NotNow",
                                       L"Открыть",
                                       L"Свернуть",
                                       L"Закрыть",
                                       L"Переместить на рабочий стол",
                                       L"Рабочий стол %s",
                                       L"NotNow Shell — сеть",
                                       L"NotNow Shell — питание",
                                       L"Сеть",
                                       L"Питание",
                                       L"Действия",
                                       L"Питание от сети",
                                       L"Питание от батареи",
                                       L"Источник питания неизвестен",
                                       L"Сведения о питании недоступны.",
                                       L"Заряд батареи: %s %",
                                       L"Блокировка",
                                       L"Сон",
                                       L"Перезагрузка",
                                       L"Выключение",
                                       L"Выйти из системы",
                                       L"Заблокировать рабочую станцию?",
                                       L"Перевести компьютер в сон?",
                                       L"Перезагрузить компьютер? Сохраните открытые документы.",
                                       L"Выключить компьютер? Сохраните открытые документы.",
                                       L"Выйти из системы? Сохраните открытые документы.",
                                       L"Windows не разрешила выполнить операцию. Приложения не завершаются принудительно.",
                                       L"Подтвердить",
                                       L"Отмена",
                                       L"Обновить",
                                       L"Настройки Windows",
                                       L"Не удалось прочитать сетевые интерфейсы.",
                                       L"Сетевой адаптер",
                                       L"Подключён",
                                       L"Нет соединения",
                                       L"Сетевые интерфейсы не найдены.",
                                       L"Перезагрузить сейчас?",
                                       L"Выключить сейчас?",
                                       L"Выйти из системы сейчас?",
                                       L"Звук: %s",
                                       L"Звук выключен",
                                       L"Устройство звука недоступно",
                                       L"Скрытые значки",
                                       L"NotNow Shell — настройки",
                                       L"Настройки",
                                       L"Проверьте значения",
                                       L"Высота: 28–90; отступы: 0–100; master: 20–80%; рабочие столы: 1–9.",
                                       L"Проверьте сочетания: например Mod+Space или Ctrl+Alt+F2. Mod соответствует "
                                       L"модификатору из конфигурации. Сочетания не должны совпадать друг с другом, "
                                       L"аварийной клавишей, настройками, переключением окон или рабочих столов.",
                                       L"Не удалось записать конфигурацию. Исходный INI не изменён.",
                                       L"Не удалось сохранить резервную копию INI. Настройки не изменены.",
                                       L"Не удалось подготовить временный INI. Настройки не изменены.",
                                       L"Не удалось заменить INI. Исходные настройки не изменены; проверьте доступ к файлу.",
                                       L"Внешний вид",
                                       L"Цветовая тема",
                                       L"Сохранить текущую",
                                       L"Положение панели",
                                       L"Сверху",
                                       L"Снизу",
                                       L"Слева",
                                       L"Справа",
                                       L"Высота панели",
                                       L"ОКНА",
                                       L"Отступы между окнами",
                                       L"Доля главного окна, %",
                                       L"Рабочих столов",
                                       L"КЛАВИШИ И ПРИЛОЖЕНИЯ",
                                       L"Открыть поиск",
                                       L"Вкл. / выкл. авто-раскладку",
                                       L"Плавающее окно",
                                       L"Следующая раскладка",
                                       L"Файловый менеджер",
                                       L"ПОВЕДЕНИЕ",
                                       L"Колесо переключает рабочие столы",
                                       L"Средняя кнопка закрывает задачу",
                                       L"История запуска",
                                       L"ЗАГРУЖАЕМЫЕ МОДУЛИ",
                                       L"Окна",
                                       L"Панель",
                                       L"Поиск и запуск",
                                       L"Значки",
                                       L"ЗАМЕТКА",
                                       (L"Отключение модуля «Настройки» уберёт и это окно. Повторно включить его можно через INI. "
                                        L"Explorer не меняется."),
                                       L"Применить",
                                       L"Окна и авто-раскладка",
                                       L"Клавиши",
                                       L"Панель и модули",
                                       L"Значки и уведомления",
                                       L"Поиск и запуск",
                                       L"Язык",
                                       L"Фон (hex)",
                                       L"Текст (hex)",
                                       L"Акцент (hex)",
                                       L"Приглушённый текст (hex)",
                                       L"Шрифт",
                                       L"Прозрачность панели, %",
                                       L"Прозрачность окон, %",
                                       L"Прозрачность окна поиска, %",
                                       L"Автоматическая раскладка окон",
                                       L"Игры — плавающие окна",
                                       L"Сворачивать игры без рамки при потере фокуса",
                                       L"Главный модификатор",
                                       L"Следующее окно",
                                       L"Предыдущее окно",
                                       L"Увеличить главное окно",
                                       L"Уменьшить главное окно",
                                       L"Аварийный выход",
                                       L"Отступ панели",
                                       L"Радиус панели",
                                       L"Сворачивать значки",
                                       L"Перехватывать область значков Explorer",
                                       L"Закреплённые значки (через запятую)",
                                       L"Раскладка клавиатуры",
                                       L"Батарея",
                                       L"ИИ-программы (через точку с запятой)",
                                       L"Игры (через точку с запятой)",
                                       L"Включать приложения Store",
                                       L"Ширина окна",
                                       L"Видимых результатов",
                                       L"Обновление списка, секунды",
                                       L"Поиск файлов и папок",
                                       L"Диски для индекса, например C:;D: (пусто = все)",
                                       L"Папки вне индекса файлов (имена через точку с запятой)",
                                       L"Адрес веб-поиска (%s = запрос)",
                                       L"Калькулятор и конвертер единиц",
                                       L"Быстрый индекс файлов через таблицу NTFS (запросит права администратора)",
                                       L"Папки для поиска по содержимому (через точку с запятой; пусто = ваша папка пользователя)",
                                       L"Быстрые настройки",
                                       L"Быстрые настройки",
                                       L"Уведомления и календарь",
                                       L"Обзор окон",
                                       L"Как в Windows",
                                       L"Английский",
                                       L"Русский",
                                       L"Включено",
                                       L"Выключено",
                                       L"Не задано",
                                       L"Введите значение · Enter завершает ввод",
                                       L"Нажмите сочетание · Esc отменяет",
                                       L"Значение не сохранено: проверьте диапазон, hex или конфликт клавиш.",
                                       L"Сохранение…",
                                       L"Не удалось сохранить. Изменения отменены; проверьте доступ к файлу.",
                                       L"Изменения сохраняются сразу · Esc возвращает к программам",
                                       L"↑ ↓ выбор · Enter открыть · Tab раздел · Ctrl+1…7",
                                       L"Enter включает модуль · ← → меняют порядок · стрелки справа перемещают",
                                       L"Панель и поиск должны оставаться включёнными: в них находятся настройки и все элементы управления.",
                                       L"Назад",
                                       L"Вперёд",
                                       L"Открыть",
                                       L"Умная раскладка",
                                       L"Комфортная ширина, px",
                                       L"Комфортная высота, px",
                                       L"Отменить изменение раскладки",
                                       L"Вернуть в раскладку",
                                       L"Перейти к окну",
                                       L"Переставить окно",
                                       L"Для этого окна не хватает места. Оно осталось плавающим. Закройте другое окно или измените комфортный минимум в настройках.",
                                       L"Приложение не приняло размер плитки. Окно осталось плавающим и доступным для работы.",
                                       L"Окна не помещаются в выбранный вариант. Предыдущая раскладка сохранена.",
                                       L"Повторить",
                                       L"Не хватает места",
                                       L"Край — вставить  ·  Центр — поменять",
                                       L"Перенести на этот монитор",
                                       L"Профиль раскладки",
                                       L"Свои настройки",
                                       L"Комфортный",
                                       L"Компактный",
                                       L"Просторный",
                                       L"Разделение для нового окна",
                                       L"Рядом",
                                       L"Друг над другом",
                                       L"Только эти приложения (.exe; .exe)",
                                       L"Исключённые приложения (.exe; .exe)",
                                       L"Сброс раздела",
                                       L"Только этот раздел вернётся к значениям по умолчанию.",
                                       L"Фокус влево",
                                       L"Фокус вправо",
                                       L"Фокус вверх",
                                       L"Фокус вниз",
                                       L"Переставить влево",
                                       L"Переставить вправо",
                                       L"Переставить вверх",
                                       L"Переставить вниз",
                                       L"Нажмите сочетание · Delete отключает · Esc отменяет",
                                       L"Некоторые дополнительные сочетания заняты или небезопасны. Выберите другие в настройках. Обычные клавиши ввода без модификаторов не перехватываются.",
                                       L"Стрелки — изменить · Enter — открыть · Ctrl+R — сброс · Esc — назад",
                                       L"По форме окна",
                                       L"Рамка активного окна",
                                       L"Толщина рамки, px",
                                       L"Анимации",
                                       L"Как в системе",
                                       L"Выключены",
                                       L"Отмена затрагивает другой рабочий стол. Сначала отмените более поздние изменения в нём. Если его история уже очищена, этот перенос отменить нельзя.",
                                       L"Понятно",
                                       L"Изменить",
                                       L"Шаблоны умной раскладки (эксперимент)",
                                       L"Сохранить раскладку рабочего стола",
                                       L"Восстановить раскладку рабочего стола",
                                       L"Меню панели / поиск · приложения, без документов",
                                       L"Раскладка рабочего стола сохранена. В шаблоне — приложения и разделения, без названий документов.",
                                       L"Раскладка рабочего стола восстановлена. Отмена доступна в меню панели.",
                                       L"Не удалось сохранить файл раскладки. Текущая раскладка не изменена; прежний шаблон остался в файле или резервной копии .bak.",
                                       L"Нельзя безопасно сопоставить раскладку. Откройте сохранённые приложения, исключите одинаковые окна одного приложения/класса и подключите сохранённые мониторы. Окна не перемещены.",
                                       L"Сохранённая раскладка не помещается с текущими ограничениями окон или мониторов. Текущая раскладка не изменена.",
                                       L"Для этого рабочего стола нет корректного шаблона. Сначала сохраните раскладку.",
                                       L"Лента (эксперимент)",
                                       L"Ширина столбца ленты, %",
                                       L"Предыдущее окно ленты",
                                       L"Следующее окно ленты",
                                       L"Отменить изменение ленты",
                                       L"Окна вне вида свёрнуты, а не вынесены за экран. Выберите окно на панели, чтобы вернуть его.",
                                       L"Не удалось безопасно свернуть или восстановить это окно. Оно остаётся доступным вне ленты. Повторная попытка — через меню задачи.",
                                       L"Группы окон (эксперимент)",
                                       L"Не удалось безопасно свернуть или восстановить это окно. Оно остаётся доступным вне группы.",
                                       L"Эти окна нельзя объединить здесь. Проверьте рабочий стол, монитор и минимальные размеры. Раскладка не изменена.",
                                       L"Предыдущая вкладка",
                                       L"Следующая вкладка",
                                       L"Все вкладки",
                                       L"Отделить вкладку",
                                       L"Разгруппировать окна",
                                       L"Стрелки выбирают вкладки. Правая кнопка — отделение и отмена. Свёрнутые вручную окна открываются через панель задач.",
                                       L"Объединить окна…",
                                       L"Объединяйте окна одного экрана во вкладки. Неактивные вкладки свёрнуты и остаются на панели задач. Группы создаются только явно.",
                                       L"Окно без заголовка",
                                       L"Выберите окно для объединения",
                                       L"Выберите, с каким окном объединить",
                                       L"Средняя кнопка — на панель",
                                       L"Найти программу, файл или команду",
                                       L"Ничего не найдено",
                                       L"Enter — запустить текст как команду",
                                       L"Клик по активному окну сворачивает его",
                                       L"Предпросмотр окон при наведении",
                                       L"Одна кнопка на программу",
                                       L"Панель показывает окна всех рабочих столов",
                                       L"Сочетания с цифрами 1…9 нажимают кнопки панели (выкл.: рабочие столы)",
                                       L"Показывать, куда встанет перетаскиваемое окно",
                                       L"В раскладку",
                                       L"Показывать заряд клавиатуры, мыши и геймпада"};
    return id >= 0 && id < Count ? (russian ? ru : en)[id] : L"";
}
// ---- More languages: `lang/<code>.txt` next to the exe (UTF-8, one `English<TAB>translation` per line, `\n` `\t` `\\`
// escaped, `#` comments). The key is the English text exactly as written in the code, so every `tr::pick(en, ru)` and
// table entry works unchanged. English and Russian stay in the code; any other language is looked up in its file and
// falls back to English when a line or the file is missing. See `tools/i18n/` and `tests/i18n_tests.py`.
struct Catalog {
    std::wstring requested = L"auto"; // `[ui] language` as given
    std::wstring code;                // resolved: en, ru, uk, de, ...
    bool resolved = false;
    std::unordered_map<std::wstring, std::wstring> lines; // only for languages other than en/ru
};
inline Catalog& catalog() {
    static Catalog value;
    return value;
}
// Languages shipped with the product, in the order of the settings choice (codes match `lang/<code>.txt`).
inline const wchar_t* const* languageCodes(int& count) {
    static const wchar_t* codes[] = {L"en", L"ru", L"uk", L"de", L"fr", L"es", L"pt-BR", L"it", L"pl", L"tr", L"nl",
                                     L"sv", L"cs", L"hu", L"ro", L"id", L"vi", L"zh-CN", L"zh-TW", L"ja", L"ko"};
    count = (int)(sizeof(codes) / sizeof(codes[0]));
    return codes;
}
inline bool knownCode(const std::wstring& code) {
    int count = 0;
    auto codes = languageCodes(count);
    for (int i = 0; i < count; ++i)
        if (code == codes[i]) return true;
    return false;
}
inline const wchar_t* nativeName(const std::wstring& code) {
    struct Name { const wchar_t* code; const wchar_t* name; };
    static const Name names[] = {{L"en", L"English"}, {L"ru", L"Русский"}, {L"uk", L"Українська"}, {L"de", L"Deutsch"},
        {L"fr", L"Français"}, {L"es", L"Español"}, {L"pt-BR", L"Português (Brasil)"}, {L"it", L"Italiano"},
        {L"pl", L"Polski"}, {L"tr", L"Türkçe"}, {L"nl", L"Nederlands"}, {L"sv", L"Svenska"}, {L"cs", L"Čeština"},
        {L"hu", L"Magyar"}, {L"ro", L"Română"}, {L"id", L"Bahasa Indonesia"}, {L"vi", L"Tiếng Việt"},
        {L"zh-CN", L"简体中文"}, {L"zh-TW", L"繁體中文"}, {L"ja", L"日本語"}, {L"ko", L"한국어"}};
    for (auto& n : names)
        if (code == n.code) return n.name;
    return code.c_str();
}
// Windows display language -> one of our codes (English when we have none).
inline std::wstring windowsCode() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (!GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH)) return L"en";
    std::wstring full = name;
    auto dash = full.find(L'-');
    std::wstring primary = full.substr(0, dash);
    if (primary == L"nb" || primary == L"nn") return L"en";
    if (primary == L"pt") return L"pt-BR";
    if (primary == L"zh") {
        bool traditional = full.find(L"TW") != std::wstring::npos || full.find(L"HK") != std::wstring::npos ||
                           full.find(L"MO") != std::wstring::npos || full.find(L"Hant") != std::wstring::npos;
        return traditional ? L"zh-TW" : L"zh-CN";
    }
    return knownCode(primary) ? primary : L"en";
}
inline std::wstring exeFolder() {
    wchar_t path[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    std::wstring p(path, n);
    auto slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}
inline std::wstring unescapeLine(const std::string& utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), &w[0], n);
    std::wstring out;
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == L'\\' && i + 1 < w.size()) {
            wchar_t c = w[++i];
            out += c == L'n' ? L'\n' : c == L't' ? L'\t' : c == L'r' ? L'\r' : c;
        } else out += w[i];
    }
    return out;
}
inline void loadLines(Catalog& c) {
    c.lines.clear();
    if (c.code == L"en" || c.code == L"ru") return;
    HANDLE file = CreateFileW((exeFolder() + L"\\lang\\" + c.code + L".txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        file = CreateFileW((exeFolder() + L"\\..\\lang\\" + c.code + L".txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (file == INVALID_HANDLE_VALUE) return;
    std::string data;
    char buffer[65536];
    DWORD got = 0;
    while (ReadFile(file, buffer, sizeof(buffer), &got, nullptr) && got) data.append(buffer, got);
    CloseHandle(file);
    size_t at = data.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    while (at < data.size()) {
        size_t end = data.find('\n', at);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t tab = line.find('\t'); // the key never holds a raw tab (it is escaped)
        if (tab == std::string::npos || tab + 1 >= line.size()) continue;
        c.lines[unescapeLine(line.substr(0, tab))] = unescapeLine(line.substr(tab + 1));
    }
}
inline Catalog& current() {
    Catalog& c = catalog();
    if (!c.resolved) {
        c.code = knownCode(c.requested) ? c.requested : windowsCode();
        loadLines(c);
        c.resolved = true;
    }
    return c;
}
inline int& forced() { // 0 = as configured, 1 = English, 2 = Russian (used briefly to read the other language's text)
    static int value = 0;
    return value;
}
inline bool russian() {
    return forced() == 2 || (forced() == 0 && current().code == L"ru");
}
inline bool english() {
    return forced() == 1 || (forced() == 0 && current().code == L"en");
}
// The code of the language in use: "en", "ru", "de", ...
inline const std::wstring& code() {
    return current().code;
}
// The Windows locale name of the language in use (month and day names, calendar rules).
inline std::wstring localeName() {
    const std::wstring& c = current().code;
    if (forced() == 1) return L"en-US";
    if (forced() == 2) return L"ru-RU";
    static const struct { const wchar_t* code; const wchar_t* locale; } map[] = {{L"en", L"en-US"}, {L"ru", L"ru-RU"},
        {L"uk", L"uk-UA"}, {L"de", L"de-DE"}, {L"fr", L"fr-FR"}, {L"es", L"es-ES"}, {L"pt-BR", L"pt-BR"}, {L"it", L"it-IT"},
        {L"pl", L"pl-PL"}, {L"tr", L"tr-TR"}, {L"nl", L"nl-NL"}, {L"sv", L"sv-SE"}, {L"cs", L"cs-CZ"}, {L"hu", L"hu-HU"},
        {L"ro", L"ro-RO"}, {L"id", L"id-ID"}, {L"vi", L"vi-VN"}, {L"zh-CN", L"zh-CN"}, {L"zh-TW", L"zh-TW"},
        {L"ja", L"ja-JP"}, {L"ko", L"ko-KR"}};
    for (auto& m : map)
        if (c == m.code) return m.locale;
    return L"en-US";
}
// Applies `[ui] language`: "auto" (the Windows language) or one of languageCodes().
inline void setLanguage(const std::wstring& value) {
    Catalog& c = catalog();
    c.requested = value.empty() ? L"auto" : value;
    c.resolved = false;
}
// English text -> text in the current language (the text itself when there is no translation).
inline const wchar_t* translate(const wchar_t* english) {
    if (forced() != 0) return english;
    Catalog& c = current();
    if (c.lines.empty()) return english;
    auto it = c.lines.find(english);
    return it == c.lines.end() ? english : it->second.c_str();
}
inline const wchar_t* get(Id id) {
    return russian() ? get(id, true) : translate(get(id, false));
}
// Text used in one place only: both languages stay side by side at the call site and follow `[ui] language` like the
// table above (the table is positional, so growing it for single strings risks shifting every later translation).
// Every other language is found by the English text.
inline const wchar_t* pick(const wchar_t* english, const wchar_t* russianText) {
    return russian() ? russianText : translate(english);
}
// Replaces the first %s of a template with `text`.
inline std::wstring format(const wchar_t* pattern, const std::wstring& text) {
    std::wstring out = pattern;
    auto at = out.find(L"%s");
    if (at != std::wstring::npos) out.replace(at, 2, text);
    return out;
}
} // namespace tr
