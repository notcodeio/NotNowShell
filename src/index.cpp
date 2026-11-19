// NotNowIndex.exe: keeps a file name index of the fixed drives in memory and answers the launcher over a named pipe.
// Runs as the normal user (no UAC): the first pass walks the drives on a background-priority thread, then one
// ReadDirectoryChangesW watcher per drive keeps the index current. Deleted or renamed files are dropped when a search
// finds them gone, so a missed notification never shows a dead result. The helper ends with the process in --parent.
// With --mft (the launcher starts it elevated when [launcher] fileIndexMft=1) NTFS volumes are read from the master file
// table instead: seconds instead of a walk. Name searches are ranked by match, folder and age (pathBoost); a content
// search ("C" request) reads the text files of the chosen folders and answers with the matching line.
#include "file_index_client.hpp"
#include "memory_trim.hpp"
#include <winioctl.h>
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
static memtrim::Idle idle; // the index is read only by a search: after half a minute without one its memory is let go (memory_trim.hpp)
static Index index_;
static fileindex::DirTable directories; // folded full path (hashed) -> entry, directories only
static std::atomic<int> state{1};
static std::atomic<bool> rescanWanted{false};
static std::vector<std::wstring> excluded; // folded directory names that are not indexed
static std::vector<std::wstring> wantedDrives; // folded "c:" prefixes, empty = every fixed drive
static bool mftMode = false;
static std::wstring profileFolded; // "c:\users\me\" for pathBoost
static std::vector<std::wstring> contentFolders; // folded prefixes with a trailing backslash; content search stays inside
static std::atomic<unsigned> contentGeneration{0}; // a newer content request cancels the older one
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
    fileindex::DirTable* dirs;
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
                sink.dirs->set(fileindex::foldText(full), child);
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
// Reads every file record of an NTFS volume (needs an elevated process to open the volume). False: not NTFS, no access
// or nothing came back; the caller walks the drive instead.
static bool readMft(const std::wstring& root, std::vector<fileindex::MftRecord>& records) {
    wchar_t system[32]{};
    if (!GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, nullptr, nullptr, system, 32) || wcscmp(system, L"NTFS")) return false;
    auto path = L"\\\\.\\" + root.substr(0, 2);
    HANDLE volume = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (volume == INVALID_HANDLE_VALUE) return false;
    struct EnumData { // MFT_ENUM_DATA_V0
        DWORDLONG start;
        LONGLONG low, high;
    } request{0, 0, MAXLONGLONG};
    std::vector<char> buffer(1 << 20);
    for (;;) {
        DWORD bytes = 0;
        if (!DeviceIoControl(volume, FSCTL_ENUM_USN_DATA, &request, sizeof(request), buffer.data(), (DWORD)buffer.size(), &bytes, nullptr))
            break; // ERROR_HANDLE_EOF at the end of the table
        if (bytes <= sizeof(DWORDLONG)) break;
        request.start = *(DWORDLONG*)buffer.data();
        for (char* at = buffer.data() + sizeof(DWORDLONG); at < buffer.data() + bytes;) {
            auto record = (USN_RECORD*)at;
            if (!record->RecordLength) break;
            if (record->MajorVersion == 2)
                records.push_back({record->FileReferenceNumber, record->ParentFileReferenceNumber,
                                   std::wstring((wchar_t*)(at + record->FileNameOffset), record->FileNameLength / sizeof(wchar_t)),
                                   (record->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
            at += record->RecordLength;
        }
    }
    CloseHandle(volume);
    return !records.empty();
}
static bool scanMft(Index& target, fileindex::DirTable& dirs, bool live, const std::wstring& root) {
    std::vector<fileindex::MftRecord> records;
    if (!readMft(root, records)) return false;
    if (live) AcquireSRWLockExclusive(&lockIndex);
    uint32_t first = (uint32_t)target.slots();
    fileindex::addMftVolume(target, root, 5, records, [](const std::wstring& name) { return isExcluded(name.c_str()); });
    uint32_t last = (uint32_t)target.slots();
    if (live) ReleaseSRWLockExclusive(&lockIndex);
    // Directory paths for the change watchers (each path is built from the parent chain).
    std::vector<std::pair<std::wstring, uint32_t>> found;
    if (live) AcquireSRWLockShared(&lockIndex);
    for (uint32_t id = first; id < last; ++id)
        if (id == first || target.directory(id)) found.push_back({fileindex::foldText(target.path(id)), id});
    if (live) ReleaseSRWLockShared(&lockIndex);
    if (live) AcquireSRWLockExclusive(&lockIndex);
    for (auto& f : found) {
        dirs.set(f.first, f.second);
        if (f.second == first && f.first.size() > 1) dirs.set(f.first.substr(0, f.first.size() - 1), f.second); // "c:\" and "c:"
    }
    if (live) ReleaseSRWLockExclusive(&lockIndex);
    return true;
}
static void scanAll(bool live) {
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // lowers the I/O priority too
    Index fresh;
    fileindex::DirTable freshDirs;
    Sink sink{live ? &index_ : &fresh, live ? &directories : &freshDirs, live};
    for (auto& root : fixedDrives()) {
        if (mftMode && scanMft(*sink.index, *sink.dirs, sink.live, root)) continue;
        if (sink.live) AcquireSRWLockExclusive(&lockIndex);
        auto id = sink.index->add(None, root, true, true);
        sink.dirs->set(fileindex::foldText(root.substr(0, root.size() - 1)), id);
        sink.dirs->set(fileindex::foldText(root), id);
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
    uint32_t parentId = None;
    if (!directories.find(index_, fileindex::foldText(parentPath), parentId)) {
        ReleaseSRWLockExclusive(&lockIndex);
        return;
    }
    auto id = index_.add(parentId, leaf, dir);
    if (dir) directories.set(fileindex::foldText(full), id);
    ReleaseSRWLockExclusive(&lockIndex);
    if (dir && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        Sink sink{&index_, &directories, true};
        walk(sink, id, full, nullptr);
    }
}
static void watch(std::wstring root) {
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // a build or a checkout writes thousands of files: the disk and the search come first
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
    // A full pass again twice a day, or when a watcher lost events (not more often than every 10 minutes: a long build
    // overflows the buffer again and again).
    ULONGLONG last = GetTickCount64();
    for (;;) {
        Sleep(30000);
        if ((rescanWanted && GetTickCount64() - last > 10ull * 60 * 1000) || GetTickCount64() - last > 12ull * 3600 * 1000) {
            rescanWanted = false;
            scanAll(false);
            last = GetTickCount64();
        }
    }
}
static double ageDays(const FILETIME& written) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto value = [](const FILETIME& t) { return ((ULONGLONG)t.dwHighDateTime << 32) | t.dwLowDateTime; };
    return value(now) > value(written) ? (double)(value(now) - value(written)) / (10000000.0 * 86400.0) : 0;
}
// Names: the best matches by name, then reordered by where they live and how recently they changed.
static std::vector<fileindex::Found> searchNames(const std::wstring& text, int limit, size_t& count) {
    struct Candidate {
        uint32_t id;
        int score;
        fileindex::Found found;
    };
    std::vector<Candidate> found;
    AcquireSRWLockShared(&lockIndex);
    count = index_.size();
    for (auto& h : index_.search(text, std::min<size_t>((size_t)limit * 8 + 8, 400))) {
        auto path = index_.path(h.id);
        if (!path.empty()) found.push_back({h.id, h.score, {index_.directory(h.id) != 0, path, {}}});
    }
    ReleaseSRWLockShared(&lockIndex);
    std::vector<uint32_t> dead;
    std::vector<Candidate> alive;
    for (auto& c : found) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(c.found.path.c_str(), GetFileExInfoStandard, &data)) {
            dead.push_back(c.id);
            continue;
        }
        c.score += fileindex::pathBoost(c.found.path, profileFolded, ageDays(data.ftLastWriteTime));
        alive.push_back(std::move(c));
    }
    std::stable_sort(alive.begin(), alive.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    std::vector<fileindex::Found> hits;
    std::set<std::wstring> seen;
    for (auto& c : alive)
        if (hits.size() < (size_t)limit && seen.insert(fileindex::foldText(c.found.path)).second) hits.push_back(std::move(c.found));
    if (!dead.empty()) {
        AcquireSRWLockExclusive(&lockIndex);
        for (auto id : dead) index_.remove(id);
        ReleaseSRWLockExclusive(&lockIndex);
    }
    return hits;
}
static bool textExtension(const wchar_t* name, size_t length) {
    static const wchar_t* extensions[] = {L"txt", L"md", L"markdown", L"log", L"ini", L"cfg", L"conf", L"json", L"xml", L"yml", L"yaml", L"toml",
                                          L"csv", L"tsv", L"html", L"htm", L"css", L"js", L"mjs", L"ts", L"tsx", L"jsx", L"c", L"cpp", L"cc",
                                          L"h", L"hpp", L"cs", L"py", L"rs", L"go", L"java", L"kt", L"kts", L"rb", L"php", L"sh", L"bat",
                                          L"cmd", L"ps1", L"psm1", L"sql", L"tex", L"rst", L"srt", L"lua", L"swift", L"gradle", L"properties",
                                          L"cmake", L"vb", L"vbs", L"reg", L"inf", L"url", L"rtf"};
    size_t dot = length;
    while (dot > 0 && name[dot - 1] != L'.') --dot;
    if (dot == 0) return false;
    size_t n = length - dot;
    if (n == 0 || n > 10) return false;
    wchar_t lower[12]{};
    for (size_t i = 0; i < n; ++i) lower[i] = fileindex::fold(name[dot + i]);
    for (auto e : extensions)
        if (!wcscmp(e, lower)) return true;
    return false;
}
// The text of a file as wide characters (UTF-16 or UTF-8 with or without a BOM, else the ANSI page); false for binary data.
static bool readText(const std::wstring& path, std::wstring& out) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    std::string bytes;
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= (2 << 20);
    if (ok) {
        bytes.resize((size_t)size.QuadPart);
        DWORD got = 0;
        ok = ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr) && got > 0;
        bytes.resize(got);
    }
    CloseHandle(file);
    if (!ok) return false;
    if (bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE) {
        out.assign((const wchar_t*)bytes.data() + 1, (bytes.size() - 2) / sizeof(wchar_t));
        return true;
    }
    if (memchr(bytes.data(), 0, std::min<size_t>(bytes.size(), 4096))) return false; // binary
    size_t skip = bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF ? 3 : 0;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data() + skip, (int)(bytes.size() - skip), nullptr, 0);
    UINT page = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        page = CP_ACP;
        flags = 0;
        n = MultiByteToWideChar(page, flags, bytes.data() + skip, (int)(bytes.size() - skip), nullptr, 0);
    }
    if (n <= 0) return false;
    out.resize(n);
    MultiByteToWideChar(page, flags, bytes.data() + skip, (int)(bytes.size() - skip), out.data(), n);
    return true;
}
// Content: text files of the chosen folders, user folders first; stops at `limit` hits, after 8 s, or when a newer
// content request has taken over.
static std::vector<fileindex::Found> searchContent(const std::wstring& text, int limit, size_t& count) {
    unsigned mine = ++contentGeneration;
    auto needle = fileindex::foldText(text);
    std::vector<fileindex::Found> hits;
    std::vector<std::pair<int, std::wstring>> files;
    AcquireSRWLockShared(&lockIndex);
    count = index_.size();
    for (uint32_t id = 0; id < index_.slots(); ++id) {
        if (!index_.valid(id) || index_.directory(id)) continue;
        auto name = index_.name(id);
        if (!textExtension(name.c_str(), name.size())) continue;
        auto path = index_.path(id);
        if (path.empty()) continue;
        auto folded = fileindex::foldText(path);
        bool inside = false;
        for (auto& folder : contentFolders)
            if (folded.compare(0, folder.size(), folder) == 0) {
                inside = true;
                break;
            }
        // Tool caches live in AppData and in dot folders (.cache, .vscode, ...).
        if (!inside || folded.find(L"\\appdata\\") != std::wstring::npos || folded.find(L"\\.") != std::wstring::npos) continue;
        files.push_back({fileindex::pathBoost(path, profileFolded, -1), std::move(path)});
    }
    ReleaseSRWLockShared(&lockIndex);
    std::stable_sort(files.begin(), files.end(), [](auto& a, auto& b) { return a.first > b.first; });
    ULONGLONG started = GetTickCount64();
    std::wstring body;
    for (auto& file : files) {
        if (contentGeneration.load() != mine || GetTickCount64() - started > 8000 || hits.size() >= (size_t)limit) break;
        // Cloud placeholders (OneDrive and the like) would be downloaded by reading them: never touch those.
        auto attributes = GetFileAttributesW(file.second.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)))
            continue;
        if (!readText(file.second, body)) continue;
        for (auto& c : body) c = fileindex::fold(c);
        auto at = body.find(needle);
        if (at == std::wstring::npos) continue;
        // The matching line, trimmed around the match (the text was folded for the search, so it is read again unfolded).
        std::wstring original;
        readText(file.second, original);
        if (original.size() != body.size()) original = body;
        size_t from = original.rfind(L'\n', at), to = original.find(L'\n', at);
        from = from == std::wstring::npos ? 0 : from + 1;
        if (to == std::wstring::npos) to = original.size();
        size_t start = at > from + 60 ? at - 60 : from, stop = std::min(to, at + needle.size() + 100);
        auto line = original.substr(start, stop - start);
        while (!line.empty() && (iswspace(line.front()) || line.front() == L'\r')) line.erase(line.begin());
        while (!line.empty() && (iswspace(line.back()) || line.back() == L'\r')) line.pop_back();
        hits.push_back({false, file.second, line});
    }
    return hits;
}
static std::wstring handle(const std::wstring& request) {
    idle.active();
    std::wstring text;
    int limit = 0;
    bool content = false;
    if (!fileindex::decodeRequest(request, text, limit, &content)) return L"R\t0\t0\n";
    std::vector<fileindex::Found> hits;
    size_t count = 0;
    if (limit > 0 && content) {
        if (text.size() >= 2) hits = searchContent(text, limit, count);
    } else if (limit > 0) {
        hits = searchNames(text, limit, count);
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
    // Fixed workers own both their pipe and their client. Silent peers cannot
    // create detached threads indefinitely or block shutdown in FlushFileBuffers.
    std::vector<std::thread> clients;
    for (unsigned i = 0; i < fileindex::PipeClients; ++i)
        clients.emplace_back([&] {
            for (;;) {
                fileindex::PipeHandle pipe(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                    PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                    fileindex::PipeClients, 1 << 17, 1 << 12, 0, &attributes));
                if (pipe.value == INVALID_HANDLE_VALUE) { Sleep(100); continue; }
                fileindex::PipeDeadline connect(2000);
                if (!fileindex::pipeConnect(pipe.value, connect)) continue;
                fileindex::PipeDeadline deadline(1500);
                wchar_t request[1024];
                DWORD got = 0;
                if (fileindex::pipeTransfer(pipe.value, false, request, sizeof(request) - sizeof(wchar_t), got, deadline) &&
                    got && got % sizeof(wchar_t) == 0) {
                    std::wstring text(request, got / sizeof(wchar_t));
                    auto reply = handle(text);
                    DWORD written = 0;
                    if (fileindex::pipeTransfer(pipe.value, true, (void*)reply.data(),
                            (DWORD)(reply.size() * sizeof(wchar_t)), written, deadline)) {
                        // Wait for the client to close after reading, without an
                        // unbounded flush that could strand this worker forever.
                        wchar_t ack;
                        fileindex::pipeTransfer(pipe.value, false, &ack, sizeof(ack), got, deadline);
                    }
                    if (text == L"X") ExitProcess(0); // the launcher asks for a restart with new settings
                }
                DisconnectNamedPipe(pipe.value);
            }
        });
    for (auto& client : clients) client.join();
    LocalFree(attributes.lpSecurityDescriptor);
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
    for (int i = 1; args && i < argc; ++i)
        if (!wcscmp(args[i], L"--mft")) mftMode = true;
    if (args) LocalFree(args);
    auto sid = fileindex::userSid();
    HANDLE once = CreateMutexW(nullptr, TRUE, (L"Local\\NotNow.Index." + sid).c_str());
    if (!once || GetLastError() == ERROR_ALREADY_EXISTS || GetLastError() == ERROR_ACCESS_DENIED) return 0;
    if (!config.empty()) {
        if (GetPrivateProfileIntW(L"launcher", L"fileIndex", 1, config.c_str()) == 0) return 0;
        wantedDrives = split(ini(config.c_str(), L"fileIndexDrives", L""), L';');
        for (auto& d : wantedDrives) d = d.substr(0, 2);
        excluded = split(ini(config.c_str(), L"fileIndexExclude", L""), L';');
        contentFolders = split(ini(config.c_str(), L"fileContentFolders", L""), L';');
    }
    {
        wchar_t profile[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH)) {
            profileFolded = fileindex::foldText(profile);
            if (!profileFolded.empty() && profileFolded.back() != L'\\') profileFolded += L'\\';
        }
        for (auto& folder : contentFolders)
            if (!folder.empty() && folder.back() != L'\\') folder += L'\\';
        if (contentFolders.empty() && !profileFolded.empty()) contentFolders.push_back(profileFolded);
    }
    for (auto name : {L"$recycle.bin", L"system volume information", L"winsxs", L"$winreagent", L"$windows.~bt", L"windowsapps", L"node_modules", L".git", L"__pycache__", L"site-packages", L".gradle", L".nuget", L".m2", L".cache"}) // tool caches: never what a person looks for, and a lot of entries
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
    std::thread([] {
        for (;;) {
            Sleep(10000);
            if (state == 2) idle.tick(30000); // the first pass is over
        }
    }).detach();
    serve();
    return 0;
}
