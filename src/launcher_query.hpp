#pragma once
// Pure helpers for the launcher's search box: a calculator, a small unit converter and URL building for web search.
// No Win32 calls, so everything here is unit-tested.
#include <cmath>
#include <cstdio>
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
namespace lq {
inline std::wstring formatNumber(double value) {
    if (value == 0) return L"0";
    wchar_t text[64];
    swprintf(text, 64, std::fabs(value) >= 1e15 || std::fabs(value) < 1e-9 ? L"%.10g" : L"%.10f", value);
    std::wstring s = text;
    if (s.find(L'e') == std::wstring::npos && s.find(L'.') != std::wstring::npos) {
        while (s.back() == L'0') s.pop_back();
        if (s.back() == L'.') s.pop_back();
    }
    return s == L"-0" ? L"0" : s;
}
class Calculator {
  public:
    // True when `text` is a complete expression that actually calculates something (a bare number is not).
    static bool evaluate(const std::wstring& text, double& result) {
        Calculator c(text);
        c.skip();
        if (c.at < c.s.size() && c.s[c.at] == L'=') ++c.at;
        double v = c.sum();
        c.skip();
        if (!c.ok || c.at != c.s.size() || !c.active || !std::isfinite(v)) return false;
        result = v;
        return true;
    }

  private:
    explicit Calculator(const std::wstring& text) : s(text) {}
    const std::wstring& s;
    size_t at = 0;
    bool ok = true, active = false; // active: an operator, a function or a constant was used
    void skip() {
        while (at < s.size() && iswspace(s[at])) ++at;
    }
    bool take(wchar_t c) {
        skip();
        if (at < s.size() && s[at] == c) {
            ++at;
            return true;
        }
        return false;
    }
    double sum() {
        double v = product();
        for (;;) {
            if (take(L'+')) { active = true; v += product(); }
            else if (take(L'-')) { active = true; v -= product(); }
            else return v;
        }
    }
    double product() {
        double v = power();
        for (;;) {
            if (take(L'*') || take(L'×')) { active = true; v *= power(); }
            else if (take(L'/') || take(L'÷')) {
                active = true;
                double d = power();
                if (d == 0) ok = false;
                else v /= d;
            } else if (take(L'%')) {
                active = true;
                double d = power();
                if (d == 0) ok = false;
                else v = std::fmod(v, d);
            } else return v;
        }
    }
    double power() {
        double base = unary();
        if (take(L'^')) {
            active = true;
            return std::pow(base, power());
        }
        return base;
    }
    double unary() {
        if (take(L'-')) { active = true; return -unary(); }
        if (take(L'+')) return unary();
        return primary();
    }
    double primary() {
        skip();
        if (!ok || at >= s.size()) { ok = false; return 0; }
        if (take(L'(')) {
            double v = sum();
            if (!take(L')')) ok = false;
            return v;
        }
        if (iswdigit(s[at]) || s[at] == L'.' || s[at] == L',') {
            double v = 0, scale = 1;
            bool fraction = false, any = false;
            for (; at < s.size(); ++at) {
                wchar_t c = s[at];
                if (iswdigit(c)) {
                    any = true;
                    if (fraction) { scale /= 10; v += (c - L'0') * scale; }
                    else v = v * 10 + (c - L'0');
                } else if ((c == L'.' || c == L',') && !fraction) fraction = true;
                else break;
            }
            if (!any) ok = false;
            return v;
        }
        if (iswalpha(s[at])) {
            std::wstring name;
            while (at < s.size() && iswalpha(s[at])) name += (wchar_t)towlower(s[at++]);
            if (name == L"pi" || name == L"π") { active = true; return 3.14159265358979323846; }
            if (name == L"e") { active = true; return 2.71828182845904523536; }
            if (!take(L'(')) { ok = false; return 0; }
            double v = sum();
            if (!take(L')')) ok = false;
            active = true;
            if (name == L"sqrt") { if (v < 0) ok = false; return std::sqrt(v); }
            if (name == L"sin") return std::sin(v);
            if (name == L"cos") return std::cos(v);
            if (name == L"tan") return std::tan(v);
            if (name == L"ln") { if (v <= 0) ok = false; return std::log(v); }
            if (name == L"log") { if (v <= 0) ok = false; return std::log10(v); }
            if (name == L"abs") return std::fabs(v);
            if (name == L"round") return std::round(v);
            if (name == L"floor") return std::floor(v);
            if (name == L"ceil") return std::ceil(v);
            ok = false;
            return 0;
        }
        ok = false;
        return 0;
    }
};
struct Unit {
    const wchar_t* names; // space-separated aliases, lower case
    char kind;            // l length, m mass, d data, t time, v volume, c temperature
    double factor;        // to the base unit of its kind (metre, gram, byte, second, litre)
};
inline const std::vector<Unit>& units() {
    static const std::vector<Unit> table = {
        {L"mm мм", 'l', 0.001}, {L"cm см", 'l', 0.01}, {L"m м", 'l', 1}, {L"km км", 'l', 1000},
        {L"in inch дюйм", 'l', 0.0254}, {L"ft фут", 'l', 0.3048}, {L"yd", 'l', 0.9144},
        {L"mi mile miles миля", 'l', 1609.344},
        {L"mg мг", 'm', 0.001}, {L"g г", 'm', 1}, {L"kg кг", 'm', 1000}, {L"t т", 'm', 1e6},
        {L"oz унция", 'm', 28.349523125}, {L"lb lbs фунт", 'm', 453.59237},
        {L"b byte", 'd', 1}, {L"kb кб", 'd', 1024}, {L"mb мб", 'd', 1048576}, {L"gb гб", 'd', 1073741824.0},
        {L"tb тб", 'd', 1099511627776.0},
        {L"ms мс", 't', 0.001}, {L"s sec с", 't', 1}, {L"min мин", 't', 60}, {L"h hr ч", 't', 3600},
        {L"d day день", 't', 86400},
        {L"ml мл", 'v', 0.001}, {L"l л", 'v', 1}, {L"gal", 'v', 3.785411784},
        {L"c °c", 'c', 0}, {L"f °f", 'c', 0}, {L"k", 'c', 0}};
    return table;
}
inline const Unit* findUnit(const std::wstring& name) {
    for (auto& u : units()) {
        std::wstring list = u.names;
        size_t p = 0;
        while (p <= list.size()) {
            auto e = list.find(L' ', p);
            if (e == std::wstring::npos) e = list.size();
            if (list.compare(p, e - p, name) == 0 && e - p == name.size()) return &u;
            p = e + 1;
        }
    }
    return nullptr;
}
// "5 km to mi", "100f в c", "2.5gb = mb": the converted amount with its unit, or false.
inline bool convert(const std::wstring& text, std::wstring& out) {
    size_t at = 0;
    auto skip = [&] { while (at < text.size() && iswspace(text[at])) ++at; };
    skip();
    size_t start = at;
    if (at < text.size() && (text[at] == L'-' || text[at] == L'+')) ++at;
    while (at < text.size() && (iswdigit(text[at]) || text[at] == L'.' || text[at] == L',')) ++at;
    if (at == start) return false;
    auto number = text.substr(start, at - start);
    for (auto& c : number) if (c == L',') c = L'.';
    wchar_t* end = nullptr;
    double amount = wcstod(number.c_str(), &end);
    if (end == number.c_str()) return false;
    auto word = [&] {
        skip();
        std::wstring w;
        while (at < text.size() && !iswspace(text[at]) && text[at] != L'=' && !(text[at] == L'-' && at + 1 < text.size() && text[at + 1] == L'>'))
            w += (wchar_t)towlower(text[at++]);
        return w;
    };
    auto from = word(), link = word();
    skip(); // "5km=mi" and "5km->mi": the sign or arrow is glued to the words
    if (at < text.size() && (text[at] == L'=' || text[at] == L'-')) {
        at += text[at] == L'-' ? 2 : 1;
        link = L"to";
    }
    if (link != L"to" && link != L"в" && link != L"in" && link != L"as" && link != L"->" && link != L"=") return false;
    auto to = word();
    skip();
    if (at != text.size()) return false;
    auto a = findUnit(from), b = findUnit(to);
    if (!a || !b || a->kind != b->kind) return false;
    double value;
    if (a->kind == 'c') {
        auto letter = [](const std::wstring& n) { return n.back(); };
        double celsius = letter(from) == L'f' ? (amount - 32) * 5 / 9 : letter(from) == L'k' ? amount - 273.15 : amount;
        value = letter(to) == L'f' ? celsius * 9 / 5 + 32 : letter(to) == L'k' ? celsius + 273.15 : celsius;
    } else
        value = amount * a->factor / b->factor;
    out = formatNumber(value) + L" " + to;
    return true;
}
inline std::wstring urlEncode(const std::wstring& text) {
    std::string utf8(WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), utf8.data(), (int)utf8.size(), nullptr, nullptr);
    std::wstring result;
    for (unsigned char c : utf8) {
        if (iswalnum(c) && c < 128) result += (wchar_t)c;
        else if (c == '-' || c == '_' || c == '.' || c == '~') result += (wchar_t)c;
        else if (c == ' ') result += L'+';
        else {
            wchar_t hex[4];
            swprintf(hex, 4, L"%%%02X", c);
            result += hex;
        }
    }
    return result;
}
inline std::wstring webUrl(const std::wstring& pattern, const std::wstring& query) {
    auto at = pattern.find(L"%s");
    if (at == std::wstring::npos) return {};
    return pattern.substr(0, at) + urlEncode(query) + pattern.substr(at + 2);
}
} // namespace lq
