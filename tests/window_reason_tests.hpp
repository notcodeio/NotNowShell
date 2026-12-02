#pragma once
// Unit checks for window_reason.hpp: the state of one window turned into the "why is it here" card.
#include "../src/window_reason.hpp"
#include <cwchar>

template <class Check> void runWindowReasonTests(Check check) {
    using namespace whyhere;
    auto managed = [] {
        Facts f;
        f.managed = Managed;
        f.space = 2;
        f.currentSpace = 2;
        f.monitor = 1;
        f.monitors = 2;
        f.areaWidth = 3840;
        f.areaHeight = 2073;
        wcscpy(f.process, L"notepad.exe");
        return f;
    };
    auto has = [](const Explanation& e, const wchar_t* text) {
        if (e.title.find(text) != std::wstring::npos || e.detail.find(text) != std::wstring::npos) return true;
        for (auto& line : e.lines)
            if (line.name.find(text) != std::wstring::npos || line.value.find(text) != std::wstring::npos) return true;
        return false;
    };

    Facts tiled = managed();
    auto e = explain(tiled, true);
    check(e.verdict == Verdict::Tiled && has(e, L"Пространство 2") && has(e, L"1 / 2") && has(e, L"3840×2073"), "a tiled window says where it stands");
    check(e.canFloat && !e.canTile && !e.canRetry && e.canRule, "a tiled window can be taken out of the tiling and given a rule");
    check(explain(tiled, false).title == L"Placed by the tiling" && has(explain(tiled, false), L"Workspace 2"), "the card speaks English too");
    check(has(e, L"ни одно не совпало"), "no rule matched is said so");

    Facts rule = managed();
    rule.floating = true;
    rule.floatSource = SourceRule;
    wcscpy(rule.rule, L"calc");
    rule.ruleFloating = 1;
    e = explain(rule, true);
    check(e.verdict == Verdict::FloatRule && has(e, L"«calc»") && has(e, L"floating=1"), "a window floating by a rule names the rule and what it does");
    check(!e.canFloat && e.canTile && !e.canRule, "a rule window can return to the tiling but needs no second rule");
    Facts ruleTwo = rule;
    ruleTwo.ruleWorkspace = 3;
    ruleTwo.rulePin = true;
    check(has(explain(ruleTwo, false), L"workspace=3") && has(explain(ruleTwo, false), L"pin=1"), "every action of the rule is listed");

    Facts later = managed();
    wcscpy(later.ruleNow, L"late");
    e = explain(later, true);
    check(e.verdict == Verdict::Tiled && has(e, L"только на новые окна") && !e.canRule, "a rule that matches now but did not act is explained");

    Facts small = managed();
    small.deferred = DeferSpace;
    small.minWidth = 1600;
    small.minHeight = 1200;
    e = explain(small, true);
    check(e.verdict == Verdict::TooSmall && has(e, L"1600×1200 px") && has(e, L"Минимальный размер"), "a window pushed out by its minimum size states that size");
    check(e.canRetry && !e.canFloat && !e.canTile, "a refused window offers a retry");
    small.minWidth = 0;
    check(explain(small, false).detail.find(L"minimum size") != std::wstring::npos, "an unknown minimum size is described without numbers");

    Facts refused = managed();
    refused.deferred = DeferGeometry;
    check(explain(refused, true).verdict == Verdict::Rejected && explain(refused, true).canRetry, "a window that ignored the geometry can be retried");
    Facts parked = managed();
    parked.deferred = DeferRibbon;
    check(explain(parked, true).verdict == Verdict::Parked, "an unsafe ribbon parking is its own reason");
    parked.deferred = DeferGroups;
    check(explain(parked, true).verdict == Verdict::Parked, "an unsafe group parking is its own reason");

    Facts pinned = managed();
    pinned.floating = true;
    pinned.pinned = true;
    pinned.floatSource = SourceRule;
    wcscpy(pinned.rule, L"clock");
    e = explain(pinned, true);
    check(e.verdict == Verdict::Pinned && has(e, L"pin=1") && !e.canFloat && !e.canTile && !e.canRetry && !e.canRule, "a pinned window offers no tiling actions");
    Facts pad = managed();
    pad.floating = true;
    pad.scratchpad = 2;
    e = explain(pad, false);
    check(e.verdict == Verdict::Scratchpad && e.title == L"Scratchpad 2" && !e.canFloat && !e.canTile, "a scratchpad window is named by its number");
    pad.pinned = true;
    check(explain(pad, true).verdict == Verdict::Scratchpad, "scratchpad wins over pinned");

    struct { int source; Verdict verdict; bool canTile; } sources[] = {{SourceUser, Verdict::FloatUser, true}, {SourceClass, Verdict::FloatClass, true},
                                                                         {SourceFrame, Verdict::FloatFrame, false}, {SourceGame, Verdict::FloatGame, true}};
    for (auto& entry : sources) {
        Facts f = managed();
        f.floating = true;
        f.floatSource = entry.source;
        auto explained = explain(f, true);
        check(explained.verdict == entry.verdict && explained.canTile == entry.canTile && !explained.canFloat, "every reason a window floats has its own verdict");
    }
    Facts off = managed();
    off.tilingOn = false;
    e = explain(off, true);
    check(e.verdict == Verdict::TilingOff && !e.canFloat && !e.canTile && !e.canRetry, "with tiling off nothing is offered");

    Facts ignored;
    ignored.managed = RuleIgnores;
    wcscpy(ignored.ruleNow, L"skip");
    e = explain(ignored, true);
    check(e.verdict == Verdict::RuleIgnores && has(e, L"«skip»") && !e.canFloat && !e.canTile && !e.canRule && e.lines.empty(), "an ignored window names the rule and has no actions");
    Facts scope;
    scope.managed = OutOfScope;
    check(explain(scope, true).verdict == Verdict::OutOfScope && has(explain(scope, true), L"includeProcesses"), "a program outside the list says which setting did it");
    Facts none;
    check(explain(none, true).verdict == Verdict::ModuleOff && !explain(none, true).canRule, "no windows module: a plain explanation, no actions");
    Facts notable;
    notable.managed = NotManageable;
    check(explain(notable, false).verdict == Verdict::NotManageable, "a window that is not manageable is said so");
    Facts elevated;
    elevated.managed = Elevated;
    auto ev = explain(elevated, true);
    check(ev.verdict == Verdict::Elevated && !ev.canFloat && !ev.canTile && !ev.canRetry && !ev.canRule &&
              has(ev, L"UIPI") && explain(elevated, false).title.find(L"Administrator") != std::wstring::npos,
          "an elevated UIPI window explains why NotNow cannot manage it in both languages");

    Facts hidden = managed();
    hidden.hidden = true;
    hidden.minimized = true;
    e = explain(hidden, true);
    check(has(e, L"сейчас не показано") && has(e, L"Свёрнуто"), "a hidden or minimized window says so");
    Facts nameless = managed();
    nameless.process[0] = 0;
    check(!explain(nameless, true).canRule, "a rule needs the program name");
    check(size(800, 600) == L"800×600 px", "sizes read as width×height");
}
