#pragma once
// Tiling glides in the real shell: with motion on a layout change moves a window through intermediate rectangles and the
// published counters grow; with motion=off the same change is one jump and nothing is counted. (The rest of the suite runs with
// motion=off, written at start, because its checks sample geometry right after a command.)
static void motionIntegration(HWND host, const std::wstring& config, std::vector<HWND>& windows) {
    auto reload = [&] {
        auto revision = (UINT_PTR)GetPropW(host, L"NotNow.ConfigRevision");
        SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
        check(until([&] { return (UINT_PTR)GetPropW(host, L"NotNow.ConfigRevision") > revision; }), "motion setting applied by live reload");
    };
    auto relayout = [&](int& distinct, ULONGLONG& took) {
        std::vector<RECT> seen;
        RECT last{};
        GetWindowRect(windows[1], &last);
        seen.push_back(last);
        ULONGLONG begun = GetTickCount64();
        SendMessageW(host, EV_COMMAND, ToggleFloat, (LPARAM)windows[2]);
        took = 0;
        while (GetTickCount64() - begun < 1500) {
            pump();
            RECT now{};
            GetWindowRect(windows[1], &now);
            if (!EqualRect(&now, &last)) {
                seen.push_back(now);
                last = now;
                took = GetTickCount64() - begun;
            }
            if (GetTickCount64() - begun > 400 && !GetPropW(host, L"NotNow.TileGliding")) break;
            Sleep(1);
        }
        distinct = (int)seen.size();
        check(until([&] { return !GetPropW(host, L"NotNow.TileGliding"); }), "glides end");
    };
    WritePrivateProfileStringW(L"windows", L"motion", L"system", config.c_str());
    reload();
    auto frames = (UINT_PTR)GetPropW(host, L"NotNow.TileFrames");
    int distinct = 0;
    ULONGLONG took = 0;
    relayout(distinct, took);
    check(distinct >= 3, "motion on: a layout change moves a window through intermediate rectangles");
    check((UINT_PTR)GetPropW(host, L"NotNow.TileFrames") > frames, "motion on: glide frames are counted");
    check(took >= 60 && took <= 600, "motion on: the glide lasts about 120-180 ms");
    std::cout << "  real shell glide: " << distinct << " distinct rectangles, last change after " << took << " ms" << std::endl;
    relayout(distinct, took); // floats back: the same again in the other direction
    check(distinct >= 3, "motion on: the way back glides too");
    WritePrivateProfileStringW(L"windows", L"motion", L"off", config.c_str());
    reload();
    frames = (UINT_PTR)GetPropW(host, L"NotNow.TileFrames");
    relayout(distinct, took);
    check(distinct == 2 && (UINT_PTR)GetPropW(host, L"NotNow.TileFrames") == frames, "motion=off: one jump, no glide frames");
    relayout(distinct, took);
    check(distinct == 2, "motion=off: the way back is one jump too");
}
