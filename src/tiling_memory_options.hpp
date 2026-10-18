#pragma once
#include "common.hpp"

namespace tilememory {
inline bool enabled(const wchar_t* config) {
    return ini(config, L"windows", L"layoutMemory", L"0") == L"1" &&
           ini(config, L"windows", L"layout", L"master") == L"smart" &&
           GetPrivateProfileIntW(L"windows", L"tiling", 1, config) &&
           GetPrivateProfileIntW(L"modules", L"windows", 1, config);
}
}
