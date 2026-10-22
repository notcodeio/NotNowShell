#pragma once
#include "common.hpp"
#include <cstdint>

namespace groupui {
struct Member {
    HWND window = nullptr;
    HMONITOR monitor = nullptr;
    std::uint64_t generation = 0;
    BOOL available = FALSE;
    wchar_t title[160]{};
};
struct Card {
    int space = 0;
    HMONITOR monitor = nullptr;
    std::uint64_t group = 0;
    RECT header{};
    HWND selected = nullptr;
    UINT first = 0, count = 0;
};
struct Snapshot {
    UINT size = sizeof(Snapshot), version = 1;
    UINT count = 0, members = 0, candidates = 0;
    Card cards[128]{};
    Member windows[256]{};
    Member choices[256]{};
};
struct Request {
    UINT size = sizeof(Request), version = 1;
    int operation = 0;
    HWND source = nullptr, target = nullptr;
    std::uint64_t generation = 0, targetGeneration = 0;
};
using QueryFn = BOOL (*)(Snapshot*);
using ExecuteFn = BOOL (*)(const Request*);
inline bool query(Snapshot& snapshot) {
    auto function = (QueryFn)GetProcAddress(GetModuleHandleW(nullptr),"ShellarchyQueryGroups");
    return function && function(&snapshot);
}
inline bool execute(const Request& request) {
    auto function = (ExecuteFn)GetProcAddress(GetModuleHandleW(nullptr),"ShellarchyGroupCommand");
    return function && function(&request);
}
}
