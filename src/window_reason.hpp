#pragma once
// "Why is this window here?": the state the windows module keeps about one window (`Facts`, plain data so it can cross
// the module boundary in a message) turned into a verdict, a sentence, a few labelled lines and the actions that make
// sense. Pure: no Win32, no strings table; `russian` picks the language. Unit-tested in tests/unit.cpp.
#include <string>
#include <vector>
#include "strings.hpp"
namespace whyhere {
// Why a managed window floats (Client::floatSource in windows.cpp).
enum FloatSource { SourceNone = 0, SourceClass, SourceFrame, SourceGame, SourceRule, SourceUser };
// Client::deferReason of a window the layout gave up on (smart_tiling.hpp defer()).
enum Deferred { DeferNone = 0, DeferSpace = 1, DeferGeometry = 2, DeferRibbon = 12, DeferGroups = 13 };
// A window the module does not manage at all.
enum Unmanaged { Managed = 0, ModuleOff, RuleIgnores, OutOfScope, NotManageable, Elevated };
enum Layout { Classic = 0, Smart, Ribbon, Groups };
constexpr int NameLength = 64;
struct Facts {
    int managed = ModuleOff;
    int layout = Classic;
    bool tilingOn = true;
    int space = 0, currentSpace = 0;    // 1-based
    int monitor = 0, monitors = 0;      // 1-based, 0 unknown
    bool hidden = false;                // lives on another workspace
    bool minimized = false;
    bool floating = false;              // floats by decision (user, rule, class, frame, game, pinned, scratchpad)
    int floatSource = SourceNone;
    bool pinned = false;
    int scratchpad = 0;                 // 1-based, 0 none
    int deferred = DeferNone;           // the layout gave up on the window (it floats until retried)
    int minWidth = 0, minHeight = 0;    // smallest size the window accepts, pixels; 0 unknown
    int areaWidth = 0, areaHeight = 0;  // work area of its monitor, pixels; 0 unknown
    // The rule that acted when the window appeared (rules act once), and the first rule that matches it now.
    wchar_t rule[NameLength + 1]{};
    wchar_t ruleNow[NameLength + 1]{};
    int ruleFloating = -1, ruleWorkspace = 0, ruleMonitor = 0;
    bool rulePin = false;
    wchar_t process[NameLength + 1]{};
};
enum class Verdict {
    Tiled, FloatUser, FloatRule, FloatClass, FloatFrame, FloatGame, TooSmall, Rejected, Parked, Pinned, Scratchpad,
    TilingOff, RuleIgnores, OutOfScope, NotManageable, Elevated, ModuleOff
};
struct Line {
    std::wstring name, value;
};
struct Explanation {
    Verdict verdict = Verdict::ModuleOff;
    std::wstring title, detail;
    std::vector<Line> lines;
    bool canFloat = false, canTile = false, canRetry = false, canRule = false; // the actions worth offering
};
inline std::wstring size(int width, int height) { return std::to_wstring(width) + L"×" + std::to_wstring(height) + L" px"; }
inline Verdict verdictOf(const Facts& f) {
    switch (f.managed) {
        case ModuleOff: return Verdict::ModuleOff;
        case RuleIgnores: return Verdict::RuleIgnores;
        case OutOfScope: return Verdict::OutOfScope;
        case NotManageable: return Verdict::NotManageable;
        case Elevated: return Verdict::Elevated;
    }
    if (f.scratchpad) return Verdict::Scratchpad;
    if (f.pinned) return Verdict::Pinned;
    if (!f.tilingOn) return Verdict::TilingOff;
    if (f.floating) {
        switch (f.floatSource) {
            case SourceClass: return Verdict::FloatClass;
            case SourceFrame: return Verdict::FloatFrame;
            case SourceGame: return Verdict::FloatGame;
            case SourceRule: return Verdict::FloatRule;
            default: return Verdict::FloatUser;
        }
    }
    if (f.deferred == DeferSpace) return Verdict::TooSmall;
    if (f.deferred == DeferRibbon || f.deferred == DeferGroups) return Verdict::Parked;
    if (f.deferred != DeferNone) return Verdict::Rejected;
    return Verdict::Tiled;
}
inline Explanation explain(const Facts& f, bool russian) {
    auto pick = [&](const wchar_t* en, const wchar_t* ru) { return std::wstring(russian ? ru : tr::translate(en)); };
    Explanation e;
    e.verdict = verdictOf(f);
    std::wstring rule = f.rule, ruleNow = f.ruleNow, process = f.process;
    auto quoted = [](const std::wstring& name) { return L"«" + name + L"»"; };
    switch (e.verdict) {
        case Verdict::ModuleOff:
            e.title = pick(L"Tiling is not running", L"Авто-раскладка не запущена");
            e.detail = pick(L"The windows module is off (or in safe mode), so no window is placed or moved.",
                            L"Модуль окон выключен (или включён безопасный режим): ни одно окно не размещается и не двигается.");
            break;
        case Verdict::RuleIgnores:
            e.title = pick(L"Ignored by a rule", L"Окно исключено правилом");
            e.detail = pick(L"The rule ", L"Правило ") + quoted(ruleNow) + pick(L" has ignore=1: the window is not managed at all.",
                                                                                 L" с ignore=1: окно не управляется совсем.");
            break;
        case Verdict::OutOfScope:
            e.title = pick(L"Outside the tiled programs", L"Программа вне списка авто-раскладки");
            e.detail = pick(L"[windows] includeProcesses / excludeProcesses leave this program out.",
                            L"[windows] includeProcesses / excludeProcesses не включают эту программу.");
            break;
        case Verdict::NotManageable:
            e.title = pick(L"Not a window to tile", L"Это окно не в авто-раскладке");
            e.detail = pick(L"NotNow Shell does not manage tool windows, its own windows or the shell.",
                            L"NotNow Shell не управляет служебными окнами, своими окнами и оболочкой.");
            break;
        case Verdict::Elevated:
            e.title = pick(L"Elevated program (Administrator)", L"Запущено от администратора");
            e.detail = pick(L"This window runs as administrator. Windows (UIPI) blocks standard apps from moving, resizing or hiding it. Restart NotNow as administrator or enable elevated startup.",
                            L"Это окно работает от имени администратора. Защита Windows (UIPI) не даёт обычной программе двигать, менять размер и скрывать его. Перезапустите NotNow от администратора или включите повышенный автозапуск.");
            break;
        case Verdict::Scratchpad:
            e.title = pick(L"Scratchpad ", L"Scratchpad ") + std::to_wstring(f.scratchpad);
            e.detail = pick(L"A scratchpad window floats, follows you to every workspace and hides on its key.",
                            L"Окно scratchpad плавает, следует за вами на любой рабочий стол и прячется по своей клавише.");
            break;
        case Verdict::Pinned:
            e.title = pick(L"Pinned on top", L"Закреплено поверх всех");
            e.detail = (f.floatSource == SourceRule && !rule.empty()
                            ? pick(L"The rule ", L"Правило ") + quoted(rule) + pick(L" has pin=1. ", L" с pin=1. ")
                            : std::wstring()) +
                       pick(L"A pinned window floats above the others on every workspace; unpin it to tile it again.",
                            L"Закреплённое окно плавает поверх остальных на всех рабочих столах; открепите его, чтобы вернуть в авто-раскладку.");
            break;
        case Verdict::TilingOff:
            e.title = pick(L"Tiling is switched off", L"Авто-раскладка выключена");
            e.detail = pick(L"With tiling off every window keeps the place you gave it.",
                            L"Пока авто-раскладка выключена, каждое окно остаётся там, где вы его поставили.");
            break;
        case Verdict::FloatUser:
            e.title = pick(L"Floating by your choice", L"Плавает по вашему выбору");
            e.detail = pick(L"You switched this window to floating. Return it to the tiling to place it again.",
                            L"Вы перевели это окно в плавающее. Верните его в авто-раскладку, чтобы оно снова встало в раскладку.");
            break;
        case Verdict::FloatRule:
            e.title = pick(L"Floating by a rule", L"Плавает по правилу");
            e.detail = pick(L"The rule ", L"Правило ") + quoted(rule) + pick(L" has floating=1, so this window is not tiled.",
                                                                              L" с floating=1: окно не в авто-раскладке.");
            break;
        case Verdict::FloatClass:
            e.title = pick(L"Floating: window class", L"Плавает: класс окна");
            e.detail = pick(L"Its window class is in [windows] floatClasses (consoles and similar windows are not tiled).",
                            L"Класс окна есть в [windows] floatClasses (консоли и похожие окна не входят в авто-раскладку).");
            break;
        case Verdict::FloatFrame:
            e.title = pick(L"Floating: fixed size", L"Плавает: фиксированный размер");
            e.detail = pick(L"The window has no sizing border (dialogs and fixed-size windows), so it cannot be resized to a tile.",
                            L"У окна нет рамки изменения размера (диалоги и окна фиксированного размера): его нельзя подогнать под ячейку.");
            break;
        case Verdict::FloatGame:
            e.title = pick(L"Floating: game or launcher", L"Плавает: игра или лаунчер");
            e.detail = pick(L"Windows of games and the launchers that started them are left alone ([windows] gameFloat).",
                            L"Окна игр и запустивших их лаунчеров не трогаются ([windows] gameFloat).");
            break;
        case Verdict::TooSmall: {
            e.title = pick(L"Floating: not enough room", L"Плавает: не хватает места");
            std::wstring need = f.minWidth > 0 && f.minHeight > 0
                                    ? pick(L"The window needs at least ", L"Окну нужно минимум ") + size(f.minWidth, f.minHeight)
                                    : pick(L"The window's minimum size", L"Минимальный размер окна");
            e.detail = need + pick(L", and the layout has no cell that big on this monitor. It tries again after a display or layout change.",
                                   L", а в раскладке на этом мониторе нет такой ячейки. Окно попробует встать снова после смены экрана или раскладки.");
            break;
        }
        case Verdict::Rejected:
            e.title = pick(L"Floating: the window refused the layout", L"Плавает: окно не приняло раскладку");
            e.detail = pick(L"It ignored the size or position the layout gave it (or stayed maximized), so it was left floating.",
                            L"Оно не приняло размер или позицию от раскладки (или осталось развёрнутым), поэтому его оставили плавающим.");
            break;
        case Verdict::Parked:
            e.title = pick(L"Floating: could not be parked", L"Плавает: не удалось убрать в ленту");
            e.detail = pick(L"Ribbon or group parking of this window was unsafe, so it stays visible and floating.",
                            L"Размещение окна в ленте или группе было небезопасным, поэтому оно осталось на виду и плавает.");
            break;
        case Verdict::Tiled:
            e.title = pick(L"Placed by the tiling", L"Размещено авто-раскладкой");
            e.detail = pick(L"The window sits in a tile of the current layout.", L"Окно стоит в ячейке текущей раскладки.");
            break;
    }
    bool managed = f.managed == Managed;
    if (managed) {
        std::wstring where = pick(L"Workspace ", L"Пространство ") + std::to_wstring(f.space);
        if (f.hidden) where += pick(L" (not the one shown)", L" (сейчас не показано)");
        e.lines.push_back({pick(L"Where", L"Где"), where});
        if (f.monitor > 0)
            e.lines.push_back({pick(L"Monitor", L"Монитор"),
                               std::to_wstring(f.monitor) + (f.monitors > 1 ? L" / " + std::to_wstring(f.monitors) : std::wstring()) +
                                   (f.areaWidth > 0 ? L"  ·  " + size(f.areaWidth, f.areaHeight) : std::wstring())});
        if (f.minimized) e.lines.push_back({pick(L"State", L"Состояние"), pick(L"Minimized", L"Свёрнуто")});
        if (f.minWidth > 0 && (e.verdict == Verdict::TooSmall || e.verdict == Verdict::Rejected))
            e.lines.push_back({pick(L"Minimum size", L"Минимальный размер"), size(f.minWidth, f.minHeight)});
    }
    if (!rule.empty()) {
        std::wstring acts;
        if (f.ruleFloating == 1) acts = L"floating=1";
        else if (f.ruleFloating == 0) acts = L"floating=0";
        if (f.ruleWorkspace) acts += (acts.empty() ? L"" : L", ") + std::wstring(L"workspace=") + std::to_wstring(f.ruleWorkspace);
        if (f.ruleMonitor) acts += (acts.empty() ? L"" : L", ") + std::wstring(L"monitor=") + std::to_wstring(f.ruleMonitor);
        if (f.rulePin) acts += (acts.empty() ? L"" : L", ") + std::wstring(L"pin=1");
        e.lines.push_back({pick(L"Rule", L"Правило"), rule + (acts.empty() ? L"" : L"  ·  " + acts)});
    } else if (!ruleNow.empty() && f.managed != RuleIgnores) {
        // Rules act once, when the window appears: a rule written later does not move windows that are already open.
        e.lines.push_back({pick(L"Rule", L"Правило"), ruleNow + pick(L"  (matches, acts on new windows only)", L"  (совпадает, действует только на новые окна)")});
    } else if (managed)
        e.lines.push_back({pick(L"Rule", L"Правило"), pick(L"none matched", L"ни одно не совпало")});
    if (!process.empty()) e.lines.push_back({pick(L"Program", L"Программа"), process});

    bool fixed = e.verdict == Verdict::Pinned || e.verdict == Verdict::Scratchpad || e.verdict == Verdict::TilingOff;
    e.canFloat = managed && f.tilingOn && !fixed && !f.floating && e.verdict != Verdict::TooSmall && e.verdict != Verdict::Rejected && e.verdict != Verdict::Parked;
    e.canTile = managed && f.tilingOn && !fixed && f.floating && e.verdict != Verdict::FloatFrame;
    e.canRetry = managed && f.tilingOn && !fixed && !f.floating && f.deferred != DeferNone;
    e.canRule = managed && !fixed && rule.empty() && ruleNow.empty() && !process.empty();
    return e;
}
} // namespace whyhere
