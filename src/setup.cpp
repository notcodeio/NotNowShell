// NotNowSetup.exe: the per-user installer and uninstaller (5.11.2026, owner: a test installer for ordinary users).
// Owner decisions: install for the current user without administrator rights (%LOCALAPPDATA%\Programs\NotNow Shell),
// a Start menu shortcut, an entry in Windows "Apps" for removal, "Start with Windows" on by default.
// The programs travel inside this exe as resource 100 (package-setup.ps1 packs them, format below). NotNow runs with
// --user-config, so the settings live in %APPDATA%\NotNow like in the Steam build; uninstalling keeps them.
//
// Command line:
//   (none)                 ask, then install;   --silent: no questions (tests, scripted installs)
//   --uninstall            ask, then remove;    with --silent: no questions
//   --dir <folder>         install folder (default %LOCALAPPDATA%\Programs\NotNow Shell)
//   --autostart            start with Windows (off by default; the box in the question is unticked)
//   --reg-root <HKCU key>  tests: the Run and Uninstall keys live under this key instead of Windows' own
//   --start-menu <folder>  tests: shortcuts go here instead of the Start menu
// Exit code: 0 done, 1 cancelled, 2 failed.
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "version.hpp"

namespace fs = std::filesystem;

namespace {
const wchar_t* ProductName = L"NotNow Shell";
const wchar_t* UninstallName = L"NotNowShell";
const wchar_t* RunValue = L"NotNow"; // the same value NotNow.exe --autostart writes (autostart.hpp)
const wchar_t* ListFile = L"install.files"; // what this installer put in the folder: removed on update and uninstall
constexpr UINT EvCommand = WM_APP + 11, QuitCommand = 300; // common.hpp: EV_COMMAND, Quit

struct Options {
    bool uninstall = false, silent = false, autostart = false, stage2 = false;
    DWORD parent = 0; // stage 2 of the uninstall waits for the copy in the folder to exit, so it can delete it
    fs::path dir, startMenu;
    std::wstring regRoot; // empty: Windows' own keys
};
Options options;
bool russian = false;

const wchar_t* pick(const wchar_t* en, const wchar_t* ru) { return russian ? ru : en; }

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
    CoTaskMemFree(path);
    return result;
}
std::wstring runKey() { return options.regRoot.empty() ? L"Software\\Microsoft\\Windows\\CurrentVersion\\Run" : options.regRoot + L"\\Run"; }
std::wstring uninstallKey() {
    return (options.regRoot.empty() ? std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall") : options.regRoot + L"\\Uninstall") +
           L"\\" + UninstallName;
}
fs::path startMenuDir() { return options.startMenu.empty() ? fs::path(knownFolder(FOLDERID_Programs)) : options.startMenu; }
fs::path selfPath() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size()));
    return path;
}
std::wstring lower(std::wstring text) {
    for (auto& c : text) c = (wchar_t)std::towlower(c);
    return text;
}
bool inside(const fs::path& file, const fs::path& folder) {
    auto f = lower(fs::path(file).lexically_normal().wstring()), d = lower(fs::path(folder).lexically_normal().wstring());
    if (!d.empty() && d.back() != L'\\') d += L'\\';
    return f.rfind(d, 0) == 0;
}

// ---- registry ----
bool setString(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
bool setNumber(HKEY key, const wchar_t* name, DWORD value) {
    return RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&value, sizeof(value)) == ERROR_SUCCESS;
}
std::wstring readString(const std::wstring& key, const wchar_t* name) {
    wchar_t buffer[4096]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS) return L"";
    return buffer;
}
bool setAutostart(bool on) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, runKey().c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    bool ok;
    if (on) ok = setString(key, RunValue, L"\"" + (options.dir / L"NotNow.exe").wstring() + L"\" --user-config");
    else {
        // Only our own entry is removed: a NotNow started from another folder (a portable copy, Steam) keeps its own.
        auto current = readString(runKey(), RunValue);
        ok = current.empty() || lower(current).find(lower(options.dir.wstring())) == std::wstring::npos ||
             RegDeleteValueW(key, RunValue) == ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return ok;
}

// ---- running copies ----
fs::path imageOf(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[MAX_PATH * 4]{};
    DWORD size = (DWORD)std::size(path);
    fs::path result = QueryFullProcessImageNameW(process, 0, path, &size) ? fs::path(path) : fs::path();
    CloseHandle(process);
    return result;
}
std::vector<DWORD> runningFromDir() {
    std::vector<DWORD> found;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W entry{sizeof(entry)};
    DWORD self = GetCurrentProcessId();
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == self) continue;
        auto image = imageOf(entry.th32ProcessID);
        if (!image.empty() && inside(image, options.dir) && lower(image.filename().wstring()) != L"notnowsetup.exe") found.push_back(entry.th32ProcessID);
    }
    CloseHandle(snapshot);
    return found;
}
// The installed NotNow quits the normal way (it gives Explorer's taskbar back and shows hidden windows); helpers follow it.
bool closeRunning() {
    auto running = runningFromDir();
    if (running.empty()) return true;
    HWND controller = nullptr;
    while ((controller = FindWindowExW(nullptr, controller, L"NotNow.Controller", nullptr))) {
        DWORD pid = 0;
        GetWindowThreadProcessId(controller, &pid);
        if (std::find(running.begin(), running.end(), pid) != running.end()) PostMessageW(controller, EvCommand, QuitCommand, 0);
    }
    for (int i = 0; i < 60 && !runningFromDir().empty(); ++i) Sleep(250);
    // Helpers that outlived the core (a flyout, the clipboard watcher) are closed by force: they hold no user data.
    for (DWORD pid : runningFromDir())
        if (HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid)) {
            TerminateProcess(process, 0);
            WaitForSingleObject(process, 3000);
            CloseHandle(process);
        }
    return runningFromDir().empty();
}

// ---- payload: "NNPK" u32 count, then per file: u32 name length (UTF-16 units), name, u64 size, bytes ----
struct Entry { std::wstring name; const BYTE* data; uint64_t size; };
std::vector<Entry> payload() {
    std::vector<Entry> files;
    HRSRC info = FindResourceW(nullptr, MAKEINTRESOURCEW(100), MAKEINTRESOURCEW(10)); // RT_RCDATA
    if (!info) return files;
    HGLOBAL loaded = LoadResource(nullptr, info);
    auto data = (const BYTE*)LockResource(loaded);
    DWORD size = SizeofResource(nullptr, info);
    if (!data || size < 8 || memcmp(data, "NNPK", 4)) return files;
    uint32_t count;
    memcpy(&count, data + 4, 4);
    size_t at = 8;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t length;
        if (at + 4 > size) return {};
        memcpy(&length, data + at, 4);
        at += 4;
        if (at + length * 2ull + 8 > size) return {};
        std::wstring name((const wchar_t*)(data + at), length);
        at += length * 2ull;
        uint64_t bytes;
        memcpy(&bytes, data + at, 8);
        at += 8;
        if (at + bytes > size) return {};
        // Names are relative paths inside the folder: never absolute, never climbing out.
        if (name.empty() || name.find(L"..") != std::wstring::npos || name.find(L':') != std::wstring::npos || name[0] == L'\\') return {};
        files.push_back({name, data + at, bytes});
        at += bytes;
    }
    return files;
}

std::vector<std::wstring> readList() {
    std::vector<std::wstring> names;
    std::wifstream in(options.dir / ListFile);
    std::wstring line;
    while (std::getline(in, line))
        if (!line.empty() && line.find(L"..") == std::wstring::npos && line.find(L':') == std::wstring::npos) names.push_back(line);
    return names;
}
void writeList(const std::vector<std::wstring>& names) {
    std::wofstream out(options.dir / ListFile, std::ios::trunc);
    for (auto& name : names) out << name << L"\n";
}
// A file of a running program cannot be overwritten but can be renamed: the old copy moves aside and is deleted later.
bool place(const fs::path& target, const BYTE* data, uint64_t size) {
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    auto fresh = target;
    fresh += L".new";
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write((const char*)data, (std::streamsize)size);
        if (!out) return false;
    }
    if (MoveFileExW(fresh.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    auto old = target;
    old += L".old";
    DeleteFileW(old.c_str());
    if (!MoveFileExW(target.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(fresh.c_str()); return false; }
    DeleteFileW(old.c_str());
    return MoveFileExW(fresh.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}
void removeEmptyFolders(const fs::path& from) {
    std::error_code error;
    std::vector<fs::path> folders;
    for (auto it = fs::recursive_directory_iterator(from, error); !error && it != fs::recursive_directory_iterator(); it.increment(error))
        if (it->is_directory(error)) folders.push_back(it->path());
    std::sort(folders.begin(), folders.end(), [](auto& a, auto& b) { return a.wstring().size() > b.wstring().size(); });
    for (auto& folder : folders) RemoveDirectoryW(folder.c_str());
}
void removeLeftovers() { // *.old copies of files that were running during an update
    std::error_code error;
    for (auto it = fs::recursive_directory_iterator(options.dir, error); !error && it != fs::recursive_directory_iterator(); it.increment(error))
        if (it->is_regular_file(error) && lower(it->path().extension().wstring()) == L".old") DeleteFileW(it->path().c_str());
}

bool shortcut(const fs::path& link, const fs::path& target, const std::wstring& arguments, const std::wstring& description) {
    IShellLinkW* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&shell))) return false;
    shell->SetPath(target.c_str());
    shell->SetArguments(arguments.c_str());
    shell->SetWorkingDirectory(target.parent_path().c_str());
    shell->SetDescription(description.c_str());
    shell->SetIconLocation((options.dir / L"NotNow.exe").c_str(), 0);
    IPersistFile* file = nullptr;
    bool ok = SUCCEEDED(shell->QueryInterface(IID_IPersistFile, (void**)&file)) && SUCCEEDED(file->Save(link.c_str(), TRUE));
    if (file) file->Release();
    shell->Release();
    return ok;
}
fs::path launchLink() { return startMenuDir() / (std::wstring(ProductName) + L".lnk"); }
fs::path removeLink() { return startMenuDir() / (std::wstring(pick(L"Uninstall ", L"Удалить ")) + ProductName + L".lnk"); }

// ---- the dialogs ----
int ask(const wchar_t* title, const std::wstring& instruction, const std::wstring& content, const wchar_t* yes, bool* check, const wchar_t* checkText,
        PCWSTR icon = TD_INFORMATION_ICON) {
    TASKDIALOG_BUTTON buttons[] = {{IDOK, yes}};
    TASKDIALOGCONFIG config{sizeof(config)};
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | (check && *check ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    config.pszWindowTitle = title;
    config.hMainIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    if (config.hMainIcon) config.dwFlags |= TDF_USE_HICON_MAIN; else config.pszMainIcon = icon;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = content.c_str();
    config.cButtons = yes ? 1 : 0;
    config.pButtons = buttons;
    config.dwCommonButtons = yes ? TDCBF_CANCEL_BUTTON : TDCBF_CLOSE_BUTTON;
    config.pszVerificationText = check ? checkText : nullptr;
    int pressed = 0;
    BOOL checked = FALSE;
    if (FAILED(TaskDialogIndirect(&config, &pressed, nullptr, &checked))) pressed = IDCANCEL;
    if (check) *check = checked != FALSE;
    return pressed;
}
void report(const std::wstring& instruction, const std::wstring& content, bool error) {
    if (options.silent) return;
    TASKDIALOGCONFIG config{sizeof(config)};
    config.pszWindowTitle = ProductName;
    config.pszMainIcon = error ? TD_ERROR_ICON : TD_INFORMATION_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = content.c_str();
    config.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    TaskDialogIndirect(&config, nullptr, nullptr, nullptr);
}

int install() {
    auto files = payload();
    if (files.empty()) { report(pick(L"The installer is damaged", L"Установщик повреждён"), pick(L"Download it again.", L"Скачайте его ещё раз."), true); return 2; }
    if (!options.silent) {
        std::wstring content = std::wstring(pick(L"Folder: ", L"Папка: ")) + options.dir.wstring();
        std::wstring instruction = std::wstring(pick(L"Install ", L"Установить ")) + ProductName + L" " + product::Version + L"?";
        if (ask(ProductName, instruction, content, pick(L"Install", L"Установить"), &options.autostart,
                pick(L"Start with Windows", L"Запускать вместе с Windows")) != IDOK)
            return 1;
    }
    if (!closeRunning()) {
        report(pick(L"NotNow Shell is still running", L"NotNow Shell ещё работает"), pick(L"Close it and run the installer again.", L"Закройте его и запустите установку ещё раз."), true);
        return 2;
    }
    std::error_code error;
    fs::create_directories(options.dir, error);
    auto before = readList();
    std::vector<std::wstring> names;
    for (auto& file : files) {
        if (!place(options.dir / file.name, file.data, file.size)) {
            report(pick(L"Could not write a file", L"Не удалось записать файл"), (options.dir / file.name).wstring(), true);
            return 2;
        }
        names.push_back(file.name);
    }
    // The installer stays in the folder: it removes the program later (Windows "Apps", the Start menu).
    auto self = selfPath();
    auto setup = options.dir / L"NotNowSetup.exe";
    if (lower(self.wstring()) != lower(setup.wstring())) {
        HANDLE source = CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        bool copied = false;
        if (source != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size{};
            GetFileSizeEx(source, &size);
            std::vector<BYTE> bytes((size_t)size.QuadPart);
            DWORD read = 0;
            copied = ReadFile(source, bytes.data(), (DWORD)bytes.size(), &read, nullptr) && read == bytes.size() &&
                     place(setup, bytes.data(), bytes.size());
            CloseHandle(source);
        }
        if (!copied) { report(pick(L"Could not write a file", L"Не удалось записать файл"), setup.wstring(), true); return 2; }
    }
    names.push_back(L"NotNowSetup.exe");
    for (auto& old : before) // files of the previous version that this one no longer has
        if (std::find_if(names.begin(), names.end(), [&](auto& n) { return lower(n) == lower(old); }) == names.end())
            DeleteFileW((options.dir / old).c_str());
    writeList(names);
    removeLeftovers();
    removeEmptyFolders(options.dir);

    fs::create_directories(startMenuDir(), error);
    shortcut(launchLink(), options.dir / L"NotNow.exe", L"--user-config", pick(L"Tiling shell next to Explorer", L"Оболочка с авто-раскладкой поверх Проводника"));
    shortcut(removeLink(), setup, L"--uninstall", pick(L"Remove NotNow Shell", L"Удалить NotNow Shell"));

    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, uninstallKey().c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        uint64_t total = 0;
        for (auto& file : files) total += file.size;
        setString(key, L"DisplayName", ProductName);
        setString(key, L"DisplayVersion", product::Version);
        setString(key, L"Publisher", L"NotNow");
        setString(key, L"DisplayIcon", (options.dir / L"NotNow.exe").wstring());
        setString(key, L"InstallLocation", options.dir.wstring());
        setString(key, L"UninstallString", L"\"" + setup.wstring() + L"\" --uninstall");
        setString(key, L"QuietUninstallString", L"\"" + setup.wstring() + L"\" --uninstall --silent");
        setNumber(key, L"NoModify", 1);
        setNumber(key, L"NoRepair", 1);
        setNumber(key, L"EstimatedSize", (DWORD)(total / 1024));
        RegCloseKey(key);
    }
    setAutostart(options.autostart);
    if (!options.silent) { // the usual last page: done, with "Launch" ticked
        bool launch = true;
        TASKDIALOGCONFIG config{sizeof(config)};
        config.dwFlags = TDF_VERIFICATION_FLAG_CHECKED;
        config.pszWindowTitle = ProductName;
        config.pszMainIcon = TD_INFORMATION_ICON;
        std::wstring instruction = pick(L"Installation complete", L"Установка завершена");
        config.pszMainInstruction = instruction.c_str();
        TASKDIALOG_BUTTON finish[] = {{IDOK, pick(L"Finish", L"Готово")}};
        config.cButtons = 1;
        config.pButtons = finish;
        config.pszVerificationText = pick(L"Launch NotNow Shell", L"Запустить NotNow Shell");
        BOOL checked = TRUE;
        if (FAILED(TaskDialogIndirect(&config, nullptr, nullptr, &checked))) checked = FALSE;
        launch = checked != FALSE;
        if (launch) ShellExecuteW(nullptr, L"open", (options.dir / L"NotNow.exe").c_str(), L"--user-config", options.dir.c_str(), SW_SHOWNORMAL);
    }
    return 0;
}

// The program in the folder cannot delete itself: the uninstaller runs from a copy in %TEMP%, which removes itself at the end.
int uninstall() {
    if (!options.stage2) {
        if (!options.silent && ask(ProductName, std::wstring(pick(L"Remove ", L"Удалить ")) + ProductName + L"?",
                                   pick(L"The program and its settings will be removed.", L"Программа и её настройки будут удалены."),
                                   pick(L"Remove", L"Удалить"), nullptr, nullptr) != IDOK)
            return 1;
        if (inside(selfPath(), options.dir)) {
            wchar_t temp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, temp);
            auto copy = fs::path(temp) / (L"NotNowSetup-remove-" + std::to_wstring(GetCurrentProcessId()) + L".exe");
            if (CopyFileW(selfPath().c_str(), copy.c_str(), FALSE)) {
                std::wstring line = L"\"" + copy.wstring() + L"\" --uninstall --stage2 --parent " + std::to_wstring(GetCurrentProcessId()) +
                                    L" --dir \"" + options.dir.wstring() + L"\"";
                if (options.silent) line += L" --silent";
                if (!options.regRoot.empty()) line += L" --reg-root \"" + options.regRoot + L"\"";
                if (!options.startMenu.empty()) line += L" --start-menu \"" + options.startMenu.wstring() + L"\"";
                STARTUPINFOW si{sizeof(si)};
                PROCESS_INFORMATION pi{};
                if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                    // This process owns the foreground (its dialog was just answered); without the hand-over the copy's
                    // "removed" dialog opened behind Windows Settings > Apps (clean Windows 11 test, 7.11.2026).
                    AllowSetForegroundWindow(pi.dwProcessId);
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                    return 0; // the copy does the work (and reports it) once this process is gone
                }
            }
        }
    }
    if (options.parent)
        if (HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, options.parent)) {
            WaitForSingleObject(parent, 30000);
            CloseHandle(parent);
        }
    if (!closeRunning()) {
        report(pick(L"NotNow Shell is still running", L"NotNow Shell ещё работает"), pick(L"Close it and try again.", L"Закройте его и попробуйте ещё раз."), true);
        return 2;
    }
    // NotNow.exe --uninstall-cleanup gives back what a crashed run left changed (taskbar, work area, Snap) and takes NotNow
    // Terminal back as the default terminal; a test run (--reg-root) keeps it to its own Run key and leaves the terminal alone.
    {
        auto core = options.dir / L"NotNow.exe";
        std::wstring line = L"\"" + core.wstring() + L"\" --uninstall-cleanup";
        if (!options.regRoot.empty()) line += L" --autostart-key \"" + runKey() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (GetFileAttributesW(core.c_str()) != INVALID_FILE_ATTRIBUTES &&
            CreateProcessW(core.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, options.dir.c_str(), &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 60000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    setAutostart(false);
    DeleteFileW(launchLink().c_str());
    DeleteFileW(removeLink().c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, uninstallKey().c_str());
    auto names = readList();
    bool ok = true;
    for (auto& name : names) {
        auto file = options.dir / name;
        for (int i = 0; i < 20 && GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES && !DeleteFileW(file.c_str()); ++i) Sleep(250);
        ok = ok && GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES;
    }
    DeleteFileW((options.dir / ListFile).c_str());
    removeLeftovers();
    removeEmptyFolders(options.dir);
    RemoveDirectoryW(options.dir.c_str());
    // The folder is ours (it is named after the product): whatever is left in it goes as well.
    if (!names.empty() && options.dir.filename() == ProductName) {
        std::error_code error;
        fs::remove_all(options.dir, error);
    }
    // Like any program: the settings and data go too (owner, 5.11.2026). Not in a test run (--reg-root): that one must not
    // touch the real profile.
    if (options.regRoot.empty()) {
        std::error_code error;
        for (auto base : {knownFolder(FOLDERID_RoamingAppData), knownFolder(FOLDERID_LocalAppData)})
            if (!base.empty()) fs::remove_all(fs::path(base) / L"NotNow", error);
        wchar_t tempPath[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tempPath)) {
            for (auto it = fs::directory_iterator(tempPath, error); !error && it != fs::directory_iterator(); it.increment(error)) {
                auto name = lower(it->path().filename().wstring());
                if (name.rfind(L"aui-", 0) == 0 && (name.find(L"notnow") != std::wstring::npos || name.find(L"safe") != std::wstring::npos || name.find(L"recovery") != std::wstring::npos)) {
                    fs::remove_all(it->path(), error);
                }
            }
        }
    }
    report(ok ? std::wstring(ProductName) + pick(L" is removed", L" удалён") : std::wstring(pick(L"Could not remove everything", L"Не всё удалось удалить")),
           ok ? std::wstring() : options.dir.wstring(), !ok);
    // After the dialog: started before it, the delete ran ~2 s later while this copy was still open and a 12 MB
    // NotNowSetup-remove-*.exe stayed in %TEMP% after every uninstall (clean Windows 11 test, 7.11.2026).
    if (options.stage2) { // this copy in %TEMP% goes away after it exits
        std::wstring line = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \"" + selfPath().wstring() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return ok ? 0 : 2;
}
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    russian = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; i < count; ++i) {
        std::wstring a = args[i];
        bool next = i + 1 < count;
        if (a == L"--uninstall") options.uninstall = true;
        else if (a == L"--silent") options.silent = true;
        else if (a == L"--stage2") options.stage2 = true;
        else if (a == L"--no-autostart") options.autostart = false;
        else if (a == L"--autostart") options.autostart = true;
        else if (a == L"--dir" && next) options.dir = args[++i];
        else if (a == L"--reg-root" && next) options.regRoot = args[++i];
        else if (a == L"--start-menu" && next) options.startMenu = args[++i];
        else if (a == L"--parent" && next) options.parent = (DWORD)_wtoi(args[++i]);
    }
    LocalFree(args);
    if (options.dir.empty()) {
        if (options.uninstall && !options.stage2) {
            // Started from Windows "Apps" or the Start menu: the folder is the one this copy lives in.
            options.dir = selfPath().parent_path();
        } else
            options.dir = fs::path(knownFolder(FOLDERID_LocalAppData)) / L"Programs" / ProductName;
    }
    options.dir = fs::absolute(options.dir).lexically_normal();
    // Never work on a drive root or a system folder by mistake.
    if (options.dir.parent_path() == options.dir || options.dir.relative_path().empty()) return 2;
    int code = options.uninstall ? uninstall() : install();
    CoUninitialize();
    return code;
}
