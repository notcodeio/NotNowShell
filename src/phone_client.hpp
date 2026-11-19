#pragma once
// Phone link, the side of the programs that talk to NotNowPhone.exe --serve (the Phone page of the quick settings, the file shelf): the
// commands it understands (WM_COPYDATA to its hidden window), starting it, and putting files into a QR share. Windows calls only.
#include <windows.h>
#include <string>
#include <vector>

namespace phoneclient {
// dwData of the WM_COPYDATA: what the serving process is asked to do (the body is UTF-8).
enum : ULONG_PTR {
    CmdState = 1,       // publish the state again
    CmdPairOpen = 2,    // pairing is open for two minutes
    CmdPairAnswer = 3,  // "1" same, "0" different
    CmdForget = 4,      // hex id of a phone
    CmdPairClose = 5,
    CmdShareFiles = 6,  // path of a text file: one file path per line (UTF-8); the serving process reads it and deletes it
    CmdShareUpload = 7, // a page on which a phone sends files and text to this PC
    CmdShareClose = 8,
    CmdLinkOn = 9       // start listening for the Android app (the link was switched on while the process was already running)
};
inline HWND serveWindow() { return FindWindowExW(HWND_MESSAGE, nullptr, L"NotNow.PhoneServe", nullptr); }
inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)std::max(n, 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}
inline bool command(HWND from, ULONG_PTR what, const std::string& body = "") {
    HWND s = serveWindow();
    if (!s) return false;
    COPYDATASTRUCT data{what, (DWORD)body.size(), (PVOID)body.data()};
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(s, WM_COPYDATA, (WPARAM)from, (LPARAM)&data, SMTO_ABORTIFHUNG, 1500, &result) != 0;
}
inline std::wstring folderOfSelf() {
    wchar_t self[MAX_PATH * 2]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring folder = self;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    return folder;
}
// Starts the serving process when none runs (`--web` unless the link is on: it then only serves QR shares and listens for no phone) and waits for it.
inline bool ensureServing(const std::wstring& config) {
    if (serveWindow()) return true;
    bool link = GetPrivateProfileIntW(L"phone", L"enabled", 0, config.c_str()) != 0;
    auto exe = folderOfSelf() + L"NotNowPhone.exe";
    auto line = L"\"" + exe + L"\" --serve" + (link ? L"" : L" --web") + L" --config \"" + config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folderOfSelf().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    for (int i = 0; i < 40 && !serveWindow(); ++i) Sleep(100);
    return serveWindow() != nullptr;
}
// The files go to the serving process as a list in a file next to the settings (a path list can be long; WM_COPYDATA is kept small).
inline bool shareFiles(const std::wstring& config, HWND from, const std::vector<std::wstring>& paths) {
    if (paths.empty() || !ensureServing(config)) return false;
    auto list = config + L".phoneshare." + std::to_wstring(GetTickCount()) + L".txt";
    std::string text;
    for (auto& p : paths) text += utf8(p) + "\n";
    FILE* f = _wfopen(list.c_str(), L"wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    if (!ok || !command(from, CmdShareFiles, utf8(list))) {
        DeleteFileW(list.c_str());
        return false;
    }
    return true;
}
inline bool shareUpload(const std::wstring& config, HWND from) { return ensureServing(config) && command(from, CmdShareUpload); }
// The Phone page of the quick settings (a second launch of a flyout closes it, so none is started while one is up).
inline void openQuickPage(const std::wstring& config, bool pair = false) {
    if (FindWindowW(L"NotNow.Quick", nullptr)) return;
    auto exe = folderOfSelf() + L"NotNowQuick.exe";
    auto line = L"\"" + exe + L"\" --quick --phone" + (pair ? L" --pair" : L"") + L" --config \"" + config + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folderOfSelf().c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
} // namespace phoneclient
