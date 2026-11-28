#pragma once
// Unit checks for Wave 4: independent Classic per-monitor state and durable monitorKey window rules.

#include "../src/windows_monitor_state.hpp"
#include "../src/rules_store.hpp"

template <class Check> void runWave4Tests(Check check) {
    classicstate::states.clear();
    {
        auto& left = classicstate::stateFor(0, L"device:left", 58, {}, {}, layout::Mode::Master);
        left.ratio = 70;
        left.gridColumns = {700, 300};
        left.mode = layout::Mode::Grid;
        auto& right = classicstate::stateFor(0, L"device:right", 58, {}, {}, layout::Mode::Master);
        check(right.ratio == 58 && right.gridColumns.empty() && right.mode == layout::Mode::Master,
              "classic per-monitor state: second monitor stays isolated at defaults");
        right.ratio = 42;
        check(classicstate::stateFor(0, L"device:left", 58, {}, {}, layout::Mode::Master).ratio == 70 &&
                  classicstate::stateFor(0, L"device:right", 58, {}, {}, layout::Mode::Master).ratio == 42,
              "classic per-monitor state: monitor ratios persist independently");
    }
    classicstate::states.clear();

    wchar_t tempDir[MAX_PATH]{}, tempFile[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tempDir) && GetTempFileNameW(tempDir, L"nwr", 0, tempFile)) {
        DeleteFileW(tempFile);
        std::wstring iniPath = std::wstring(tempFile) + L".ini";
        std::vector<rules::Rule> list;
        rules::Rule byKey;
        byKey.name = L"pinnedMonitor";
        byKey.process = L"code.exe";
        byKey.monitorKey = L"device:\\\\?\\display#abc";
        list.push_back(byKey);

        rules::Rule byIndex;
        byIndex.name = L"indexMonitor";
        byIndex.process = L"notepad.exe";
        byIndex.monitor = 2;
        list.push_back(byIndex);

        check(rules::save(iniPath.c_str(), list, 5), "rules store saves durable monitorKey and numeric monitor rules");
        auto loaded = rules::load(iniPath.c_str(), 5);
        check(loaded.size() == 2 && loaded[0].monitor == 0 && loaded[0].monitorKey == byKey.monitorKey &&
                  loaded[1].monitor == 2 && loaded[1].monitorKey.empty(),
              "rules store roundtrips both durable monitorKey and 1-based monitor index");
        DeleteFileW(iniPath.c_str());
    }
    {
        auto base = layout::tile({0, 0, 3840, 2100}, 2, 10, 58, layout::Mode::Master, nullptr, nullptr, 5800);
        auto fine = layout::tile({0, 0, 3840, 2100}, 2, 10, 58, layout::Mode::Master, nullptr, nullptr, 5845);
        auto fit = layout::constrained({0, 0, 3840, 2100}, 10, 58, layout::Mode::Master, {{100, 100}, {100, 100}}, nullptr, nullptr, 5845);
        check(base.size() == 2 && fine.size() == 2 && fit.size() == 2 && fine[0].w > base[0].w && fine[0].w < base[0].w + 38 &&
                  fit[0].w == fine[0].w,
              "master sub-percent share positions the split without integer-percent snapping");
    }
}
