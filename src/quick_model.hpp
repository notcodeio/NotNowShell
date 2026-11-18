#pragma once
// Pure logic of the quick settings panel and the notification centre (NotNowQuick.exe): calendar grid, the notification
// history file, night light colour maths. No Win32 calls except the UTF-8 conversion, so the unit tests cover it.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "strings.hpp"
namespace quick {
// ---- Calendar ----------------------------------------------------------------------------------------------------------
namespace cal {
inline bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
inline int daysIn(int y, int m) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leap(y) ? 29 : days[std::clamp(m, 1, 12) - 1];
}
// 0 = Monday ... 6 = Sunday (Sakamoto).
inline int weekday(int y, int m, int d) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) --y;
    int sunday0 = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; // 0 = Sunday
    return (sunday0 + 6) % 7;
}
inline void shift(int& y, int& m, int delta) {
    int index = y * 12 + (m - 1) + delta;
    y = std::clamp(index / 12, 1601, 9999);
    m = index % 12 + 1;
    if (m < 1) m += 12;
}
struct Cell {
    int year = 0, month = 0, day = 0;
    bool inMonth = false;
};
// Six weeks of seven days starting on `firstDay` (0 = Monday ... 6 = Sunday); the days around the month are filled in.
inline std::vector<Cell> grid(int y, int m, int firstDay) {
    std::vector<Cell> cells;
    int lead = (weekday(y, m, 1) - firstDay + 7) % 7;
    int py = y, pm = m;
    shift(py, pm, -1);
    int previous = daysIn(py, pm);
    for (int i = 0; i < lead; ++i) cells.push_back({py, pm, previous - lead + 1 + i, false});
    for (int d = 1; d <= daysIn(y, m); ++d) cells.push_back({y, m, d, true});
    int ny = y, nm = m;
    shift(ny, nm, 1);
    for (int d = 1; cells.size() < 42; ++d) cells.push_back({ny, nm, d, false});
    return cells;
}
} // namespace cal
// ---- Notification history ------------------------------------------------------------------------------------------------
// One line per notification in `<ini>.notifications.log`, UTF-8: "<FILETIME>\t<exe>\t<title>\t<text>[\t<launch>]". The tray appends,
// the centre reads, clears and deletes. Tabs and line breaks inside the fields become spaces. `launch` (R62, notice_app.hpp) names
// the program that sent it ("exe:<path>" or "aumid:<id>"); lines written before it, and notifications of a program that cannot be
// named, end after the text and are read as having no launch.
struct Entry {
    unsigned long long time = 0; // FILETIME (100 ns since 1601)
    std::wstring app, title, text, launch;
    std::string raw; // the exact line, to delete one entry
};
inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}
inline std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring out(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n);
    return out;
}
inline std::wstring flat(const std::wstring& text, size_t limit) {
    std::wstring out;
    for (auto c : text) out += (c == L'\t' || c == L'\r' || c == L'\n') ? L' ' : c;
    if (out.size() > limit) out.resize(limit);
    return out;
}
inline std::string formatLine(unsigned long long time, const std::wstring& app, const std::wstring& title, const std::wstring& text,
                              const std::wstring& launch = L"") {
    auto line = std::to_string(time) + "\t" + utf8(flat(app, 64)) + "\t" + utf8(flat(title, 120)) + "\t" + utf8(flat(text, 400));
    if (!launch.empty()) line += "\t" + utf8(flat(launch, 520));
    return line;
}
inline bool parseLine(const std::string& line, Entry& entry) {
    size_t a = line.find('\t');
    if (a == std::string::npos || a == 0) return false;
    size_t b = line.find('\t', a + 1), c = b == std::string::npos ? b : line.find('\t', b + 1);
    if (b == std::string::npos || c == std::string::npos) return false;
    for (size_t i = 0; i < a; ++i)
        if (line[i] < '0' || line[i] > '9') return false;
    entry.time = std::strtoull(line.substr(0, a).c_str(), nullptr, 10);
    entry.app = wide(line.substr(a + 1, b - a - 1));
    entry.title = wide(line.substr(b + 1, c - b - 1));
    size_t d = line.find('\t', c + 1);
    entry.text = wide(line.substr(c + 1, d == std::string::npos ? std::string::npos : d - c - 1));
    entry.launch = d == std::string::npos ? L"" : wide(line.substr(d + 1));
    entry.raw = line;
    return true;
}
// Newest first, at most `limit` entries; damaged lines are skipped.
inline std::vector<Entry> parseAll(const std::string& bytes, size_t limit) {
    std::vector<Entry> entries;
    size_t at = 0;
    while (at < bytes.size()) {
        size_t end = bytes.find('\n', at);
        if (end == std::string::npos) end = bytes.size();
        auto line = bytes.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Entry entry;
        if (parseLine(line, entry)) entries.push_back(std::move(entry));
        at = end + 1;
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& x, const Entry& y) { return x.time > y.time; });
    if (entries.size() > limit) entries.resize(limit);
    return entries;
}
// "discord.exe" -> "Discord".
inline std::wstring prettyApp(std::wstring exe) {
    if (exe.size() > 4 && !_wcsicmp(exe.c_str() + exe.size() - 4, L".exe")) exe.resize(exe.size() - 4);
    if (!exe.empty()) exe[0] = (wchar_t)towupper(exe[0]);
    return exe;
}
inline std::wstring ageText(unsigned long long now, unsigned long long then, bool russian) {
    if (then == 0 || now < then) return L"";
    unsigned long long seconds = (now - then) / 10000000ull;
    auto number = [](unsigned long long n) { return std::to_wstring(n); };
    if (seconds < 60) return russian ? L"сейчас" : tr::translate(L"now");
    if (seconds < 3600) return number(seconds / 60) + (russian ? L" мин" : tr::translate(L" min"));
    if (seconds < 86400) return number(seconds / 3600) + (russian ? L" ч" : tr::translate(L" h"));
    return number(seconds / 86400) + (russian ? L" дн" : tr::translate(L" d"));
}
// ---- Night light ---------------------------------------------------------------------------------------------------------
// Colour temperature (Kelvin) to channel multipliers 0..1 (Tanner Helland's fit), never darker than half so that the
// driver accepts the gamma ramp.
inline void nightMultipliers(int kelvin, float& r, float& g, float& b) {
    double t = std::clamp(kelvin, 1900, 6500) / 100.0;
    double red = 255, green, blue;
    if (t > 66) {
        red = 329.698727446 * std::pow(t - 60, -0.1332047592);
        green = 288.1221695283 * std::pow(t - 60, -0.0755148492);
    } else
        green = 99.4708025861 * std::log(t) - 161.1195681661;
    blue = t >= 66 ? 255 : t <= 19 ? 0 : 138.5177312231 * std::log(t - 10) - 305.0447927307;
    auto unit = [](double v) { return (float)std::clamp(v, 0.0, 255.0) / 255.f; };
    r = std::max(unit(red), .5f);
    g = std::max(unit(green), .5f);
    b = std::max(unit(blue), .5f);
}
// ---- Monitors of the Display page ------------------------------------------------------------------------------------------
namespace screens {
// "\\.\DISPLAY2" -> 2, the number Windows gives the screen; 0 when the name has no number.
inline int number(const std::wstring& gdiName) {
    size_t at = gdiName.find_last_not_of(L"0123456789");
    if (at == std::wstring::npos || at + 1 >= gdiName.size()) return 0;
    return _wtoi(gdiName.c_str() + at + 1);
}
// The device instance of a monitor from its interface path:
// "\\?\DISPLAY#BOE0867#4&2c&0&UID8388688#{e6f07b5f-...}" -> "DISPLAY\BOE0867\4&2c&0&UID8388688".
inline std::wstring instanceOfPath(const std::wstring& path) {
    std::wstring out = path;
    if (out.rfind(L"\\\\?\\", 0) == 0) out.erase(0, 4);
    size_t guid = out.find(L"#{");
    if (guid != std::wstring::npos) out.resize(guid);
    for (auto& c : out)
        if (c == L'#') c = L'\\';
    return out;
}
// WMI names a monitor by its device instance plus "_0" (WmiMonitorBrightness.InstanceName): does it belong to this path?
inline bool sameMonitor(const std::wstring& wmiInstance, const std::wstring& path) {
    auto instance = instanceOfPath(path);
    if (instance.empty() || wmiInstance.size() < instance.size()) return false;
    if (_wcsnicmp(wmiInstance.c_str(), instance.c_str(), instance.size())) return false;
    return wmiInstance.size() == instance.size() || wmiInstance[instance.size()] == L'_';
}
// A raw DDC/CI value in [low, high] as percent and back.
inline int percentOf(unsigned long low, unsigned long current, unsigned long high) {
    if (high <= low) return -1;
    current = std::clamp(current, low, high);
    return (int)((current - low) * 100 / (high - low));
}
inline unsigned long rawOf(int percent, unsigned long low, unsigned long high) {
    return low + (unsigned long)std::clamp(percent, 0, 100) * (high - low) / 100;
}
// Scale ("Make everything bigger"). Windows keeps it per monitor as a step relative to the recommended one: the display
// configuration answers (minimum, current, maximum) in steps of this list, where the minimum always lands on 100 %.
constexpr int ScaleSteps[] = {100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};
constexpr int ScaleStepCount = (int)(sizeof(ScaleSteps) / sizeof(ScaleSteps[0]));
inline int recommendedStep(int minimum) { return std::clamp(-minimum, 0, ScaleStepCount - 1); }
// The current scale in percent, -1 when the answer makes no sense.
inline int scalePercent(int minimum, int current) {
    int at = recommendedStep(minimum) + current;
    return minimum <= 0 && at >= 0 && at < ScaleStepCount ? ScaleSteps[at] : -1;
}
inline int recommendedScale(int minimum) { return ScaleSteps[recommendedStep(minimum)]; }
// The scales the monitor allows, smallest first.
inline std::vector<int> scaleChoices(int minimum, int maximum) {
    std::vector<int> out;
    int last = std::min(recommendedStep(minimum) + maximum, ScaleStepCount - 1);
    for (int i = 0; i <= last; ++i) out.push_back(ScaleSteps[i]);
    return out;
}
// What to send for `percent`: the step relative to the recommended one; false for a scale that is not in the list.
inline bool scaleRelative(int percent, int minimum, int& relative) {
    for (int i = 0; i < ScaleStepCount; ++i)
        if (ScaleSteps[i] == percent) {
            relative = i - recommendedStep(minimum);
            return true;
        }
    return false;
}
struct Size {
    int width = 0, height = 0;
    bool operator==(const Size& o) const { return width == o.width && height == o.height; }
};
// The resolutions of a monitor's mode list, largest first, each once (refresh rates and colour depths fold together).
inline std::vector<Size> uniqueSizes(std::vector<Size> modes) {
    modes.erase(std::remove_if(modes.begin(), modes.end(), [](const Size& s) { return s.width < 640 || s.height < 480; }), modes.end());
    std::sort(modes.begin(), modes.end(), [](const Size& a, const Size& b) {
        return a.width != b.width ? a.width > b.width : a.height > b.height;
    });
    modes.erase(std::unique(modes.begin(), modes.end()), modes.end());
    return modes;
}
// ---- Night light per monitor ([night] section) -------------------------------------------------------------------------
// A monitor that takes colour gains over DDC/CI (VCP 0x16/0x18/0x1A) is warmed by the monitor itself: its own red/green/blue
// gains scaled by the night multipliers. Its gains and colour preset (0x14) from before are kept in the INI while it is warm
// and given back when the light goes off. The INI key of a monitor is its device instance with '\' as '_' (stable across
// reboots and ports of the same cable).
inline std::wstring nightKey(const std::wstring& devicePath) {
    auto key = instanceOfPath(devicePath);
    for (auto& c : key)
        if (c == L'\\' || c == L'=' || c == L'[' || c == L']' || c == L';') c = L'_';
    return key;
}
struct NightSetting {
    bool on = false;
    int kelvin = 3400;
};
// "1,3400" -> on at 3400 K; anything else -> `fallback`.
inline NightSetting parseNight(const std::wstring& text, NightSetting fallback) {
    auto comma = text.find(L',');
    if (comma == std::wstring::npos || comma == 0) return fallback;
    auto flag = text.substr(0, comma);
    if (flag != L"0" && flag != L"1") return fallback;
    wchar_t* end = nullptr;
    long kelvin = std::wcstol(text.c_str() + comma + 1, &end, 10);
    if (!end || *end || kelvin <= 0) return fallback;
    return {flag == L"1", std::clamp((int)kelvin, 2000, 6000)};
}
inline std::wstring formatNight(const NightSetting& s) { return std::wstring(s.on ? L"1," : L"0,") + std::to_wstring(std::clamp(s.kelvin, 2000, 6000)); }
// The monitor's own colour setting before we touched it.
struct Gains {
    int red = -1, green = -1, blue = -1, preset = -1; // -1: not known
    bool known() const { return red >= 0 && green >= 0 && blue >= 0; }
};
inline std::wstring formatGains(const Gains& g) {
    return std::to_wstring(g.red) + L"," + std::to_wstring(g.green) + L"," + std::to_wstring(g.blue) + L"," + std::to_wstring(g.preset);
}
inline bool parseGains(const std::wstring& text, Gains& out) {
    int values[4]{};
    size_t at = 0;
    for (int i = 0; i < 4; ++i) {
        size_t comma = text.find(L',', at);
        auto part = text.substr(at, comma == std::wstring::npos ? std::wstring::npos : comma - at);
        if (part.empty()) return false;
        wchar_t* end = nullptr;
        long value = std::wcstol(part.c_str(), &end, 10);
        if (!end || *end || value < -1 || value > 65535) return false;
        values[i] = (int)value;
        if ((comma == std::wstring::npos) != (i == 3)) return false; // exactly four numbers
        if (comma != std::wstring::npos) at = comma + 1;
    }
    Gains g{values[0], values[1], values[2], values[3]};
    if (!g.known()) return false;
    out = g;
    return true;
}
// The warm gains: each of the monitor's own gains times the night multiplier of its channel (red stays, blue drops most).
inline Gains warmGains(const Gains& original, int kelvin) {
    float r = 1, g = 1, b = 1;
    nightMultipliers(kelvin, r, g, b);
    auto scale = [](int value, float k) { return std::max(0, (int)std::lround(value * k)); };
    return {scale(original.red, r), scale(original.green, g), scale(original.blue, b), original.preset};
}
constexpr int UserColourPreset = 0x0B; // MCCS "User 1": the mode in which a monitor takes its colour gains
// "SDR content brightness" (HDR on): Windows keeps an SDR white level where 1000 = 80 nits; its own slider runs 0..100 over
// 1000..6000 (80..480 nits) in steps of 50.
inline int sdrPercentOf(unsigned long level) { return std::clamp(((int)std::min<unsigned long>(level, 100000) - 1000 + 25) / 50, 0, 100); }
inline unsigned long sdrLevelOf(int percent) { return 1000ul + (unsigned long)std::clamp(percent, 0, 100) * 50ul; }
// One entry of a monitor's mode list: the size (own orientation) and the refresh rate in Hz.
struct Mode {
    Size size;
    int hz = 0;
};
// The refresh rates the monitor offers at `size`, highest first, each once ("0" and "1" mean "the hardware default": left out).
inline std::vector<int> ratesAt(const std::vector<Mode>& modes, Size size) {
    std::vector<int> out;
    for (auto& m : modes)
        if (m.size == size && m.hz > 1) out.push_back(m.hz);
    std::sort(out.begin(), out.end(), [](int a, int b) { return a > b; });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}
// Turning a screen a quarter (0 = landscape, 1 = portrait, 2 = landscape flipped, 3 = portrait flipped, like DMDO_*):
// the desktop size swaps its sides when the turn changes between landscape and portrait.
inline Size rotatedSize(Size size, int from, int to) {
    if ((from & 1) != (to & 1)) std::swap(size.width, size.height);
    return size;
}
} // namespace screens
// ---- Colour filter and the one colour matrix ([quick] colorFilter=none|gray|invert) -------------------------------------
// The Magnification API takes one 5x5 matrix for the whole screen, in row-vector form: out[j] = sum over i of in[i] * m[i][j],
// with in = (r, g, b, a, 1); row 4 adds a constant. The filter and the night light are two such matrices; the screen gets their
// product, the filter first and the warmth over it, so a grey screen is a warm grey and both work together.
enum Filter { FilterNone = 0, FilterGray = 1, FilterInvert = 2 };
constexpr int FilterCount = 3;
inline const wchar_t* filterName(int filter) {
    return filter == FilterGray ? L"gray" : filter == FilterInvert ? L"invert" : L"none";
}
inline int filterOf(const std::wstring& name) {
    if (!_wcsicmp(name.c_str(), L"gray") || !_wcsicmp(name.c_str(), L"grey")) return FilterGray;
    if (!_wcsicmp(name.c_str(), L"invert")) return FilterInvert;
    return FilterNone;
}
struct Matrix {
    float m[5][5];
};
inline Matrix identityMatrix() {
    Matrix out{};
    for (int i = 0; i < 5; ++i) out.m[i][i] = 1.f;
    return out;
}
// `a` applied first, then `b`.
inline Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j)
            for (int k = 0; k < 5; ++k) out.m[i][j] += a.m[i][k] * b.m[k][j];
    return out;
}
inline Matrix filterMatrix(int filter) {
    Matrix out = identityMatrix();
    if (filter == FilterGray) { // the luminance of sRGB (Rec. 709) on all three channels
        const float weight[3] = {.2126f, .7152f, .0722f};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) out.m[i][j] = weight[i];
    } else if (filter == FilterInvert) {
        for (int i = 0; i < 3; ++i) {
            out.m[i][i] = -1.f;
            out.m[4][i] = 1.f;
        }
    }
    return out;
}
inline Matrix nightMatrix(bool on, int kelvin) {
    Matrix out = identityMatrix();
    if (on) nightMultipliers(kelvin, out.m[0][0], out.m[1][1], out.m[2][2]);
    return out;
}
inline Matrix colorMatrix(bool night, int kelvin, int filter) { return multiply(filterMatrix(filter), nightMatrix(night, kelvin)); }
// One colour through the matrix (alpha 1), for the tests.
inline void transform(const Matrix& matrix, const float in[3], float out[3]) {
    const float v[5] = {in[0], in[1], in[2], 1.f, 1.f};
    for (int j = 0; j < 3; ++j) {
        out[j] = 0.f;
        for (int i = 0; i < 5; ++i) out[j] += v[i] * matrix.m[i][j];
    }
}
// The warmth slider of the Display page: 0 = 6000 K (barely warm) .. 1 = 2000 K (warmest), in steps of 100 K.
inline int kelvinOfWarmth(float warmth) {
    int kelvin = 6000 - (int)std::lround(std::clamp(warmth, 0.f, 1.f) * 4000.f);
    return std::clamp((kelvin + 50) / 100 * 100, 2000, 6000);
}
inline float warmthOfKelvin(int kelvin) { return (6000 - std::clamp(kelvin, 2000, 6000)) / 4000.f; }
// ---- Which sliders and tiles the user keeps in quick settings ([quick] sliders= / tiles=, comma-separated names) --------------
namespace shown {
// A missing key shows everything; a present key shows exactly the listed names (unknown names are ignored, an empty value hides all).
inline unsigned mask(const std::wstring& text, bool present, const wchar_t* const* names, int count) {
    if (!present) return (1u << count) - 1;
    unsigned bits = 0;
    size_t from = 0;
    while (from <= text.size()) {
        size_t to = text.find(L',', from);
        if (to == std::wstring::npos) to = text.size();
        std::wstring word = text.substr(from, to - from);
        while (!word.empty() && iswspace(word.front())) word.erase(word.begin());
        while (!word.empty() && iswspace(word.back())) word.pop_back();
        for (int i = 0; i < count; ++i)
            if (_wcsicmp(word.c_str(), names[i]) == 0) bits |= 1u << i;
        from = to + 1;
    }
    return bits;
}
// The listed names in the listed order (a name twice counts once); a missing key means every name in its canonical order.
inline std::vector<int> order(const std::wstring& text, bool present, const wchar_t* const* names, int count) {
    std::vector<int> out;
    if (!present) {
        for (int i = 0; i < count; ++i) out.push_back(i);
        return out;
    }
    size_t from = 0;
    while (from <= text.size()) {
        size_t to = text.find(L',', from);
        if (to == std::wstring::npos) to = text.size();
        std::wstring word = text.substr(from, to - from);
        while (!word.empty() && iswspace(word.front())) word.erase(word.begin());
        while (!word.empty() && iswspace(word.back())) word.pop_back();
        for (int i = 0; i < count; ++i)
            if (_wcsicmp(word.c_str(), names[i]) == 0 && std::find(out.begin(), out.end(), i) == out.end()) out.push_back(i);
        from = to + 1;
    }
    return out;
}
inline std::wstring joinOrder(const std::vector<int>& indices, const wchar_t* const* names, int count) {
    std::wstring out;
    for (int i : indices)
        if (i >= 0 && i < count) out += (out.empty() ? L"" : L",") + std::wstring(names[i]);
    return out;
}
inline std::wstring join(unsigned bits, const wchar_t* const* names, int count) {
    std::wstring out;
    for (int i = 0; i < count; ++i)
        if (bits & (1u << i)) out += (out.empty() ? L"" : L",") + std::wstring(names[i]);
    return out;
}
} // namespace shown
} // namespace quick
