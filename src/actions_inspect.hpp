#pragma once
// "File info and SHA-256" and "Remove photo metadata" jobs of Shellarchy Actions (pure logic in actions_clean.hpp). Info reads the file once
// (streamed, cancellable) and creates nothing. The cleaner writes "name-clean.jpg/png" next to the original through a hidden temp file, never
// replacing anything. No window code.
#include "actions_zip.hpp"
#include "actions_clean.hpp"
namespace actionsinspect {
using actionsimage::Result;
using actionsimage::fail;
using actionsimage::longPath;
inline std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); } // Exif text is ASCII
// "Canon EOS 5D" (the make is not repeated when the model already starts with it)
inline std::wstring cameraOf(const actionsclean::Exif& e) {
    std::string text = e.model.compare(0, e.make.size(), e.make) == 0 ? e.model : (e.make + (e.make.empty() || e.model.empty() ? "" : " ") + e.model);
    return widen(text);
}
inline Result inspect(const std::wstring& path, const std::atomic<bool>& cancel) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    HANDLE h = actionszip::openRead(path);
    if (h == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
    struct Close { HANDLE h; ~Close() { CloseHandle(h); } } closer{h};
    uint64_t size = actionszip::sizeOf(h);
    actionsclean::Sha256 hash;
    std::vector<uint8_t> buffer(1 << 20), head;
    for (uint64_t done = 0; done < size;) {
        if (cancel) { result.cancelled = true; return result; }
        DWORD got = 0;
        if (!ReadFile(h, buffer.data(), (DWORD)buffer.size(), &got, nullptr) || !got) return fail(tr::pick(L"Cannot read the file", L"Не удалось прочитать файл"));
        if (head.size() < (256u << 10)) head.insert(head.end(), buffer.begin(), buffer.begin() + std::min<size_t>(got, (256u << 10) - head.size()));
        hash.update(buffer.data(), got);
        done += got;
    }
    auto sha = widen(hash.hex());
    bool ru = tr::russian();
    std::wstring summary = actions::sizeText(size, ru), report = actions::leafOf(path) + L"\r\n  " + std::wstring(tr::pick(L"Size: ", L"Размер: ")) + actions::sizeText(size, ru) + L" (" + std::to_wstring(size) + L" B)\r\n";
    uint32_t w = 0, ht = 0;
    actionsclean::Exif exif;
    auto kind = actions::detectKind(head.data(), head.size());
    if (kind == actions::FileKind::Jpeg) actionsclean::jpegInfo(head.data(), head.size(), exif, w, ht);
    else if (kind == actions::FileKind::Png) actionsclean::pngSize(head.data(), head.size(), w, ht);
    if (w && ht) {
        auto dims = std::to_wstring(w) + L"×" + std::to_wstring(ht);
        summary += L"  ·  " + dims;
        report += L"  " + std::wstring(tr::pick(L"Picture: ", L"Картинка: ")) + dims + L"\r\n";
    }
    if (exif.valid) {
        auto camera = cameraOf(exif);
        if (!camera.empty()) summary += L"  ·  " + camera, report += L"  " + std::wstring(tr::pick(L"Camera: ", L"Камера: ")) + camera + L"\r\n";
        if (!exif.taken.empty()) report += L"  " + std::wstring(tr::pick(L"Taken: ", L"Снято: ")) + widen(exif.taken) + L"\r\n";
        if (exif.gps) summary += std::wstring(L"  ·  ") + tr::pick(L"has GPS location", L"есть GPS-координаты"), report += L"  " + std::wstring(tr::pick(L"GPS location: present (Remove photo metadata clears it)", L"GPS-координаты: есть (их убирает «Удалить данные из фото»)")) + L"\r\n";
    }
    report += L"  SHA-256: " + sha + L"\r\n";
    result.ok = true;
    result.output = path;
    result.before = result.after = size;
    result.warning = L"SHA-256 " + sha.substr(0, 10) + L"…" + sha.substr(sha.size() - 6) + L"  ·  " + summary;
    result.detail = report;
    return result;
}
// ---- Remove photo metadata --------------------------------------------------------------------------------------------------------------
constexpr uint64_t CleanLimit = 256ull << 20; // read whole into memory: bigger photos are refused
inline Result clean(const std::wstring& source, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    HANDLE h = actionszip::openRead(source);
    if (h == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)"));
    uint64_t size = actionszip::sizeOf(h);
    std::vector<uint8_t> in;
    bool read = size > 0 && size <= CleanLimit;
    if (read) {
        in.resize((size_t)size);
        DWORD got = 0;
        for (size_t at = 0; read && at < in.size(); at += got) read = ReadFile(h, in.data() + at, (DWORD)std::min<size_t>(1 << 24, in.size() - at), &got, nullptr) && got;
    }
    CloseHandle(h);
    if (size > CleanLimit) return fail(tr::pick(L"The file is too large (over 256 MB)", L"Файл слишком большой (больше 256 МБ)"));
    if (!read) return fail(tr::pick(L"Cannot read the file", L"Не удалось прочитать файл"));
    auto kind = actions::detectKind(in.data(), in.size());
    std::vector<uint8_t> out;
    actionsclean::Exif found;
    bool ok = kind == actions::FileKind::Jpeg ? actionsclean::stripJpeg(in, out, found) : kind == actions::FileKind::Png ? actionsclean::stripPng(in, out, found) : false;
    if (kind != actions::FileKind::Jpeg && kind != actions::FileKind::Png) return fail(tr::pick(L"Only JPEG and PNG pictures are supported", L"Поддерживаются только картинки JPEG и PNG"));
    if (!ok) return fail(tr::pick(L"The picture is damaged", L"Картинка повреждена"));
    result.before = in.size();
    if (out.size() >= in.size()) { // nothing to remove (a turned photo keeps its small orientation tag, so equal size counts too)
        result.skipped = true;
        result.error = tr::pick(L"No personal data found: nothing to remove", L"Личных данных не найдено: убирать нечего");
        return result;
    }
    std::wstring folder = actionsimage::folderFor(source, outFolder), temp;
    HANDLE t = actionsimage::createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    bool written = true;
    DWORD code = 0;
    for (size_t at = 0; written && at < out.size();) {
        if (cancel) { written = false; break; }
        DWORD put = 0, chunk = (DWORD)std::min<size_t>(1 << 20, out.size() - at);
        written = WriteFile(t, out.data() + at, chunk, &put, nullptr) && put == chunk;
        if (!written) code = GetLastError();
        at += put;
    }
    if (written && FlushFileBuffers(t) == 0) written = false, code = GetLastError();
    CloseHandle(t);
    if (cancel) { DeleteFileW(longPath(temp).c_str()); result.cancelled = true; return result; }
    if (!written) { DeleteFileW(longPath(temp).c_str()); return fail(actionsimage::writeError(code)); }
    Result placed = actionsimage::placeTemp(temp, folder, actions::stemOf(actions::leafOf(source)) + L"-clean", actions::extensionFor(kind), cancel);
    placed.before = in.size();
    placed.after = out.size();
    if (placed.ok) {
        std::wstring what = actions::sizeText(in.size() - out.size(), tr::russian()) + tr::pick(L" of metadata removed", L" метаданных убрано");
        if (found.gps) what += std::wstring(L"  ·  ") + tr::pick(L"GPS location removed", L"GPS-координаты убраны");
        placed.warning = what;
    }
    return placed;
}
} // namespace actionsinspect
