#pragma once
#include "common.hpp"

// Watches the folder Files shows (not its subtree) and tells the window when its contents change.
// One thread per watched folder; stop() never waits on the UI thread: the thread cancels its own read, closes its
// handles and exits. Messages carry the watch token so a late message from the previous folder is ignored.
// `changed`: WPARAM = token. `gone` (the folder was removed or renamed): WPARAM = token, LPARAM = new std::wstring*
// with the nearest folder above it that still exists (the receiver deletes it).
namespace fileswatch {
struct Shared {
    HANDLE stop = nullptr;
    std::wstring path;
    HWND owner = nullptr;
    UINT changed = 0, gone = 0;
    WPARAM token = 0;
};
inline bool exists(const std::wstring& path) {
    auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}
inline std::wstring survivor(std::wstring path) {
    for (;;) {
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
        auto slash = path.find_last_of(L"\\/");
        if (slash == std::wstring::npos) return {};
        path.resize(slash == 2 ? 3 : slash);
        if (exists(path)) return path;
        if (path.size() <= 3) return {};
    }
}
inline DWORD WINAPI watchThread(void* parameter) {
    auto shared = (Shared*)parameter;
    auto directory = CreateFileW(shared->path.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    OVERLAPPED operation{};
    operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<DWORD> buffer(16384); // 64 KB, DWORD-aligned as ReadDirectoryChangesW requires
    bool gone = false;
    bool armed = false;
    while (directory != INVALID_HANDLE_VALUE && operation.hEvent) {
        ResetEvent(operation.hEvent);
        // Some network and virtual file systems do not support change notification: then there is no watch (F5 still works).
        if (!ReadDirectoryChangesW(directory, buffer.data(), (DWORD)(buffer.size() * sizeof(DWORD)), FALSE,
                                   FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_ATTRIBUTES |
                                       FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE,
                                   nullptr, &operation, nullptr)) {
            gone = !exists(shared->path);
            break;
        }
        if (!armed) {
            armed = true;
            SetPropW(shared->owner, L"NotNow.Files.Watching", (HANDLE)shared->token);
        }
        HANDLE events[] = {shared->stop, operation.hEvent};
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            CancelIoEx(directory, &operation);
            DWORD ignored = 0;
            GetOverlappedResult(directory, &operation, &ignored, TRUE);
            break;
        }
        DWORD bytes = 0;
        // A failed read, an empty one (the buffer overflowed) or any batch of changes: re-read the folder as a whole.
        bool read = GetOverlappedResult(directory, &operation, &bytes, FALSE) != FALSE;
        if (!exists(shared->path)) { gone = true; break; }
        if (!read) break;
        PostMessageW(shared->owner, shared->changed, shared->token, 0);
    }
    // Close the folder first: an open handle would keep a folder that is being deleted alive (delete pending).
    if (directory != INVALID_HANDLE_VALUE) CloseHandle(directory);
    if (operation.hEvent) CloseHandle(operation.hEvent);
    if (shared->owner) RemovePropW(shared->owner, L"NotNow.Files.Watching");
    if (gone && WaitForSingleObject(shared->stop, 0) != WAIT_OBJECT_0) {
        auto target = new std::wstring(survivor(shared->path));
        if (!PostMessageW(shared->owner, shared->gone, shared->token, (LPARAM)target)) delete target;
    }
    CloseHandle(shared->stop);
    delete shared;
    return 0;
}
class Watcher {
    HANDLE stopEvent = nullptr, thread = nullptr;
    HWND ownerWnd = nullptr;
    WPARAM token = 0;

  public:
    WPARAM current() const { return token; }
    void watch(const std::wstring& path, HWND owner, UINT changed, UINT gone) {
        stop();
        ownerWnd = owner;
        ++token;
        auto shared = new Shared{nullptr, path, owner, changed, gone, token};
        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent || !DuplicateHandle(GetCurrentProcess(), stopEvent, GetCurrentProcess(), &shared->stop, 0, FALSE,
                                           DUPLICATE_SAME_ACCESS)) {
            delete shared;
            return;
        }
        thread = CreateThread(nullptr, 0, watchThread, shared, 0, nullptr);
        if (!thread) {
            CloseHandle(shared->stop);
            delete shared;
        }
    }
    void stop(DWORD wait = 0) {
        ++token; // anything the old thread still posts is stale
        if (ownerWnd) {
            RemovePropW(ownerWnd, L"NotNow.Files.Watching");
            ownerWnd = nullptr;
        }
        if (stopEvent) {
            SetEvent(stopEvent);
            CloseHandle(stopEvent);
            stopEvent = nullptr;
        }
        if (thread) {
            if (wait) WaitForSingleObject(thread, wait);
            CloseHandle(thread);
            thread = nullptr;
        }
    }
};
} // namespace fileswatch
