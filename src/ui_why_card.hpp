#pragma once
// The "Why is this window here?" card as popup-menu rows (window_reason.hpp -> ui_menu.hpp): the title with its sentence,
// the labelled lines, then the actions that make sense for the window. Ids of the actions are the enum below.
#include "ui_menu.hpp"
#include "window_reason.hpp"
#include "strings.hpp"
namespace ui {
namespace whycard {
enum Action { None = 0, ToggleFloating = 1, MakeRule = 2, Retry = 3 };
inline std::vector<MenuItem> items(const whyhere::Explanation& card) {
    std::vector<MenuItem> rows;
    MenuItem head;
    head.info = true;
    head.label = card.title;
    head.description = card.detail;
    rows.push_back(head);
    if (!card.lines.empty()) rows.push_back(MenuItem::line());
    for (auto& line : card.lines) {
        MenuItem row;
        row.info = true;
        row.label = line.name;
        row.detail = line.value;
        rows.push_back(row);
    }
    auto action = [](int id, const wchar_t* english, const wchar_t* russian) {
        MenuItem entry;
        entry.id = id;
        entry.label = tr::pick(english, russian);
        return entry;
    };
    std::vector<MenuItem> actions;
    if (card.canFloat) actions.push_back(action(ToggleFloating, L"Exclude from tiling", L"Исключить из авто-раскладки"));
    if (card.canTile) actions.push_back(action(ToggleFloating, L"Return to tiling", L"Вернуть в авто-раскладку"));
    if (card.canRule) actions.push_back(action(MakeRule, L"Create a rule from this window", L"Создать правило из этого окна"));
    if (card.canRetry) actions.push_back(action(Retry, L"Try again", L"Повторить"));
    if (!actions.empty()) rows.push_back(MenuItem::line());
    rows.insert(rows.end(), actions.begin(), actions.end());
    return rows;
}
} // namespace whycard
} // namespace ui
