#pragma once
// Pure helpers of the volume mixer (no COM, no windows): grouping keys, display names, slider maths.
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string>
namespace mixer {
inline std::wstring lower(std::wstring text) {
    for (auto& c : text) c = (wchar_t)towlower(c);
    return text;
}
// All audio sessions of one program (Chrome opens several) share one slider: the key is its lower-case image path.
// System sounds have no process and use the fixed key "system". Returns "" for a session that cannot be shown.
inline std::wstring groupKey(const std::wstring& imagePath, bool systemSounds) {
    if (systemSounds) return L"system";
    return lower(imagePath);
}
// "C:\Apps\spotify.exe" -> "Spotify". Used when neither the session nor the file version names the program.
inline std::wstring nameFromPath(const std::wstring& path) {
    auto slash = path.find_last_of(L"\\/");
    std::wstring file = slash == std::wstring::npos ? path : path.substr(slash + 1);
    auto dot = file.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) file.resize(dot);
    if (!file.empty()) file[0] = (wchar_t)towupper(file[0]);
    return file;
}
// Session names such as "@%SystemRoot%\System32\AudioSrv.Dll,-202" are resource references, not text.
inline bool resourceReference(const std::wstring& name) {
    return !name.empty() && name[0] == L'@';
}
inline std::wstring chooseName(const std::wstring& sessionName, const std::wstring& description, const std::wstring& product,
                               const std::wstring& path) {
    for (const auto* name : {&sessionName, &description, &product})
        if (!name->empty() && !resourceReference(*name)) return *name;
    return nameFromPath(path);
}
inline int percent(float level) {
    return (int)std::lround(std::clamp(level, 0.f, 1.f) * 100.f);
}
// Slider position -> level; the track runs from `left` to `right` in pixels.
inline float levelAt(int x, int left, int right) {
    if (right <= left) return 0.f;
    return std::clamp((float)(x - left) / (float)(right - left), 0.f, 1.f);
}
inline int xAt(float level, int left, int right) {
    return left + (int)std::lround(std::clamp(level, 0.f, 1.f) * (float)(right - left));
}
// Mouse wheel: one notch moves the level by `stepPercent`, snapped to whole percent.
inline float stepped(float level, int notches, int stepPercent = 5) {
    int next = std::clamp(percent(level) + notches * stepPercent, 0, 100);
    return next / 100.f;
}
// Several sessions of a program behave as one: the loudest sets the slider, muted means all muted.
struct Merge {
    float level = 0, peak = 0;
    bool muted = true, any = false;
    void add(float sessionLevel, float sessionPeak, bool sessionMuted) {
        level = any ? std::max(level, sessionLevel) : sessionLevel;
        peak = std::max(peak, sessionPeak);
        muted = muted && sessionMuted;
        any = true;
    }
};
// Height of the window in logical pixels for `apps` program rows (capped at `maxRows`).
inline int windowHeight(int apps, int maxRows = 8) {
    constexpr int header = 52, pad = 12, row = 56, divider = 9, listEnd = 8, footer = 40; // header: "Sound", as network and power
    int rows = std::clamp(apps, 1, maxRows); // an empty list still shows one line of text
    return header + pad + row + divider + rows * row + listEnd + footer;
}
} // namespace mixer
