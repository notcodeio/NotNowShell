#pragma once
// What the guide remembers: whether it was shown, and the last "what's new" release the user opened. The file sits next to
// the settings (<ini>.onboarding). Version 1 (the old lesson course) is still read: anyone who had seen it has seen the guide.
#include "onboarding_model.hpp"
#include <sstream>
#include <windows.h>

namespace onboarding {
constexpr unsigned Version = 2;
struct Progress {
    bool seen = false;
    int news = 0; // the newest release whose page was opened
};
inline std::string serialize(const Progress& p) {
    return "NotNow-onboarding 2\n" + std::to_string(p.seen) + " " + std::to_string(p.news) + "\n";
}
inline bool parse(const std::string& bytes, Progress& result) {
    if (bytes.size() > 4096) return false;
    std::istringstream input(bytes);
    std::string header, extra;
    int version = 0;
    if (!(input >> header >> version) || (header != "NotNow-onboarding" && header != "Shellarchy-onboarding" && header != "Aether-onboarding")) return false;
    Progress p;
    if (version == 2) {
        int seen = 0;
        if (!(input >> seen >> p.news) || (seen != 0 && seen != 1) || p.news < 0 || (input >> extra)) return false;
        p.seen = seen != 0;
    } else if (version == 1) {
        // seen finished page completed skipped, as the lesson course wrote them; any trace of use means "has seen it"
        int seen = 0, finished = 0, page = 0;
        unsigned completed = 0, skipped = 0;
        if (!(input >> seen >> finished >> page >> completed >> skipped) || (seen != 0 && seen != 1) ||
            (finished != 0 && finished != 1) || page < 0 || page > 7 || (completed & ~63u) || (skipped & ~63u) ||
            (completed & skipped) || (input >> extra))
            return false;
        p.seen = seen || finished || page || completed || skipped;
    } else
        return false;
    result = p;
    return true;
}
enum class Load { Missing, Ok, Invalid };
inline std::wstring progressPath(const std::wstring& config) {
    return config + L".onboarding";
}
inline Load load(const std::wstring& config, Progress& result) {
    auto file = CreateFileW(progressPath(config).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? Load::Missing : Load::Invalid;
    LARGE_INTEGER length{};
    std::string bytes;
    bool ok = GetFileSizeEx(file, &length) && length.QuadPart > 0 && length.QuadPart <= 4096;
    DWORD got = 0;
    if (ok) {
        bytes.resize((size_t)length.QuadPart);
        ok = ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr) && got == bytes.size();
    }
    CloseHandle(file);
    Progress parsed;
    if (!ok || !parse(bytes, parsed)) return Load::Invalid;
    result = parsed;
    return Load::Ok;
}
inline bool store(const std::wstring& config, const Progress& progress) {
    auto destination = progressPath(config),
         temporary = destination + L".tmp-" + std::to_wstring(GetCurrentProcessId());
    auto bytes = serialize(progress);
    auto file =
        CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == bytes.size() &&
              FlushFileBuffers(file);
    CloseHandle(file);
    if (ok)
        ok = MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) !=
             FALSE;
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}
// UTF-8 file (the what's-new text) as wide text; empty when missing or unreadable.
inline std::wstring readText(const std::wstring& path) {
    auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER length{};
    std::string bytes;
    DWORD got = 0;
    bool ok = GetFileSizeEx(file, &length) && length.QuadPart > 0 && length.QuadPart <= (1 << 20);
    if (ok) {
        bytes.resize((size_t)length.QuadPart);
        ok = ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr) && got == bytes.size();
    }
    CloseHandle(file);
    if (!ok) return L"";
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF)
        bytes.erase(0, 3);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring text(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), text.data(), n);
    return text;
}
inline std::wstring newsPath(const std::wstring& folder) { return folder + L"\\onboarding\\whatsnew.txt"; }
// The guide opens by itself on the first start (4.11.2026, owner; it was hidden from 24.10): `[onboarding] enabled=0` hides it.
inline bool enabled(const wchar_t* config) { return GetPrivateProfileIntW(L"onboarding", L"enabled", 1, config) != 0; }
enum class Due { No, Welcome, News };
// What the core should open by itself at sign-in. A damaged or future-version file never makes a popup on every start.
inline Due due(const std::wstring& config, int latestNews) {
    Progress p;
    auto read = load(config, p);
    if (read == Load::Missing || (read == Load::Ok && !p.seen)) return Due::Welcome;
    return read == Load::Ok && p.news < latestNews ? Due::News : Due::No;
}
constexpr const wchar_t* WindowClass = L"NotNow.Onboarding";
} // namespace onboarding
