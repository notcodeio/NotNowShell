#pragma once
// 7z / TAR jobs of Shellarchy Actions on top of the tar.exe that ships with Windows (bsdtar = libarchive; actionslaunch::tarExe()): "Add to 7z",
// "Add to TAR.GZ" and "Extract archive" (7z, RAR, TAR, TAR.GZ/XZ/BZ2/ZST). No library of ours, no new license. The tool runs as a child process with an
// argument line we build (names are quoted, never run through a shell), at below-normal priority, without a window. Packing writes a hidden temp file
// that is moved into place without replacing anything; extraction goes into a NEW folder that is removed completely on error, cancel or when it grows
// past the limits. bsdtar itself refuses "..", and strips absolute paths; after it ends we also refuse any link (symlink/junction) in the result.
// shortcut: the tool's version is not checked (an old tar.exe may not read RAR5/ZSTD: the job then fails with its message); the command line is limited to
// ~30000 characters, so very long selections are refused; no progress inside one archive; a plain .gz of one file (not a tar) is not supported.
#include "actions_image.hpp"
#include "actions_zip.hpp"
#include "actions_launch.hpp"
namespace actionstar {
using actionsimage::Result;
using actionsimage::fail;
using actionsimage::longPath;
struct Run {
    bool started = false, cancelled = false, stopped = false;
    DWORD code = 1;
    std::wstring message; // the first line tar.exe wrote
};
// Runs tar.exe with `arguments` in `folder` (a plain path: the current directory of the child). Its stdin is `input` (an archive file to read, or none)
// and its stdout `output` (an archive file to write, or the message pipe). Files go through handles, not names, because tar.exe reads names from its
// command line in the ANSI code page: a name with characters outside it (an accent on a Cyrillic system, CJK) would be lost. `watch` is asked about
// once a second and the process is killed when it says false.
inline Run run(const std::wstring& arguments, const std::wstring& folder, HANDLE input, HANDLE output, const std::atomic<bool>& cancel, const std::function<bool()>& watch) {
    Run r;
    auto exe = actionslaunch::tarExe();
    if (exe.empty()) return r;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &sa, 1 << 16)) return r;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = input ? nullptr : CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    HANDLE in = input ? input : nul, out = output ? output : write;
    for (HANDLE h : {in, out}) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    // only these handles go to the child: other workers' files and pipes stay theirs
    HANDLE inherited[3] = {in, out, write}; // the list may not repeat a handle (stdout is the message pipe when no output file is given)
    DWORD inheritedCount = out == write ? 2 : 3;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> storage(size);
    auto list = (LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    bool ready = InitializeProcThreadAttributeList(list, 1, 0, &size) && UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, inheritedCount * sizeof(HANDLE), nullptr, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in;
    si.StartupInfo.hStdOutput = out;
    si.StartupInfo.hStdError = write;
    si.lpAttributeList = list;
    std::wstring line = L"\"" + exe + L"\" " + arguments;
    PROCESS_INFORMATION pi{};
    BOOL ok = ready && CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, folder.empty() ? nullptr : folder.c_str(), &si.StartupInfo, &pi);
    if (size) DeleteProcThreadAttributeList(list);
    CloseHandle(write);
    if (nul) CloseHandle(nul);
    if (!ok) { CloseHandle(read); return r; }
    CloseHandle(pi.hThread);
    r.started = true;
    std::string text;
    auto drain = [&] {
        DWORD avail = 0;
        char buffer[4096];
        while (PeekNamedPipe(read, nullptr, 0, nullptr, &avail, nullptr) && avail) {
            DWORD got = 0;
            if (!ReadFile(read, buffer, sizeof(buffer), &got, nullptr) || !got) break;
            if (text.size() < 8192) text.append(buffer, got);
        }
    };
    ULONGLONG lastWatch = GetTickCount64();
    for (;;) {
        DWORD waited = WaitForSingleObject(pi.hProcess, 100);
        drain();
        if (waited == WAIT_OBJECT_0) break;
        bool kill = cancel;
        r.cancelled = kill;
        if (!kill && GetTickCount64() - lastWatch >= 1000) {
            lastWatch = GetTickCount64();
            if (watch && !watch()) kill = r.stopped = true;
        }
        if (kill) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            drain();
            break;
        }
    }
    GetExitCodeProcess(pi.hProcess, &r.code);
    CloseHandle(pi.hProcess);
    CloseHandle(read);
    int len = MultiByteToWideChar(CP_OEMCP, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring wide((size_t)std::max(len, 0), L'\0');
    if (len > 0) MultiByteToWideChar(CP_OEMCP, 0, text.data(), (int)text.size(), wide.data(), len);
    auto end = wide.find_first_of(L"\r\n");
    r.message = wide.substr(0, end);
    return r;
}
inline std::wstring toolError(const Run& r, const wchar_t* en, const wchar_t* ru) {
    if (!r.started) return tr::pick(L"tar.exe of Windows was not found or did not start", L"tar.exe из Windows не найден или не запустился");
    std::wstring text = tr::pick(en, ru);
    if (!r.message.empty()) text += L": " + r.message;
    return text;
}
// ---- Folder trees (never following links) -----------------------------------------------------------------------------------------
struct Tree {
    uint64_t files = 0, bytes = 0;
    bool link = false;
};
inline void measure(const std::wstring& dir, Tree& t) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW(longPath(dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = f.cFileName;
        if (name == L"." || name == L"..") continue;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) t.link = true;
        else if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) measure(dir + L"\\" + name, t);
        else ++t.files, t.bytes += (uint64_t)f.nFileSizeHigh << 32 | f.nFileSizeLow;
    } while (FindNextFileW(h, &f));
    FindClose(h);
}
// Deletes a folder and everything in it; a link is removed itself, never followed.
inline void removeTree(const std::wstring& dir) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW(longPath(dir + L"\\*").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = f.cFileName;
            if (name == L"." || name == L"..") continue;
            auto path = dir + L"\\" + name;
            SetFileAttributesW(longPath(path).c_str(), FILE_ATTRIBUTE_NORMAL);
            bool folder = f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, link = f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT;
            if (folder && !link) removeTree(path);
            else if (folder) RemoveDirectoryW(longPath(path).c_str());
            else DeleteFileW(longPath(path).c_str());
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(longPath(dir).c_str());
}
// ---- Add to 7z / TAR.GZ -------------------------------------------------------------------------------------------------------
// True when the name survives the ANSI code page: tar.exe gets names on its command line in that code page, so others cannot be passed to it.
inline bool ansiSafe(const std::wstring& name) {
    if (name.empty()) return true;
    BOOL lost = FALSE;
    int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, name.data(), (int)name.size(), nullptr, 0, nullptr, &lost);
    return n > 0 && !lost;
}
// Same contract as actionszip::create: one archive named after the only file or the folder; a file that cannot be opened is left out (per[i]).
// tar.exe runs in the target folder and writes the temp file by its short ASCII name; the sources are named relative to the first file's folder (-C when it is not the target).
// shortcut: a file whose name (or, for a second folder, its folder's name) is not in the ANSI code page is left out with a message pointing to ZIP.
inline Result pack(const std::vector<std::wstring>& sources, const wchar_t* ext, const std::atomic<bool>& cancel, const std::wstring& outFolder, const std::function<void(size_t)>& onStart,
                   const std::function<void(size_t, const Result&)>& onEnd, std::vector<Result>& per) {
    per.assign(sources.size(), Result());
    if (sources.empty()) return fail(tr::pick(L"No files", L"Нет файлов"));
    std::wstring folder = actionsimage::folderFor(sources[0], outFolder), temp, names, lastParent = folder;
    for (size_t i = 0; i < sources.size() && !cancel; ++i) {
        onStart(i);
        Result r;
        HANDLE f = actionszip::openRead(sources[i]);
        auto parent = actionsimage::parentOf(sources[i]), leaf = actions::leafOf(sources[i]);
        if (f == INVALID_HANDLE_VALUE) r = fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
        else if (!ansiSafe(leaf) || (actions::lowerAscii(parent) != actions::lowerAscii(lastParent) && !ansiSafe(parent)))
            r = fail(tr::pick(L"The name has characters that tar.exe of Windows cannot take (use ZIP, or rename the file)", L"В имени есть символы, которые tar.exe из Windows не принимает (используйте ZIP или переименуйте файл)"));
        else {
            r.before = actionszip::sizeOf(f);
            r.ok = true;
            if (actions::lowerAscii(parent) != actions::lowerAscii(lastParent)) names += L" -C \"" + parent + L"\"", lastParent = parent;
            names += L" \"" + std::wstring(leaf[0] == L'-' || leaf[0] == L'@' ? L".\\" : L"") + leaf + L"\"";
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        per[i] = r;
        onEnd(i, r);
    }
    Result total;
    if (cancel) { total.cancelled = true; return total; }
    if (names.empty()) return fail(per.size() == 1 && !per[0].error.empty() ? per[0].error : std::wstring(tr::pick(L"No file could be added", L"Ни один файл не удалось добавить")));
    if (names.size() > 30000) return fail(tr::pick(L"Too many files for one archive (select fewer)", L"Слишком много файлов для одного архива (выберите меньше)"));
    HANDLE t = actionsimage::createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    CloseHandle(t);
    DeleteFileW(longPath(temp).c_str()); // tar creates it: over the hidden placeholder it would be refused. A named file is not padded to 10240 bytes like stdout is
    bool sevenZip = std::wstring(ext) == L".7z";
    auto result = run(std::wstring(sevenZip ? L"--format 7zip -cf \"" : L"-czf \"") + actions::leafOf(temp) + L"\"" + names, folder, nullptr, nullptr, cancel, nullptr);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    LARGE_INTEGER size{};
    bool flushed = GetFileAttributesExW(longPath(temp).c_str(), GetFileExInfoStandard, &data);
    size.QuadPart = (LONGLONG)((uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow);
    if (result.cancelled || cancel) { DeleteFileW(longPath(temp).c_str()); total.cancelled = true; return total; }
    if (!result.started || result.code != 0 || !flushed || size.QuadPart == 0) {
        DeleteFileW(longPath(temp).c_str());
        for (auto& r : per) r.ok = false;
        return fail(toolError(result, L"Cannot create the archive", L"Не удалось создать архив"));
    }
    std::wstring parent = actions::leafOf(actionsimage::parentOf(sources[0]));
    std::wstring stem = sources.size() == 1 || parent.empty() || parent.back() == L':' || parent == L"." ? actions::stemOf(actions::leafOf(sources[0])) : parent;
    total = actionsimage::placeTemp(temp, folder, stem, ext, cancel);
    if (!total.ok) for (auto& r : per) r.ok = false;
    else for (auto& r : per) r.after = (uint64_t)size.QuadPart;
    return total;
}
// ---- Extract archive ----------------------------------------------------------------------------------------------------------
inline Result extract(const std::wstring& source, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    if (actionslaunch::tarExe().empty()) return fail(toolError(Run(), L"", L""));
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(longPath(source).c_str(), GetFileExInfoStandard, &data)) result.before = (uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow;
    else return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
    std::wstring folder = actionsimage::folderFor(source, outFolder), stem = actions::stemOf(actions::leafOf(source));
    if (actions::lowerAscii(stem).size() > 4 && actions::lowerAscii(stem).compare(stem.size() - 4, 4, L".tar") == 0) stem.resize(stem.size() - 4); // name.tar.gz -> name
    std::wstring root;
    for (int n = 1; n < 10000 && root.empty(); ++n) {
        auto candidate = folder + L"\\" + actions::candidateName(stem, L"", n);
        if (CreateDirectoryW(longPath(candidate).c_str(), nullptr)) root = candidate;
        else if (GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    if (root.empty()) return fail(tr::pick(L"Cannot create the folder for the files", L"Не удалось создать папку для файлов"));
    // the watch: the result may not pass 16 GB or leave the disk with under 64 MB
    auto watch = [&]() {
        Tree t;
        measure(root, t);
        ULARGE_INTEGER freeBytes{};
        return t.bytes <= (16ull << 30) && (!GetDiskFreeSpaceExW(longPath(folder).c_str(), &freeBytes, nullptr, nullptr) || freeBytes.QuadPart > (64ull << 20));
    };
    HANDLE archive = actionszip::openRead(source); // tar.exe reads it from stdin: the name never goes through its ANSI command line
    if (archive == INVALID_HANDLE_VALUE) { removeTree(root); return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)")); }
    auto ran = run(L"-xf -", root, archive, nullptr, cancel, watch);
    CloseHandle(archive);
    if (ran.cancelled || cancel) { removeTree(root); result = Result(); result.cancelled = true; return result; }
    if (ran.stopped) { removeTree(root); return fail(tr::pick(L"The archive unpacks to too much data (over 16 GB or the disk is full): stopped", L"Архив распаковывается в слишком большой объём (больше 16 ГБ или диск заполнен): остановлено")); }
    if (!ran.started || ran.code != 0) { removeTree(root); return fail(toolError(ran, L"Cannot extract the archive", L"Не удалось распаковать архив")); }
    Tree t;
    measure(root, t);
    if (t.link) { removeTree(root); return fail(tr::pick(L"The archive contains links (symlinks): refused, nothing was extracted", L"В архиве есть ссылки (symlink): отказ, ничего не распаковано")); }
    if (!t.files) { removeTree(root); return fail(tr::pick(L"The archive is empty", L"Архив пустой")); }
    result.ok = true;
    result.output = root;
    result.after = t.bytes;
    result.warning = std::to_wstring(t.files) + tr::pick(L" files", L" файлов");
    return result;
}
} // namespace actionstar
