#pragma once
// EN/RU string table for AetherUI's own UI. The language follows Windows (`[ui] language=auto`) unless the
// config forces `en` or `ru`. Names that users search for (launcher actions) are also searchable in the
// other language, see `get(id, russian)`.
#include <string>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace tr {
enum Id {
    TabAll,
    TabApps,
    TabGames,
    TabAi,
    TabSystem,
    KindAction,
    KindStore,
    KindLink,
    KindApp,
    KindGame,
    ActFiles,
    ActSound,
    ActNetwork,
    ActPower,
    ActSettings,
    WinSettings,
    KindWinSettings,
    NothingHere,
    Indexing,
    TypeToSearch,
    RunQuoted, // contains %s for the typed text
    Hints,
    MixerEmpty,
    MixerSystem,
    MixerSettings,
    MixerNoDevice,
    MixerTitle,
    MenuLaunch,
    MenuTilingPause,
    MenuTilingEnable,
    MenuLayout,
    MenuLayoutMaster,
    MenuLayoutGrid,
    MenuLayoutColumns,
    MenuLayoutMonocle,
    MenuFiles,
    MenuSound,
    MenuNetwork,
    MenuPower,
    MenuScreenshot,
    MenuSettings,
    MenuRestoreExplorer,
    MenuQuit,
    TaskActivate,
    TaskMinimize,
    TaskClose,
    TaskMoveTo,
    TaskWorkspace, // contains %s for the number
    Count
};
inline const wchar_t* get(Id id, bool russian) {
    static const wchar_t* en[Count] = {L"All",
                                       L"Apps",
                                       L"Games",
                                       L"AI",
                                       L"System",
                                       L"AetherUI action",
                                       L"Store app",
                                       L"Link",
                                       L"Application",
                                       L"Game",
                                       L"Files",
                                       L"Sound",
                                       L"Network",
                                       L"Power",
                                       L"AetherUI Settings",
                                       L"Windows Settings",
                                       L"Windows setting",
                                       L"Nothing here",
                                       L"Indexing Start menu…",
                                       L"Type to search",
                                       L"Run “%s”  —  Enter",
                                       L"↑ ↓ select    Enter open    Tab category    F5 refresh    Esc close",
                                       L"No app is playing sound",
                                       L"System sounds",
                                       L"Sound settings",
                                       L"Output device unavailable",
                                       L"AetherUI — sound",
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
                                       L"Screenshot (region)",
                                       L"AetherUI settings",
                                       L"Restore Explorer and exit",
                                       L"Exit AetherUI",
                                       L"Activate",
                                       L"Minimize",
                                       L"Close",
                                       L"Move to workspace",
                                       L"Workspace %s"};
    static const wchar_t* ru[Count] = {L"Все",
                                       L"Программы",
                                       L"Игры",
                                       L"ИИ",
                                       L"Система",
                                       L"Действие AetherUI",
                                       L"Приложение Store",
                                       L"Ссылка",
                                       L"Приложение",
                                       L"Игра",
                                       L"Файлы",
                                       L"Звук",
                                       L"Сеть Wi-Fi",
                                       L"Питание",
                                       L"Настройки AetherUI",
                                       L"Параметры Windows",
                                       L"Параметры системы",
                                       L"Здесь пусто",
                                       L"Индексирую меню «Пуск»…",
                                       L"Начните вводить",
                                       L"Запустить «%s»  —  Enter",
                                       L"↑ ↓ выбор    Enter открыть    Tab категория    F5 обновить    Esc закрыть",
                                       L"Сейчас ничего не играет",
                                       L"Системные звуки",
                                       L"Параметры звука",
                                       L"Устройство вывода недоступно",
                                       L"AetherUI — звук",
                                       L"Запустить приложение",
                                       L"Приостановить тайлинг",
                                       L"Включить тайлинг",
                                       L"Раскладка",
                                       L"Главное окно и стопка",
                                       L"Сетка",
                                       L"Колонки",
                                       L"Одно окно",
                                       L"Файловый менеджер",
                                       L"Звук",
                                       L"Сеть",
                                       L"Питание",
                                       L"Снимок области экрана",
                                       L"Настройки AetherUI",
                                       L"Вернуть Проводник и выйти",
                                       L"Выйти из AetherUI",
                                       L"Открыть",
                                       L"Свернуть",
                                       L"Закрыть",
                                       L"Переместить на рабочий стол",
                                       L"Рабочий стол %s"};
    return id >= 0 && id < Count ? (russian ? ru : en)[id] : L"";
}
inline int& forced() { // 0 = follow Windows, 1 = English, 2 = Russian
    static int value = 0;
    return value;
}
inline bool windowsRussian() {
    static const bool russian = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
    return russian;
}
inline bool russian() {
    return forced() == 2 || (forced() == 0 && windowsRussian());
}
// Applies `[ui] language`: "en", "ru" or anything else (auto).
inline void setLanguage(const std::wstring& value) {
    forced() = value == L"en" ? 1 : value == L"ru" ? 2 : 0;
}
inline const wchar_t* get(Id id) {
    return get(id, russian());
}
// Replaces the first %s of a template with `text`.
inline std::wstring format(const wchar_t* pattern, const std::wstring& text) {
    std::wstring out = pattern;
    auto at = out.find(L"%s");
    if (at != std::wstring::npos) out.replace(at, 2, text);
    return out;
}
} // namespace tr
