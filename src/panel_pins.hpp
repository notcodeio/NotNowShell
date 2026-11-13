#pragma once
// Programs pinned to the panel (`[panel] pinned=` in the INI): the target of every pin is what launches it, either the path
// of an executable or "shell:AppsFolder\<application id>" for Store apps. A running window belongs to a pin when it comes
// from the same executable or has the same application id. The pure parts (list format, classification) are tested in
// tests/panel_pins_tests.hpp; the window and COM parts are below `namespace pins::shell`.
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <propsys.h>
#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace pins {
struct Pin {
    std::wstring target; // what ShellExecute starts
    std::wstring exe;    // lower-case path of the executable ("" for a Store app)
    std::wstring aumid;  // application id ("" for a plain executable)
};
inline std::wstring lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return text;
}
constexpr const wchar_t* AppsFolder = L"shell:AppsFolder\\";
// "--" in the list is a divider between groups of pins, not a program.
constexpr const wchar_t* DividerTarget = L"--";
inline Pin classify(const std::wstring& target) {
    Pin pin;
    pin.target = target;
    if (target == DividerTarget) return pin;
    if (target.size() > wcslen(AppsFolder) && !_wcsnicmp(target.c_str(), AppsFolder, wcslen(AppsFolder)))
        pin.aumid = target.substr(wcslen(AppsFolder));
    else
        pin.exe = lower(target);
    return pin;
}
inline bool isDivider(const Pin& pin) { return pin.target == DividerTarget; }
// "|" cannot be part of a Windows path: it separates the pins in the INI value. Empty parts and repeats are dropped.
inline std::vector<Pin> parse(const std::wstring& text) {
    std::vector<Pin> list;
    size_t at = 0;
    while (at <= text.size()) {
        size_t bar = text.find(L'|', at);
        if (bar == std::wstring::npos) bar = text.size();
        auto part = text.substr(at, bar - at);
        while (!part.empty() && iswspace(part.front())) part.erase(part.begin());
        while (!part.empty() && iswspace(part.back())) part.pop_back();
        if (!part.empty()) {
            auto pin = classify(part);
            bool known = pin.target != DividerTarget && std::any_of(list.begin(), list.end(), [&](const Pin& other) { return lower(other.target) == lower(pin.target); });
            if (!known) list.push_back(pin);
        }
        at = bar + 1;
    }
    return list;
}
inline std::wstring format(const std::vector<Pin>& list) {
    std::wstring text;
    for (auto& pin : list) text += (text.empty() ? L"" : L"|") + pin.target;
    return text;
}
inline int indexOf(const std::vector<Pin>& list, const std::wstring& target) {
    auto wanted = lower(target);
    for (size_t i = 0; i < list.size(); ++i)
        if (lower(list[i].target) == wanted) return (int)i;
    return -1;
}
// Does a program with this image path and application id belong to the pin?
inline bool matches(const Pin& pin, const std::wstring& imageLower, const std::wstring& aumid) {
    if (!pin.aumid.empty()) return !aumid.empty() && lower(aumid) == lower(pin.aumid);
    return !imageLower.empty() && imageLower == pin.exe;
}
// The target to pin for a running program: Store apps by their application id, everything else by the executable.
inline std::wstring targetFor(const std::wstring& image, const std::wstring& aumid) {
    bool store = !aumid.empty() && aumid.find(L'!') != std::wstring::npos; // "PackageFamily!App"
    if (store) return std::wstring(AppsFolder) + aumid;
    return image;
}
// The programs pinned to the Windows taskbar (`found`) that this panel has not looked at before (`seen`) are appended to
// `list`; `seen` grows by everything found, so a program the user unpins from the panel does not come back. A program that
// is already in `list` is not added twice. `baseline` (no `seen` list yet) only remembers what is there and adds nothing.
// True when `list` or `seen` changed.
inline bool mergeWindowsPins(std::vector<Pin>& list, std::vector<Pin>& seen, const std::vector<std::wstring>& found, bool baseline) {
    bool changed = false;
    for (auto& target : found) {
        if (target.empty() || indexOf(seen, target) >= 0) continue;
        seen.push_back(classify(target));
        changed = true;
        if (!baseline && indexOf(list, target) < 0) list.push_back(classify(target));
    }
    return changed;
}
} // namespace pins

namespace pins::shell {
inline std::wstring imageOf(HWND w) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    std::wstring image;
    if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH]{};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(process, 0, path, &size)) image = path;
        CloseHandle(process);
    }
    return image;
}
inline std::wstring aumidOf(HWND w) {
    std::wstring id;
    IPropertyStore* store = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(w, IID_PPV_ARGS(&store))) && store) {
        const PROPERTYKEY key{{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal) id = value.pwszVal;
        PropVariantClear(&value);
        store->Release();
    }
    return id;
}
// Name and icon of a target as the shell shows them (an .exe path or shell:AppsFolder\...).
inline std::wstring displayName(const std::wstring& target) {
    std::wstring name;
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&item))) && item) {
        PWSTR text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text)) && text) { name = text; CoTaskMemFree(text); }
        item->Release();
    }
    if (name.empty()) {
        auto slash = target.find_last_of(L"\\/");
        name = slash == std::wstring::npos ? target : target.substr(slash + 1);
    }
    return name;
}
inline HICON iconOf(const std::wstring& target, int size) {
    HICON icon = nullptr;
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&item))) && item) {
        IShellItemImageFactory* factory = nullptr;
        if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&factory))) && factory) {
            HBITMAP bitmap = nullptr;
            if (SUCCEEDED(factory->GetImage({size, size}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap)) && bitmap) {
                ICONINFO info{TRUE, 0, 0, nullptr, bitmap};
                info.hbmMask = CreateBitmap(size, size, 1, 1, nullptr); // all-zero mask: the colour bitmap's alpha does the work
                BITMAP measured{};
                GetObjectW(bitmap, sizeof(measured), &measured);
                if (info.hbmMask && measured.bmWidth > 0) icon = CreateIconIndirect(&info);
                if (info.hbmMask) DeleteObject(info.hbmMask);
                DeleteObject(bitmap);
            }
            factory->Release();
        }
        item->Release();
    }
    // The image factory gives nothing for some system programs (explorer.exe): without this the pin showed the icon of
    // NotNow itself, the process that owns the pin's stand-in window.
    SHFILEINFOW info{};
    if (!icon && SHGetFileInfoW(target.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon) icon = info.hIcon;
    return icon;
}
// What a shortcut (.lnk) starts: a Store app by "shell:AppsFolder\<application id>", anything else by the executable it
// points to. "" when the shortcut cannot be read. Slow (COM, disk): not for the UI thread.
inline std::wstring targetOfLink(const std::wstring& path) {
    std::wstring target;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link)) || !link) return target;
    IPersistFile* file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&file)) && file) {
        if (SUCCEEDED(file->Load(path.c_str(), STGM_READ))) {
            IPropertyStore* store = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_IPropertyStore, (void**)&store)) && store) {
                const PROPERTYKEY key{{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal && value.pwszVal[0] &&
                    wcschr(value.pwszVal, L'!'))
                    target = std::wstring(AppsFolder) + value.pwszVal; // a Store app: started by its id
                PropVariantClear(&value);
                store->Release();
            }
            if (target.empty()) {
                wchar_t exe[MAX_PATH]{};
                if (SUCCEEDED(link->GetPath(exe, MAX_PATH, nullptr, 0)) && exe[0]) target = exe;
            }
        }
        file->Release();
    }
    link->Release();
    return target;
}
// What the user pinned to the Windows taskbar (the shortcuts in "User Pinned\TaskBar"), as pin targets: a Store or
// self-naming app by its application id, everything else by the executable the shortcut starts. Explorer is left out (the
// panel has its own files button). Read on the first start (a tester lost FL Studio and every other pinned program then,
// 11.11.2026) and again whenever the folder changes: a program pinned to the Windows taskbar later appears on the panel too.
inline std::wstring windowsTaskbarFolder() {
    PWSTR roaming = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) || !roaming) return L"";
    std::wstring folder = std::wstring(roaming) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\";
    CoTaskMemFree(roaming);
    return folder;
}
inline std::vector<std::wstring> windowsTaskbarPins() {
    std::vector<std::wstring> targets;
    auto folder = windowsTaskbarFolder();
    if (folder.empty()) return targets;
    std::vector<std::wstring> links;
    WIN32_FIND_DATAW found{};
    HANDLE search = FindFirstFileW((folder + L"*.lnk").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) return targets;
    do links.push_back(folder + found.cFileName);
    while (FindNextFileW(search, &found));
    FindClose(search);
    std::sort(links.begin(), links.end()); // no order is stored next to the shortcuts: keep it stable at least
    for (auto& path : links) {
        auto target = targetOfLink(path);
        auto name = lower(target);
        bool explorer = name.size() >= 12 && name.compare(name.size() - 12, 12, L"explorer.exe") == 0;
        if (!target.empty() && !explorer) targets.push_back(target);
    }
    return targets;
}
struct Recent {
    std::wstring name, path;
};
// The recent documents of a program that names itself (explicit application id), newest first.
inline std::vector<Recent> recentOf(const std::wstring& aumid, UINT maximum = 8) {
    std::vector<Recent> list;
    if (aumid.empty()) return list;
    IApplicationDocumentLists* lists = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ApplicationDocumentLists, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&lists))) || !lists) return list;
    lists->SetAppID(aumid.c_str());
    IObjectArray* array = nullptr;
    if (SUCCEEDED(lists->GetList(ADLT_RECENT, maximum, IID_PPV_ARGS(&array))) && array) {
        UINT count = 0;
        array->GetCount(&count);
        for (UINT i = 0; i < count && list.size() < maximum; ++i) {
            IShellItem* item = nullptr;
            if (FAILED(array->GetAt(i, IID_PPV_ARGS(&item))) || !item) continue;
            Recent entry;
            PWSTR text = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text)) && text) { entry.name = text; CoTaskMemFree(text); }
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text)) && text) { entry.path = text; CoTaskMemFree(text); }
            item->Release();
            if (!entry.name.empty() && !entry.path.empty()) list.push_back(entry);
        }
        array->Release();
    }
    lists->Release();
    return list;
}
} // namespace pins::shell
