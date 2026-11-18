#pragma once
// Part of tray.cpp: files dropped on the file shelf's icon in the tray row.
// The tray window is an OLE drop target (RegisterDragDrop); over the shelf icon it accepts files ("copy": nothing is moved), lights the
// icon, and keeps the shelf card open beside it (NotNowShelf.exe, WM_APP+2). A drop writes the paths to `<ini>.shelfdrop.<tick>`
// (UTF-16, one per line) and posts WM_APP+3: no synchronous call into the shelf process from this thread (src/shelf.cpp reads them).
static bool oleReady = false, dropRegistered = false;
static int shelfSlotAt(POINTL screen) {
    if (!tray) return -1;
    POINT p{screen.x, screen.y};
    ScreenToClient(tray, &p);
    int x = vertical() ? p.y : p.x;
    if (x < 0 || x >= leadCells() * cell) return -1;
    int slot = slotAt(x);
    return slot >= 0 && slot < lead() && indicators[slot].kind == Indicator::Shelf ? slot : -1;
}
static std::vector<std::wstring> droppedPaths(IDataObject* data) {
    std::vector<std::wstring> paths;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium))) return paths;
    if (auto drop = (HDROP)GlobalLock(medium.hGlobal)) {
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT k = 0; k < n; ++k) {
            UINT len = DragQueryFileW(drop, k, nullptr, 0);
            std::wstring path(len, L'\0');
            DragQueryFileW(drop, k, path.data(), len + 1);
            paths.push_back(path);
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return paths;
}
struct ShelfDropTarget final : IDropTarget {
    LONG refs = 1;
    HWND owner = nullptr; // the shelf island's window (owner, 18.11.2026: the pulled-out shelf takes files too); null = the tray row
    bool files = false;
    int lit = -1;           // the slot lit while a drag is over it
    ULONGLONG openedAt = 0; // when the shelf was last asked to keep its card open
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }
    // The slot of the shelf under the drag: in the tray row its slot, on the island 0 (the whole island is the icon).
    int slotOf(POINTL at) {
        if (!owner) return shelfSlotAt(at);
        auto s = satelliteOf(owner);
        return s && s->kind == Indicator::Shelf ? 0 : -1;
    }
    POINT anchorOf(int slot) { return owner ? satelliteAnchor(owner) : flyoutPoint(slotStart(slot) + slotLength(slot) / 2); }
    void light(int slot) {
        if (slot == lit) return;
        lit = slot;
        if (owner) {
            if (auto s = satelliteOf(owner)) s->hot = slot >= 0;
            InvalidateRect(owner, nullptr, FALSE);
        } else
            hover = slot;
        tip.hideNow();
        kick();
    }
    void over(POINTL at, DWORD* effect) {
        int slot = files ? slotOf(at) : -1;
        *effect = slot >= 0 ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        light(slot);
        if (slot >= 0 && GetTickCount64() - openedAt > 300) { // the card hangs beside the icon while the drag stays over it
            openedAt = GetTickCount64();
            if (HWND shelf = shelfWindow()) {
                POINT anchor = anchorOf(slot);
                PostMessageW(shelf, WM_APP + 2, (WPARAM)anchor.x, (LPARAM)anchor.y);
            }
        }
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL at, DWORD* effect) override {
        FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        files = SUCCEEDED(data->QueryGetData(&format));
        openedAt = 0;
        over(at, effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL at, DWORD* effect) override {
        over(at, effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        light(-1);
        if (!owner) hover = -1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL at, DWORD* effect) override {
        *effect = DROPEFFECT_NONE;
        int slot = files ? slotOf(at) : -1;
        bool onIcon = slot >= 0;
        light(-1);
        if (!owner) hover = -1;
        if (!onIcon) return S_OK;
        auto paths = droppedPaths(data);
        HWND shelf = shelfWindow();
        if (paths.empty() || !shelf) return S_OK;
        std::wstring text;
        for (auto& p : paths) text += p + L"\n";
        std::wstring file = std::wstring(host.config) + L".shelfdrop." + std::to_wstring(GetTickCount64());
        HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return S_OK;
        DWORD written = 0;
        WriteFile(h, text.data(), (DWORD)(text.size() * sizeof(wchar_t)), &written, nullptr);
        CloseHandle(h);
        POINT anchor = anchorOf(slot);
        PostMessageW(shelf, WM_APP + 3, 0, 0);
        PostMessageW(shelf, WM_APP + 2, (WPARAM)anchor.x, (LPARAM)anchor.y);
        *effect = DROPEFFECT_COPY;
        return S_OK;
    }
};
static void startShelfDrop() {
    if (!tray || dropRegistered) return;
    HRESULT ole = OleInitialize(nullptr);
    oleReady = SUCCEEDED(ole);
    HRESULT drop = E_FAIL;
    if (oleReady) {
        auto* target = new ShelfDropTarget;
        drop = RegisterDragDrop(tray, target);
        dropRegistered = SUCCEEDED(drop);
        target->Release();
    }
    wchar_t note[96];
    swprintf(note, 96, L"Tray: shelf drop target ole=%08lX register=%08lX", (unsigned long)ole, (unsigned long)drop);
    startupLog(host, note);
}
// The shelf island's window takes files as the tray row's icon does (called from placeSatellites / dropSatellite, on the tray thread).
static bool dropReady() { return oleReady && dropRegistered; }
static void dropTargetOn(HWND window) {
    if (!oleReady || !window) return;
    auto* target = new ShelfDropTarget;
    target->owner = window;
    RegisterDragDrop(window, target);
    target->Release();
}
static void dropTargetOff(HWND window) {
    if (oleReady && window) RevokeDragDrop(window);
}
static void stopShelfDrop() {
    if (dropRegistered && tray) RevokeDragDrop(tray);
    dropRegistered = false;
    if (oleReady) OleUninitialize();
    oleReady = false;
}
