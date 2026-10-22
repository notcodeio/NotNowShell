#pragma once
// Pure tutorial state. Exercises only change this small teaching desktop, never the user's windows/configuration.
#include "layout.hpp"
#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>

namespace onboarding {
constexpr unsigned Version = 1, Lessons = 6, AllLessons = (1u << Lessons) - 1;
constexpr int FinishPage = Lessons + 1;
enum class Action {
    OpenLauncher,
    LaunchNotes,
    AddWindow,
    ResizeSplit,
    FloatWindow,
    MoveWindow,
    TileWindow,
    MoveToSecond,
    VisitSecond,
    ReturnFirst,
    ChooseTheme,
    OpenExitMenu,
    RestoreDesktop
};
struct Progress {
    bool seen = false, finished = false;
    int page = 0;
    unsigned completed = 0, skipped = 0;
    bool done(int lesson) const { return lesson >= 1 && lesson <= (int)Lessons && (completed & (1u << (lesson - 1))); }
    bool covered(int lesson) const {
        return lesson >= 1 && lesson <= (int)Lessons && ((completed | skipped) & (1u << (lesson - 1)));
    }
    void complete(int lesson) {
        if (lesson >= 1 && lesson <= (int)Lessons) {
            completed |= 1u << (lesson - 1);
            skipped &= ~(1u << (lesson - 1));
        }
    }
    void skip() {
        if (page >= 1 && page <= (int)Lessons && !done(page)) skipped |= 1u << (page - 1);
    }
    bool advance() {
        if (page >= 1 && page <= (int)Lessons && !covered(page)) return false;
        if (page == FinishPage) {
            if ((completed | skipped) != AllLessons) return false;
            finished = true;
            return true;
        }
        ++page;
        return true;
    }
};
inline std::string serialize(const Progress& p) {
    return "Shellarchy-onboarding 1\n" + std::to_string(p.seen) + " " + std::to_string(p.finished) + " " +
           std::to_string(p.page) + " " + std::to_string(p.completed) + " " + std::to_string(p.skipped) + "\n";
}
inline bool parse(const std::string& bytes, Progress& result) {
    if (bytes.size() > 4096) return false;
    std::istringstream input(bytes);
    std::string header, extra;
    int version = 0, seen = 0, finished = 0;
    Progress p;
    if (!(input >> header >> version >> seen >> finished >> p.page >> p.completed >> p.skipped) ||
        (header != "Shellarchy-onboarding" && header != "Aether-onboarding") || version != (int)Version ||
        (seen != 0 && seen != 1) || (finished != 0 && finished != 1) || p.page < 0 || p.page > FinishPage ||
        (p.completed & ~AllLessons) || (p.skipped & ~AllLessons) || (p.completed & p.skipped) || (input >> extra))
        return false;
    if (finished && (p.completed | p.skipped) != AllLessons) return false;
    p.seen = seen != 0;
    p.finished = finished != 0;
    result = p;
    return true;
}
struct Desktop {
    int windows = 1, ratio = 58, workspace = 1, notesWorkspace = 1, floatX = 336, floatY = 112;
    bool launcher = false, floating = false, moved = false, light = false, exitMenu = false, restored = false;
    unsigned tasks = 0;
    bool moveFloating(int x, int y) {
        if (!floating) return false;
        floatX = std::clamp(x, 24, 524);
        floatY = std::clamp(y, 78, 192);
        if (std::abs(floatX - 336) >= 8 || std::abs(floatY - 112) >= 8) {
            moved = true;
            tasks |= 2;
        }
        return moved;
    }
    bool perform(int lesson, Action action, int value = 0) {
        switch (lesson) {
            case 1:
                if (action == Action::OpenLauncher) launcher = true;
                if (action == Action::LaunchNotes && launcher) {
                    launcher = false;
                    windows = 2;
                    tasks |= 1;
                }
                return (tasks & 1) == 1;
            case 2:
                if (action == Action::AddWindow) {
                    windows = 2;
                    tasks |= 1;
                }
                if (action == Action::ResizeSplit && windows == 2) {
                    ratio = std::clamp(value, 35, 70);
                    if (ratio != 58) tasks |= 2;
                }
                return (tasks & 3) == 3;
            case 3:
                windows = 2;
                if (action == Action::FloatWindow) {
                    floating = true;
                    tasks |= 1;
                }
                if (action == Action::MoveWindow) moveFloating(426, 150);
                if (action == Action::TileWindow && floating && moved) {
                    floating = false;
                    tasks |= 4;
                }
                return (tasks & 7) == 7;
            case 4:
                if (action == Action::MoveToSecond) {
                    notesWorkspace = 2;
                    tasks |= 1;
                }
                if (action == Action::VisitSecond) {
                    workspace = 2;
                    if (notesWorkspace == 2) tasks |= 2;
                }
                if (action == Action::ReturnFirst) {
                    workspace = 1;
                    if ((tasks & 3) == 3) tasks |= 4;
                }
                return (tasks & 7) == 7;
            case 5:
                if (action == Action::ChooseTheme) {
                    light = value != 0;
                    tasks |= 1;
                }
                return (tasks & 1) == 1;
            case 6:
                if (action == Action::OpenExitMenu) {
                    exitMenu = true;
                    tasks |= 1;
                }
                if (action == Action::RestoreDesktop && exitMenu) {
                    restored = true;
                    exitMenu = false;
                    tasks |= 2;
                }
                return (tasks & 3) == 3;
        }
        return false;
    }
};
// Replay frames use the very same exercise transitions as Practice, without touching Progress.
inline Desktop demonstration(int lesson, double fraction) {
    Desktop d;
    auto at = [&](double t) {
        return fraction >= t;
    };
    switch (lesson) {
        case 1:
            if (at(.20)) d.perform(1, Action::OpenLauncher);
            if (at(.70)) d.perform(1, Action::LaunchNotes);
            break;
        case 2:
            if (at(.20)) d.perform(2, Action::AddWindow);
            if (at(.45)) d.perform(2, Action::ResizeSplit, (int)(58 - 18 * std::min(1., (fraction - .45) / .30)));
            break;
        case 3:
            d.windows = 2;
            if (at(.15)) d.perform(3, Action::FloatWindow);
            if (at(.40))
                d.moveFloating(336 + (int)(90 * std::min(1., (fraction - .40) / .30)),
                               112 + (int)(38 * std::min(1., (fraction - .40) / .30)));
            if (at(.80)) d.perform(3, Action::TileWindow);
            break;
        case 4:
            if (at(.20)) d.perform(4, Action::MoveToSecond);
            if (at(.45)) d.perform(4, Action::VisitSecond);
            if (at(.80)) d.perform(4, Action::ReturnFirst);
            break;
        case 5: d.perform(5, Action::ChooseTheme, at(.5)); break;
        case 6:
            d.perform(6, Action::OpenExitMenu);
            if (at(.75)) d.perform(6, Action::RestoreDesktop);
            break;
    }
    return d;
}
} // namespace onboarding
