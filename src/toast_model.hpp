#pragma once
// Pure part of the Windows toast bridge: what a toast payload (the XML an application hands to Windows) says, and which
// toasts we leave to Windows. No Windows calls, so the unit tests cover it.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>
namespace toast {
struct Parsed {
    std::wstring title, text, launch; // title: the first text line; text: the others, one per line
    std::string scenario;             // "", "reminder", "alarm", "incomingCall", "urgent"
    bool progress = false;            // carries a progress bar: updated again and again, never shown as a card
    bool valid = false;
};
inline std::wstring fromUtf8(const std::string& bytes) {
    if (bytes.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring out((size_t)std::max(n, 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), out.data(), n);
    return out;
}
// &amp; &lt; &gt; &quot; &apos; &#123; &#x1F;
inline std::wstring decode(const std::wstring& s) {
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != L'&') {
            out += s[i];
            continue;
        }
        size_t end = s.find(L';', i);
        if (end == std::wstring::npos || end - i > 10) {
            out += s[i];
            continue;
        }
        auto name = s.substr(i + 1, end - i - 1);
        if (name == L"amp") out += L'&';
        else if (name == L"lt") out += L'<';
        else if (name == L"gt") out += L'>';
        else if (name == L"quot") out += L'"';
        else if (name == L"apos") out += L'\'';
        else if (!name.empty() && name[0] == L'#') {
            unsigned long code = 0;
            try {
                code = name.size() > 1 && (name[1] == L'x' || name[1] == L'X') ? std::stoul(name.substr(2), nullptr, 16) : std::stoul(name.substr(1));
            } catch (...) {
                out += s.substr(i, end - i + 1);
                i = end;
                continue;
            }
            if (code >= 0x10000) {
                code -= 0x10000;
                out += (wchar_t)(0xD800 + (code >> 10));
                out += (wchar_t)(0xDC00 + (code & 0x3FF));
            } else if (code)
                out += (wchar_t)code;
        } else {
            out += s.substr(i, end - i + 1);
        }
        i = end;
    }
    return out;
}
// Value of attribute `name` inside the tag text `tag` (everything between '<' and '>'), or "".
inline std::wstring attribute(const std::wstring& tag, const std::wstring& name) {
    size_t at = 0;
    while ((at = tag.find(name, at)) != std::wstring::npos) {
        bool boundary = at > 0 && iswspace(tag[at - 1]);
        size_t p = at + name.size();
        while (p < tag.size() && iswspace(tag[p])) ++p;
        if (boundary && p < tag.size() && tag[p] == L'=') {
            ++p;
            while (p < tag.size() && iswspace(tag[p])) ++p;
            if (p < tag.size() && (tag[p] == L'"' || tag[p] == L'\'')) {
                wchar_t quote = tag[p];
                size_t end = tag.find(quote, p + 1);
                if (end != std::wstring::npos) return decode(tag.substr(p + 1, end - p - 1));
            }
        }
        at += name.size();
    }
    return {};
}
inline std::wstring collapse(const std::wstring& s) {
    std::wstring out;
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}
// The visible texts of a toast in document order (attribution lines last), the launch string and the scenario.
inline Parsed parse(const std::string& xmlUtf8) {
    Parsed p;
    auto xml = fromUtf8(xmlUtf8);
    size_t root = xml.find(L"<toast");
    if (root == std::wstring::npos) return p;
    size_t rootEnd = xml.find(L'>', root);
    if (rootEnd == std::wstring::npos) return p;
    auto rootTag = xml.substr(root + 1, rootEnd - root - 1);
    p.launch = attribute(rootTag, L"launch");
    auto scenario = attribute(rootTag, L"scenario");
    p.scenario.assign(scenario.begin(), scenario.end());
    p.progress = xml.find(L"<progress") != std::wstring::npos;
    size_t binding = xml.find(L"<binding", rootEnd);
    size_t bindingEnd = binding == std::wstring::npos ? std::wstring::npos : xml.find(L"</binding>", binding);
    if (binding == std::wstring::npos || bindingEnd == std::wstring::npos) return p;
    std::vector<std::wstring> lines, attribution;
    for (size_t at = binding; (at = xml.find(L"<text", at)) != std::wstring::npos && at < bindingEnd;) {
        size_t tagEnd = xml.find(L'>', at);
        if (tagEnd == std::wstring::npos) break;
        if (tagEnd > at && xml[tagEnd - 1] == L'/') { // <text id="1"/>: nothing to show
            at = tagEnd;
            continue;
        }
        auto tag = xml.substr(at + 1, tagEnd - at - 1);
        size_t close = xml.find(L"</text>", tagEnd);
        if (close == std::wstring::npos) break;
        auto content = collapse(decode(xml.substr(tagEnd + 1, close - tagEnd - 1)));
        bool placeholder = content.size() > 2 && content.front() == L'{' && content.back() == L'}'; // data binding, filled in later
        if (!content.empty() && !placeholder) (attribute(tag, L"placement") == L"attribution" ? attribution : lines).push_back(content);
        at = close;
    }
    lines.insert(lines.end(), attribution.begin(), attribution.end());
    if (lines.empty()) return p;
    p.title = lines[0];
    for (size_t i = 1; i < lines.size(); ++i) p.text += (p.text.empty() ? L"" : L"\n") + lines[i];
    p.valid = true;
    return p;
}
// Calls and alarms keep their own full-screen style in Windows: they are not taken over.
inline bool leaveToWindows(const Parsed& p) { return p.scenario == "incomingCall" || p.scenario == "alarm" || p.progress; }
// "Microsoft.WindowsStore_8wekyb3d8bbwe!App" -> "WindowsStore"; "{GUID}\WindowsPowerShell\v1.0\powershell.exe" -> "powershell"; the shell's own name is better.
inline std::wstring guessApp(const std::wstring& aumid) {
    std::wstring name = aumid;
    auto bang = name.find(L'!');
    if (bang != std::wstring::npos) name = name.substr(0, bang);
    auto slash = name.find_last_of(L"\\/");
    if (slash != std::wstring::npos) name = name.substr(slash + 1);
    auto dotExe = name.size() > 4 ? name.substr(name.size() - 4) : std::wstring();
    std::transform(dotExe.begin(), dotExe.end(), dotExe.begin(), towlower);
    if (dotExe == L".exe") name.resize(name.size() - 4);
    auto underscore = name.find(L'_');
    if (underscore != std::wstring::npos) name = name.substr(0, underscore);
    auto dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot + 1 < name.size() && bang != std::wstring::npos) name = name.substr(dot + 1);
    return name;
}
} // namespace toast
