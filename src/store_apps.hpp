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
