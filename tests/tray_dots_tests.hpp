#pragma once
#include "../src/tray_dots.hpp"
#include "../src/icon_pixels.hpp"
#include <vector>
template<class Check> void runTrayDotsTests(Check check) {
    using namespace traydots;
    Watch w;
    check(!lit(w), "tray dot: an icon never seen has no dot");
    see(w, 7, false);
    check(!lit(w), "tray dot: the first picture is the quiet one");
    see(w, 7, false);
    check(!lit(w), "tray dot: the same picture again is still quiet");
    see(w, 9, false);
    check(lit(w), "tray dot: another picture lights the dot");
    see(w, 7, false);
    check(!lit(w), "tray dot: back to the quiet picture, the dot goes out");
    Watch started; // a program that starts with unread messages: its first picture already has the badge
    see(started, 5, true);
    check(lit(started), "tray dot: a red badge lights the dot at once, no quiet picture needed");
    see(started, 6, false);
    check(!lit(started), "tray dot: the first picture without a badge becomes the quiet one");
    see(started, 5, true);
    check(lit(started), "tray dot: the badge comes back, the dot too");
    const uint8_t a[] = {1, 2, 3, 4}, b[] = {1, 2, 3, 5};
    check(hash(a, 4) == hash(a, 4) && hash(a, 4) != hash(b, 4), "tray dot: the picture hash tells pictures apart");
    // 10x10 pixels (BGRA): a blue icon, the same with a 3x3 red badge, and an icon that is red as a whole.
    std::vector<uint8_t> blue(400), badged, red(400);
    for (size_t i = 0; i < 100; ++i) { blue[i * 4] = 220; blue[i * 4 + 1] = 120; blue[i * 4 + 2] = 20; blue[i * 4 + 3] = 255; red[i * 4 + 2] = 230; red[i * 4 + 3] = 255; }
    badged = blue;
    for (size_t y = 0; y < 3; ++y)
        for (size_t x = 0; x < 3; ++x) { auto p = &badged[(y * 10 + x) * 4]; p[0] = 30; p[1] = 30; p[2] = 230; }
    check(!redBadge(blue.data(), 100) && redBadge(badged.data(), 100), "tray dot: a small red patch is a badge, a plain icon is not");
    check(!redBadge(red.data(), 100), "tray dot: an icon that is red all over is a logo, not a badge");
    check(property(L"C:\\Apps\\Telegram.EXE") == L"NotNow.TrayDot.telegram.exe" && property(L"Telegram.exe") == L"NotNow.TrayDot.telegram.exe",
          "tray dot: the property is named after the program, in lower case, path or bare name alike");
    check(property(L"").empty() && property(L"C:\\Apps\\").empty(), "tray dot: no program name, no property");
    // Crisp icon sizes (icon_pixels.hpp): a size close to a real icon size lands on it, others stay as asked.
    check(iconpixels::crispSize(25) == 24 && iconpixels::crispSize(30) == 32 && iconpixels::crispSize(35) == 32 && iconpixels::crispSize(60) == 64 &&
              iconpixels::crispSize(16) == 16 && iconpixels::crispSize(32) == 32 && iconpixels::crispSize(48) == 48,
          "icon size: 125/150/175/300 % scales draw icons at 24/32/32/64 px, where Windows has a real image");
    check(iconpixels::crispSize(20) == 20 && iconpixels::crispSize(36) == 36 && iconpixels::crispSize(40) == 40 && iconpixels::crispSize(100) == 100,
          "icon size: a size far from any real image is left as asked (never shrunk or grown by more than a tenth)");
}
