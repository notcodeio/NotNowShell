#pragma once
// PDF jobs of Shellarchy Actions: Merge PDFs, Extract pages, Split into pages (qpdf through actions_pdfops.hpp). Like the image worker, every
// result goes to a hidden temp file in the target folder and is moved into place without replacing anything. No window code.
#include <fcntl.h>
#include <io.h>
#include "actions_image.hpp"
#include "actions_pdfops.hpp"
namespace actionspdfjob {
using actionsimage::Result;
inline std::wstring errorText(pdfops::Error e) {
    switch (e) {
        case pdfops::Error::Encrypted: return tr::pick(L"The PDF is protected (password or restrictions): not supported", L"PDF защищён (пароль или ограничения): не поддерживается");
        case pdfops::Error::Damaged: return tr::pick(L"The PDF is damaged", L"PDF повреждён");
        case pdfops::Error::Write: return tr::pick(L"Cannot write the result", L"Не удалось записать результат");
        default: return tr::pick(L"Cannot open the PDF (in use or no access)", L"Не удалось открыть PDF (занят или нет доступа)");
    }
}
inline std::shared_ptr<pdfops::Doc> openDoc(const std::wstring& path, std::wstring& error) {
    pdfops::Error e;
    auto doc = pdfops::open(actionsimage::longPath(path), e);
    if (!doc) error = errorText(e);
    return doc;
}
// Writes the pages to a new hidden temp file in `folder` and moves it to "stem.pdf" ("stem (2).pdf"…).
inline Result savePdf(const std::vector<std::pair<const pdfops::Doc*, int>>& pages, const std::wstring& folder, const std::wstring& stem, const std::atomic<bool>& cancel) {
    std::wstring temp;
    HANDLE h = actionsimage::createTemp(folder, temp);
    if (h == INVALID_HANDLE_VALUE) return actionsimage::fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY);
    FILE* file = fd < 0 ? nullptr : _fdopen(fd, "wb");
    if (!file) {
        if (fd < 0) CloseHandle(h);
        else _close(fd);
        DeleteFileW(actionsimage::longPath(temp).c_str());
        return actionsimage::fail(tr::pick(L"Cannot write the result", L"Не удалось записать результат"));
    }
    auto e = pdfops::save(pages, file);
    bool flushed = e == pdfops::Error::None && FlushFileBuffers(h) != 0;
    DWORD code = GetLastError();
    fclose(file); // closes the handle too
    if (cancel) { DeleteFileW(actionsimage::longPath(temp).c_str()); Result r; r.cancelled = true; return r; }
    if (e != pdfops::Error::None || !flushed) {
        DeleteFileW(actionsimage::longPath(temp).c_str());
        return actionsimage::fail(e == pdfops::Error::None ? actionsimage::writeError(code) : errorText(e));
    }
    return actionsimage::placeTemp(temp, folder, stem, L".pdf", cancel);
}
// Extract pages (params.pages) or Split into pages (one file per page, in a new folder "name-pages") from ONE document.
// shortcut: a split folder gets "(2)" like a file when taken; pages are copied one by one (a 1000-page PDF takes a while), no progress inside one file.
inline Result process(const std::wstring& source, const actionsimage::Params& params, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    using actions::Op;
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(actionsimage::longPath(source).c_str(), GetFileExInfoStandard, &data)) result.before = (uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow;
    if (actionsimage::sniff(source) != actions::FileKind::Pdf) return actionsimage::fail(tr::pick(L"Not a PDF file", L"Это не PDF-файл"));
    std::wstring error;
    auto doc = openDoc(source, error);
    if (!doc) return actionsimage::fail(error);
    int total = pdfops::pageCount(*doc);
    if (total < 1) return actionsimage::fail(tr::pick(L"The PDF has no pages", L"В PDF нет страниц"));
    std::wstring folder = actionsimage::folderFor(source, outFolder), stem = actions::stemOf(actions::leafOf(source));
    if (params.action->op == Op::Extract) {
        std::vector<int> numbers;
        if (!actions::resolvePages(params.pages, total, numbers))
            return actionsimage::fail(tr::pick(L"The page list reaches past the last page (the PDF has ", L"Список страниц выходит за последнюю (в PDF ") + std::to_wstring(total) + tr::pick(L" pages)", L" стр.)"));
        std::vector<std::pair<const pdfops::Doc*, int>> pages;
        for (int p : numbers) pages.emplace_back(doc.get(), p);
        result = savePdf(pages, folder, stem + L"-pages", cancel);
        if (result.ok) result.warning = std::to_wstring(numbers.size()) + tr::pick(L" pages", L" стр.");
    } else {
        // the folder first: "name-pages", then "name-pages (2)"…; it is created, never reused
        std::wstring dir;
        for (int n = 1; n < 10000 && dir.empty(); ++n) {
            auto candidate = folder + L"\\" + actions::candidateName(stem + L"-pages", L"", n);
            if (CreateDirectoryW(actionsimage::longPath(candidate).c_str(), nullptr)) dir = candidate;
            else if (GetLastError() != ERROR_ALREADY_EXISTS) break;
        }
        if (dir.empty()) return actionsimage::fail(tr::pick(L"Cannot create the folder for the pages", L"Не удалось создать папку для страниц"));
        size_t width = std::to_wstring(total).size();
        for (int p = 1; p <= total; ++p) {
            auto number = std::to_wstring(p);
            auto page = savePdf({{doc.get(), p}}, dir, stem + L"-p" + std::wstring(width - number.size(), L'0') + number, cancel);
            if (!page.ok) {
                if (!page.cancelled) result.error = page.error;
                result.cancelled = page.cancelled;
                return result; // the pages written so far stay in the folder
            }
            if (p == 1) result.output = page.output;
        }
        result.ok = true;
        result.warning = std::to_wstring(total) + tr::pick(L" files", L" файлов");
        return result;
    }
    return result;
}
// Merge PDFs: the documents in list order into "first-merged.pdf". A document that cannot be opened is left out and reported in per[i].
inline Result merge(const std::vector<std::wstring>& sources, const std::atomic<bool>& cancel, const std::wstring& outFolder, const std::function<void(size_t)>& onStart,
                    const std::function<void(size_t, const Result&)>& onEnd, std::vector<Result>& per) {
    per.assign(sources.size(), Result());
    if (sources.empty()) return actionsimage::fail(tr::pick(L"No files", L"Нет файлов"));
    std::vector<std::shared_ptr<pdfops::Doc>> docs(sources.size());
    std::vector<std::pair<const pdfops::Doc*, int>> pages;
    for (size_t i = 0; i < sources.size() && !cancel; ++i) {
        onStart(i);
        Result r;
        if (actionsimage::sniff(sources[i]) != actions::FileKind::Pdf) r = actionsimage::fail(tr::pick(L"Not a PDF file", L"Это не PDF-файл"));
        else {
            std::wstring error;
            docs[i] = openDoc(sources[i], error);
            if (!docs[i]) r = actionsimage::fail(error);
            else {
                for (int p = 1, n = pdfops::pageCount(*docs[i]); p <= n; ++p) pages.emplace_back(docs[i].get(), p);
                WIN32_FILE_ATTRIBUTE_DATA data{};
                if (GetFileAttributesExW(actionsimage::longPath(sources[i]).c_str(), GetFileExInfoStandard, &data)) r.before = (uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow;
                r.after = r.before;
                r.ok = true;
            }
        }
        per[i] = r;
        onEnd(i, r);
    }
    Result total;
    if (cancel) { total.cancelled = true; return total; }
    if (pages.empty()) return actionsimage::fail(tr::pick(L"No PDF could be added", L"Ни один PDF не удалось добавить"));
    total = savePdf(pages, actionsimage::folderFor(sources[0], outFolder), actions::stemOf(actions::leafOf(sources[0])) + L"-merged", cancel);
    if (!total.ok) for (auto& r : per) r.ok = false;
    return total;
}
} // namespace actionspdfjob
