#pragma once
// The web search of the launcher ("? text"): [launcher] webEngine = google|bing|duckduckgo|yandex|custom picks the engine
// (default google); only "custom" uses the address in [launcher] webSearch. An older INI that holds a changed webSearch and no
// webEngine keeps working: that address counts as the custom one.
#include <string>
namespace websearch {
struct Engine {
    const wchar_t* id;
    const wchar_t* name;
    const wchar_t* pattern;
};
inline constexpr Engine Engines[] = {{L"google", L"Google", L"https://www.google.com/search?q=%s"},
                                     {L"bing", L"Bing", L"https://www.bing.com/search?q=%s"},
                                     {L"duckduckgo", L"DuckDuckGo", L"https://duckduckgo.com/?q=%s"},
                                     {L"yandex", L"Yandex", L"https://yandex.com/search/?text=%s"}};
inline const wchar_t* DefaultPattern = Engines[0].pattern;
// `engine` is the value of webEngine ("" when the INI has none), `custom` the value of webSearch.
inline std::wstring resolveId(const std::wstring& engine, const std::wstring& custom) {
    if (engine.empty()) return custom.empty() || custom == DefaultPattern ? L"google" : L"custom";
    for (auto& known : Engines)
        if (engine == known.id) return engine;
    return engine == L"custom" ? L"custom" : L"google";
}
inline std::wstring patternFor(const std::wstring& id, const std::wstring& custom) {
    for (auto& known : Engines)
        if (id == known.id) return known.pattern;
    return custom.empty() ? std::wstring(DefaultPattern) : custom;
}
// The name shown in the launcher row; empty for a custom address.
inline std::wstring nameFor(const std::wstring& id) {
    for (auto& known : Engines)
        if (id == known.id) return known.name;
    return L"";
}
} // namespace websearch
