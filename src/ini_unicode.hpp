#pragma once
// WritePrivateProfileString keeps the encoding of an existing file: into an ANSI file every character outside the
// system code page becomes '?' and a value in quotes loses them. Configuration files are therefore kept as UTF-16LE
// with a BOM, the only form the profile API stores without loss. An ANSI or UTF-8 file (with or without a BOM) is converted once, in place,
// through a temporary file; the original is kept next to it as `<name>.ansi.bak`.
#include "common.hpp"

namespace iniunicode {
inline std::wstring decode(const std::vector<char>& bytes, bool& alreadyUnicode) {
    alreadyUnicode = false;
    if (bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE) {
        alreadyUnicode = true;
        return {};
    }
    size_t offset = 0;
    UINT page = CP_ACP;
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF) {
        offset = 3;
        page = CP_UTF8;
    } else if (std::any_of(bytes.begin(), bytes.end(), [](char c) { return (unsigned char)c >= 0x80; }))
        // Most editors (Windows 11 Notepad, VS Code) save UTF-8 without a BOM. Text in a legacy code page is almost never
        // valid UTF-8, so strict UTF-8 is tried first and the code page is the fallback below.
        page = CP_UTF8;
    int length = (int)(bytes.size() - offset);
    if (!length) return {};
    int count = MultiByteToWideChar(page, page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, bytes.data() + offset, length, nullptr, 0);
    if (!count && page == CP_UTF8) {
        page = CP_ACP;
        count = MultiByteToWideChar(page, 0, bytes.data() + offset, length, nullptr, 0);
    }
    if (!count) return {};
    std::wstring text(count, L'\0');
    MultiByteToWideChar(page, page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, bytes.data() + offset, length, text.data(), count);
    // Lone line feeds become CR LF: the profile API of a Unicode file expects Windows line ends.
    std::wstring result;
    result.reserve(text.size() + text.size() / 16);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) result.push_back(L'\r');
        result.push_back(text[i]);
    }
    return result;
}
// True when the file is (now) UTF-16LE or does not exist; false when it could not be converted.
inline bool ensure(const std::wstring& path) {
    auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    LARGE_INTEGER size{};
    std::vector<char> bytes;
    bool loaded = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= (4 << 20);
    DWORD received = 0;
    if (loaded) {
        bytes.resize((size_t)size.QuadPart);
        loaded = bytes.empty() || (ReadFile(file, bytes.data(), (DWORD)bytes.size(), &received, nullptr) && received == bytes.size());
    }
    CloseHandle(file);
    if (!loaded) return false;
    bool unicode = false;
    auto text = decode(bytes, unicode);
    if (unicode) return true;
    if (bytes.empty()) return true; // nothing to convert
    auto temporary = path + L".unicode.tmp";
    auto out = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    std::vector<wchar_t> data;
    data.push_back(0xFEFF);
    data.insert(data.end(), text.begin(), text.end());
    DWORD written = 0;
    bool stored = WriteFile(out, data.data(), (DWORD)(data.size() * sizeof(wchar_t)), &written, nullptr) &&
                  written == data.size() * sizeof(wchar_t) && FlushFileBuffers(out);
    CloseHandle(out);
    if (stored) {
        auto backup = path + L".ansi.bak";
        // Pure ASCII converts exactly; only text that depends on the code page deserves a safety copy.
        bool ascii = std::all_of(bytes.begin(), bytes.end(), [](char c) { return (unsigned char)c < 0x80; });
        if (!ascii && GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES) CopyFileW(path.c_str(), backup.c_str(), TRUE);
        stored = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }
    if (!stored) DeleteFileW(temporary.c_str());
    return stored;
}
} // namespace iniunicode
