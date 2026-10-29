#pragma once
// Drag and drop of files for the file manager (OLE). The selection leaves as a shell data object, so Explorer, browsers and mail
// clients take it like a drag from Explorer itself; a drop of files from any program is reported to the owner, which copies or
// moves them (the shell operation must not run inside Drop: the source program waits for it).
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <objidl.h>
#include <cwctype>
#include <string>
#include <vector>
#include <functional>
namespace files::dnd {
class Source : public IDropSource {
    LONG refs = 1;

  public:
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropSource) { *out = this; AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override {
        auto left = InterlockedDecrement(&refs);
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape) return DRAGDROP_S_CANCEL;
        return (keys & MK_LBUTTON) ? S_OK : DRAGDROP_S_DROP;
    }
    STDMETHODIMP GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};
// The shell's own data object for items of one folder (CF_HDROP, shell ID list, drag image support).
inline IDataObject* dataObject(const std::vector<std::wstring>& paths) {
    std::vector<PIDLIST_ABSOLUTE> full;
    for (auto& path : paths) {
        PIDLIST_ABSOLUTE id = nullptr;
        if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr)) && id) full.push_back(id);
    }
    IDataObject* object = nullptr;
    if (!full.empty() && full.size() == paths.size()) {
        auto parent = ILClone(full[0]);
        if (parent && ILRemoveLastID(parent)) {
            std::vector<PCUITEMID_CHILD> kids;
            for (auto id : full) kids.push_back(ILFindLastID(id));
            if (FAILED(SHCreateDataObject(parent, (UINT)kids.size(), kids.data(), nullptr, IID_IDataObject, (void**)&object))) object = nullptr;
        }
        if (parent) ILFree(parent);
    }
    for (auto id : full) ILFree(id);
    return object;
}
// Runs the drag (modal loop, returns when the button is released); the effect the target performed, 0 when cancelled.
inline DWORD drag(const std::vector<std::wstring>& paths) {
    auto object = dataObject(paths);
    if (!object) return 0;
    auto source = new Source;
    DWORD effect = 0;
    if (DoDragDrop(object, source, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect) != DRAGDROP_S_DROP) effect = 0;
    source->Release();
    object->Release();
    return effect;
}
inline bool sameVolume(const std::wstring& a, const std::wstring& b) {
    return a.size() > 1 && b.size() > 1 && a[1] == L':' && b[1] == L':' && towupper(a[0]) == towupper(b[0]);
}
// What `where` answers for the Recycle Bin place: the drop moves the items to the bin.
inline const wchar_t* const BinTarget = L"::recycle";
inline std::wstring parentOf(const std::wstring& path) {
    auto slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}
// The effect Explorer would pick: Ctrl copies, Shift moves, otherwise a move on the same drive and a copy elsewhere.
inline DWORD chooseEffect(DWORD keys, DWORD allowed, bool sameDrive) {
    DWORD want = (keys & MK_CONTROL) ? DROPEFFECT_COPY : (keys & MK_SHIFT) ? DROPEFFECT_MOVE : sameDrive ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    if (want & allowed) return want;
    return (allowed & DROPEFFECT_COPY) ? DROPEFFECT_COPY : (allowed & DROPEFFECT_MOVE) ? DROPEFFECT_MOVE : DROPEFFECT_NONE;
}
inline std::vector<std::wstring> pathsOf(IDataObject* object) {
    std::vector<std::wstring> paths;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (FAILED(object->GetData(&format, &medium))) return paths;
    if (auto drop = (HDROP)GlobalLock(medium.hGlobal)) {
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            UINT length = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(length, L'\0');
            DragQueryFileW(drop, i, path.data(), length + 1);
            paths.push_back(path);
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return paths;
}
class Target : public IDropTarget {
    LONG refs = 1;
    std::vector<std::wstring> held; // what is being dragged (read at DragEnter: the volume decides copy or move)
    std::wstring folder;

  public:
    // Where a drop at the screen point would land ("" = nowhere); `hover` shows it (the folder row), -1 clears.
    std::function<std::wstring(POINT)> where;
    std::function<void(const std::vector<std::wstring>&, const std::wstring&, bool)> dropped;
    std::function<void()> left;
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) { *out = this; AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override {
        auto remaining = InterlockedDecrement(&refs);
        if (!remaining) delete this;
        return remaining;
    }
    STDMETHODIMP DragEnter(IDataObject* object, DWORD keys, POINTL at, DWORD* effect) override {
        held = pathsOf(object);
        return DragOver(keys, at, effect);
    }
    STDMETHODIMP DragOver(DWORD keys, POINTL at, DWORD* effect) override {
        folder = where ? where({at.x, at.y}) : L"";
        auto same = folder; // compared without the trailing slash of a drive root ("C:\" is the parent "C:" of C:\a.txt)
        if (same.size() == 3 && same[1] == L':' && same[2] == L'\\') same.pop_back();
        bool noop = true; // every dragged item already lives in the target folder
        bool inside = false; // a folder dropped into itself or below itself
        for (auto& path : held) {
            noop = noop && !_wcsicmp(parentOf(path).c_str(), same.c_str());
            inside = inside || (same.size() >= path.size() && !_wcsnicmp(same.c_str(), path.c_str(), path.size()) && (same.size() == path.size() || same[path.size()] == L'\\'));
        }
        if (held.empty() || folder.empty() || noop || inside) {
            *effect = DROPEFFECT_NONE;
            return S_OK;
        }
        if (folder == BinTarget) *effect = (*effect & DROPEFFECT_MOVE) ? DROPEFFECT_MOVE : DROPEFFECT_NONE;
        else *effect = chooseEffect(keys, *effect, sameVolume(held[0], folder));
        return S_OK;
    }
    STDMETHODIMP DragLeave() override {
        held.clear();
        if (left) left();
        return S_OK;
    }
    STDMETHODIMP Drop(IDataObject* object, DWORD keys, POINTL at, DWORD* effect) override {
        if (held.empty()) held = pathsOf(object);
        DragOver(keys, at, effect);
        auto paths = pathsOf(object);
        auto target = folder;
        held.clear();
        if (left) left();
        if (*effect != DROPEFFECT_NONE && !paths.empty() && !target.empty() && dropped) dropped(paths, target, *effect == DROPEFFECT_MOVE);
        return S_OK;
    }
};
} // namespace files::dnd
