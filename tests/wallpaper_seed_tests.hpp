#pragma once
// Unit checks for wallpaper_seed.hpp (7.11.2026): `palette=material` follows NotNow's own per-workspace wallpaper.
// Works in a temporary folder; LOCALAPPDATA points there while the checks run, so the real colour cache is never touched.
#include "../src/wallpaper_seed.hpp"
#include <cstdio>

static bool writeSolidBmp(const std::wstring& path, BYTE red, BYTE green, BYTE blue) {
    const int width = 32, height = 18, row = width * 3;
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = width;
    info.biHeight = height;
    info.biPlanes = 1;
    info.biBitCount = 24;
    info.biSizeImage = row * height;
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + info.biSizeImage;
    std::vector<BYTE> pixels(info.biSizeImage);
    for (int i = 0; i < width * height; ++i) {
        pixels[i * 3] = blue;
        pixels[i * 3 + 1] = green;
        pixels[i * 3 + 2] = red;
    }
    auto out = _wfopen(path.c_str(), L"wb");
    if (!out) return false;
    fwrite(&file, sizeof(file), 1, out);
    fwrite(&info, sizeof(info), 1, out);
    fwrite(pixels.data(), 1, pixels.size(), out);
    fclose(out);
    return true;
}

template <class Check> void runWallpaperSeedTests(Check check) {
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    auto folder = std::wstring(temp) + L"notnow-seed-test-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(folder.c_str(), nullptr);
    auto ini = folder + L"\\seed.ini", blue = folder + L"\\blue.bmp", red = folder + L"\\red.bmp";
    check(writeSolidBmp(blue, 30, 110, 230) && writeSolidBmp(red, 220, 40, 40), "seed: test pictures written");

    check(wallpaperseed::ownPath(ini.c_str(), 0).empty(), "seed: no [wallpapers] entry means no own wallpaper");
    WritePrivateProfileStringW(L"wallpapers", L"default", (L"  \"" + blue + L"\"  ").c_str(), ini.c_str());
    WritePrivateProfileStringW(L"wallpapers", L"2", red.c_str(), ini.c_str());
    check(wallpaperseed::ownPath(ini.c_str(), 0) == blue, "seed: a workspace without its own picture uses default= (quotes and spaces dropped)");
    check(wallpaperseed::ownPath(ini.c_str(), 1) == red, "seed: workspace 2 uses its own picture");
    WritePrivateProfileStringW(L"wallpapers", L"3", (folder + L"\\missing.png").c_str(), ini.c_str());
    check(wallpaperseed::ownPath(ini.c_str(), 2).empty(), "seed: a missing picture is not followed (the desktop shows Windows' wallpaper)");
    WritePrivateProfileStringW(L"wallpapers", L"3", nullptr, ini.c_str());

    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    auto blueSeed = wallpaperseed::decode(blue), redSeed = wallpaperseed::decode(red);
    if (com) CoUninitialize();
    auto apart = [](float a, float b) { float d = std::fabs(a - b); return std::min(d, 360.f - d); };
    check(blueSeed.valid && redSeed.valid && apart(blueSeed.hue, redSeed.hue) > 90.f, "seed: a blue and a red wallpaper give clearly different hues");

    // refresh() writes the cache under LOCALAPPDATA: point it at the test folder.
    wchar_t saved[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", saved, MAX_PATH);
    SetEnvironmentVariableW(L"LOCALAPPDATA", folder.c_str());
    SetEnvironmentVariableW(L"NOTNOW_FAKE_NO_ENGINE", L"1"); // the owner's PC runs Wallpaper Engine, whose picture would win
    {
        check(wallpaperseed::refresh(ini.c_str(), 0), "seed: the first look at workspace 1 sets the colours");
        check(apart(skin::readSeed().hue, blueSeed.hue) < 1.f, "seed: workspace 1 takes the hue of its (default) wallpaper");
        check(!wallpaperseed::refresh(ini.c_str(), 0), "seed: the same picture again changes nothing (no reload)");
        check(wallpaperseed::refresh(ini.c_str(), 1) && apart(skin::readSeed().hue, redSeed.hue) < 1.f,
              "seed: switching to workspace 2 follows its own wallpaper");
        check(wallpaperseed::refresh(ini.c_str(), 0) && apart(skin::readSeed().hue, blueSeed.hue) < 1.f,
              "seed: switching back uses the remembered hue");
    }
    SetEnvironmentVariableW(L"NOTNOW_FAKE_NO_ENGINE", nullptr);
    SetEnvironmentVariableW(L"LOCALAPPDATA", saved);
    DeleteFileW((folder + L"\\NotNow\\wallpaper-seed.ini").c_str());
    RemoveDirectoryW((folder + L"\\NotNow").c_str());
    DeleteFileW(ini.c_str());
    DeleteFileW(blue.c_str());
    DeleteFileW(red.c_str());
    RemoveDirectoryW(folder.c_str());
}
