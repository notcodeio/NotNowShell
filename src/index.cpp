// AetherUIIndex.exe: keeps a file name index of the fixed drives in memory and answers the launcher over a named pipe.
// Runs as the normal user (no UAC): the first pass walks the drives on a background-priority thread, then one
// ReadDirectoryChangesW watcher per drive keeps the index current. Deleted or renamed files are dropped when a search
// finds them gone, so a missed notification never shows a dead result. The helper ends with the process in --parent.
#include "file_index_client.hpp"
#include <atomic>
#include <cwctype>
#include <cwchar>
#include <set>
#include <unordered_map>
#include <thread>
#include <shellapi.h>
using fileindex::Index;
using fileindex::None;
static SRWLOCK lockIndex = SRWLOCK_INIT;
static Index index_;
static std::unordered_map<std::wstring, uint32_t> directories; // folded full path -> entry, directories only
static std::atomic<int> state{1};
static std::atomic<bool> rescanWanted{false};
static std::vector<std::wstring> excluded; // folded directory names that are not indexed
static std::vector<std::wstring> wantedDrives; // folded "c:" prefixes, empty = every fixed drive
static std::wstring ini(const wchar_t* file, const wchar_t* key, const wchar_t* fallback) {
    wchar_t text[2048]{};
    GetPrivateProfileStringW(L"launcher", key, fallback, text, 2048, file);
    return text;
}
static std::vector<std::wstring> split(const std::wstring& text, wchar_t separator) {
    std::vector<std::wstring> list;
    size_t at = 0;
    while (at <= text.size()) {
        auto end = text.find(separator, at);
        if (end == std::wstring::npos) end = text.size();
        auto part = text.substr(at, end - at);
        while (!part.empty() && iswspace(part.front())) part.erase(part.begin());
        while (!part.empty() && iswspace(part.back())) part.pop_back();
        if (!part.empty()) list.push_back(fileindex::foldText(part));
        at = end + 1;
    }
    return list;
}
static bool isExcluded(const wchar_t* name) {
    auto folded = fileindex::foldText(name);
    return std::find(excluded.begin(), excluded.end(), folded) != excluded.end();
}
// Walks `path` (already an entry `id`) into `target`; `lockTarget` is held per directory so searches interleave.
struct Sink {
    Index* index;
    std::unordered_map<std::wstring, uint32_t>* dirs;
    bool live; // the live index: writers must take the exclusive lock
};
static void walk(Sink& sink, uint32_t id, const std::wstring& path, std::atomic<bool>* stop) {
    std::vector<std::pair<uint32_t, std::wstring>> stack{{id, path}};
    while (!stack.empty()) {
        if (stop && stop->load()) return;
        auto [parent, directory] = std::move(stack.back());
        stack.pop_back();
        std::wstring pattern = directory;
        if (pattern.back() != L'\\') pattern += L'\\';
        auto base = pattern;
        pattern += L'*';
        WIN32_FIND_DATAW data;
        HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) continue;
        struct Found {
            std::wstring name;
            bool dir, follow;
        };
        std::vector<Found> found;
        do {
            if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
            bool dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool reparse = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (dir && isExcluded(data.cFileName)) continue;
            found.push_back({data.cFileName, dir, dir && !reparse});
        } while (FindNextFileW(find, &data));
        FindClose(find);
        if (sink.live) AcquireSRWLockExclusive(&lockIndex);
        std::vector<std::pair<uint32_t, std::wstring>> next;
        for (auto& f : found) {
            auto child = sink.index->add(parent, f.name, f.dir);
            if (f.dir) {
                auto full = base + f.name;
                (*sink.dirs)[fileindex::foldText(full)] = child;
                if (f.follow) next.push_back({child, full});
            }
        }
        if (sink.live) ReleaseSRWLockExclusive(&lockIndex);
        for (auto& n : next) stack.push_back(std::move(n));
    }
}
static std::vector<std::wstring> fixedDrives() {
    std::vector<std::wstring> drives;
    wchar_t letters[256]{};
    DWORD n = GetLogicalDriveStringsW(255, letters);
    for (DWORD i = 0; i < n;) {
        std::wstring root = letters + i;
        i += (DWORD)root.size() + 1;
        if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        auto folded = fileindex::foldText(root.substr(0, 2));
        if (!wantedDrives.empty() && std::find(wantedDrives.begin(), wantedDrives.end(), folded) == wantedDrives.end()) continue;
        drives.push_back(root);
    }
    return drives;
}
static void scanAll(bool live) {
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // lowers the I/O priority too
    Index fresh;
    std::unordered_map<std::wstring, uint32_t> freshDirs;
    Sink sink{live ? &index_ : &fresh, live ? &directories : &freshDirs, live};
    for (auto& root : fixedDrives()) {
        if (sink.live) AcquireSRWLockExclusive(&lockIndex);
        auto id = sink.index->add(None, root, true, true);
        (*sink.dirs)[fileindex::foldText(root.substr(0, root.size() - 1))] = id;
        (*sink.dirs)[fileindex::foldText(root)] = id;
        if (sink.live) ReleaseSRWLockExclusive(&lockIndex);
        walk(sink, id, root, nullptr);
    }
    if (!live) {
        AcquireSRWLockExclusive(&lockIndex);
        std::swap(index_, fresh);
        std::swap(directories, freshDirs);
        ReleaseSRWLockExclusive(&lockIndex);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    state = 2;
}
static std::wstring parentOf(const std::wstring& path) {
    auto cut = path.find_last_of(L'\\');
    return cut == std::wstring::npos ? std::wstring() : path.substr(0, cut);
}
// A new file or directory reported by a watcher.
static void added(const std::wstring& full) {
    auto leaf = full.substr(full.find_last_of(L'\\') + 1);
    auto attributes = GetFileAttributesW(full.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    bool dir = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (dir && isExcluded(leaf.c_str())) return;
    auto parentPath = parentOf(full);
    if (parentPath.size() == 2) parentPath += L'\\'; // "C:" -> "C:\"
    AcquireSRWLockExclusive(&lockIndex);
    auto it = directories.find(fileindex::foldText(parentPath));
    if (it == directories.end()) {
        ReleaseSRWLockExclusive(&lockIndex);
        return;
    }
    auto id = index_.add(it->second, leaf, dir);
    if (dir) directories[fileindex::foldText(full)] = id;
    ReleaseSRWLockExclusive(&lockIndex);
    if (dir && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        Sink sink{&index_, &directories, true};
        walk(sink, id, full, nullptr);
    }
}
static void watch(std::wstring root) {
    HANDLE dir = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (dir == INVALID_HANDLE_VALUE) return;
    std::vector<char> buffer(1 << 17);
    for (;;) {
        DWORD bytes = 0;
        if (!ReadDirectoryChangesW(dir, buffer.data(), (DWORD)buffer.size(), TRUE,
                                   FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME, &bytes, nullptr, nullptr))
            break;
        if (!bytes) { // the buffer overflowed: some changes were lost
            rescanWanted = true;
            continue;
        }
        for (char* at = buffer.data();;) {
            auto info = (FILE_NOTIFY_INFORMATION*)at;
            if (info->Action == FILE_ACTION_ADDED || info->Action == FILE_ACTION_RENAMED_NEW_NAME)
                added(root + std::wstring(info->FileName, info->FileNameLength / sizeof(wchar_t)));
            if (!info->NextEntryOffset) break;
            at += info->NextEntryOffset;
        }
    }
    CloseHandle(dir);
}
static void indexThread() {
    scanAll(true);
    std::vector<std::thread> watchers;
    for (auto& root : fixedDrives()) watchers.emplace_back(watch, root);
    for (auto& w : watchers) w.detach();
    // A full pass again twice a day, or right away when a watcher lost events.
    ULONGLONG last = GetTickCount64();
    for (;;) {
        Sleep(30000);
        if (rescanWanted || GetTickCount64() - last > 12ull * 3600 * 1000) {
            rescanWanted = false;
            scanAll(false);
            last = GetTickCount64();
        }
    }
}
static std::wstring handle(const std::wstring& request) {
    std::wstring text;
    int limit = 0;
    if (!fileindex::decodeRequest(request, text, limit)) return L"R\t0\t0\n";
    std::vector<std::pair<bool, std::wstring>> hits;
    size_t count;
    if (limit > 0) {
        std::vector<std::pair<uint32_t, std::pair<bool, std::wstring>>> found;
        AcquireSRWLockShared(&lockIndex);
        count = index_.size();
        for (auto& h : index_.search(text, (size_t)limit * 2 + 4)) {
            auto path = index_.path(h.id);
            if (!path.empty()) found.push_back({h.id, {index_.directory(h.id), path}});
        }
        ReleaseSRWLockShared(&lockIndex);
        std::vector<uint32_t> dead;
        std::set<std::wstring> seen;
        for (auto& f : found) {
            if (GetFileAttributesW(f.second.second.c_str()) == INVALID_FILE_ATTRIBUTES) {
                dead.push_back(f.first);
                continue;
            }
            if (seen.insert(fileindex::foldText(f.second.second)).second && hits.size() < (size_t)limit) hits.push_back(f.second);
        }
        if (!dead.empty()) {
            AcquireSRWLockExclusive(&lockIndex);
            for (auto id : dead) index_.remove(id);
            ReleaseSRWLockExclusive(&lockIndex);
        }
    } else {
        AcquireSRWLockShared(&lockIndex);
        count = index_.size();
        ReleaseSRWLockShared(&lockIndex);
    }
    return fileindex::encodeReply(state, count, hits);
}
static void serve() {
    auto sid = fileindex::userSid();
    auto sddl = L"D:(A;;GA;;;" + sid + L")";
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, FALSE};
    if (sid.empty() ||
        !ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &attributes.lpSecurityDescriptor, nullptr))
        return;
    auto name = fileindex::pipeName();
    for (;;) {
        HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                       PIPE_UNLIMITED_INSTANCES, 1 << 17, 1 << 12, 0, &attributes);
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }
        if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            std::thread([pipe] {
                wchar_t request[1024];
                DWORD got = 0;
                if (ReadFile(pipe, request, sizeof(request) - sizeof(wchar_t), &got, nullptr)) {
                    auto reply = handle(std::wstring(request, got / sizeof(wchar_t)));
                    DWORD written = 0;
                    WriteFile(pipe, reply.data(), (DWORD)(reply.size() * sizeof(wchar_t)), &written, nullptr);
                    FlushFileBuffers(pipe);
                }
                DisconnectNamedPipe(pipe);
                CloseHandle(pipe);
            }).detach();
        } else
            CloseHandle(pipe);
    }
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring config;
    DWORD parent = 0;
    for (int i = 1; args && i + 1 < argc; ++i) {
        if (!wcscmp(args[i], L"--config")) config = args[++i];
        else if (!wcscmp(args[i], L"--parent")) parent = (DWORD)_wtoi(args[++i]);
    }
    if (args) LocalFree(args);
    auto sid = fileindex::userSid();
    HANDLE once = CreateMutexW(nullptr, TRUE, (L"Local\\AetherUI.Index." + sid).c_str());
    if (!once || GetLastError() == ERROR_ALREADY_EXISTS || GetLastError() == ERROR_ACCESS_DENIED) return 0;
    if (!config.empty()) {
        if (GetPrivateProfileIntW(L"launcher", L"fileIndex", 1, config.c_str()) == 0) return 0;
        wantedDrives = split(ini(config.c_str(), L"fileIndexDrives", L""), L';');
        for (auto& d : wantedDrives) d = d.substr(0, 2);
        excluded = split(ini(config.c_str(), L"fileIndexExclude", L""), L';');
    }
    for (auto name : {L"$recycle.bin", L"system volume information", L"winsxs", L"$winreagent", L"$windows.~bt", L"windowsapps", L"node_modules", L".git"})
        if (std::find(excluded.begin(), excluded.end(), name) == excluded.end()) excluded.push_back(name);
    if (parent) {
        if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, parent)) {
            std::thread([process] {
                WaitForSingleObject(process, INFINITE);
                ExitProcess(0);
            }).detach();
        } else
            return 0; // the launcher is already gone
    }
    std::thread(indexThread).detach();
    serve();
    return 0;
}
