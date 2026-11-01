#pragma once
#include "ui_kit.hpp"
#include "glyphs.hpp"
#include "strings.hpp"

namespace fileui {
enum class Icon { Folder, File, Home, Desktop, Download, Picture, Music, Drive, Trash,
                  Back, Forward, Up, Plus, Close, Minimize, Maximize, Search, Copy, Cut, Paste, More, Details, Grid, List, Sort };
inline void icon(const ui::Canvas& canvas, render::Device& device, Icon kind, RECT box, D2D1_COLOR_F ink) {
    float scale = canvas.st.s, centerX = (box.left + box.right) * .5f, centerY = (box.top + box.bottom) * .5f;
    auto line = [&](float left, float top, float right, float bottom) {
        canvas.line(D2D1::Point2F(centerX + left * scale, centerY + top * scale),
                    D2D1::Point2F(centerX + right * scale, centerY + bottom * scale), ink, 1.5f * scale);
    };
    auto frame = [&](float left, float top, float right, float bottom, float radius = 2) {
        canvas.stroke(D2D1::RectF(centerX + left * scale, centerY + top * scale,
                                 centerX + right * scale, centerY + bottom * scale), radius, ink, 1.3f * scale);
    };
    switch (kind) {
        case Icon::Folder:
            glyphs::draw(canvas.rt, device.d2dFactory, glyphs::Kind::Files,
                         D2D1::RectF(centerX - 11 * scale, centerY - 11 * scale, centerX + 11 * scale, centerY + 11 * scale), scale, ink);
            break;
        case Icon::Back: case Icon::Forward: {
            float direction = kind == Icon::Back ? 1.f : -1.f;
            line(-6 * direction, 0, 6 * direction, 0);
            line(-6 * direction, 0, -1 * direction, -5);
            line(-6 * direction, 0, -1 * direction, 5);
            break;
        }
        case Icon::Up: line(0, -7, 0, 7); line(0, -7, -5, -2); line(0, -7, 5, -2); break;
        case Icon::Sort: // ⇅: up on the left, down on the right
            line(-4, -7, -4, 7); line(-4, -7, -8, -3); line(-4, -7, 0, -3);
            line(4, -7, 4, 7); line(4, 7, 0, 3); line(4, 7, 8, 3);
            break;
        case Icon::Download: line(0, -7, 0, 4); line(0, 4, -5, -1); line(0, 4, 5, -1); line(-7, 8, 7, 8); break;
        case Icon::Plus: line(-6, 0, 6, 0); line(0, -6, 0, 6); break;
        case Icon::Close: line(-4, -4, 4, 4); line(-4, 4, 4, -4); break;
        case Icon::Minimize: line(-5, 0, 5, 0); break;
        case Icon::Maximize: frame(-5, -5, 5, 5, 0); break;
        case Icon::Desktop: frame(-8, -6, 8, 5); line(0, 5, 0, 9); line(-4, 9, 4, 9); break;
        case Icon::Home: line(-8, -1, 0, -8); line(0, -8, 8, -1); frame(-6, -1, 6, 8); frame(-2, 2, 2, 8, 0); break;
        case Icon::Drive: frame(-8, -5, 8, 6); line(-7, 2, 7, 2); line(4, 4, 5, 4); break;
        case Icon::Search: frame(-7, -7, 4, 4, 6); line(3, 3, 8, 8); break;
        case Icon::Music: line(-2, 5, -2, -6); line(-2, -6, 7, -8); line(7, -8, 7, 3); frame(-7, 3, -2, 8, 3); frame(2, 1, 7, 6, 3); break;
        case Icon::Picture: frame(-8, -7, 8, 7); line(-7, 4, -1, -2); line(-1, -2, 3, 2); line(3, 2, 7, -1); break;
        case Icon::Trash: frame(-5, -4, 5, 8); line(-7, -6, 7, -6); line(-2, -8, 2, -8); line(-2, -1, -2, 5); line(2, -1, 2, 5); break;
        case Icon::Copy: frame(-6, -7, 4, 5); frame(-2, -3, 8, 9); break;
        case Icon::Cut: frame(-7, 2, -2, 7, 3); frame(2, 2, 7, 7, 3); line(-5, -8, 4, 3); line(5, -8, -4, 3); break;
        case Icon::Paste: frame(-6, -6, 6, 8); frame(-3, -8, 3, -4); break;
        case Icon::Details: frame(-8, -7, 8, 7); line(2, -7, 2, 7); break;
        case Icon::Grid:
            for (int row : {-7, 2}) for (int column : {-7, 2}) frame(column, row, column + 5, row + 5, 1);
            break;
        case Icon::List: for (int row : {-5, 0, 5}) { line(-7, row, -5, row); line(-1, row, 7, row); } break;
        case Icon::More: for (int offset : {-5, 0, 5}) frame((float)offset, 0, (float)offset + 1, 1, 1); break;
        case Icon::File: frame(-6, -8, 6, 8); line(-3, -2, 3, -2); line(-3, 2, 3, 2); line(-3, 5, 1, 5); break;
    }
}
// What an entry is, for its colour. Lightness and chroma come from the theme accent (so every palette keeps its mood), the
// hue is fixed per kind: folders amber, pictures violet, music pink, video purple, documents blue, archives coral, code teal.
enum class Kind { Folder, Image, Audio, Video, Document, Archive, Code, Program, Other };
inline Kind kindOf(const std::wstring& name, bool directory) {
    if (directory) return Kind::Folder;
    auto dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return Kind::Other;
    std::wstring ext = name.substr(dot + 1);
    for (auto& ch : ext) ch = (wchar_t)towlower(ch);
    auto in = [&](std::initializer_list<const wchar_t*> list) {
        for (auto item : list) if (ext == item) return true;
        return false;
    };
    if (in({L"png", L"jpg", L"jpeg", L"gif", L"bmp", L"webp", L"svg", L"ico", L"heic", L"tif", L"tiff"})) return Kind::Image;
    if (in({L"mp3", L"wav", L"flac", L"ogg", L"m4a", L"aac", L"opus", L"wma"})) return Kind::Audio;
    if (in({L"mp4", L"mkv", L"avi", L"mov", L"webm", L"wmv"})) return Kind::Video;
    if (in({L"txt", L"md", L"pdf", L"doc", L"docx", L"rtf", L"odt", L"xls", L"xlsx", L"csv", L"ppt", L"pptx", L"log"})) return Kind::Document;
    if (in({L"zip", L"rar", L"7z", L"tar", L"gz", L"xz", L"bz2", L"iso", L"cab"})) return Kind::Archive;
    if (in({L"cpp", L"hpp", L"c", L"h", L"cs", L"py", L"js", L"ts", L"json", L"xml", L"html", L"css", L"ps1", L"bat", L"cmd", L"sh", L"ini",
            L"yml", L"yaml", L"toml", L"java", L"rs", L"go", L"lua", L"kt"})) return Kind::Code;
    if (in({L"exe", L"msi", L"dll", L"lnk", L"appx", L"msix"})) return Kind::Program;
    return Kind::Other;
}
// Kind::Other has no colour of its own: the caller keeps its neutral ink.
inline COLORREF tint(const ui::Style& style, Kind kind) {
    static const float hues[] = {75.f, 320.f, 5.f, 295.f, 250.f, 40.f, 185.f, 145.f};
    auto accent = skin::toLch(style.accent);
    bool light = skin::isLight(style.bg);
    float lightness = light ? std::min(accent.l, 0.58f) : std::max(accent.l, 0.72f);
    return skin::fromLchClamped(lightness, std::max(accent.c, 0.09f), hues[std::min((int)kind, 7)]);
}
inline std::wstring size(ULONGLONG bytes) {
    bool ru = tr::russian();
    const wchar_t* units[] = {ru ? L"Б" : L"B", ru ? L"КБ" : L"KB", ru ? L"МБ" : L"MB", ru ? L"ГБ" : L"GB", ru ? L"ТБ" : L"TB"};
    double amount = (double)bytes;
    int unit = 0;
    while (amount >= 1024 && unit < 4) { amount /= 1024; ++unit; }
    wchar_t text[64];
    if (unit) {
        swprintf(text, 64, L"%.1f %s", amount, units[unit]);
        if (ru)
            for (auto& ch : text)
                if (ch == L'.') ch = L',';
    }
    else swprintf(text, 64, L"%llu %s", bytes, units[0]);
    return text;
}
inline std::wstring date(FILETIME modified) {
    FILETIME local{};
    SYSTEMTIME time{};
    if (!FileTimeToLocalFileTime(&modified, &local) || !FileTimeToSystemTime(&local, &time)) return L"—";
    wchar_t text[64];
    swprintf(text, 64, L"%02d.%02d.%04d  %02d:%02d", time.wDay, time.wMonth, time.wYear, time.wHour, time.wMinute);
    return text;
}
struct Layout {
    int width = 0, height = 0, sidebar = 0, right = 0, top = 0, bottom = 0;
    RECT list{}, address{}, search{};
    void set(int clientWidth, int clientHeight, int dpi, bool details, bool grid = false) {
        auto px = [&](int value) { return MulDiv(value, dpi, 96); };
        width = clientWidth; height = clientHeight;
        sidebar = px(194);
        right = width - ((details && width >= px(1080)) ? px(272) : 0);
        top = grid ? px(206) : px(232); bottom = std::max(top, height - px(34)); // the grid has no column header row
        list = {sidebar + px(16), top, right - px(16), bottom};
        search = {width - px(230), px(57), width - px(20), px(85)};
        address = {px(146), px(57), search.left - px(56), px(85)};
    }
};
}
