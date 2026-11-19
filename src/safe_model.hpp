#pragma once
// The Safe (R57): logins and passwords kept on this PC, behind a master password. Pure logic with no window code (unit-tested):
// the records and their file format, the encryption, the import of the CSV file a browser exports, the password generator.
//  * Encryption: the master password goes through PBKDF2-HMAC-SHA256 (random salt, `Iterations` rounds) to an AES-256 key; the
//    records are sealed with AES-256-GCM (the header is authenticated too). The whole thing is then wrapped with DPAPI, so the
//    file also opens only for this Windows account. File: "NNSAFE1\n" + DPAPI( version, iterations, salt, nonce, tag, cipher ).
//  * A wrong master password and a damaged file are told apart: GCM refuses to open either, but a file DPAPI cannot open at all
//    (another Windows user) is `Damaged`, and a file that opens up to the GCM check with a wrong key is `Wrong`.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>
namespace safe {
struct Record {
    unsigned long long id = 0;
    unsigned long long time = 0; // FILETIME of the last change
    std::wstring title, user, password, url, note;
};
constexpr uint32_t Iterations = 400000;
constexpr size_t SaltSize = 16, NonceSize = 12, TagSize = 16, KeySize = 32;
inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)std::max(size, 0), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size, nullptr, nullptr);
    return out;
}
inline std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring out((size_t)std::max(size, 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size);
    return out;
}
// Overwrites a string's bytes before it goes (a password should not linger in freed memory).
inline void wipe(std::string& s) {
    volatile char* p = s.empty() ? nullptr : &s[0];
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}
inline void wipe(std::wstring& s) {
    volatile wchar_t* p = s.empty() ? nullptr : &s[0];
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}
inline bool random(void* data, size_t size) { return BCryptGenRandom(nullptr, (PUCHAR)data, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0; }
// ---- Records: "NNSAFE-DATA 1\n", then per record "<id> <time> <title> <user> <password> <url> <note>" byte lengths + "\n" and the five payloads one after another + "\n"
inline std::string serialize(const std::vector<Record>& list) {
    std::string out = "NNSAFE-DATA 1\n";
    for (auto& r : list) {
        std::string f[5] = {utf8(r.title), utf8(r.user), utf8(r.password), utf8(r.url), utf8(r.note)};
        out += std::to_string(r.id) + " " + std::to_string(r.time);
        for (auto& s : f) out += " " + std::to_string(s.size());
        out += "\n";
        for (auto& s : f) out += s;
        out += "\n";
        for (auto& s : f) wipe(s);
    }
    return out;
}
inline std::vector<Record> parse(const std::string& bytes) {
    std::vector<Record> list;
    static const std::string header = "NNSAFE-DATA 1\n";
    if (bytes.compare(0, header.size(), header) != 0) return list;
    size_t at = header.size();
    while (at < bytes.size()) {
        size_t eol = bytes.find('\n', at);
        if (eol == std::string::npos) break;
        unsigned long long id = 0, time = 0, n[5] = {};
        if (sscanf(bytes.substr(at, eol - at).c_str(), "%llu %llu %llu %llu %llu %llu %llu", &id, &time, &n[0], &n[1], &n[2], &n[3], &n[4]) != 7) break;
        unsigned long long total = n[0] + n[1] + n[2] + n[3] + n[4];
        if (eol + 1 + total + 1 > bytes.size() || bytes[eol + 1 + total] != '\n') break;
        Record r;
        r.id = id;
        r.time = time;
        size_t p = eol + 1;
        std::wstring* fields[5] = {&r.title, &r.user, &r.password, &r.url, &r.note};
        for (int i = 0; i < 5; ++i) {
            *fields[i] = wide(bytes.substr(p, (size_t)n[i]));
            p += (size_t)n[i];
        }
        list.push_back(std::move(r));
        at = eol + 1 + (size_t)total + 1;
    }
    return list;
}
inline unsigned long long nextId(const std::vector<Record>& list) {
    unsigned long long id = 0;
    for (auto& r : list) id = std::max(id, r.id);
    return id + 1;
}
// ---- Encryption --------------------------------------------------------------------------------------------------------------
inline bool deriveKey(const std::wstring& master, const unsigned char* salt, uint32_t iterations, std::string& key) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) return false;
    std::string password = utf8(master);
    key.assign(KeySize, '\0');
    bool ok = BCryptDeriveKeyPBKDF2(alg, (PUCHAR)password.data(), (ULONG)password.size(), (PUCHAR)salt, (ULONG)SaltSize, iterations, (PUCHAR)key.data(), (ULONG)KeySize, 0) == 0;
    wipe(password);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}
inline std::string dpapi(const std::string& in) {
    DATA_BLOB a{(DWORD)in.size(), (BYTE*)in.data()}, b{};
    if (!CryptProtectData(&a, L"NotNow safe", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &b)) return {};
    std::string out((const char*)b.pbData, b.cbData);
    LocalFree(b.pbData);
    return out;
}
inline bool undpapi(const std::string& in, std::string& out) {
    DATA_BLOB a{(DWORD)in.size(), (BYTE*)in.data()}, b{};
    if (!CryptUnprotectData(&a, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &b)) return false;
    out.assign((const char*)b.pbData, b.cbData);
    SecureZeroMemory(b.pbData, b.cbData);
    LocalFree(b.pbData);
    return true;
}
inline const char* magic() { return "NNSAFE1\n"; }
// A new file for these records under this master password (empty on failure).
inline std::string encrypt(const std::string& plain, const std::wstring& master, uint32_t iterations = Iterations) {
    unsigned char salt[SaltSize], nonce[NonceSize];
    if (!random(salt, SaltSize) || !random(nonce, NonceSize)) return {};
    std::string key;
    if (!deriveKey(master, salt, iterations, key)) return {};
    std::string head;
    head += (char)1;
    for (int i = 0; i < 4; ++i) head += (char)((iterations >> (8 * i)) & 0xFF);
    head.append((const char*)salt, SaltSize);
    head.append((const char*)nonce, NonceSize);
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    std::string cipher(plain.size(), '\0'), tag(TagSize, '\0');
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0 &&
              BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) == 0 &&
              BCryptGenerateSymmetricKey(alg, &handle, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0) == 0;
    if (ok) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce;
        info.cbNonce = NonceSize;
        info.pbTag = (PUCHAR)tag.data();
        info.cbTag = TagSize;
        info.pbAuthData = (PUCHAR)head.data();
        info.cbAuthData = (ULONG)head.size();
        ULONG done = 0;
        ok = BCryptEncrypt(handle, (PUCHAR)plain.data(), (ULONG)plain.size(), &info, nullptr, 0, (PUCHAR)cipher.data(), (ULONG)cipher.size(), &done, 0) == 0;
    }
    if (handle) BCryptDestroyKey(handle);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    wipe(key);
    if (!ok) return {};
    std::string file = magic() + dpapi(head + tag + cipher);
    return file.size() > 8 ? file : std::string();
}
enum class Open { Ok, Wrong, Damaged };
// Opens a file: `Wrong` for a wrong master password, `Damaged` for anything else that does not open (a cut file, another Windows user).
inline Open decrypt(const std::string& file, const std::wstring& master, std::string& plain) {
    plain.clear();
    if (file.size() < 8 || file.compare(0, 8, magic()) != 0) return Open::Damaged;
    std::string inner;
    if (!undpapi(file.substr(8), inner)) return Open::Damaged;
    constexpr size_t HeadSize = 1 + 4 + SaltSize + NonceSize;
    if (inner.size() < HeadSize + TagSize || inner[0] != 1) return Open::Damaged;
    uint32_t iterations = 0;
    for (int i = 0; i < 4; ++i) iterations |= (uint32_t)(unsigned char)inner[1 + i] << (8 * i);
    if (iterations < 1000 || iterations > 20000000u) return Open::Damaged;
    std::string head = inner.substr(0, HeadSize), tag = inner.substr(HeadSize, TagSize), cipher = inner.substr(HeadSize + TagSize);
    std::string key;
    if (!deriveKey(master, (const unsigned char*)head.data() + 5, iterations, key)) return Open::Damaged;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    std::string out(cipher.size(), '\0');
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0 &&
              BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) == 0 &&
              BCryptGenerateSymmetricKey(alg, &handle, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0) == 0;
    bool opened = false;
    if (ok) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)head.data() + 5 + SaltSize;
        info.cbNonce = NonceSize;
        info.pbTag = (PUCHAR)tag.data();
        info.cbTag = TagSize;
        info.pbAuthData = (PUCHAR)head.data();
        info.cbAuthData = (ULONG)head.size();
        ULONG done = 0;
        opened = BCryptDecrypt(handle, (PUCHAR)cipher.data(), (ULONG)cipher.size(), &info, nullptr, 0, (PUCHAR)out.data(), (ULONG)out.size(), &done, 0) == 0;
    }
    if (handle) BCryptDestroyKey(handle);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    wipe(key);
    if (!ok) return Open::Damaged;
    if (!opened) {
        wipe(out);
        return Open::Wrong;
    }
    plain = std::move(out);
    return Open::Ok;
}
// ---- Import of a browser's CSV -----------------------------------------------------------------------------------------------
// Fields in quotes may hold commas, doubled quotes and line breaks; lines end in CRLF or LF; a leading BOM is skipped.
inline std::vector<std::vector<std::wstring>> parseCsv(const std::wstring& text) {
    std::vector<std::vector<std::wstring>> rows;
    std::vector<std::wstring> row;
    std::wstring field;
    bool quoted = false, any = false;
    size_t i = text.size() && text[0] == 0xFEFF ? 1 : 0;
    auto endField = [&] {
        row.push_back(field);
        field.clear();
        any = true;
    };
    auto endRow = [&] {
        if (any || !field.empty()) {
            endField();
            rows.push_back(row);
        }
        row.clear();
        any = false;
    };
    for (; i < text.size(); ++i) {
        wchar_t c = text[i];
        if (quoted) {
            if (c == L'"') {
                if (i + 1 < text.size() && text[i + 1] == L'"') field += L'"', ++i;
                else quoted = false;
            } else
                field += c;
        } else if (c == L'"' && field.empty()) {
            quoted = true;
            any = true;
        } else if (c == L',')
            endField();
        else if (c == L'\r') {
            if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            endRow();
        } else if (c == L'\n')
            endRow();
        else
            field += c;
    }
    endRow();
    return rows;
}
inline std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), towlower);
    return s;
}
// The part of an address that names the site: "https://www.example.com/login" -> "example.com".
inline std::wstring hostOf(const std::wstring& url) {
    std::wstring s = url;
    size_t scheme = s.find(L"://");
    if (scheme != std::wstring::npos) s = s.substr(scheme + 3);
    size_t end = s.find_first_of(L"/?#");
    if (end != std::wstring::npos) s = s.substr(0, end);
    size_t at = s.find(L'@');
    if (at != std::wstring::npos) s = s.substr(at + 1);
    size_t colon = s.find(L':');
    if (colon != std::wstring::npos) s = s.substr(0, colon);
    if (lower(s).compare(0, 4, L"www.") == 0) s = s.substr(4);
    return s;
}
struct Imported {
    std::vector<Record> records;
    int skipped = 0;  // rows without a password and a login
    bool known = true; // false: the header had no password column, nothing was read
};
// Chrome, Edge, Opera, Brave, Yandex (name,url,username,password,note), Firefox (url,username,password,...), Bitwarden
// (name,notes,login_uri,login_username,login_password), KeePass (Account,Login Name,Password,Web Site,Comments).
inline Imported importCsv(const std::wstring& text) {
    Imported result;
    auto rows = parseCsv(text);
    if (rows.empty()) {
        result.known = false;
        return result;
    }
    int col[5] = {-1, -1, -1, -1, -1}; // title, user, password, url, note
    static const wchar_t* names[5][6] = {{L"name", L"title", L"account", L"", L"", L""},
                                         {L"username", L"login_username", L"login name", L"login", L"user", L"user name"},
                                         {L"password", L"login_password", L"", L"", L"", L""},
                                         {L"url", L"login_uri", L"web site", L"website", L"", L""},
                                         {L"note", L"notes", L"comments", L"comment", L"", L""}};
    for (size_t c = 0; c < rows[0].size(); ++c) {
        auto head = lower(rows[0][c]);
        for (int f = 0; f < 5; ++f)
            for (auto name : names[f])
                if (*name && head == name && col[f] < 0) col[f] = (int)c;
    }
    if (col[2] < 0) {
        result.known = false;
        return result;
    }
    auto cell = [&](const std::vector<std::wstring>& row, int f) { return col[f] >= 0 && (size_t)col[f] < row.size() ? row[col[f]] : std::wstring(); };
    for (size_t r = 1; r < rows.size(); ++r) {
        Record rec;
        rec.title = cell(rows[r], 0);
        rec.user = cell(rows[r], 1);
        rec.password = cell(rows[r], 2);
        rec.url = cell(rows[r], 3);
        rec.note = cell(rows[r], 4);
        if (rec.password.empty() && rec.user.empty()) {
            ++result.skipped;
            continue;
        }
        if (rec.title.empty()) rec.title = hostOf(rec.url);
        if (rec.title.empty()) rec.title = rec.user;
        result.records.push_back(std::move(rec));
    }
    return result;
}
// Adds the imported records that the list does not hold yet (same address, login and password); returns how many were added.
inline int merge(std::vector<Record>& list, std::vector<Record> incoming, unsigned long long now) {
    int added = 0;
    for (auto& r : incoming) {
        bool same = std::any_of(list.begin(), list.end(), [&](const Record& e) { return e.url == r.url && e.user == r.user && e.password == r.password; });
        if (same) continue;
        r.id = nextId(list);
        r.time = now;
        list.push_back(std::move(r));
        ++added;
    }
    return added;
}
// ---- Password generator ------------------------------------------------------------------------------------------------------
// `length` characters from the sets the flags allow, with at least one of each chosen set; unbiased (the random bytes are drawn again
// when they fall in the uneven tail).
inline std::wstring generate(int length = 20, bool symbols = true) {
    static const wchar_t lowerSet[] = L"abcdefghijkmnopqrstuvwxyz", upperSet[] = L"ABCDEFGHJKLMNPQRSTUVWXYZ", digitSet[] = L"23456789", symbolSet[] = L"!@#$%^&*-_=+?";
    std::vector<std::wstring> sets = {lowerSet, upperSet, digitSet};
    if (symbols) sets.push_back(symbolSet);
    std::wstring all;
    for (auto& s : sets) all += s;
    length = std::clamp(length, (int)sets.size(), 128);
    auto pick = [&](const std::wstring& from) -> wchar_t {
        for (;;) {
            unsigned char b = 0;
            if (!random(&b, 1)) return from[0];
            unsigned limit = 256 - 256 % (unsigned)from.size();
            if (b < limit) return from[b % from.size()];
        }
    };
    std::wstring out;
    for (auto& s : sets) out += pick(s);
    while ((int)out.size() < length) out += pick(all);
    for (size_t i = out.size(); i > 1; --i) { // shuffle, so the guaranteed ones do not sit at the front
        unsigned char b[2] = {};
        random(b, 2);
        std::swap(out[i - 1], out[((b[0] << 8) | b[1]) % i]);
    }
    return out;
}
} // namespace safe
