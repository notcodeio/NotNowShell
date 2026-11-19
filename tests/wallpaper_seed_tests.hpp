#pragma once
// Unit checks for wallpaper_seed.hpp (7.11.2026): the hue of a picture (`palette=material`). NotNow's own per-workspace
// wallpapers are gone (20.11.2026): what the desktop shows is Windows' or Wallpaper Engine's picture, which a test cannot
// switch, so only `decode` is checked.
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
    auto blue = folder + L"\\blue.bmp", red = folder + L"\\red.bmp";
    check(writeSolidBmp(blue, 30, 110, 230) && writeSolidBmp(red, 220, 40, 40), "seed: test pictures written");

    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    auto blueSeed = wallpaperseed::decode(blue), redSeed = wallpaperseed::decode(red);
    if (com) CoUninitialize();
    auto apart = [](float a, float b) { float d = std::fabs(a - b); return std::min(d, 360.f - d); };
    check(blueSeed.valid && redSeed.valid && apart(blueSeed.hue, redSeed.hue) > 90.f, "seed: a blue and a red wallpaper give clearly different hues");

    DeleteFileW(blue.c_str());
    DeleteFileW(red.c_str());
    RemoveDirectoryW(folder.c_str());
}
