#pragma once
#include "common.hpp"
#include <knownfolders.h>
#include <shlguid.h>
#include <propkey.h>
namespace store {
struct App {
    std::wstring name, id;
};
inline bool validId(const std::wstring& id) {
    auto separator = id.find(L'!');
    if (id.size() > 256 || separator == std::wstring::npos || separator == 0 || separator + 1 == id.size() ||
        id.find(L'!', separator + 1) != std::wstring::npos)
        return false;
    for (auto c : id)
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_' ||
              c == L'.' || c == L'-' || c == L'!'))
            return false;
    return true;
}
inline HRESULT enumerate(std::vector<App>& apps) {
    IShellItem* folder = nullptr;
    auto result =
        SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, __uuidof(IShellItem), (void**)&folder);
    if (FAILED(result)) return result;
    IEnumShellItems* items = nullptr;
    result = folder->BindToHandler(nullptr, BHID_EnumItems, __uuidof(IEnumShellItems), (void**)&items);
    folder->Release();
    if (FAILED(result)) return result;
    IShellItem* item = nullptr;
    while (apps.size() < 2048 && items->Next(1, &item, nullptr) == S_OK) {
        IShellItem2* details = nullptr;
        if (SUCCEEDED(item->QueryInterface(__uuidof(IShellItem2), (void**)&details))) {
            wchar_t* id = nullptr;
            wchar_t* name = nullptr;
            if (SUCCEEDED(details->GetString(PKEY_AppUserModel_ID, &id)) && id && validId(id) &&
                SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && name) {
                std::wstring label = name;
                std::replace(label.begin(), label.end(), L'\r', L' ');
                std::replace(label.begin(), label.end(), L'\n', L' ');
                apps.push_back({label, id});
            }
            if (id) CoTaskMemFree(id);
            if (name) CoTaskMemFree(name);
            details->Release();
        }
        item->Release();
        item = nullptr;
    }
    items->Release();
    return S_OK;
}
inline bool save(const std::wstring& path, const std::vector<App>& apps) {
    auto temp = path + L".tmp";
    auto file = _wfopen(temp.c_str(), L"wb");
    if (!file) return false;
    std::wstring text = L"\xFEFF[index]\r\ncount=" + std::to_wstring(apps.size()) + L"\r\n";
    for (size_t i = 0; i < apps.size(); ++i)
        text += L"[app:" + std::to_wstring(i) + L"]\r\nname=" + apps[i].name + L"\r\nid=" + apps[i].id + L"\r\n";
    bool ok = fwrite(text.data(), sizeof(wchar_t), text.size(), file) == text.size();
    if (fclose(file) != 0) ok = false;
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}
// Reads the index written by save() in one pass. GetPrivateProfileString would
// reopen and reparse the file for every key, which is quadratic for 2048 apps.
inline std::vector<App> load(const std::wstring& path) {
    std::vector<App> apps;
    auto file = _wfopen(path.c_str(), L"rb");
    if (!file) return apps;
    std::wstring text;
    wchar_t buffer[4096];
    size_t read = 0;
    while ((read = fread(buffer, sizeof(wchar_t), 4096, file)) > 0 && text.size() < (8u << 20))
        text.append(buffer, read);
    fclose(file);
    if (!text.empty() && text[0] == 0xFEFF) text.erase(0, 1);
    std::wstring name, id;
    bool inApp = false;
    auto flush = [&] {
        if (inApp && !name.empty() && validId(id) && apps.size() < 2048) apps.push_back({name, id});
        name.clear();
        id.clear();
    };
    size_t pos = 0;
    while (pos < text.size()) {
        auto end = text.find(L'\n', pos);
        if (end == std::wstring::npos) end = text.size();
        auto line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (!line.empty() && line[0] == L'[') {
            flush();
            inApp = line.rfind(L"[app:", 0) == 0;
        } else if (inApp) {
            if (line.rfind(L"name=", 0) == 0)
                name = line.substr(5);
            else if (line.rfind(L"id=", 0) == 0)
                id = line.substr(3);
        }
        pos = end + 1;
    }
    flush();
    return apps;
}
inline HRESULT activate(const std::wstring& id) {
    if (!validId(id)) return E_INVALIDARG;
    IApplicationActivationManager* manager = nullptr;
    auto result = CoCreateInstance(__uuidof(ApplicationActivationManager), nullptr, CLSCTX_LOCAL_SERVER,
                                   __uuidof(IApplicationActivationManager), (void**)&manager);
    if (FAILED(result)) return result;
    CoAllowSetForegroundWindow(manager, nullptr);
    DWORD process = 0;
    result = manager->ActivateApplication(id.c_str(), nullptr, AO_NOERRORUI, &process);
    manager->Release();
    return result;
}
} // namespace store
