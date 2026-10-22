// Manual QA: shows the Shellarchy popup menu (and its submenu) without the shell. Usage: menu-preview.exe config.ini x y [bottom]
#include "../src/common.hpp"
#include "../src/ui_menu.hpp"
#include "../src/strings.hpp"
int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring config = argc > 1 ? argv[1] : L"shellarchy.ini";
    POINT at{argc > 2 ? _wtoi(argv[2]) : 200, argc > 3 ? _wtoi(argv[3]) : 200};
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MenuPreviewOwner";
    RegisterClassW(&wc);
    HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"MenuPreviewOwner", L"owner", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    render::Device device;
    ui::Style style;
    style.init(config.c_str(), (int)GetDpiForWindow(owner));
    tr::setLanguage(ini(config.c_str(), L"ui", L"language", L"auto"));
    auto item = [](int id, tr::Id label, glyphs::Kind g = glyphs::Kind::None) {
        ui::MenuItem e; e.id = id; e.label = tr::get(label); e.glyph = g; return e; };
    ui::MenuItem layout = item(0, tr::MenuLayout);
    layout.sub = {item(11, tr::MenuLayoutMaster), item(12, tr::MenuLayoutGrid), item(13, tr::MenuLayoutColumns), item(14, tr::MenuLayoutMonocle)};
    ui::MenuItem quit = item(99, tr::MenuQuit); quit.danger = true;
    std::vector<ui::MenuItem> items = {item(1, tr::MenuLaunch), item(2, tr::MenuTilingPause), layout, ui::MenuItem::line(),
        item(3, tr::MenuFiles, glyphs::Kind::Files), item(4, tr::MenuSound, glyphs::Kind::Sound), item(5, tr::MenuNetwork, glyphs::Kind::Network),
        item(6, tr::MenuPower, glyphs::Kind::Power), item(7, tr::MenuScreenshot), item(8, tr::MenuSettings, glyphs::Kind::Settings),
        ui::MenuItem::line(), item(9, tr::MenuRestoreExplorer), quit};
    ui::MenuPlacement where;
    where.at = at;
    int id = ui::popup(device, style, owner, items, where);
    wchar_t text[64];
    wsprintfW(text, L"%d", id);
    MessageBoxW(nullptr, text, L"menu result", MB_OK);
    return 0;
}
