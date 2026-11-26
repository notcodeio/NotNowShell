#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "ui_icons.hpp"
#include "vsync.hpp"
#include "clip_model.hpp"
#include "clip_seal.hpp"
#include "quick_model.hpp"
#include "text_field.hpp"
#include "flyout_frame.hpp"
#include "crash_handler.hpp"
#include "uipi.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <atomic>
#include <map>
#include <thread>
#include <condition_variable>
#include <deque>
#include <mutex>
// Clipboard history. One exe, two roles:
//   --watch [--parent <pid>] : hidden, listens for clipboard changes (AddClipboardFormatListener) and keeps the history in
//                              `<ini>.clipboard` (images as bitmaps in `<ini>.clipboard.d`). The launcher module starts it.
//   --show                   : the window (Mod+V): search box, pinned entries, the history; Enter or a click pastes the entry
//                              into the window that was active before. A second launch closes it.
// Entries the owner marks as private (password managers: ExcludeClipboardContentFromMonitorProcessing,
// CanIncludeInClipboardHistory = 0) are never stored.
static std::wstring configPath;
static std::wstring storePath() { return configPath + L".clipboard"; }
static std::wstring blobDir() { return configPath + L".clipboard.d"; }
// Files next to the history: <id>.bmp (an image), <id>.rtf and <id>.htm (the formatting of a text, R53). `kind` picks the extension.
enum BlobKind { BlobImage = 0, BlobRtf = 1, BlobHtml = 2 };
static std::wstring blobPath(unsigned long long id, int kind = BlobImage) {
    static const wchar_t* extensions[] = {L".bmp", L".rtf", L".htm"};
    return blobDir() + L"\\" + std::to_wstring(id) + extensions[kind];
}
static unsigned long long blobKey(unsigned long long id, int kind) { return id * 4 + (unsigned)kind; }
static std::wstring blobPathOfKey(unsigned long long key) { return blobPath(key / 4, (int)(key % 4)); }
static const wchar_t* WatchClass = L"NotNow.ClipWatch";
static const wchar_t* ShowClass = L"NotNow.Clip";
enum ClipCommand : ULONG_PTR { CmdPin = 1, CmdRemove = 2, CmdClear = 3, CmdPromote = 4 };
static bool enabledSetting() { return GetPrivateProfileIntW(L"clipboard", L"enabled", 0, configPath.c_str()) != 0; }
static size_t limitSetting() { return (size_t)number(configPath.c_str(), L"clipboard", L"limit", 50, 5, 500); }
static unsigned daysSetting() { return (unsigned)number(configPath.c_str(), L"clipboard", L"days", 30, 0, 3650); }
static bool persistSetting() { return GetPrivateProfileIntW(L"clipboard", L"persist", 0, configPath.c_str()) != 0; }
static unsigned long long fileTimeNow() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
// ---- Sealing: what the history keeps on disk is locked with AES-GCM, the key wrapped with DPAPI (clip_seal.hpp) (R55) ------------------------------------------------
// The store, the image files and the formatting files start with SealMagic and then hold a CryptProtectData blob: another
// Windows user, or a copy of the files on another PC, cannot read them. A file without the magic is an older, plain one: it
// is read as it is and sealed the next time it is written (the watcher seals what is there at its start). `[clipboard]
// encrypt=0` writes plain files again (the history only in memory, persist=0, never reaches the disk anyway). A sealed file
// that cannot be opened (another user, a damaged blob) reads as empty: a history that is gone, never a crash.
static bool encryptSetting() { return GetPrivateProfileIntW(L"clipboard", L"encrypt", 1, configPath.c_str()) != 0; }
static std::string readRaw(const std::wstring& path) {
    std::string bytes;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (1ll << 31)) {
        bytes.resize((size_t)size.QuadPart);
        DWORD got = 0;
        if (!ReadFile(f, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(f);
    return bytes;
}
static std::string readFile(const std::wstring& path) { return clip::unseal(readRaw(path)); }
// Writes through a temporary file, sealed (see above): the bytes on disk are never the plain history.
static bool writeFileAtomic(const std::wstring& path, const void* data, size_t size) {
    auto sealed = clip::seal(std::string((const char*)data, size), encryptSetting());
    auto temp = path + L".tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(f, sealed.data(), (DWORD)sealed.size(), &put, nullptr) && put == sealed.size();
    CloseHandle(f);
    return ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
// ================================================== the watcher ==================================================
namespace watch {
static HWND hwnd;
static std::vector<clip::Entry> list;
static UINT ownFormat;
static DWORD lastSequence = 0, parentPid = 0;
// Memory-only history ([clipboard] persist=0, the default). The window is another process and reads the same files, so the
// files stay, but as "volatile" ones (review 6.11.2026; before, a plain file kept every copied text on disk until a clean exit):
// the watcher holds each open with FILE_FLAG_DELETE_ON_CLOSE, so Windows deletes it as soon as the watcher ends in any way
// (exit, crash, kill), and FILE_ATTRIBUTE_TEMPORARY keeps the data in the file cache instead of writing it out. Only a power
// cut can leave one, and the next start deletes it. The mode is chosen once at start; a change of the setting during the
// session is applied at exit (switched to "keep": the session's history is written as normal files; switched off: deleted).
static bool memoryOnly = false;
static HANDLE storeHandle = INVALID_HANDLE_VALUE;
static std::map<unsigned long long, HANDLE> blobHandles;
static HANDLE openVolatile(const std::wstring& path) {
    return CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
}
static bool writeVolatile(HANDLE f, const void* data, size_t size) {
    LARGE_INTEGER zero{};
    DWORD put = 0;
    return SetFilePointerEx(f, zero, nullptr, FILE_BEGIN) && WriteFile(f, data, (DWORD)size, &put, nullptr) && put == size && SetEndOfFile(f);
}
static void deleteBlobFile(unsigned long long id, int kind) {
    auto open = blobHandles.find(blobKey(id, kind));
    if (open != blobHandles.end()) {
        CloseHandle(open->second); // delete-on-close: the file goes with the handle
        blobHandles.erase(open);
    } else
        DeleteFileW(blobPath(id, kind).c_str());
}
static void deleteBlob(const clip::Entry& e) {
    if (e.type == clip::Type::Image) deleteBlobFile(e.id, BlobImage);
    if (e.formats & clip::FormatRtf) deleteBlobFile(e.id, BlobRtf);
    if (e.formats & clip::FormatHtml) deleteBlobFile(e.id, BlobHtml);
}
static bool writeBlob(unsigned long long id, const std::string& bytes, int kind = BlobImage) {
    CreateDirectoryW(blobDir().c_str(), nullptr);
    if (!memoryOnly) return writeFileAtomic(blobPath(id, kind), bytes.data(), bytes.size());
    deleteBlobFile(id, kind); // a text copied again with other formatting: the old file goes first
    HANDLE f = openVolatile(blobPath(id, kind));
    if (f == INVALID_HANDLE_VALUE) return false;
    if (!writeVolatile(f, bytes.data(), bytes.size())) {
        CloseHandle(f);
        return false;
    }
    blobHandles[blobKey(id, kind)] = f;
    return true;
}
// Memory-only start: whatever an earlier run left (a power cut, a build before 6.11.2026, the images of pinned entries
// that a clean exit used to leave behind) is removed.
static void removeLeftovers() {
    DeleteFileW(storePath().c_str());
    DeleteFileW((storePath() + L".tmp").c_str());
    WIN32_FIND_DATAW found{};
    HANDLE search = FindFirstFileW((blobDir() + L"\\*").c_str(), &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((blobDir() + L"\\" + found.cFileName).c_str());
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    RemoveDirectoryW(blobDir().c_str());
}
static void save() {
    auto bytes = clip::serialize(list);
    if (!memoryOnly) {
        writeFileAtomic(storePath(), bytes.data(), bytes.size());
        return;
    }
    if (storeHandle == INVALID_HANDLE_VALUE) storeHandle = openVolatile(storePath());
    if (storeHandle != INVALID_HANDLE_VALUE) writeVolatile(storeHandle, bytes.data(), bytes.size());
}
static void load() { list = clip::parse(readFile(storePath())); }
// At the start: a store, an image or a formatting file that an older build left plain is written again, sealed.
static void sealWhatIsPlain() {
    if (!encryptSetting()) return;
    auto plain = [](const std::wstring& path) {
        auto raw = readRaw(path);
        return !raw.empty() && !clip::isCurrent(raw); // plain, or sealed by the first build (slow on pictures)
    };
    for (auto& e : list) {
        if (e.type == clip::Type::Image && plain(blobPath(e.id, BlobImage))) writeBlob(e.id, readFile(blobPath(e.id, BlobImage)), BlobImage);
        if ((e.formats & clip::FormatRtf) && plain(blobPath(e.id, BlobRtf))) writeBlob(e.id, readFile(blobPath(e.id, BlobRtf)), BlobRtf);
        if ((e.formats & clip::FormatHtml) && plain(blobPath(e.id, BlobHtml))) writeBlob(e.id, readFile(blobPath(e.id, BlobHtml)), BlobHtml);
    }
    if (plain(storePath())) save();
}
static void dropped(const std::vector<clip::Entry>& gone) {
    for (auto& e : gone) deleteBlob(e);
}
constexpr size_t TextLimit = 1u << 20;       // characters
constexpr SIZE_T ImageLimit = 64u << 20;      // bytes of a picture (a 4K screenshot is about 33 MB); a bigger one is not kept
constexpr SIZE_T FormatLimit = 16u << 20;     // bytes of the RTF or the HTML of one text; a bigger one is not kept (the plain text still is)
// RTF and HTML ("Rich Text Format", "HTML Format") of the text on the clipboard: the bytes as the program put them, without the padding.
static std::string formatBytes(UINT format) {
    std::string out;
    if (!format || !IsClipboardFormatAvailable(format)) return out;
    if (auto h = GetClipboardData(format)) {
        SIZE_T size = GlobalSize(h);
        auto p = (const char*)GlobalLock(h);
        if (p && size > 0 && size <= FormatLimit) {
            while (size > 0 && p[size - 1] == '\0') --size;
            out.assign(p, size);
        }
        if (p) GlobalUnlock(h);
    }
    return out;
}
static std::wstring globalText(HGLOBAL h) {
    auto p = (const wchar_t*)GlobalLock(h);
    if (!p) return {};
    size_t room = GlobalSize(h) / sizeof(wchar_t), n = 0;
    while (n < room && p[n]) ++n;
    // Up to a million characters; a longer text is not kept at all (a silently cut copy would paste something else than was copied).
    std::wstring out = n > TextLimit ? std::wstring() : std::wstring(p, n);
    GlobalUnlock(h);
    return out;
}
// Reads the clipboard into an entry (and, for an image, the bitmap file bytes). False when there is nothing to keep.
static bool read(clip::Entry& entry, std::string& bitmap, std::string* rtf = nullptr, std::string* html = nullptr) {
    static const UINT rtfFormat = RegisterClipboardFormatW(L"Rich Text Format");
    static const UINT htmlFormat = RegisterClipboardFormatW(L"HTML Format");
    static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    static const UINT viewerIgnore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    static const UINT canInclude = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    bool opened = false;
    for (int i = 0; i < 12 && !opened; ++i) {
        opened = OpenClipboard(hwnd) != 0;
        if (!opened) Sleep(25);
    }
    if (!opened) return false;
    bool keep = false;
    if (!IsClipboardFormatAvailable(exclude) && !IsClipboardFormatAvailable(viewerIgnore) && !IsClipboardFormatAvailable(ownFormat)) {
        bool allowed = true;
        if (IsClipboardFormatAvailable(canInclude))
            if (auto h = GetClipboardData(canInclude))
                if (auto p = (const DWORD*)GlobalLock(h)) {
                    allowed = GlobalSize(h) < sizeof(DWORD) || *p != 0;
                    GlobalUnlock(h);
                }
        if (allowed) {
            if (IsClipboardFormatAvailable(CF_HDROP)) {
                if (auto drop = (HDROP)GetClipboardData(CF_HDROP)) {
                    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
                    std::wstring paths;
                    for (UINT i = 0; i < n && i < 200; ++i) {
                        wchar_t path[MAX_PATH * 4]{};
                        if (DragQueryFileW(drop, i, path, MAX_PATH * 4)) paths += (paths.empty() ? L"" : L"\n") + std::wstring(path);
                    }
                    if (!paths.empty()) {
                        entry.type = clip::Type::Files;
                        entry.text = paths;
                        entry.count = (int)std::min<UINT>(n, 200);
                        keep = true;
                    }
                }
            } else if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
                if (auto h = GetClipboardData(CF_UNICODETEXT)) {
                    auto text = globalText(h);
                    if (!clip::trimmed(text).empty()) {
                        entry.type = clip::Type::Text;
                        entry.text = text;
                        keep = true;
                        // The formatting rides along (R53): the same privacy rules, the clipboard was already cleared for them above.
                        if (rtf) *rtf = formatBytes(rtfFormat);
                        if (html) *html = formatBytes(htmlFormat);
                        entry.formats = (rtf && !rtf->empty() ? clip::FormatRtf : 0) | (html && !html->empty() ? clip::FormatHtml : 0);
                    }
                }
            } else if (IsClipboardFormatAvailable(CF_DIB)) {
                if (auto h = GetClipboardData(CF_DIB)) {
                    SIZE_T size = GlobalSize(h);
                    auto p = (const BYTE*)GlobalLock(h);
                    if (p && size > sizeof(BITMAPINFOHEADER) && size < ImageLimit) {
                        auto header = (const BITMAPINFOHEADER*)p;
                        DWORD palette = header->biClrUsed ? header->biClrUsed : (header->biBitCount <= 8 ? (1u << header->biBitCount) : 0);
                        DWORD masks = header->biCompression == BI_BITFIELDS && header->biSize == sizeof(BITMAPINFOHEADER) ? 12 : 0;
                        DWORD offset = 14 + header->biSize + palette * 4 + masks;
                        BITMAPFILEHEADER file{};
                        file.bfType = 0x4D42;
                        file.bfSize = (DWORD)(14 + size);
                        file.bfOffBits = offset;
                        bitmap.assign((const char*)&file, 14);
                        bitmap.append((const char*)p, size);
                        entry.type = clip::Type::Image;
                        entry.text = std::to_wstring(header->biWidth) + L"x" + std::to_wstring(std::abs(header->biHeight));
                        keep = true;
                    }
                    if (p) GlobalUnlock(h);
                }
            }
        }
    }
    CloseClipboard();
    return keep;
}
static void update() {
    if (!enabledSetting()) return;
    DWORD sequence = GetClipboardSequenceNumber();
    if (sequence == lastSequence) return;
    lastSequence = sequence;
    clip::Entry entry;
    std::string bitmap, rtf, html;
    if (!read(entry, bitmap, &rtf, &html)) return;
    entry.id = clip::nextId(list);
    entry.time = fileTimeNow();
    if (entry.type == clip::Type::Image && !writeBlob(entry.id, bitmap)) return;
    int before = 0; // the same text copied again keeps its entry (and its id): its old formatting files are replaced or removed
    for (auto& old : list)
        if (old.type == entry.type && old.text == entry.text) before = old.formats;
    clip::push(list, entry);
    if (entry.type == clip::Type::Text) {
        auto& kept = list.front();
        int now = 0;
        if (!rtf.empty() && writeBlob(kept.id, rtf, BlobRtf)) now |= clip::FormatRtf;
        if (!html.empty() && writeBlob(kept.id, html, BlobHtml)) now |= clip::FormatHtml;
        if ((before & clip::FormatRtf) && !(now & clip::FormatRtf)) deleteBlobFile(kept.id, BlobRtf);
        if ((before & clip::FormatHtml) && !(now & clip::FormatHtml)) deleteBlobFile(kept.id, BlobHtml);
        kept.formats = now;
    }
    dropped(clip::prune(list, limitSetting(), daysSetting(), fileTimeNow()));
    save();
}
static unsigned long long idOf(const COPYDATASTRUCT* c) {
    unsigned long long id = 0;
    if (c->cbData >= sizeof(id) && c->lpData) memcpy(&id, c->lpData, sizeof(id));
    return id;
}
static bool wiped = false;
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_CLIPBOARDUPDATE: SetTimer(w, 1, 150, nullptr); return 0; // the owner may still be writing: look when it settles
        case WM_TIMER:
            if (a == 1) {
                KillTimer(w, 1);
                update();
            } else if (a == 3) { // the history was switched off in the settings: nothing stays, the watcher ends
                if (!enabledSetting()) {
                    for (auto& e : list) deleteBlob(e);
                    list.clear();
                    wiped = true;
                    PostQuitMessage(0);
                }
            } else if (a == 2) {
                static HANDLE parent = nullptr;
                if (parentPid && !parent) parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
                if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) PostQuitMessage(0);
            }
            return 0;
        case WM_COPYDATA: {
            auto c = (const COPYDATASTRUCT*)b;
            if (!c) return FALSE;
            clip::Entry gone;
            bool changed = false;
            switch (c->dwData) {
                case CmdPin: changed = clip::togglePin(list, idOf(c)); break;
                case CmdRemove:
                    if (clip::remove(list, idOf(c), &gone)) deleteBlob(gone), changed = true;
                    break;
                case CmdClear: {
                    auto gone = clip::clearUnpinned(list);
                    dropped(gone);
                    changed = !gone.empty();
                    break;
                }
                case CmdPromote: changed = clip::promote(list, idOf(c), fileTimeNow()); break;
            }
            if (changed) save();
            return TRUE;
        }
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
static int run(DWORD parentId) {
    parentPid = parentId;
    if (FindWindowExW(HWND_MESSAGE, nullptr, WatchClass, nullptr)) return 0; // already running
    if (!enabledSetting()) return 0;
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = WatchClass;
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    hwnd = CreateWindowExW(0, WatchClass, L"NotNow Shell clipboard", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return 1;
    ownFormat = RegisterClipboardFormatW(L"NotNow.Clip.Own");
    memoryOnly = !persistSetting();
    if (!memoryOnly) {
        load();
        sealWhatIsPlain();
    } else {
        removeLeftovers();
        list.clear();
        save(); // the (empty) volatile store exists from the start, so the window never reads an old one
    }
    if (parentPid) {
    }
    AddClipboardFormatListener(hwnd);
    if (parentPid) {
        SetTimer(hwnd, 2, 2000, nullptr);
    }
    SetTimer(hwnd, 3, 1500, nullptr);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    RemoveClipboardFormatListener(hwnd);
    if (wiped) { // switched off: close the memory-only files (that deletes them) and remove whatever is on disk
        for (auto& open : blobHandles) CloseHandle(open.second);
        blobHandles.clear();
        if (storeHandle != INVALID_HANDLE_VALUE) CloseHandle(storeHandle);
        storeHandle = INVALID_HANDLE_VALUE;
        removeLeftovers();
        return 0;
    }
    bool keep = persistSetting(); // the setting now: it may have been switched since the start
    if (memoryOnly) { // closing the handles deletes the files (a crash or kill does the same)
        for (auto& open : blobHandles) {
            std::string bytes;
            LARGE_INTEGER size{}, zero{};
            if (keep && GetFileSizeEx(open.second, &size) && size.QuadPart > 0 && size.QuadPart < (1ll << 31) &&
                SetFilePointerEx(open.second, zero, nullptr, FILE_BEGIN)) {
                bytes.resize((size_t)size.QuadPart);
                DWORD got = 0;
                if (!ReadFile(open.second, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
                bytes.resize(got);
            }
            CloseHandle(open.second);
            if (!bytes.empty()) writeFileAtomic(blobPathOfKey(open.first), bytes.data(), bytes.size());
        }
        blobHandles.clear();
        if (storeHandle != INVALID_HANDLE_VALUE) CloseHandle(storeHandle);
        storeHandle = INVALID_HANDLE_VALUE;
        if (keep) { // switched to "keep" during the session: this session's history stays
            memoryOnly = false;
            save();
        } else
            RemoveDirectoryW(blobDir().c_str());
    } else if (!keep) { // switched to memory-only during the session: nothing stays
        for (auto& e : list) deleteBlob(e);
        removeLeftovers();
    }
    return 0;
}
} // namespace watch
// ================================================== the window ==================================================
static HWND window, previous;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static flyouts::Placement placement;
static flyouts::Shown frameShown;
static vsync::Pump frames;
static int dpi = 96, panelWidth = 0, anchorX = 0, anchorY = 0;
static bool anchored = false, closing = false, activated = false;
static double openedAt = 0, closingAt = 0, lastTick = 0;
static float heightShown = 0;
enum : UINT_PTR { AnimTimer = 1, DataTimer = 2 };
static int px(int n) { return MulDiv(n, dpi, 96); }
static double nowMs() { return vsync::nowMs(); }
static std::vector<clip::Entry> list;
static std::vector<size_t> shown; // indices into `list`, as listed
static textfield::Field query;
static int selected = -1, contentHeight = 0, listTop = 0, listHeight = 0, listTotal = 0, scrollY = 0, hoverButton = 0; // hoverButton: 1 pin, 2 remove
static std::vector<float> hot;
// Buttons ease like every other kit control: hover over ui::time::Hover, press over ui::time::Press (index = hoverButton id;
// 4 = the row itself). `pressButton` is what the left button went down on.
static int pressButton = 0;
static float buttonHot[5]{}, buttonDown[5]{};
// "Clear": the unpinned rows slide off to the right one after another (ClearStagger apart, ClearSlide each), then they are
// dropped and the window eases to its new height. 0 = not clearing.
static double clearingAt = 0;
constexpr float ClearSlide = .20f, ClearStagger = .03f;
static void finishClear();
static FILETIME storeStamp{};
struct Row {
    bool header;
    int entry; // position in `shown`
    int y, h;
    std::wstring title;
};
static std::vector<Row> rows;
constexpr int RowDip = 52, HeaderH = 30, TitleH = 52, SearchH = 34, TabsH = 30, FooterH = 44, MaxRows = 8;
// The tabs (All / Text / Links / Images / Files / Pinned). The pill under the current tab slides to the new one (tabLeft/tabRight ease
// towards the tab's box); the list below fades and moves a few DIP in the direction of the change (listSwitchAt, listSwitchDir).
static clip::Tab tab = clip::Tab::All;
static float tabLeft = -1, tabRight = -1, tabHot[clip::TabCount]{}, tabDown[clip::TabCount]{};
static int hoverTab = -1, pressTab = -1, listSwitchDir = 0;
static double listSwitchAt = 0;
static int rowH() { return ui::density::rows(RowDip); } // [appearance] density
static float openVisibility() { return ui::popupVisible(openedAt, closingAt, closing, nowMs()); }
static void applyGeometry() {
    float visible = openVisibility();
    int height = std::max(1, heightShown > 0 ? (int)lroundf(heightShown) : contentHeight);
    frameShown.apply(window, flyouts::frame(placement, visible, panelWidth, height, contentHeight, dpi), visible, true);
}
static bool adminNote = false; // the target window runs as administrator: the entry is on the clipboard, the user presses Ctrl+V
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static void startClose() {
    if (closing) return;
    closing = true;
    closingAt = nowMs();
    wake();
}
static bool hasUnpinned() {
    for (auto& e : list)
        if (!e.pinned) return true;
    return false;
}
// `shown` indexes `list` and is only rebuilt by relayout(): after the list shrank (Clear, remove, a reload of the store)
// the selection still points past its end. relayout() reads it first thing, so it must tolerate that (crash dump
// NotNowClip.exe.16788, 21.10.2026: Clear on a selected row read list[1] of an empty list).
static unsigned long long selectedId() {
    if (selected < 0 || selected >= (int)shown.size() || shown[selected] >= list.size()) return 0;
    return list[shown[selected]].id;
}
static RECT rowRect(const Row& r) { return RECT{px(8), listTop + r.y - scrollY, panelWidth - px(8), listTop + r.y - scrollY + r.h}; }
static void ensureVisible() {
    for (auto& r : rows)
        if (!r.header && r.entry == selected) {
            if (r.y < scrollY) scrollY = r.y;
            else if (r.y + r.h > scrollY + listHeight) scrollY = r.y + r.h - listHeight;
        }
    scrollY = std::clamp(scrollY, 0, std::max(0, listTotal - listHeight));
}
static void relayout(bool keepSelection = true) {
    auto keep = keepSelection ? selectedId() : 0;
    shown = clip::view(list, query.text, tab);
    selected = -1;
    if (keepSelection && keep)
        for (size_t i = 0; i < shown.size(); ++i)
            if (list[shown[i]].id == keep) selected = (int)i;
    if (selected < 0 && !shown.empty()) selected = 0;
    rows.clear();
    int y = 0;
    bool anyPinned = false;
    for (auto i : shown) anyPinned |= list[i].pinned;
    if (tab == clip::Tab::Pinned) anyPinned = false; // every row is pinned: no headers to tell them apart
    bool pinHeader = false, restHeader = false;
    for (size_t pos = 0; pos < shown.size(); ++pos) {
        const auto& e = list[shown[pos]];
        if (anyPinned && e.pinned && !pinHeader) {
            rows.push_back({true, -1, y, px(HeaderH), tr::pick(L"Pinned", L"Закреплено")});
            y += px(HeaderH);
            pinHeader = true;
        }
        if (anyPinned && !e.pinned && !restHeader) {
            rows.push_back({true, -1, y, px(HeaderH), tr::pick(L"Recent", L"Недавние")});
            y += px(HeaderH);
            restHeader = true;
        }
        rows.push_back({false, (int)pos, y, px(rowH()), L""});
        y += px(rowH());
    }
    listTotal = y;
    listTop = px(TitleH + SearchH + 6 + TabsH + 8);
    listHeight = rows.empty() ? px(104) : std::min(y, px(rowH()) * MaxRows);
    contentHeight = listTop + listHeight + px(6) + px(FooterH);
    hot.resize(shown.size(), 0.f);
    ensureVisible();
    InvalidateRect(window, nullptr, FALSE);
    wake();
}
static void load() {
    list = clip::parse(readFile(storePath()));
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(storePath().c_str(), GetFileExInfoStandard, &info)) storeStamp = info.ftLastWriteTime;
}
static bool storeChanged() {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(storePath().c_str(), GetFileExInfoStandard, &info)) return false;
    return CompareFileTime(&info.ftLastWriteTime, &storeStamp) != 0;
}
// Commands go to the watcher from a thread of their own, in order: WM_COPYDATA can only be sent synchronously, and the watcher
// deletes image files and rewrites the store before it answers (a Clear of a long history held this window for most of a second).
// The window has already changed its own copy of the list, so nothing here waits for the reply. `flushCommands` (before the
// process ends) lets the queue drain, so a paste's Promote is never lost.
namespace commands {
static std::mutex lock;
static std::condition_variable wake;
static std::deque<std::pair<ClipCommand, unsigned long long>> queue;
static bool stopping = false;
static std::thread worker;
static void loop() {
    for (;;) {
        std::pair<ClipCommand, unsigned long long> next;
        {
            std::unique_lock<std::mutex> hold(lock);
            wake.wait(hold, [] { return stopping || !queue.empty(); });
            if (queue.empty()) return; // stopping, and everything has been sent
            next = queue.front();
            queue.pop_front();
        }
        HWND watcher = FindWindowExW(HWND_MESSAGE, nullptr, WatchClass, nullptr);
        if (!watcher) continue;
        unsigned long long id = next.second;
        COPYDATASTRUCT data{(ULONG_PTR)next.first, sizeof(id), &id};
        DWORD_PTR result = 0;
        SendMessageTimeoutW(watcher, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG, 2000, &result);
    }
}
} // namespace commands
static void sendCommand(ClipCommand command, unsigned long long id) {
    {
        std::lock_guard<std::mutex> hold(commands::lock);
        commands::queue.emplace_back(command, id);
    }
    if (!commands::worker.joinable()) commands::worker = std::thread(commands::loop);
    commands::wake.notify_one();
}
static void flushCommands() {
    if (!commands::worker.joinable()) return;
    {
        std::lock_guard<std::mutex> hold(commands::lock);
        commands::stopping = true;
    }
    commands::wake.notify_one();
    commands::worker.join();
}
// ---- Thumbnails of images (WIC, on first sight) --------------------------------------------------------------------------
struct Thumb {
    int w = 0, h = 0;
    std::vector<BYTE> pixels; // premultiplied BGRA
    ID2D1Bitmap* bitmap = nullptr;
    ID2D1RenderTarget* owner = nullptr;
    bool failed = false;
};
static std::map<unsigned long long, Thumb> thumbs;
static int thumbBudget = 0;
static void decodeThumb(unsigned long long id, Thumb& t) {
    t.failed = true;
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    // Read through readFile (it shares delete): WIC's own file open fails on the watcher's delete-on-close images.
    auto bytes = readFile(blobPath(id));
    IWICStream* stream = nullptr;
    if (!bytes.empty() && SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory((BYTE*)bytes.data(), (DWORD)bytes.size())) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        if (w && h) {
            // A square crop of the middle, 64 px: enough for a 32 px tile at 200%.
            UINT side = std::min(w, h), edge = 64;
            IWICBitmapClipper* clipper = nullptr;
            if (SUCCEEDED(factory->CreateBitmapClipper(&clipper))) {
                WICRect rect{(INT)((w - side) / 2), (INT)((h - side) / 2), (INT)side, (INT)side};
                if (SUCCEEDED(clipper->Initialize(frame, &rect)) && SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                    SUCCEEDED(scaler->Initialize(clipper, edge, edge, WICBitmapInterpolationModeFant)) &&
                    SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                    SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                    t.w = t.h = (int)edge;
                    t.pixels.resize(edge * edge * 4);
                    if (SUCCEEDED(converter->CopyPixels(nullptr, (UINT)edge * 4, (UINT)t.pixels.size(), t.pixels.data()))) t.failed = false;
                }
                render::release(clipper);
            }
        }
    }
    render::release(converter);
    render::release(scaler);
    render::release(frame);
    render::release(decoder);
    render::release(stream);
    render::release(factory);
}
static ID2D1Bitmap* thumbBitmap(ID2D1RenderTarget* rt, unsigned long long id) {
    auto& t = thumbs[id];
    if (t.failed) return nullptr;
    if (t.pixels.empty()) {
        if (thumbBudget <= 0) return nullptr;
        --thumbBudget;
        decodeThumb(id, t);
        if (t.failed) return nullptr;
        wake();
    }
    if (t.bitmap && t.owner != rt) { // another render target (device lost)
        render::release(t.bitmap);
    }
    if (!t.bitmap) {
        rt->CreateBitmap(D2D1::SizeU(t.w, t.h), t.pixels.data(), t.w * 4,
                         D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &t.bitmap);
        t.owner = rt;
    }
    return t.bitmap;
}
// ---- Drawing -----------------------------------------------------------------------------------------------------------
static wchar_t kindGlyph(clip::Kind kind) {
    switch (kind) {
        case clip::Kind::Link: return 0xE71B;
        case clip::Kind::Mail: return 0xE715;
        case clip::Kind::Path: return 0xE8B7;
        case clip::Kind::Code: return 0xE943;
        case clip::Kind::Files: return 0xE8A5;
        case clip::Kind::Image: return 0xE91B;
        default: return 0xE8C8;
    }
}
// The tile colour of an entry type comes from the theme (accent, warning, muted and their mixes), so it reads on light themes and
// in high contrast too; the glyph on it is drawn with skin::onAccent of the tile colour.
static COLORREF kindColor(clip::Kind kind) {
    switch (kind) {
        case clip::Kind::Link: return style.accent;
        case clip::Kind::Mail: return style.warning;
        case clip::Kind::Path:
        case clip::Kind::Code: return ui::blend(style.accent, style.fg, 40);
        case clip::Kind::Files: return ui::blend(style.accent, style.warning, 50);
        case clip::Kind::Image: return ui::blend(style.accent, style.muted, 50);
        default: return style.muted;
    }
}
static void icon(const ui::Canvas& c, wchar_t code, float cx, float cy, float size, D2D1_COLOR_F ink) {
    const wchar_t* face = ui::icons::family(c.write);
    if (!face) return;
    float half = size * 1.3f;
    RECT box{(LONG)lroundf(cx - half), (LONG)lroundf(cy - half), (LONG)lroundf(cx + half), (LONG)lroundf(cy + half)};
    render::text(c.rt, c.write, std::wstring(1, code), box, face, size, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
}
static std::wstring countText(size_t n) {
    if (!tr::russian()) return std::to_wstring(n) + (n == 1 ? tr::pick(L" item", L" запись") : tr::pick(L" items", L" записей"));
    size_t m10 = n % 10, m100 = n % 100;
    return std::to_wstring(n) + (m10 == 1 && m100 != 11 ? L" запись" : (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) ? L" записи" : L" записей");
}
static std::wstring titleOf(const clip::Entry& e) {
    if (e.type == clip::Type::Image) return tr::pick(L"Image ", L"Изображение ") + [&] {
        auto x = e.text.find(L'x');
        return x == std::wstring::npos ? e.text : e.text.substr(0, x) + L" × " + e.text.substr(x + 1);
    }();
    if (e.type == clip::Type::Files) {
        auto first = e.text.substr(0, e.text.find(L'\n'));
        auto slash = first.find_last_of(L"\\/");
        auto name = slash == std::wstring::npos ? first : first.substr(slash + 1);
        return e.count > 1 ? name + tr::pick(L" and ", L" и ещё ") + std::to_wstring(e.count - 1) + tr::pick(L" more", L"") : name;
    }
    return clip::preview(e);
}
static void drawEntryRow(const ui::Canvas& c, const clip::Entry& e, const RECT& r, float amount, int pos) {
    float down = selected == pos ? buttonDown[4] : 0.f; // a press on the row itself (paste): the ui::press rule
    auto box = ui::pressedBox(render::rect(r), down, style.s);
    float s = style.s, cy = (box.top + box.bottom) / 2;
    float luma = (GetRValue(style.accent) * .2126f + GetGValue(style.accent) * .7152f + GetBValue(style.accent) * .0722f) / 255.f;
    auto onAccent = luma > .55f ? D2D1::ColorF(.07f, .08f, .10f, 1.f) : D2D1::ColorF(1.f, 1.f, 1.f, 1.f); // readable on the accent fill
    if (amount > .01f) {
        c.fill(box, ui::radius::Base, c.accent(.9f * amount));
        ui::pressShade(c, box, ui::radius::Base, down);
    }
    auto ink = [&](float alpha) {
        auto base = c.fg(alpha);
        return D2D1::ColorF(base.r + (onAccent.r - base.r) * amount, base.g + (onAccent.g - base.g) * amount, base.b + (onAccent.b - base.b) * amount, alpha + (1.f - alpha) * amount * .15f);
    };
    auto kind = clip::kindOf(e);
    float tx = box.left + px(10), ty = cy - px(16);
    auto tile = D2D1::RectF(tx, ty, tx + px(32), ty + px(32));
    ID2D1Bitmap* bitmap = e.type == clip::Type::Image ? thumbBitmap(c.rt, e.id) : nullptr;
    if (bitmap) {
        ID2D1BitmapBrush* brush = nullptr;
        c.rt->CreateBitmapBrush(bitmap, &brush);
        if (brush) {
            brush->SetTransform(D2D1::Matrix3x2F::Scale(px(32) / (float)bitmap->GetSize().width, px(32) / (float)bitmap->GetSize().height) *
                                D2D1::Matrix3x2F::Translation(tx, ty));
            c.rt->FillRoundedRectangle(D2D1::RoundedRect(tile, ui::radius::Base * s, ui::radius::Base * s), brush);
            brush->Release();
        }
    } else {
        auto fill = render::color(kindColor(kind), 1.f);
        c.fill(tile, ui::radius::Base, amount > .01f ? D2D1_COLOR_F(D2D1::ColorF(1.f, 1.f, 1.f, ui::alpha::OnAccentTile * amount)) : fill);
        if (amount > .01f && amount < .99f) c.fill(tile, ui::radius::Base, D2D1::ColorF(fill.r, fill.g, fill.b, 1.f - amount));
        icon(c, kindGlyph(kind), tx + px(16), ty + px(16), 17 * s, amount > .5f ? onAccent : render::color(skin::onAccent(kindColor(kind))));
    }
    bool showButtons = amount > .3f;
    float textRight = box.right - px(e.pinned || showButtons ? (showButtons ? 76 : 40) : 12);
    RECT line{(LONG)(tx + px(44)), (LONG)box.top + px(7), (LONG)textRight, (LONG)cy + px(2)};
    RECT age{(LONG)(tx + px(44)), (LONG)cy, (LONG)textRight, (LONG)box.bottom - px(7)};
    c.text(titleOf(e), line, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, ink(.95f));
    std::wstring caption = quick::ageText(fileTimeNow(), e.time, tr::russian());
    if (e.pinned && e.type == clip::Type::Text) caption = tr::pick(L"Pinned", L"Закреплено");
    c.text(caption, age, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, ink(.6f));
    if (e.formats) { // a small tag after the age: this copy keeps its formatting (bold, tables, links) when pasted
        float after = ui::measure(c.write, caption, style.face, ui::font::Label * s) + px(8);
        float tagW = px(24), tagH = px(15), tagX = (float)age.left + after, tagY = (float)(age.top + age.bottom) / 2 - tagH / 2;
        auto tag = D2D1::RectF(tagX, tagY, tagX + tagW, tagY + tagH);
        c.fill(tag, ui::radius::Base, ink(.16f));
        RECT tagBox{(LONG)tag.left, (LONG)tag.top, (LONG)tag.right, (LONG)tag.bottom};
        c.text(L"Aa", tagBox, ui::font::Caption - 1, DWRITE_FONT_WEIGHT_SEMI_BOLD, ink(.75f), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    float bx = box.right - px(12) - px(14);
    if (showButtons) {
        // pin, then remove
        float rx = bx, px2 = bx - px(32);
        // Only the selected row has live buttons; the hover pill grows in, a press darkens it and sinks the glyph a little.
        auto pill = [&](int id, float x, wchar_t glyph, float size) {
            float h = selected == pos ? buttonHot[id] : 0.f, d = selected == pos ? buttonDown[id] : 0.f;
            float half = px(14) * (.86f + .14f * h) * (1.f - ui::press::Scale * d);
            auto pillBox = D2D1::RectF(x - half, cy - half, x + half, cy + half);
            if (h > .01f) c.fill(pillBox, ui::radius::Base, D2D1::ColorF(1.f, 1.f, 1.f, ui::alpha::OnAccent * h));
            ui::pressShade(c, pillBox, ui::radius::Base, d);
            icon(c, glyph, x, cy, size * s * (1.f - ui::press::Scale * d), onAccent);
        };
        pill(2, rx, 0xE711, 14);
        pill(1, px2, e.pinned ? 0xE77A : 0xE718, 15);
    } else if (e.pinned)
        icon(c, 0xE718, bx, cy, 15 * s, c.accent());
}
// ---- Tabs ---------------------------------------------------------------------------------------------------------------
static std::wstring tabLabel(int i) {
    switch (i) {
        case 0: return tr::pick(L"All", L"Все");
        case 1: return tr::pick(L"Text", L"Текст");
        case 2: return tr::pick(L"Links", L"Ссылки");
        case 3: return tr::pick(L"Images", L"Картинки");
        case 4: return tr::pick(L"Files", L"Файлы");
    }
    return L""; // 5: Pinned is a pin glyph
}
static std::wstring tabEmptyHint() {
    switch (tab) {
        case clip::Tab::Text: return tr::pick(L"Copied text appears here.", L"Скопированный текст появится здесь.");
        case clip::Tab::Links: return tr::pick(L"Copied links appear here.", L"Скопированные ссылки появятся здесь.");
        case clip::Tab::Images: return tr::pick(L"Copied pictures appear here.", L"Скопированные картинки появятся здесь.");
        case clip::Tab::Files: return tr::pick(L"Copied files appear here.", L"Скопированные файлы появятся здесь.");
        case clip::Tab::Pinned: return tr::pick(L"Pin an entry and it stays here.", L"Закрепите запись, и она останется здесь.");
        default: return L"";
    }
}
// The boxes of the six tabs across the strip: each as wide as its word needs, all stretched to fill the strip.
static void tabBoxes(RECT (&out)[clip::TabCount]) {
    int left = px(12), right = panelWidth - px(12), top = px(TitleH + SearchH + 6), bottom = top + px(TabsH), gap = px(2);
    float want[clip::TabCount], sum = 0;
    for (int i = 0; i < clip::TabCount; ++i) {
        want[i] = i == clip::TabCount - 1 ? (float)px(30) : (device.write ? ui::measure(device.write, tabLabel(i), style.face, ui::font::Caption * style.s) : (float)px(40)) + px(18);
        sum += want[i];
    }
    float k = (right - left - gap * (clip::TabCount - 1)) / sum, x = (float)left;
    for (int i = 0; i < clip::TabCount; ++i) {
        out[i] = RECT{(LONG)lroundf(x), top, (LONG)lroundf(x + want[i] * k), bottom};
        x += want[i] * k + gap;
    }
}
static int hitTab(int x, int y) {
    RECT box[clip::TabCount];
    tabBoxes(box);
    for (int i = 0; i < clip::TabCount; ++i)
        if (x >= box[i].left && x < box[i].right && y >= box[i].top && y < box[i].bottom) return i;
    return -1;
}
static void setTab(int i) {
    i = (i + clip::TabCount) % clip::TabCount;
    if (i == (int)tab) return;
    listSwitchDir = i > (int)tab ? 1 : -1;
    tab = (clip::Tab)i;
    listSwitchAt = ui::reducedMotion() ? 0 : nowMs();
    scrollY = 0;
    relayout(false);
}
static void drawTabs(const ui::Canvas& c) {
    RECT box[clip::TabCount];
    tabBoxes(box);
    float s = style.s;
    int current = (int)tab;
    if (tabLeft < 0) tabLeft = (float)box[current].left, tabRight = (float)box[current].right;
    for (int i = 0; i < clip::TabCount; ++i) {
        auto r = D2D1::RectF((float)box[i].left, (float)box[i].top, (float)box[i].right, (float)box[i].bottom);
        if (i != current && tabHot[i] > .01f) c.fill(r, ui::radius::Base, c.fg(ui::alpha::Hover * tabHot[i]));
    }
    auto pill = D2D1::RectF(tabLeft, (float)box[0].top, tabRight, (float)box[0].bottom);
    c.fill(pill, ui::radius::Base, c.fg(.14f));
    if (tabDown[current] > .01f) ui::pressShade(c, ui::pressedBox(pill, tabDown[current], s), ui::radius::Base, tabDown[current]);
    for (int i = 0; i < clip::TabCount; ++i) {
        float amount = i == current ? 1.f : tabHot[i];
        auto ink = c.fg(i == current ? .95f : .6f + .25f * amount);
        if (i == clip::TabCount - 1)
            icon(c, 0xE718, (box[i].left + box[i].right) / 2.f, (box[i].top + box[i].bottom) / 2.f, 14 * s, i == current ? c.accent() : ink);
        else
            c.text(tabLabel(i), box[i], ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, ink, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
// "Clear" empties the whole history (never a pinned entry), so it is offered on the All tab only: on another tab it would also
// remove entries the tab does not show.
static bool canClearNow() { return tab == clip::Tab::All && hasUnpinned(); }
static void drawList(const ui::Canvas& c, ID2D1RenderTarget* rt, const RECT& client) {
    float s = style.s;
    (void)s;
    // Switching tabs: the list fades in and comes a few DIP from the side the new tab lies on.
    ui::FadeLayers switchLayer(rt);
    if (listSwitchAt > 0) {
        float t = std::clamp((float)((nowMs() - listSwitchAt) / 1000.0 / ui::time::Open), 0.f, 1.f), in = ui::ease(t);
        if (in < .999f) switchLayer.row(in, listSwitchDir * (1.f - in) * px(8), 0);
    }
    if (rows.empty()) {
        RECT area{px(16), listTop, client.right - px(16), listTop + listHeight};
        bool none = list.empty(), tabOnly = !none && query.text.empty() && tab != clip::Tab::All;
        RECT headline{area.left, area.top + px(24), area.right, area.top + px(54)};
        RECT hint{area.left, area.top + px(52), area.right, area.top + px(80)};
        bool off = none && !enabledSetting(); // the history is off: say so instead of promising that copies appear here
        c.text(off ? tr::pick(L"Clipboard history is off", L"История буфера выключена")
                   : none ? tr::pick(L"Nothing copied yet", L"Пока ничего не скопировано")
                          : tabOnly ? tr::pick(L"Nothing here yet", L"Здесь пока пусто") : tr::pick(L"Nothing found", L"Ничего не найдено"),
               headline, ui::font::Title, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
        if (none || tabOnly)
            c.text(off ? tr::pick(L"Turn it on in Settings → Laboratory", L"Включите в «Настройки → Лаборатория»")
                       : tabOnly ? tabEmptyHint() : tr::pick(L"Text, files and images you copy appear here.", L"Текст, файлы и картинки появятся здесь."),
                   hint, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    rt->PushAxisAlignedClip(D2D1::RectF((float)px(0), (float)listTop, (float)client.right, (float)(listTop + listHeight)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    D2D1_MATRIX_3X2_F base;
    rt->GetTransform(&base);
    float clearT = clearingAt > 0 ? (float)((nowMs() - clearingAt) / 1000.0) : 0.f;
    int sliding = 0; // visible rows that leave, in order, for the stagger
    for (auto& row : rows) {
        auto r = rowRect(row);
        if (r.bottom < listTop || r.top > listTop + listHeight) continue;
        bool leaves = clearingAt > 0 && (row.header ? row.title == tr::pick(L"Recent", L"Недавние") : !list[shown[row.entry]].pinned);
        if (leaves) {
            float t = std::clamp((clearT - sliding++ * ClearStagger) / ClearSlide, 0.f, 1.f);
            float offset = ui::ease(t) * client.right;
            if (offset >= client.right) continue;
            rt->SetTransform(D2D1::Matrix3x2F::Translation(offset, 0) * base);
        }
        if (row.header) {
            RECT label{px(18), r.top + px(8), client.right - px(18), r.bottom};
            c.text(row.title, label, ui::font::Label, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.55f));
        } else
            drawEntryRow(c, list[shown[row.entry]], r, row.entry < (int)hot.size() ? hot[row.entry] : 0.f, row.entry);
        if (leaves) rt->SetTransform(base);
    }
    rt->PopAxisAlignedClip();
}
static void drawContent(ID2D1RenderTarget* rt, const RECT& r) {
    ui::Canvas c{rt, device.write, style};
    float s = style.s;
    thumbBudget = 1;
    RECT title{px(18), 0, r.right - px(18), px(TitleH)};
    c.text(tr::pick(L"Clipboard", L"Буфер обмена"), title, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    // search field
    auto field = D2D1::RectF((float)px(12), (float)px(TitleH), (float)(r.right - px(12)), (float)px(TitleH + SearchH));
    c.fill(field, ui::radius::Base, c.fg(.08f));
    icon(c, 0xE721, field.left + px(16), (field.top + field.bottom) / 2, 14 * s, c.fg(.55f));
    RECT text{(LONG)field.left + px(32), (LONG)field.top, (LONG)field.right - px(10), (LONG)field.bottom};
    if (query.text.empty()) c.text(tr::pick(L"Search", L"Поиск"), text, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.5f));
    else {
        if (query.hasSelection()) {
            float a = ui::measure(c.write, query.text.substr(0, query.begin()), style.face, ui::font::Paragraph * s), b = ui::measure(c.write, query.text.substr(0, query.end()), style.face, ui::font::Paragraph * s);
            c.fill(D2D1::RectF(text.left + a, field.top + px(7), text.left + b, field.bottom - px(7)), 3, c.accent(.4f));
        }
        c.text(query.text, text, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
    }
    float caretX = text.left + (query.text.empty() ? 0.f : ui::measure(c.write, query.text.substr(0, query.caret), style.face, ui::font::Paragraph * s));
    c.line(D2D1::Point2F(caretX, field.top + px(9)), D2D1::Point2F(caretX, field.bottom - px(9)), c.fg(.8f), 1.f * s);
    drawTabs(c);
    drawList(c, rt, r);
    // footer
    float footerTop = (float)(listTop + listHeight + px(6));
    ui::divider(c, 0, (float)r.right, footerTop);
    RECT count{px(18), (LONG)footerTop, r.right / 2, (LONG)footerTop + px(FooterH)};
    if (adminNote) c.text(tr::pick(L"Admin window: press Ctrl+V", L"Окно от администратора: нажмите Ctrl+V"), RECT{count.left, count.top, r.right - px(130), count.bottom}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, render::color(style.warning));
    else c.text(countText(tab == clip::Tab::All ? list.size() : shown.size()), count, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    RECT clear{r.right - px(18) - px(110), (LONG)footerTop, r.right - px(18), (LONG)footerTop + px(FooterH)};
    bool canClear = canClearNow();
    if (canClear && (buttonHot[3] > .01f || buttonDown[3] > .01f)) {
        // A soft pill behind the caption (same hover/press alphas as the kit buttons).
        float w = ui::measure(c.write, tr::pick(L"Clear", L"Очистить"), style.face, ui::font::Caption * s), mid = (footerTop + footerTop + px(FooterH)) / 2;
        auto pillBox = D2D1::RectF(clear.right - w - px(10), mid - px(13), (float)clear.right + px(10), mid + px(13));
        c.fill(pillBox, ui::radius::Base, c.fg(ui::alpha::Hover * buttonHot[3]));
        ui::pressShade(c, ui::pressedBox(pillBox, buttonDown[3], s), ui::radius::Base, buttonDown[3]);
    }
    c.text(tr::pick(L"Clear", L"Очистить"), clear, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, canClear ? c.accent(.85f + .15f * buttonHot[3]) : c.fg(.3f),
           DWRITE_TEXT_ALIGNMENT_TRAILING);
}
static void draw() {
    RECT r;
    GetClientRect(window, &r);
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    drawContent(rt, r);
    target.end();
}
static void step() {
    double now = nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = ui::popupMoving(openedAt, closingAt, closing, now);
    for (size_t i = 0; i < hot.size(); ++i) busy |= ui::approach(hot[i], (int)i == selected ? 1.f : 0.f, dt, ui::time::Hover);
    if (clearingAt > 0) {
        busy = true;
        if ((now - clearingAt) / 1000.0 >= ClearSlide + ClearStagger * (MaxRows + 2)) finishClear();
    }
    for (int id = 1; id < 5; ++id) {
        busy |= ui::approach(buttonHot[id], hoverButton == id ? 1.f : 0.f, dt, ui::time::Hover);
        busy |= ui::approach(buttonDown[id], pressButton == id ? 1.f : 0.f, dt, ui::time::Press);
    }
    for (int i = 0; i < clip::TabCount; ++i) {
        busy |= ui::approach(tabHot[i], hoverTab == i ? 1.f : 0.f, dt, ui::time::Hover);
        busy |= ui::approach(tabDown[i], pressTab == i ? 1.f : 0.f, dt, ui::time::Press);
    }
    {   // the pill slides to the current tab
        RECT box[clip::TabCount];
        tabBoxes(box);
        float goalLeft = (float)box[(int)tab].left, goalRight = (float)box[(int)tab].right, k = 1.f - expf(-22.f * dt);
        if (tabLeft < 0 || ui::reducedMotion()) tabLeft = goalLeft, tabRight = goalRight;
        else {
            tabLeft += (goalLeft - tabLeft) * k;
            tabRight += (goalRight - tabRight) * k;
        }
        if (fabsf(tabLeft - goalLeft) < .5f && fabsf(tabRight - goalRight) < .5f) tabLeft = goalLeft, tabRight = goalRight;
        else busy = true;
    }
    if (listSwitchAt > 0) {
        if ((now - listSwitchAt) / 1000.0 >= ui::time::Open) listSwitchAt = 0;
        else busy = true;
    }
    float goal = (float)contentHeight;
    heightShown = ui::reducedMotion() ? goal : heightShown + (goal - heightShown) * (1.f - expf(-16.f * dt));
    if (fabsf(heightShown - goal) < .6f) heightShown = goal;
    busy |= heightShown != goal;
    for (auto& t : thumbs)
        if (t.second.pixels.empty() && !t.second.failed) busy = true;
    applyGeometry();
    InvalidateRect(window, nullptr, FALSE);
    if (ui::popupGone(openedAt, closingAt, closing, now)) {
        DestroyWindow(window);
        return;
    }
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
// ---- Putting an entry back on the clipboard and pasting it --------------------------------------------------------------
static bool setClipboard(const clip::Entry& e, bool plain = false) {
    static const UINT own = RegisterClipboardFormatW(L"NotNow.Clip.Own");
    bool opened = false;
    for (int i = 0; i < 12 && !opened; ++i) {
        opened = OpenClipboard(window) != 0;
        if (!opened) Sleep(20);
    }
    if (!opened) return false;
    EmptyClipboard();
    bool ok = false;
    auto put = [&](UINT format, const void* data, size_t size) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, size);
        if (!h) return false;
        if (auto p = GlobalLock(h)) {
            memcpy(p, data, size);
            GlobalUnlock(h);
        }
        if (!SetClipboardData(format, h)) {
            GlobalFree(h);
            return false;
        }
        return true;
    };
    if (e.type == clip::Type::Text) {
        ok = put(CF_UNICODETEXT, e.text.c_str(), (e.text.size() + 1) * sizeof(wchar_t));
        // The formatting that was copied with it (R53) goes back too unless plain text was requested.
        if (ok && !plain) {
            static const UINT rtfFormat = RegisterClipboardFormatW(L"Rich Text Format");
            static const UINT htmlFormat = RegisterClipboardFormatW(L"HTML Format");
            if (e.formats & clip::FormatRtf) {
                auto bytes = readFile(blobPath(e.id, BlobRtf));
                if (!bytes.empty()) bytes.push_back('\0'), put(rtfFormat, bytes.data(), bytes.size());
            }
            if (e.formats & clip::FormatHtml) {
                auto bytes = readFile(blobPath(e.id, BlobHtml));
                if (!bytes.empty()) bytes.push_back('\0'), put(htmlFormat, bytes.data(), bytes.size());
            }
        }
    } else if (e.type == clip::Type::Files) {
        std::wstring paths;
        for (size_t p = 0; p <= e.text.size();) {
            auto end = e.text.find(L'\n', p);
            auto one = e.text.substr(p, end == std::wstring::npos ? end : end - p);
            if (!one.empty()) paths += one + L'\0';
            if (end == std::wstring::npos) break;
            p = end + 1;
        }
        paths += L'\0';
        std::string blob(sizeof(DROPFILES) + paths.size() * sizeof(wchar_t), '\0');
        auto drop = (DROPFILES*)blob.data();
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        memcpy(blob.data() + sizeof(DROPFILES), paths.data(), paths.size() * sizeof(wchar_t));
        ok = put(CF_HDROP, blob.data(), blob.size());
    } else {
        auto bytes = readFile(blobPath(e.id));
        if (bytes.size() > 14) ok = put(CF_DIB, bytes.data() + 14, bytes.size() - 14);
    }
    char mark = 1;
    if (ok && own) put(own, &mark, 1);
    CloseClipboard();
    return ok;
}
static void sendPaste() {
    INPUT keys[4]{};
    for (auto& k : keys) k.type = INPUT_KEYBOARD;
    keys[0].ki.wVk = VK_CONTROL;
    keys[1].ki.wVk = 'V';
    keys[2].ki.wVk = 'V';
    keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
    keys[3].ki.wVk = VK_CONTROL;
    keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, keys, sizeof(INPUT));
}
// `keys` false: only the clipboard is set (scripts and tests).
static void paste(int pos, bool keys = true, bool plain = false) {
    if (pos < 0 || pos >= (int)shown.size()) return;
    auto e = list[shown[pos]];
    if (!setClipboard(e, plain)) return;
    sendCommand(CmdPromote, e.id);
    if (keys && previous && IsWindow(previous) && uipi::blocksInput(previous)) {
        adminNote = true; // Windows blocks keys into it: say so, the window stays open
        wake();
        return;
    }
    if (keys && previous && IsWindow(previous)) {
        SetForegroundWindow(previous);
        for (int i = 0; i < 40 && GetForegroundWindow() != previous; ++i) Sleep(5);
        if (GetForegroundWindow() == previous) sendPaste();
    }
    startClose();
}
static void reload() {
    load();
    relayout();
}
static void togglePin(int pos) {
    if (pos < 0 || pos >= (int)shown.size()) return;
    auto id = list[shown[pos]].id;
    sendCommand(CmdPin, id);
    clip::togglePin(list, id);
    relayout();
}
static void removeAt(int pos) {
    if (pos < 0 || pos >= (int)shown.size()) return;
    auto id = list[shown[pos]].id;
    sendCommand(CmdRemove, id);
    clip::remove(list, id);
    thumbs.erase(id);
    relayout();
}
static void finishClear() {
    clearingAt = 0;
    clip::clearUnpinned(list);
    relayout(false); // the window then eases to its new height (heightShown)
}
static void clearAll() {
    if (clearingAt > 0) return;
    sendCommand(CmdClear, 0); // the watcher works while the rows slide away
    if (ui::reducedMotion()) return finishClear();
    clearingAt = nowMs();
    wake();
}
// ---- Pointer ------------------------------------------------------------------------------------------------------------
static int hitRow(int x, int y) {
    if (y < listTop || y >= listTop + listHeight) return -1;
    for (auto& row : rows)
        if (!row.header) {
            auto r = rowRect(row);
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return row.entry;
        }
    return -1;
}
static int hitButton(int x, int y, int pos) { // 1 pin, 2 remove on the row at `pos`
    for (auto& row : rows)
        if (!row.header && row.entry == pos) {
            auto r = rowRect(row);
            float bx = (float)(r.right - px(12) - px(14)), cy = (r.top + r.bottom) / 2.f;
            if (fabsf(y - cy) > px(14)) return 0;
            if (fabsf(x - bx) <= px(14)) return 2;
            if (fabsf(x - (bx - px(32))) <= px(14)) return 1;
        }
    return 0;
}
static RECT clearRect() {
    RECT client;
    GetClientRect(window, &client);
    int top = listTop + listHeight + px(6);
    return RECT{client.right - px(18) - px(110), top, client.right - px(18), top + px(FooterH)};
}
static void keyEdit(bool changed) {
    if (changed) {
        scrollY = 0;
        relayout(false);
    } else
        InvalidateRect(window, nullptr, FALSE);
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_APP + 9: // automation: put the entry at position `a` on the clipboard; lParam 1 also sends Ctrl+V to the previous window
            paste((int)a, b == 1);
            return 0;
        case WM_APP + 10: // automation: the Clear button
            if (canClearNow()) clearAll();
            return 0;
        case WM_APP + 11: // automation: go to tab `a` (0 All, 1 Text, 2 Links, 3 Images, 4 Files, 5 Pinned)
            if (a < (WPARAM)clip::TabCount) setTab((int)a);
            return 0;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                step();
            } else if (a == DataTimer && !closing && clearingAt == 0 && storeChanged()) { // not while rows slide away
                reload();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            int pos = hitRow(x, y), button = pos >= 0 ? hitButton(x, y, pos) : 0;
            auto clear = clearRect();
            if (x >= clear.left && x < clear.right && y >= clear.top && y < clear.bottom) button = 3;
            if (int overTab = hitTab(x, y); overTab != hoverTab) {
                hoverTab = overTab;
                wake();
            }
            if (pos != selected && pos >= 0) {
                selected = pos;
                wake();
            }
            if (button != hoverButton) {
                hoverButton = button;
                wake();
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hoverButton = 0;
            pressButton = 0;
            hoverTab = pressTab = -1;
            wake();
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            int pos = hitRow(x, y), button = pos >= 0 ? hitButton(x, y, pos) : 0;
            auto clear = clearRect();
            if (x >= clear.left && x < clear.right && y >= clear.top && y < clear.bottom) button = 3;
            else if (pos >= 0 && !button) button = 4;
            pressButton = button;
            pressTab = hitTab(x, y);
            wake();
            return 0;
        }
        case WM_LBUTTONUP: {
            pressButton = 0;
            wake();
            int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
            if (pressTab >= 0) { // a tab: it counts when the button comes up over the tab it went down on
                int pressed = pressTab;
                pressTab = -1;
                if (clearingAt == 0 && hitTab(x, y) == pressed) setTab(pressed);
                return 0;
            }
            if (clearingAt > 0) return 0; // the list is on its way out
            auto clear = clearRect();
            if (x >= clear.left && x < clear.right && y >= clear.top && y < clear.bottom) {
                if (canClearNow()) clearAll();
                return 0;
            }
            int pos = hitRow(x, y);
            if (pos < 0) return 0;
            int button = hitButton(x, y, pos);
            if (button == 2) removeAt(pos);
            else if (button == 1) togglePin(pos);
            else paste(pos);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1;
            scrollY = std::clamp(scrollY + delta * px(rowH()), 0, std::max(0, listTotal - listHeight));
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_CHAR:
            if (a >= 32 && a != 127) {
                wchar_t ch = (wchar_t)a;
                keyEdit(query.insert(std::wstring(1, ch)));
            }
            return 0;
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
            int count = (int)shown.size();
            switch (a) {
                case VK_ESCAPE:
                    if (!query.text.empty()) {
                        query.clear();
                        keyEdit(true);
                    } else
                        startClose();
                    break;
                case VK_RETURN: paste(selected, true, shift); break;
                case VK_TAB:
                    if (clearingAt == 0) setTab((int)tab + (shift ? -1 : 1));
                    break;
                case '1': case '2': case '3': case '4': case '5': case '6':
                    if (ctrl && clearingAt == 0) setTab((int)a - '1');
                    break;
                case VK_DOWN:
                case VK_UP:
                    if (count) {
                        selected = std::clamp((selected < 0 ? (a == VK_DOWN ? -1 : count) : selected) + (a == VK_DOWN ? 1 : -1), 0, count - 1);
                        ensureVisible();
                        wake();
                    }
                    break;
                case VK_NEXT:
                case VK_PRIOR:
                    if (count) {
                        selected = std::clamp(selected + (a == VK_NEXT ? 1 : -1) * MaxRows / 2, 0, count - 1);
                        ensureVisible();
                        wake();
                    }
                    break;
                case VK_DELETE: removeAt(selected); break;
                case VK_BACK: keyEdit(query.backspace(ctrl)); break;
                case VK_LEFT: query.left(shift, ctrl), keyEdit(false); break;
                case VK_RIGHT: query.right(shift, ctrl), keyEdit(false); break;
                case VK_HOME: query.home(shift), keyEdit(false); break;
                case VK_END: query.finish(shift), keyEdit(false); break;
                case 'A':
                    if (ctrl) query.selectAll(), keyEdit(false);
                    break;
                case 'P':
                    if (ctrl) togglePin(selected);
                    break;
            }
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(a) == WA_INACTIVE) {
                if (activated) startClose();
            } else
                activated = true;
            return 0;
        case WM_MOUSEACTIVATE: return MA_ACTIVATE;
        case WM_CLOSE: startClose(); return 0;
        case WM_DESTROY:
            frames.stop();
            KillTimer(w, DataTimer);
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
// The window is called up from the keyboard, not from a panel button, so it stands in the middle of the screen under the
// cursor (a little above the centre, where the eye rests) and grows downwards from a fixed top edge.
static flyouts::Placement centred() {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    int workW = mi.rcWork.right - mi.rcWork.left, workH = mi.rcWork.bottom - mi.rcWork.top;
    int tallest = px(TitleH + SearchH + 12) + px(rowH()) * MaxRows + px(6 + FooterH);
    flyouts::Placement p;
    p.anchoredTop = true;
    p.x = mi.rcWork.left + (workW - panelWidth) / 2;
    p.y = std::max<int>(mi.rcWork.top + px(12), std::min<int>(mi.rcWork.top + workH * 22 / 100 - px(40), mi.rcWork.bottom - tallest - px(24)));
    return p;
}
// The window may find no watcher (it ended, or never started): it starts one that ends with the core, never one without a parent
// (a watcher left behind would keep collecting after NotNow was closed). No core window: no watcher.
static void startWatcher() {
    if (FindWindowExW(HWND_MESSAGE, nullptr, WatchClass, nullptr) || !enabledSetting()) return;
    DWORD core = 0;
    if (HWND controller = FindWindowW(L"NotNow.Controller", nullptr)) GetWindowThreadProcessId(controller, &core);
    if (!core) return;
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    auto line = L"\"" + std::wstring(path) + L"\" --watch --parent " + std::to_wstring(core) + L" --config \"" + configPath + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(path, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"NotNowClip", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\notnow.ini";
    bool watcher = false;
    DWORD parent = 0;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--anchor") && i + 2 < argc) {
                anchorX = _wtoi(args[++i]);
                anchorY = _wtoi(args[++i]);
                anchored = true;
            } else if (!wcscmp(args[i], L"--parent") && i + 1 < argc) parent = (DWORD)_wtoi(args[++i]);
            else if (!wcscmp(args[i], L"--watch")) watcher = true;
        }
        LocalFree(args);
    }
    crash::testFault();
    if (watcher) {
        int code = watch::run(parent);
        if (SUCCEEDED(com)) CoUninitialize();
        return code;
    }
    if (auto open = FindWindowW(ShowClass, nullptr)) { // a second launch closes the window
        PostMessageW(open, WM_CLOSE, 0, 0);
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }
    previous = GetForegroundWindow();
    startWatcher();
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = ShowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)); // the program's own icon in the title bar, taskbar and Alt+Tab
    RegisterClassW(&wc);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, ShowClass,
                             tr::pick(L"NotNow Shell — clipboard", L"NotNow Shell — буфер обмена"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    style.init(configPath.c_str(), dpi);
    panelWidth = px(360);
    DWORD corner = ui::radius::windowCorners(); // as round as the cards inside ([appearance] cornerRadius)
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    load();
    relayout(false);
    heightShown = ui::reducedMotion() ? (float)contentHeight : (float)std::min(contentHeight, px(TitleH + SearchH + 60));
    placement = centred();
    openedAt = nowMs();
    applyGeometry();
    ShowWindow(window, SW_SHOWNA);
    SetForegroundWindow(window);
    SetTimer(window, DataTimer, 1000, nullptr);
    wake();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    flushCommands();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
