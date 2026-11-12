#pragma once
// Per-workspace wallpapers in the real shell on the isolated desktop (included by tests/integration.cpp): the layer appears
// inside the desktop host below the icons, follows the workspace with a 140 ms crossfade, shows Windows' wallpaper (hides)
// on a workspace without a picture, survives unrelated settings writes without flashing, and goes away with its config.
static void writeSolidBitmap(const std::wstring& path, unsigned char r, unsigned char g, unsigned char b) {
    const int side = 64;
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = side;
    info.biHeight = side;
    info.biPlanes = 1;
    info.biBitCount = 24;
    info.biSizeImage = side * side * 3;
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + info.biSizeImage;
    std::vector<unsigned char> pixels(info.biSizeImage);
    for (size_t i = 0; i < pixels.size(); i += 3) {
        pixels[i] = b;
        pixels[i + 1] = g;
        pixels[i + 2] = r;
    }
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written;
    WriteFile(f, &file, sizeof(file), &written, nullptr);
    WriteFile(f, &info, sizeof(info), &written, nullptr);
    WriteFile(f, pixels.data(), (DWORD)pixels.size(), &written, nullptr);
    CloseHandle(f);
}
static HWND wallpaperControl() { return FindWindowExW(HWND_MESSAGE, nullptr, L"NotNow.WallpaperControl", nullptr); }
static int wallpaperProp(const wchar_t* name) {
    auto control = wallpaperControl();
    return control ? (int)(INT_PTR)GetPropW(control, name) : -1;
}
static HWND wallpaperWindow() {
    auto progman = FindWindowW(L"Progman", nullptr);
    auto worker = progman ? FindWindowExW(progman, nullptr, L"WorkerW", nullptr) : nullptr;
    return worker ? FindWindowExW(worker, nullptr, L"NotNow.Wallpaper", nullptr) : nullptr;
}
// What the layer draws in the middle of the first monitor right now (it composes front and back pictures itself, and the
// shell runs in another process, so a GDI capture of a desktop DWM does not compose is not possible): CLR_INVALID = nothing.
static COLORREF wallpaperPixel() {
    auto control = wallpaperControl();
    return control ? (COLORREF)SendMessageW(control, WM_APP + 4, 0, 0) : CLR_INVALID;
}
static void wallpaperIntegration(HWND host, const std::wstring& config, const std::wstring& root) {
    auto red = root + L"\\wallpaper-red.bmp", blue = root + L"\\wallpaper-blue.bmp", missing = root + L"\\wallpaper-missing.bmp";
    writeSolidBitmap(red, 200, 30, 30);
    writeSolidBitmap(blue, 30, 30, 200);
    auto put = [&](const wchar_t* key, const std::wstring& value) { WritePrivateProfileStringW(L"wallpapers", key, value.empty() ? nullptr : value.c_str(), config.c_str()); };
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return (UINT_PTR)GetPropW(host, L"NotNow.CurrentSpace") == 1; }), "wallpaper test starts on workspace 1");
    check(wallpaperControl() == nullptr && wallpaperWindow() == nullptr, "no wallpaper layer without a [wallpapers] section");
    put(L"1", red);
    put(L"2", blue);
    put(L"4", missing);
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return wallpaperWindow() != nullptr; }), "wallpaper window is created inside the desktop host");
    auto layer = wallpaperWindow();
    wchar_t cls[64]{};
    GetClassNameW(GetParent(layer), cls, 64);
    check(!wcscmp(cls, L"WorkerW") && (GetWindowLongPtrW(layer, GWL_STYLE) & WS_CHILD), "the wallpaper window is a child of the WorkerW below the icons");
    // the layers stay at the bottom of their parent (one per monitor: only other layers may lie below this one)
    bool lowest = true;
    for (HWND below = GetWindow(layer, GW_HWNDNEXT); below && lowest; below = GetWindow(below, GW_HWNDNEXT)) {
        wchar_t name[64]{};
        GetClassNameW(below, name, 64);
        lowest = !wcscmp(name, L"NotNow.Wallpaper");
    }
    check(lowest, "the wallpaper window is the lowest child of its host");
    check(until([&] { return wallpaperProp(L"NotNow.Wallpaper.Front") == 1 && wallpaperProp(L"NotNow.Wallpaper.Amount") == 1000; }),
          "workspace 1 shows its picture after the load on the background thread");
    check(wallpaperProp(L"NotNow.Wallpaper.Images") == 1, "one picture is cached");
    auto sample = wallpaperPixel();
    check(sample != CLR_INVALID && GetRValue(sample) > 150 && GetBValue(sample) < 80, "workspace 1 draws the red picture");
    check(until([&] { return IsWindowVisible(layer) != FALSE; }), "the wallpaper window is visible for a workspace with a picture");
    // Switching to workspace 2 crossfades: sample the state until the fade ends. Posted, not sent: the core hides and shows
    // windows inside the switch, and a SendMessage returned only after the whole fade had run (seen: first sample at 1000).
    PostMessageW(host, EV_COMMAND, Workspace + 1, 0);
    bool partway = false;
    int samples = 0, lastFront = 0, lastBack = 0, lastAmount = 0;
    COLORREF lastMix = CLR_INVALID;
    ULONGLONG begun = GetTickCount64(), fadeEnded = 0;
    while (GetTickCount64() - begun < 8000) { // the suite slows the fade to ~2 s (NOTNOW_WALLPAPER_FADE_SPEED in integration.cpp)
        pump();
        int amount = wallpaperProp(L"NotNow.Wallpaper.Amount"), front = wallpaperProp(L"NotNow.Wallpaper.Front"), back = wallpaperProp(L"NotNow.Wallpaper.Back");
        if (front != lastFront || back != lastBack) ++samples; // counts state changes for the report below
        lastFront = front, lastBack = back, lastAmount = amount;
        if (front == 2 && back == 1 && amount > 0 && amount < 1000) {
            auto mix = wallpaperPixel(); // red fading to blue: both channels are in between
            lastMix = mix;
            if (mix != CLR_INVALID && GetRValue(mix) > 30 && GetRValue(mix) < 200 && GetBValue(mix) > 30 && GetBValue(mix) < 200) partway = true;
        }
        if (front == 2 && amount == 1000) {
            fadeEnded = GetTickCount64();
            break;
        }
        Sleep(2);
    }
    check(fadeEnded != 0, "workspace 2 ends up showing its own picture");
    if (!partway)
        std::wcerr << L"  crossfade: " << (fadeEnded ? fadeEnded - begun : 0) << L" ms, state changes " << samples << L", last front/back/amount "
                   << lastFront << L"/" << lastBack << L"/" << lastAmount << L", last mid pixel "
                   << (lastMix == CLR_INVALID ? -1 : (int)GetRValue(lastMix)) << L"," << (lastMix == CLR_INVALID ? -1 : (int)GetBValue(lastMix)) << std::endl;
    check(partway, "the switch crossfades through a state where both pictures are drawn");
    check(wallpaperProp(L"NotNow.Wallpaper.Images") == 2, "two pictures are cached after two workspaces");
    sample = wallpaperPixel();
    check(sample != CLR_INVALID && GetBValue(sample) > 150 && GetRValue(sample) < 80, "workspace 2 draws the blue picture after the fade");
    // Workspace 3 has no picture and no default: Windows' wallpaper shows (our window hides).
    SendMessageW(host, EV_COMMAND, Workspace + 2, 0);
    check(until([&] { return wallpaperProp(L"NotNow.Wallpaper.Front") == 0 && wallpaperProp(L"NotNow.Wallpaper.Coverage") == 0 && !IsWindowVisible(layer); }),
          "a workspace without a picture hides the layer so Windows' wallpaper shows");
    // Workspace 4 names a missing file: still Windows' wallpaper, no crash, and the core stays alive.
    SendMessageW(host, EV_COMMAND, Workspace + 3, 0);
    Sleep(300);
    pump();
    check(wallpaperProp(L"NotNow.Wallpaper.Front") == 0 && !IsWindowVisible(layer) && IsWindow(host), "an unreadable picture leaves Windows' wallpaper alone");
    // Back to workspace 1: the first picture is cached (no second decode needed) and returns.
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return wallpaperProp(L"NotNow.Wallpaper.Front") == 1 && wallpaperProp(L"NotNow.Wallpaper.Amount") == 1000 && IsWindowVisible(layer); }),
          "returning to workspace 1 shows its picture again");
    // An unrelated setting written to the INI reloads the config but must not restart the layer.
    WritePrivateProfileStringW(L"appearance", L"panelOpacity", L"87", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    Sleep(200);
    pump();
    check(wallpaperProp(L"NotNow.Wallpaper.Front") == 1 && wallpaperProp(L"NotNow.Wallpaper.Amount") == 1000 && wallpaperProp(L"NotNow.Wallpaper.Images") == 2,
          "unrelated settings do not flash or reload the wallpapers");
    WritePrivateProfileStringW(L"appearance", L"panelOpacity", nullptr, config.c_str());
    // A default covers every workspace without its own entry.
    put(L"default", blue);
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    SendMessageW(host, EV_COMMAND, Workspace + 2, 0);
    check(until([&] { return wallpaperProp(L"NotNow.Wallpaper.Front") > 0 && wallpaperProp(L"NotNow.Wallpaper.Amount") == 1000 && wallpaperWindow() && IsWindowVisible(wallpaperWindow()); }),
          "the default wallpaper is used by a workspace without its own");
    // Unloading the panel module while the layer is shown must end cleanly (the layer's thread is joined in Stop, and in shell mode
    // its windows are children of a window owned by the thread that waits).
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    check(until([&] { return wallpaperWindow() != nullptr && IsWindowVisible(wallpaperWindow()); }), "the layer is shown before the panel module unloads");
    WritePrivateProfileStringW(L"modules", L"panel", L"0", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return !hasModule(child.dwProcessId, L"panel.dll") && wallpaperControl() == nullptr && wallpaperWindow() == nullptr; }),
          "unloading the panel module ends the wallpaper layer without a hang");
    WritePrivateProfileStringW(L"modules", L"panel", L"1", config.c_str());
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return hasModule(child.dwProcessId, L"panel.dll") && wallpaperWindow() != nullptr; }), "the layer comes back with the panel module");
    // Removing the section removes the layer and leaves Windows' wallpaper.
    SendMessageW(host, EV_COMMAND, Workspace, 0);
    for (auto key : {L"1", L"2", L"4", L"default"}) put(key, L"");
    SendMessageW(host, EV_COMMAND, ReloadConfig, 0);
    check(until([&] { return wallpaperWindow() == nullptr; }), "removing [wallpapers] destroys the wallpaper windows");
    DeleteFileW(red.c_str());
    DeleteFileW(blue.c_str());
}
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
