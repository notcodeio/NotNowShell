#pragma once
// "Read QR code" job of Shellarchy Actions: the picture is decoded with WIC (actionsocr::load), zxing-cpp (actions_qr.hpp) reads every QR code in it,
// the texts go to "name-qr.txt" (UTF-8 with BOM, one per line) and into the report that "Copy text" puts on the clipboard.
#include "actions_ocr.hpp"
#include "actions_qr.hpp"
namespace actionsqr {
using actionsimage::Result;
using actionsimage::fail;
inline Result read(const std::wstring& source, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(actionsimage::longPath(source).c_str(), GetFileExInfoStandard, &info)) result.before = (uint64_t)info.nFileSizeHigh << 32 | info.nFileSizeLow;
    std::vector<BYTE> pixels;
    UINT w = 0, h = 0;
    if (!actionsocr::load(source, 4096, pixels, w, h)) return fail(tr::pick(L"Cannot read the picture", L"Не удалось прочитать картинку"));
    auto codes = qrdecode::read(pixels.data(), (int)w, (int)h, (int)w * 4);
    if (codes.empty()) {
        result.skipped = true;
        result.error = tr::pick(L"No QR code found in the picture", L"В картинке не найден QR-код");
        return result;
    }
    std::string utf8 = "\xEF\xBB\xBF";
    std::wstring shown, report = actions::leafOf(source) + L"\r\n";
    for (const auto& code : codes) {
        utf8 += code + "\r\n";
        int n = MultiByteToWideChar(CP_UTF8, 0, code.data(), (int)code.size(), nullptr, 0);
        std::wstring wide((size_t)std::max(n, 0), L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, code.data(), (int)code.size(), wide.data(), n);
        for (auto& c : wide)
            if (c == L'\r' || c == L'\n') c = L' ';
        if (shown.empty()) shown = wide.size() > 70 ? wide.substr(0, 70) + L"…" : wide;
        report += wide + L"\r\n";
    }
    std::wstring folder = actionsimage::folderFor(source, outFolder), temp;
    HANDLE t = actionsimage::createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    DWORD put = 0, code = 0;
    bool written = WriteFile(t, utf8.data(), (DWORD)utf8.size(), &put, nullptr) && put == utf8.size() && FlushFileBuffers(t);
    if (!written) code = GetLastError();
    CloseHandle(t);
    if (!written) { DeleteFileW(actionsimage::longPath(temp).c_str()); return fail(actionsimage::writeError(code)); }
    auto placed = actionsimage::placeTemp(temp, folder, actions::stemOf(actions::leafOf(source)) + L"-qr", L".txt", cancel);
    placed.before = result.before;
    placed.after = utf8.size();
    if (placed.ok) {
        placed.warning = (codes.size() > 1 ? std::to_wstring(codes.size()) + L" × " : std::wstring()) + shown;
        placed.detail = report;
    }
    return placed;
}
} // namespace actionsqr
