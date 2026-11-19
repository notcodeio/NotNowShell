#pragma once
// Sealing of the clipboard history on disk (R55): what NotNowClip.exe keeps in files is locked, so another Windows user, or a
// copy of the files on another PC, cannot read it. Pure functions on bytes (no files, no settings), so the unit tests cover them.
//  * NNSEAL2 (written now): a random AES-256-GCM key locks the bytes (fast: a 14 MB picture takes milliseconds); only that
//    32-byte key is wrapped with DPAPI. Layout: magic, u32 wrapped-key size, wrapped key, nonce 12, tag 16, cipher text.
//  * NNSEAL1 (the first build): the whole file went through DPAPI, which is slow on pictures (about 50 ms per MB). Still read;
//    the watcher writes such files again as NNSEAL2.
//  * A file without a magic is an older plain one: unseal() returns it as it is.
//  * A sealed file that cannot be opened (another user, a damaged blob) unseals to nothing: a history that is gone, never a crash.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <cstring>
#include <string>
namespace clip {
inline const char* sealMagic() { return "NNSEAL2\n"; }
inline const char* sealMagicV1() { return "NNSEAL1\n"; }
constexpr size_t SealMagicSize = 8;
inline bool hasMagic(const std::string& bytes, const char* magic) { return bytes.size() > SealMagicSize && bytes.compare(0, SealMagicSize, magic) == 0; }
inline bool isSealed(const std::string& bytes) { return hasMagic(bytes, sealMagic()) || hasMagic(bytes, sealMagicV1()); }
inline bool isCurrent(const std::string& bytes) { return hasMagic(bytes, sealMagic()); } // the form written now (NNSEAL1 and plain are rewritten)
namespace sealdetail {
// AES-256-GCM through CNG. `tag` is 16 bytes, `nonce` 12. Encrypts `in` into `out` (same size) or decrypts it (checking the tag).
inline bool gcm(bool encrypt, const unsigned char* key, const unsigned char* nonce, unsigned char* tag, const unsigned char* in, size_t size, unsigned char* out) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) return false;
    if (BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &k, nullptr, 0, (PUCHAR)key, 32, 0) >= 0) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce;
        info.cbNonce = 12;
        info.pbTag = tag;
        info.cbTag = 16;
        ULONG done = 0;
        NTSTATUS st = encrypt ? BCryptEncrypt(k, (PUCHAR)in, (ULONG)size, &info, nullptr, 0, out, (ULONG)size, &done, 0)
                              : BCryptDecrypt(k, (PUCHAR)in, (ULONG)size, &info, nullptr, 0, out, (ULONG)size, &done, 0);
        ok = st >= 0 && done == size;
    }
    if (k) BCryptDestroyKey(k);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}
} // namespace sealdetail
// `enabled` false (or empty input, or any failure) returns the bytes unchanged.
inline std::string seal(const std::string& plain, bool enabled = true) {
    if (!enabled || plain.empty() || plain.size() > 0x7fffffffu) return plain;
    unsigned char key[32], nonce[12], tag[16];
    if (BCryptGenRandom(nullptr, key, sizeof(key), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 || BCryptGenRandom(nullptr, nonce, sizeof(nonce), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return plain;
    std::string cipher(plain.size(), '\0');
    if (!sealdetail::gcm(true, key, nonce, tag, (const unsigned char*)plain.data(), plain.size(), (unsigned char*)cipher.data())) {
        SecureZeroMemory(key, sizeof(key));
        return plain;
    }
    DATA_BLOB in{sizeof(key), key}, out{};
    bool wrapped = CryptProtectData(&in, L"NotNow clipboard", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) != 0;
    SecureZeroMemory(key, sizeof(key));
    if (!wrapped) return plain;
    std::string result(sealMagic(), SealMagicSize);
    DWORD wrappedSize = out.cbData;
    result.append((const char*)&wrappedSize, 4);
    result.append((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    result.append((const char*)nonce, 12);
    result.append((const char*)tag, 16);
    result += cipher;
    return result;
}
inline std::string unseal(const std::string& bytes) {
    if (hasMagic(bytes, sealMagicV1())) { // the first build: the whole file is one DPAPI blob
        DATA_BLOB in{(DWORD)(bytes.size() - SealMagicSize), (BYTE*)bytes.data() + SealMagicSize}, out{};
        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
        std::string result((const char*)out.pbData, out.cbData);
        LocalFree(out.pbData);
        return result;
    }
    if (!hasMagic(bytes, sealMagic())) return bytes;
    size_t at = SealMagicSize;
    if (bytes.size() < at + 4) return {};
    DWORD wrappedSize = 0;
    memcpy(&wrappedSize, bytes.data() + at, 4);
    at += 4;
    if (wrappedSize == 0 || wrappedSize > 4096 || bytes.size() < at + wrappedSize + 12 + 16) return {};
    DATA_BLOB in{wrappedSize, (BYTE*)bytes.data() + at}, keyBlob{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &keyBlob)) return {};
    unsigned char key[32]{};
    bool keyOk = keyBlob.cbData == sizeof(key);
    if (keyOk) memcpy(key, keyBlob.pbData, sizeof(key));
    SecureZeroMemory(keyBlob.pbData, keyBlob.cbData);
    LocalFree(keyBlob.pbData);
    if (!keyOk) return {};
    at += wrappedSize;
    unsigned char nonce[12], tag[16];
    memcpy(nonce, bytes.data() + at, 12);
    memcpy(tag, bytes.data() + at + 12, 16);
    at += 28;
    size_t size = bytes.size() - at;
    std::string plain(size, '\0');
    bool ok = sealdetail::gcm(false, key, nonce, tag, (const unsigned char*)bytes.data() + at, size, (unsigned char*)plain.data());
    SecureZeroMemory(key, sizeof(key));
    if (!ok) return {};
    return plain;
}
} // namespace clip
