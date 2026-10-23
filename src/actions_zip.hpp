#pragma once
// ZIP jobs of Shellarchy Actions: "Add to ZIP" (one archive from the selected files) and "Extract ZIP" (into a new folder next to the archive).
// zlib (third_party/zlib) does the deflate/inflate; the container is written and read here. Like every worker, the archive goes to a hidden
// temp file and is moved into place without replacing anything; extraction goes into a NEW folder and is rolled back completely on error or
// cancel. Extraction refuses unsafe paths (actions::safeEntryPath), passwords, bombs (actions::zipBomb) and lying size fields. No window code.
// shortcut: no ZIP64 (an archive or a file over 4 GB, or over 65535 files, is refused), no passwords, no folders in the selection, methods
// 0 and 8 only; upgrade when asked.
#include "actions_image.hpp"
#include "../third_party/zlib/zlib.h"
namespace actionszip {
using actionsimage::Result;
using actionsimage::fail;
using actionsimage::longPath;
constexpr size_t Chunk = 256 * 1024;
inline void put16(std::string& s, unsigned v) { s.push_back((char)(v & 255)), s.push_back((char)(v >> 8 & 255)); }
inline void put32(std::string& s, uint32_t v) { put16(s, v & 0xFFFF), put16(s, v >> 16); }
inline unsigned get16(const uint8_t* p) { return p[0] | p[1] << 8; }
inline uint32_t get32(const uint8_t* p) { return get16(p) | (uint32_t)get16(p + 2) << 16; }
inline std::string utf8(const std::wstring& s) {
    std::string out((size_t)WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), (int)out.size(), nullptr, nullptr);
    return out;
}
// UTF-8 when valid, else the old DOS code page (what old archivers write).
inline std::wstring decodeName(const uint8_t* p, size_t n) {
    for (UINT page : {(UINT)CP_UTF8, 437u}) {
        int len = MultiByteToWideChar(page, page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, (const char*)p, (int)n, nullptr, 0);
        if (len <= 0) continue;
        std::wstring out((size_t)len, L'\0');
        MultiByteToWideChar(page, 0, (const char*)p, (int)n, out.data(), len);
        return out;
    }
    return L"";
}
inline HANDLE openRead(const std::wstring& path) {
    return CreateFileW(longPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
}
inline uint64_t sizeOf(HANDLE h) {
    LARGE_INTEGER size{};
    return GetFileSizeEx(h, &size) ? (uint64_t)size.QuadPart : 0;
}
inline bool readAt(HANDLE h, uint64_t at, void* buffer, size_t n) {
    LARGE_INTEGER to;
    to.QuadPart = (LONGLONG)at;
    DWORD got = 0;
    return SetFilePointerEx(h, to, nullptr, FILE_BEGIN) && ReadFile(h, buffer, (DWORD)n, &got, nullptr) && got == n;
}
inline void dosTime(HANDLE h, uint16_t& time, uint16_t& date) {
    FILETIME w{}, local{};
    time = 0, date = 0x21; // 1980-01-01
    if (GetFileTime(h, nullptr, nullptr, &w) && FileTimeToLocalFileTime(&w, &local)) {
        WORD d = 0, t = 0;
        if (FileTimeToDosDateTime(&local, &d, &t)) time = t, date = d;
    }
}
// ---- Add to ZIP ------------------------------------------------------------------------------------------------------------
// One archive from `sources` (in list order) named after the only file, or after the folder they are in. A file that cannot be opened is left
// out and reported in per[i]; per[i].ok means "it is in the archive" (before = size, after = packed size).
inline Result create(const std::vector<std::wstring>& sources, const std::atomic<bool>& cancel, const std::wstring& outFolder, const std::function<void(size_t)>& onStart,
                     const std::function<void(size_t, const Result&)>& onEnd, std::vector<Result>& per) {
    per.assign(sources.size(), Result());
    if (sources.empty()) return fail(tr::pick(L"No files", L"Нет файлов"));
    if (sources.size() > 65535) return fail(tr::pick(L"Too many files for one ZIP (65535)", L"Слишком много файлов для одного ZIP (65535)"));
    std::wstring folder = actionsimage::folderFor(sources[0], outFolder), temp;
    HANDLE t = actionsimage::createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    struct Entry {
        std::string name;
        uint32_t crc, packed, size, offset;
        uint16_t time, date;
    };
    std::vector<Entry> entries;
    std::string buffer;
    uint64_t position = 0;
    bool io = true;
    DWORD code = 0;
    auto flush = [&] {
        for (size_t at = 0; io && at < buffer.size();) {
            DWORD put = 0;
            if (!WriteFile(t, buffer.data() + at, (DWORD)std::min<size_t>(1 << 20, buffer.size() - at), &put, nullptr) || !put) io = false, code = GetLastError();
            at += put;
        }
        buffer.clear();
    };
    auto write = [&](const void* p, size_t n) {
        buffer.append((const char*)p, n);
        position += n;
        if (buffer.size() >= (1u << 20)) flush();
    };
    std::wstring problem;
    std::set<std::wstring> taken;
    std::vector<uint8_t> in(Chunk), out(Chunk);
    for (size_t i = 0; i < sources.size() && io && problem.empty() && !cancel; ++i) {
        onStart(i);
        Result r;
        HANDLE f = openRead(sources[i]);
        uint64_t size = f == INVALID_HANDLE_VALUE ? 0 : sizeOf(f);
        if (f == INVALID_HANDLE_VALUE) r = fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
        else if (size >= 0xFFFFFFFFull || position >= 0xF0000000ull) {
            r = fail(tr::pick(L"Too large for a ZIP without ZIP64 (4 GB)", L"Слишком большой для ZIP (4 ГБ)"));
            if (position >= 0xF0000000ull) problem = r.error;
        } else {
            auto leaf = actions::leafOf(sources[i]);
            auto name = actions::planOutputName(actions::stemOf(leaf), leaf.size() > actions::stemOf(leaf).size() ? leaf.substr(actions::stemOf(leaf).size()) : L"", [&](const std::wstring& n) { return taken.count(actions::lowerAscii(n)) != 0; });
            taken.insert(actions::lowerAscii(name));
            Entry e{utf8(name), 0, 0, 0, (uint32_t)position, 0, 0};
            dosTime(f, e.time, e.date);
            std::string head;
            put32(head, 0x04034b50), put16(head, 20), put16(head, 0x0808), put16(head, 8), put16(head, e.time), put16(head, e.date);
            put32(head, 0), put32(head, 0), put32(head, 0), put16(head, (unsigned)e.name.size()), put16(head, 0);
            write(head.data(), head.size());
            write(e.name.data(), e.name.size());
            z_stream z{};
            deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
            uLong crc = crc32(0, nullptr, 0);
            bool readOk = true;
            for (bool last = false; !last && io && !cancel;) {
                DWORD got = 0;
                if (!ReadFile(f, in.data(), (DWORD)in.size(), &got, nullptr)) { readOk = false; break; }
                last = got < in.size();
                crc = crc32(crc, in.data(), got);
                e.size += got;
                z.next_in = in.data();
                z.avail_in = got;
                do {
                    z.next_out = out.data();
                    z.avail_out = (uInt)out.size();
                    deflate(&z, last ? Z_FINISH : Z_NO_FLUSH);
                    write(out.data(), out.size() - z.avail_out);
                    e.packed += (uint32_t)(out.size() - z.avail_out);
                } while (z.avail_out == 0);
            }
            deflateEnd(&z);
            if (!readOk) problem = tr::pick(L"Cannot read a file", L"Не удалось прочитать файл");
            else if (io && !cancel) {
                e.crc = (uint32_t)crc;
                std::string tail;
                put32(tail, 0x08074b50), put32(tail, e.crc), put32(tail, e.packed), put32(tail, e.size);
                write(tail.data(), tail.size());
                entries.push_back(e);
                r.ok = true;
                r.before = e.size;
                r.after = e.packed;
            }
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        per[i] = r;
        onEnd(i, r);
    }
    if (problem.empty() && position >= 0xF0000000ull) problem = tr::pick(L"Too large for a ZIP without ZIP64 (4 GB)", L"Слишком большой для ZIP (4 ГБ)");
    if (io && !cancel && problem.empty() && !entries.empty()) {
        uint32_t start = (uint32_t)position;
        for (const auto& e : entries) {
            std::string c;
            put32(c, 0x02014b50), put16(c, 20), put16(c, 20), put16(c, 0x0808), put16(c, 8), put16(c, e.time), put16(c, e.date);
            put32(c, e.crc), put32(c, e.packed), put32(c, e.size), put16(c, (unsigned)e.name.size());
            put16(c, 0), put16(c, 0), put16(c, 0), put16(c, 0), put32(c, 0), put32(c, e.offset);
            write(c.data(), c.size());
            write(e.name.data(), e.name.size());
        }
        std::string end;
        put32(end, 0x06054b50), put16(end, 0), put16(end, 0), put16(end, (unsigned)entries.size()), put16(end, (unsigned)entries.size());
        put32(end, (uint32_t)position - start), put32(end, start), put16(end, 0);
        write(end.data(), end.size());
        flush();
        if (io && FlushFileBuffers(t) == 0) io = false, code = GetLastError();
    }
    CloseHandle(t);
    Result total;
    auto drop = [&] { DeleteFileW(longPath(temp).c_str()); };
    if (cancel) { drop(); total.cancelled = true; return total; }
    if (!io || !problem.empty() || entries.empty()) {
        drop();
        for (auto& r : per) r.ok = false;
        return fail(!io ? actionsimage::writeError(code) : !problem.empty() ? problem : std::wstring(tr::pick(L"No file could be added", L"Ни один файл не удалось добавить")));
    }
    std::wstring parent = actions::leafOf(actionsimage::parentOf(sources[0]));
    std::wstring stem = sources.size() == 1 || parent.empty() || parent.back() == L':' || parent == L"." ? actions::stemOf(actions::leafOf(sources[0])) : parent;
    total = actionsimage::placeTemp(temp, folder, stem, L".zip", cancel);
    if (!total.ok) for (auto& r : per) r.ok = false;
    return total;
}
// ---- Extract ZIP -----------------------------------------------------------------------------------------------------------
struct Member {
    std::wstring path; // safe, relative, with "\"
    bool folder = false;
    uint32_t crc = 0, packed = 0, size = 0, offset = 0;
    unsigned method = 0;
    uint16_t time = 0, date = 0;
};
// Reads and checks the whole table of contents before anything is written.
inline bool readMembers(HANDLE h, uint64_t fileSize, std::vector<Member>& members, uint64_t& unpacked, std::wstring& error) {
    auto damaged = [&] { error = tr::pick(L"The ZIP is damaged or is not a ZIP", L"ZIP повреждён или это не ZIP"); return false; };
    if (fileSize < 22) return damaged();
    size_t tailSize = (size_t)std::min<uint64_t>(fileSize, 22 + 65535);
    std::vector<uint8_t> tail(tailSize);
    if (!readAt(h, fileSize - tailSize, tail.data(), tailSize)) return damaged();
    size_t end = tailSize - 22 + 1;
    while (end-- > 0 && get32(&tail[end]) != 0x06054b50) {}
    if (end == (size_t)-1) return damaged();
    unsigned count = get16(&tail[end + 10]);
    uint32_t directorySize = get32(&tail[end + 12]), directoryAt = get32(&tail[end + 16]);
    if (count == 0xFFFF || directorySize == 0xFFFFFFFF || directoryAt == 0xFFFFFFFF) { error = tr::pick(L"ZIP64 archives (over 4 GB) are not supported", L"Архивы ZIP64 (больше 4 ГБ) не поддерживаются"); return false; }
    if (!count) { error = tr::pick(L"The ZIP is empty", L"ZIP пустой"); return false; }
    if (directorySize > (256u << 20) || (uint64_t)directoryAt + directorySize > fileSize) return damaged();
    std::vector<uint8_t> dir(directorySize);
    if (!readAt(h, directoryAt, dir.data(), directorySize)) return damaged();
    uint64_t packed = 0;
    unpacked = 0;
    size_t at = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (at + 46 > dir.size() || get32(&dir[at]) != 0x02014b50) return damaged();
        const uint8_t* p = &dir[at];
        size_t nameLength = get16(p + 28), skip = nameLength + get16(p + 30) + get16(p + 32);
        if (at + 46 + skip > dir.size()) return damaged();
        unsigned flags = get16(p + 8);
        Member m;
        m.method = get16(p + 10);
        m.time = (uint16_t)get16(p + 12), m.date = (uint16_t)get16(p + 14);
        m.crc = get32(p + 16), m.packed = get32(p + 20), m.size = get32(p + 24), m.offset = get32(p + 42);
        if (flags & 0x41) { error = tr::pick(L"The ZIP is protected by a password: not supported", L"ZIP защищён паролем: не поддерживается"); return false; }
        if (m.packed == 0xFFFFFFFF || m.size == 0xFFFFFFFF || m.offset == 0xFFFFFFFF) { error = tr::pick(L"ZIP64 archives (over 4 GB) are not supported", L"Архивы ZIP64 (больше 4 ГБ) не поддерживаются"); return false; }
        if (m.method != 0 && m.method != 8) { error = tr::pick(L"The ZIP uses a compression method that is not supported", L"ZIP использует неподдерживаемый способ сжатия"); return false; }
        auto raw = decodeName(p + 46, nameLength);
        if (!actions::safeEntryPath(raw, m.path, m.folder)) { error = tr::pick(L"The ZIP has an unsafe file name (\"..\", a drive or a reserved name): nothing was extracted", L"В ZIP небезопасное имя файла («..», диск или зарезервированное имя): ничего не распаковано"); return false; }
        if (!m.folder && ((m.method == 0 && m.packed != m.size) || (m.method == 8 && m.size && !m.packed))) return damaged();
        packed += m.packed;
        unpacked += m.size;
        members.push_back(std::move(m));
        at += 46 + skip;
    }
    if (actions::zipBomb(std::max<uint64_t>(packed, fileSize), unpacked)) { error = tr::pick(L"The ZIP unpacks to an absurd size (zip bomb?): refused", L"ZIP распаковывается в нелепо большой объём (zip-бомба?): отказ"); return false; }
    return true;
}
inline Result extract(const std::wstring& source, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    HANDLE h = openRead(source);
    if (h == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
    struct Close { HANDLE h; ~Close() { CloseHandle(h); } } closer{h};
    uint64_t fileSize = sizeOf(h), unpacked = 0;
    result.before = fileSize;
    std::vector<Member> members;
    std::wstring error;
    if (!readMembers(h, fileSize, members, unpacked, error)) return fail(error);
    std::wstring folder = actionsimage::folderFor(source, outFolder);
    ULARGE_INTEGER freeBytes{};
    if (GetDiskFreeSpaceExW(longPath(folder).c_str(), &freeBytes, nullptr, nullptr) && freeBytes.QuadPart < unpacked + (16ull << 20)) return fail(tr::pick(L"Not enough free disk space", L"Не хватает места на диске"));
    // the new folder: "name", then "name (2)"…; created, never reused
    std::wstring root, stem = actions::stemOf(actions::leafOf(source));
    for (int n = 1; n < 10000 && root.empty(); ++n) {
        auto candidate = folder + L"\\" + actions::candidateName(stem, L"", n);
        if (CreateDirectoryW(longPath(candidate).c_str(), nullptr)) root = candidate;
        else if (GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    if (root.empty()) return fail(tr::pick(L"Cannot create the folder for the files", L"Не удалось создать папку для файлов"));
    std::vector<std::wstring> files, dirs{root};
    auto rollBack = [&] {
        for (auto it = files.rbegin(); it != files.rend(); ++it) DeleteFileW(longPath(*it).c_str());
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) RemoveDirectoryW(longPath(*it).c_str());
    };
    auto makeDirs = [&](const std::wstring& relative) { // every part of "a\b\c" under the root
        std::wstring path = root;
        for (size_t at = 0; at < relative.size();) {
            size_t end = relative.find(L'\\', at);
            if (end == std::wstring::npos) end = relative.size();
            path += L"\\" + relative.substr(at, end - at);
            at = end + 1;
            if (CreateDirectoryW(longPath(path).c_str(), nullptr)) dirs.push_back(path);
            else if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
        }
        return true;
    };
    auto stop = [&](const std::wstring& text) {
        rollBack();
        return fail(text);
    };
    auto damaged = tr::pick(L"The ZIP is damaged", L"ZIP повреждён");
    std::vector<uint8_t> in(Chunk), out(Chunk);
    uint64_t written = 0;
    size_t fileCount = 0;
    for (const auto& m : members) {
        if (cancel) { rollBack(); result = Result(); result.cancelled = true; return result; }
        auto slash = m.path.find_last_of(L'\\');
        std::wstring parent = slash == std::wstring::npos ? L"" : m.path.substr(0, slash), leaf = m.path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        if (!makeDirs(m.folder ? m.path : parent)) return stop(tr::pick(L"Cannot create a folder from the ZIP", L"Не удалось создать папку из ZIP"));
        if (m.folder) continue;
        // a second entry with the same name does not replace the first
        std::wstring base = root + (parent.empty() ? L"" : L"\\" + parent);
        auto name = actions::planOutputName(actions::stemOf(leaf), leaf.size() > actions::stemOf(leaf).size() ? leaf.substr(actions::stemOf(leaf).size()) : L"", [&](const std::wstring& n) { return actionsimage::exists(base + L"\\" + n); });
        auto target = base + L"\\" + name;
        uint8_t local[30];
        if (!readAt(h, m.offset, local, 30) || get32(local) != 0x04034b50) return stop(damaged);
        uint64_t data = (uint64_t)m.offset + 30 + get16(local + 26) + get16(local + 28);
        if (data + m.packed > fileSize) return stop(damaged);
        HANDLE o = CreateFileW(longPath(target).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (o == INVALID_HANDLE_VALUE) return stop(actionsimage::writeError(GetLastError()));
        files.push_back(target);
        z_stream z{};
        bool inflating = m.method == 8 && inflateInit2(&z, -15) == Z_OK;
        uLong crc = crc32(0, nullptr, 0);
        uint64_t got = 0, left = m.packed, at = data;
        bool good = m.method != 8 || inflating, ended = m.method != 8 || (!m.size && !m.packed);
        DWORD code = 0;
        auto emit = [&](const uint8_t* p, size_t n) {
            if (got + n > m.size) return good = false; // more than the table says
            DWORD put = 0;
            if (!WriteFile(o, p, (DWORD)n, &put, nullptr) || put != n) return code = GetLastError(), good = false;
            crc = crc32(crc, p, (uInt)n);
            got += n;
            written += n;
            return true;
        };
        while (good && !cancel && left) {
            size_t n = (size_t)std::min<uint64_t>(left, in.size());
            if (!readAt(h, at, in.data(), n)) { good = false; break; }
            at += n, left -= n;
            if (m.method == 0) { emit(in.data(), n); continue; }
            z.next_in = in.data();
            z.avail_in = (uInt)n;
            do { // until the output buffer is not full: nothing is left inside zlib
                z.next_out = out.data();
                z.avail_out = (uInt)out.size();
                int status = inflate(&z, Z_NO_FLUSH);
                if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) { good = false; break; }
                emit(out.data(), out.size() - z.avail_out);
                if (status == Z_STREAM_END) { ended = true; break; }
            } while (good && z.avail_out == 0);
            if (ended) break;
        }
        if (inflating) inflateEnd(&z);
        if (good && !cancel) {
            FILETIME local, utc;
            if (DosDateTimeToFileTime(m.date, m.time, &local) && LocalFileTimeToFileTime(&local, &utc)) SetFileTime(o, nullptr, nullptr, &utc);
        }
        CloseHandle(o);
        if (cancel) { rollBack(); result = Result(); result.cancelled = true; return result; }
        if (!good) return stop(code ? actionsimage::writeError(code) : damaged);
        if (!ended || got != m.size || (uint32_t)crc != m.crc) return stop(damaged);
        ++fileCount;
    }
    result.ok = true;
    result.output = root;
    result.after = written;
    result.warning = std::to_wstring(fileCount) + tr::pick(L" files", L" файлов");
    return result;
}
} // namespace actionszip
