#pragma once
#include "../src/tiling_memory_file.hpp"
#include "../src/strings.hpp"

static void memoryIntegration(HWND controller, const std::wstring& config) {
    auto previous = ini(config.c_str(), L"windows", L"layoutMemory");
    WritePrivateProfileStringW(L"windows", L"layoutMemory", L"1", config.c_str());
    auto revision = (UINT_PTR)GetPropW(controller, L"Shellarchy.ConfigRevision");
    SendMessageW(controller, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return (UINT_PTR)GetPropW(controller, L"Shellarchy.ConfigRevision") > revision; }), "layout memory enabled through real live reload");
    SendMessageW(controller, EV_COMMAND, Workspace + 4, 0);
    std::vector<HWND> fixtures;
    for (auto name : {L"Shellarchy.MemoryFixtureA", L"Shellarchy.MemoryFixtureB"}) {
        WNDCLASSW definition{};
        definition.lpfnWndProc = fixture;
        definition.hInstance = GetModuleHandleW(nullptr);
        definition.lpszClassName = name;
        check(RegisterClassW(&definition) != 0, "register persistent foreign class");
        fixtures.push_back(CreateWindowExW(0, name, L"Private document title", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            100, 100, 400, 300, nullptr, nullptr, definition.hInstance, nullptr));
        check(fixtures.back() != nullptr, "create foreign memory fixture");
    }
    PostMessageW(controller, EV_REFRESH, 0, 0);
    check(until([&] {
        for (auto window : fixtures) if (!GetPropW(window, L"Shellarchy.Managed") || GetPropW(window, L"Shellarchy.Floating")) return false;
        return true;
    }), "foreign saved-layout fixtures tiled");
    Sleep(250); pump();
    std::vector<RECT> saved(fixtures.size());
    for (std::size_t index = 0; index < fixtures.size(); ++index) GetWindowRect(fixtures[index], &saved[index]);
    auto matches = [&](const std::vector<RECT>& expected) {
        for (std::size_t index = 0; index < fixtures.size(); ++index) {
            RECT actual{};
            if (!GetWindowRect(fixtures[index], &actual) || !EqualRect(&actual, &expected[index])) return false;
        }
        return true;
    };
    auto path = config + L".layout-5.bin";
    PostMessageW(locate(L"Shellarchy.Panel"), WM_RBUTTONUP, MK_RBUTTON, MAKELPARAM(1, 1));
    HWND menu = nullptr;
    check(until([&] { menu = locate(L"Shellarchy.Menu"); return menu && IsWindowVisible(menu); }), "saved-layout commands available in real panel menu");
    SendMessageW(menu, WM_KEYDOWN, VK_HOME, 0);
    for (int index = 0; index < 4; ++index) SendMessageW(menu, WM_KEYDOWN, VK_DOWN, 0);
    SendMessageW(menu, WM_KEYDOWN, VK_RETURN, 0);
    auto noticeReason = [&](int reason) {
        auto notice = locate(L"Shellarchy.TilingNotice");
        return notice && IsWindowVisible(notice) && (UINT_PTR)GetPropW(notice, L"Shellarchy.TilingNoticeReason") == UINT(reason);
    };
    check(until([&] { return tilememory::read(path).has_value() && noticeReason(6); }), "actual panel menu writes versioned workspace template");
    SendMessageW(GetDlgItem(locate(L"Shellarchy.TilingNotice"), 1), BM_CLICK, 0, 0);
    auto swapped = saved;
    std::swap(swapped[0], swapped[1]);
    auto horizontal = (saved[0].left + saved[0].right) != (saved[1].left + saved[1].right);
    auto swapCommand = horizontal ? (saved[1].left > saved[0].left ? SwapRight : SwapLeft) :
                                    (saved[1].top > saved[0].top ? SwapDown : SwapUp);
    SendMessageW(controller, EV_COMMAND, swapCommand, LPARAM(fixtures.front()));
    check(until([&] { return matches(swapped); }), "foreign layout changed before restore");
    PostMessageW(controller, EV_COMMAND, Launch, 0);
    check(until([] { return IsWindowVisible(locate(L"Shellarchy.Launcher")) != 0; }), "launcher opens for saved layout action");
    tr::setLanguage(ini(config.c_str(), L"ui", L"language", L"auto"));
    auto query = GetDlgItem(locate(L"Shellarchy.Launcher"), 1);
    SendMessageW(query, WM_SETTEXT, 0, LPARAM(tr::get(tr::LayoutRestore)));
    PostMessageW(query, WM_KEYDOWN, VK_RETURN, 0);
    check(until([&] { return matches(saved) && noticeReason(7); }), "localized launcher action restores exact foreign geometry");
    SendMessageW(GetDlgItem(locate(L"Shellarchy.TilingNotice"), 1), BM_CLICK, 0, 0);
    SendMessageW(controller, EV_COMMAND, UndoTiling, 0);
    check(until([&] { return matches(swapped); }), "foreign persisted-layout restore uses existing Undo history");
    WritePrivateProfileStringW(L"modules", L"windows", L"0", config.c_str());
    SendMessageW(controller, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return !hasModule(child.dwProcessId, L"windows.dll"); }), "saved layout survives actual windows DLL unload");
    check(tilememory::read(path).has_value(), "unload never erases saved layout");
    WritePrivateProfileStringW(L"modules", L"windows", L"1", config.c_str());
    SendMessageW(controller, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return hasModule(child.dwProcessId, L"windows.dll") && GetPropW(fixtures.front(), L"Shellarchy.Managed"); }),
          "fresh module rediscovers foreign windows");
    for (auto window : fixtures) SendMessageW(controller, EV_COMMAND, MoveWorkspace + 4, LPARAM(window));
    SendMessageW(controller, EV_COMMAND, Workspace + 4, 0);
    SendMessageW(controller, EV_COMMAND, RestoreTilingLayout, 0);
    check(until([&] { return matches(saved) && noticeReason(7); }), "disk template rebinds after real DLL reload");
    SendMessageW(GetDlgItem(locate(L"Shellarchy.TilingNotice"), 1), BM_CLICK, 0, 0);
    for (auto window : fixtures) DestroyWindow(window);
    PostMessageW(controller, EV_REFRESH, 0, 0);
    SendMessageW(controller, EV_COMMAND, Workspace, 0);
    WritePrivateProfileStringW(L"windows", L"layoutMemory", previous.empty() ? nullptr : previous.c_str(), config.c_str());
    revision = (UINT_PTR)GetPropW(controller, L"Shellarchy.ConfigRevision");
    SendMessageW(controller, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return (UINT_PTR)GetPropW(controller, L"Shellarchy.ConfigRevision") > revision; }), "memory test restores original option");
    check(DeleteFileW(path.c_str()) != 0, "test template removed from selected build");
    DeleteFileW((path + L".bak").c_str());
    for (auto name : {L"Shellarchy.MemoryFixtureA", L"Shellarchy.MemoryFixtureB"}) UnregisterClassW(name, GetModuleHandleW(nullptr));
}
