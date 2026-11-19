#pragma once
// Sealing of the clipboard history on disk (R55): what NotNowClip.exe keeps in files is wrapped with DPAPI (CryptProtectData),
// so another Windows user, or a copy of the files on another PC, cannot read it. Pure functions on bytes (no files, no
// settings), so the unit tests cover them.
//  * A sealed file is SealMagic followed by the DPAPI blob.
//  * A file without the magic is an older plain one: unseal() returns it as it is.
//  * A sealed file that cannot be opened (another user, a damaged blob) unseals to nothing: a history that is gone, never a crash.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#include <string>
namespace clip {
inline const char* sealMagic() { return "NNSEAL1\n"; }
constexpr size_t SealMagicSize = 8;
inline bool isSealed(const std::string& bytes) { return bytes.size() > SealMagicSize && bytes.compare(0, SealMagicSize, sealMagic()) == 0; }
// `enabled` false (or empty input, or a DPAPI failure) returns the bytes unchanged.
inline std::string seal(const std::string& plain, bool enabled = true) {
    if (!enabled || plain.empty()) return plain;
    DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()}, out{};
    if (!CryptProtectData(&in, L"NotNow clipboard", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return plain;
    std::string result(sealMagic(), SealMagicSize);
    result.append((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}
inline std::string unseal(const std::string& bytes) {
    if (!isSealed(bytes)) return bytes;
    DATA_BLOB in{(DWORD)(bytes.size() - SealMagicSize), (BYTE*)bytes.data() + SealMagicSize}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string result((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}
} // namespace clip
