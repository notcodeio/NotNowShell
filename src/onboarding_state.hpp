#pragma once
#include "onboarding_model.hpp"
#include <windows.h>

namespace onboarding {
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
// The first-run course and its menu entries are hidden for now (24.10.2026, owner): `[onboarding] enabled=1` brings them back, `--onboarding` still opens it.
inline bool enabled(const wchar_t* config) { return GetPrivateProfileIntW(L"onboarding", L"enabled", 0, config) != 0; }
inline bool firstRun(const std::wstring& config) {
    Progress p;
    auto read = load(config, p);
    // A damaged/future-version state must never create a popup on every sign-in. Manual replay is always available.
    return read == Load::Missing || (read == Load::Ok && !p.seen);
}
constexpr UINT TutorialAction = WM_APP + 91;
constexpr const wchar_t* WindowClass = L"Shellarchy.Onboarding";
} // namespace onboarding
