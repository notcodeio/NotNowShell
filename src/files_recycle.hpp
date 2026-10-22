#pragma once
#include "files_model.hpp"
#include <shobjidl.h>

// The Recycle Bin inside Files. Everything goes through the shell, nothing of the bin's own format is read:
// - list(): the items of FOLDERID_RecycleBinFolder with their original folder and deletion time (shell properties);
// - restore(): the bin's own "undelete" verb (Windows asks itself when the name is taken again);
// - erase(): IFileOperation delete without undo; empty(): SHEmptyRecycleBin; query(): SHQueryRecycleBin;
// - watch(): SHChangeNotifyRegister on the bin (deletions from Explorer or other programs show up at once).
// Entries keep their shell parsing name in `item` (the handle for restore/erase) and their file in `path` (preview).
namespace recycle {
inline const wchar_t* const Location = L"shell:RecycleBinFolder";
inline bool is(const std::wstring& path) {
    return !_wcsicmp(path.c_str(), Location) || !_wcsicmp(path.c_str(), L"shell:RecycleBin") ||
           !_wcsicmp(path.c_str(), L"Корзина") || !_wcsicmp(path.c_str(), L"Recycle Bin");
}
// Property keys by value (propkey.h needs INITGUID or propsys.lib; clang here ignores __declspec(uuid) anyway).
inline PROPERTYKEY key(DWORD a, WORD b, WORD c, BYTE d0, BYTE d1, BYTE d2, BYTE d3, BYTE d4, BYTE d5, BYTE d6, BYTE d7, DWORD id) {
    return PROPERTYKEY{GUID{a, b, c, {d0, d1, d2, d3, d4, d5, d6, d7}}, id};
}
inline PROPERTYKEY storage(DWORD id) { // FMTID_Storage: 10 ItemNameDisplay, 12 Size, 14 DateModified
    return key(0xB725F130, 0x47EF, 0x101A, 0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC, id);
}
inline PROPERTYKEY displaced(DWORD id) { // FMTID_Displaced: 2 DeletedFrom, 3 DateDeleted
    return key(0x9B174B33, 0x40FF, 0x11D2, 0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71, id);
}
inline std::wstring take(PWSTR text) {
    std::wstring value = text ? text : L"";
    CoTaskMemFree(text);
    return value;
}
// Needs COM on the calling thread.
inline bool list(std::vector<files::Entry>& out, DWORD& error) {
    out.clear();
    error = 0;
    IShellItem* bin = nullptr;
    IEnumShellItems* items = nullptr;
    HRESULT result = SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr, IID_IShellItem, (void**)&bin);
    if (SUCCEEDED(result)) result = bin->BindToHandler(nullptr, BHID_EnumItems, IID_IEnumShellItems, (void**)&items);
    if (FAILED(result)) {
        if (bin) bin->Release();
        error = (DWORD)result;
        return false;
    }
    IShellItem* item = nullptr;
    while (items->Next(1, &item, nullptr) == S_OK) {
        IShellItem2* details = nullptr;
        if (SUCCEEDED(item->QueryInterface(IID_IShellItem2, (void**)&details))) {
            files::Entry entry{};
            PWSTR text = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEEDITING, &text))) entry.name = take(text);
            else if (SUCCEEDED(details->GetString(storage(10), &text))) entry.name = take(text);
            // The ID list inside the bin, not the parsing name: that is the path of the $R file, and a menu for it
            // is an ordinary file's menu (no "undelete").
            PIDLIST_ABSOLUTE id = nullptr;
            if (SUCCEEDED(SHGetIDListFromObject(item, &id)) && id) {
                auto bytes = (const BYTE*)id;
                entry.item.assign(bytes, bytes + ILGetSize(id));
                CoTaskMemFree(id);
            }
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) entry.path = take(text);
            if (SUCCEEDED(details->GetString(displaced(2), &text))) entry.origin = take(text);
            details->GetUInt64(storage(12), &entry.size);
            details->GetFileTime(displaced(3), &entry.deleted);
            details->GetFileTime(storage(14), &entry.modified);
            SFGAOF attributes = 0;
            item->GetAttributes(SFGAO_FOLDER, &attributes);
            entry.attributes = (attributes & SFGAO_FOLDER) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            // Every name the shell gives follows Explorer's "hide extensions"; Files shows extensions everywhere, and
            // the $R file keeps the original one.
            auto dot = entry.path.find_last_of(L".\\");
            if (!(attributes & SFGAO_FOLDER) && dot != std::wstring::npos && entry.path[dot] == L'.') {
                auto extension = entry.path.substr(dot);
                if (entry.name.size() < extension.size() ||
                    _wcsicmp(entry.name.c_str() + entry.name.size() - extension.size(), extension.c_str()))
                    entry.name += extension;
            }
            if (!entry.item.empty()) out.push_back(std::move(entry));
            details->Release();
        }
        item->Release();
    }
    items->Release();
    bin->Release();
    return true;
}
using Items = std::vector<std::vector<BYTE>>;
inline HRESULT arrayOf(const Items& items, IShellItemArray** out) {
    *out = nullptr;
    std::vector<PCIDLIST_ABSOLUTE> ids;
    for (auto& item : items)
        if (item.size() >= sizeof(USHORT)) ids.push_back((PCIDLIST_ABSOLUTE)item.data());
    return ids.empty() ? HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
                       : SHCreateShellItemArrayFromIDLists((UINT)ids.size(), ids.data(), out);
}
// Puts the items back where they were deleted from.
inline HRESULT restore(HWND owner, const Items& names) {
    IShellItemArray* array = nullptr;
    IContextMenu* menu = nullptr;
    HRESULT result = arrayOf(names, &array);
    if (SUCCEEDED(result)) result = array->BindToHandler(nullptr, BHID_SFUIObject, IID_IContextMenu, (void**)&menu);
    HMENU popup = SUCCEEDED(result) ? CreatePopupMenu() : nullptr;
    if (popup) result = menu->QueryContextMenu(popup, 0, 1, 0x7FFF, CMF_NORMAL);
    if (popup && SUCCEEDED(result)) {
        CMINVOKECOMMANDINFOEX info{};
        info.cbSize = sizeof(info);
        info.fMask = CMIC_MASK_UNICODE;
        info.hwnd = owner;
        info.lpVerb = "undelete";
        info.lpVerbW = L"undelete";
        info.nShow = SW_SHOWNORMAL;
        result = menu->InvokeCommand((CMINVOKECOMMANDINFO*)&info);
    }
    if (popup) DestroyMenu(popup);
    if (menu) menu->Release();
    if (array) array->Release();
    return result;
}
// Deletes the items for good (the caller has asked). S_FALSE: the user cancelled the shell's progress.
inline HRESULT erase(HWND owner, const Items& names) {
    IShellItemArray* array = nullptr;
    IFileOperation* operation = nullptr;
    HRESULT result = arrayOf(names, &array);
    if (SUCCEEDED(result))
        result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, (void**)&operation);
    if (SUCCEEDED(result)) result = operation->SetOwnerWindow(owner);
    if (SUCCEEDED(result)) result = operation->SetOperationFlags(FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR);
    if (SUCCEEDED(result)) result = operation->DeleteItems(array);
    if (SUCCEEDED(result)) result = operation->PerformOperations();
    BOOL aborted = FALSE;
    if (SUCCEEDED(result) && SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && aborted) result = S_FALSE;
    if (operation) operation->Release();
    if (array) array->Release();
    return result;
}
inline HRESULT empty(HWND owner) { return SHEmptyRecycleBinW(owner, nullptr, SHERB_NOCONFIRMATION | SHERB_NOSOUND); }
inline bool query(ULONGLONG& count, ULONGLONG& bytes) {
    SHQUERYRBINFO info{};
    info.cbSize = sizeof(info);
    if (FAILED(SHQueryRecycleBinW(nullptr, &info))) return false;
    count = (ULONGLONG)info.i64NumItems;
    bytes = (ULONGLONG)info.i64Size;
    return true;
}
// Change notifications of the bin as `message` (SHCNRF_NewDelivery: lock and unlock in the handler). 0 on failure.
inline ULONG watch(HWND owner, UINT message) {
    PIDLIST_ABSOLUTE bin = nullptr;
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &bin))) return 0;
    SHChangeNotifyEntry entry{bin, TRUE};
    ULONG id = SHChangeNotifyRegister(owner, SHCNRF_ShellLevel | SHCNRF_InterruptLevel | SHCNRF_NewDelivery, SHCNE_ALLEVENTS,
                                      message, 1, &entry);
    CoTaskMemFree(bin);
    return id;
}
} // namespace recycle
