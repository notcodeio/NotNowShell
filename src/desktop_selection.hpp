#pragma once
// The selection on the NotNow desktop (NotNowDesktop.exe, window class NotNow.Desktop). The view lives in that process, so the
// quick preview and the Actions chord ask it: `read()` posts `Query` to the window, which writes the selected file paths (UTF-8,
// one per line) to desktop-selection.txt and answers with their number. Call from a worker thread, never from a UI thread.
#include <windows.h>
#include <string>
#include <vector>
namespace desktopsel {
constexpr const wchar_t* WindowClass = L"NotNow.Desktop";
constexpr UINT Query = WM_APP + 41;
constexpr ULONG_PTR SelectData = 0x4E534C31; // WM_COPYDATA dwData: select the file whose path is the payload (UTF-16, with its NUL)
inline bool isHost(const wchar_t* cls) { return !wcscmp(cls, WindowClass); }
inline std::wstring file() {
    wchar_t base[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    return std::wstring(base) + L"\\NotNow\\desktop-selection.txt";
}
inline std::string toUtf8(const std::wstring& text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out(length > 0 ? length : 0, '\0');
    if (length > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), length, nullptr, nullptr);
    return out;
}
inline std::wstring fromUtf8(const std::string& text) {
    int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    std::wstring out(length > 0 ? length : 0, L'\0');
    if (length > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), length);
    return out;
}
// The helper side: writes the paths atomically (a reader never sees half a list).
inline bool write(const std::vector<std::wstring>& paths) {
    std::string text;
    for (auto& path : paths) text += toUtf8(path) + "\n";
    auto target = file(), temp = target + L".tmp";
    HANDLE out = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(out, text.data(), (DWORD)text.size(), &written, nullptr) && written == text.size();
    CloseHandle(out);
    return ok && MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
}
// The asking side.
inline std::vector<std::wstring> read(HWND host) {
    std::vector<std::wstring> paths;
    DWORD_PTR count = 0;
    DeleteFileW(file().c_str()); // a stale list from an earlier question must never answer this one
    if (!SendMessageTimeoutW(host, Query, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 1500, &count) || !count) return paths;
    HANDLE in = CreateFileW(file().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in == INVALID_HANDLE_VALUE) return paths;
    std::string data(GetFileSize(in, nullptr), '\0');
    DWORD got = 0;
    ReadFile(in, data.data(), (DWORD)data.size(), &got, nullptr);
    CloseHandle(in);
    data.resize(got);
    for (size_t start = 0; start < data.size();) {
        auto end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        if (end > start) paths.push_back(fromUtf8(data.substr(start, end - start)));
        start = end + 1;
    }
    return paths;
}
} // namespace desktopsel
