#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "safe_model.hpp"
#include "skin.hpp"
#include <cmath>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// Chrome Native Messaging host for the NotNow Safe (`notnow.ini.safe`).
// Reads 4-byte LE length-prefixed UTF-8 JSON commands from stdin and replies over stdout.
// Unlocked credentials stay only in process memory and wipe after IdleLockSeconds.

namespace {

constexpr ULONGLONG IdleLockMs = 180ULL * 1000ULL;

struct State {
    bool unlocked = false;
    std::wstring master;
    std::vector<safe::Record> records;
    std::wstring vaultPath;
    ULONGLONG lastActivity = 0;
};

bool fileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

ULONGLONG fileModifiedTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    return ((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime;
}

std::wstring exeDirectory() {
    wchar_t buf[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    if (!n || n >= 32768) return L".";
    std::wstring s(buf, n);
    auto slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

std::wstring appDataSafePath() {
    wchar_t appData[32768]{};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, 32768);
    if (!n || n >= 32768) return {};
    return std::wstring(appData, n) + L"\\NotNow\\notnow.ini.safe";
}

std::wstring localSafePath() {
    return exeDirectory() + L"\\notnow.ini.safe";
}

std::wstring iniPathForSafe(const std::wstring& vaultPath) {
    if (vaultPath.size() > 5) {
        std::wstring tail = vaultPath.substr(vaultPath.size() - 5);
        if (_wcsicmp(tail.c_str(), L".safe") == 0) return vaultPath.substr(0, vaultPath.size() - 5);
    }
    return {};
}

std::wstring readIniString(const std::wstring& path, const wchar_t* section, const wchar_t* key, const wchar_t* def) {
    wchar_t buf[256]{};
    GetPrivateProfileStringW(section, key, def, buf, 256, path.c_str());
    return buf;
}

COLORREF makeColor(int r, int g, int b) {
    return (COLORREF)((r & 0xFF) | ((g & 0xFF) << 8) | ((b & 0xFF) << 16));
}

COLORREF parseHexColor(std::wstring text, COLORREF fallback) {
    if (!text.empty() && text[0] == L'#') text.erase(0, 1);
    if (text.size() != 6) return fallback;
    wchar_t* end = nullptr;
    unsigned long v = wcstoul(text.c_str(), &end, 16);
    if (!end || *end) return fallback;
    return makeColor((int)((v >> 16) & 0xFF), (int)((v >> 8) & 0xFF), (int)(v & 0xFF));
}

std::string hexCss(COLORREF c) {
    char buf[16];
    snprintf(buf, sizeof(buf), "#%02x%02x%02x", (int)GetRValue(c), (int)GetGValue(c), (int)GetBValue(c));
    return buf;
}

COLORREF blendRgb(COLORREF a, COLORREF b, int pct) {
    auto mix = [&](int x, int y) { return (x * (100 - pct) + y * pct) / 100; };
    return makeColor(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}

COLORREF shadeRgb(COLORREF c, int pct) {
    return makeColor(GetRValue(c) * pct / 100, GetGValue(c) * pct / 100, GetBValue(c) * pct / 100);
}

std::string jsonEscapeW(const std::wstring& s);

std::string resolveThemeJson(const State& state) {
    std::wstring ini = iniPathForSafe(state.vaultPath);
    if (ini.empty() || !fileExists(ini)) {
        std::wstring fallback = exeDirectory() + L"\\notnow.ini";
        if (fileExists(fallback)) ini = fallback;
    }
    COLORREF defBg = makeColor(0x18, 0x1B, 0x24);
    COLORREF defFg = makeColor(0xC6, 0xD0, 0xF5);
    COLORREF defAccent = makeColor(0x8C, 0xAA, 0xEE);
    COLORREF defMuted = makeColor(0x8B, 0x91, 0xAD);
    COLORREF defDanger = makeColor(0xEB, 0x5C, 0x5C);
    COLORREF defWarning = makeColor(0xFA, 0xC2, 0x4D);

    COLORREF bg = defBg, fg = defFg, accent = defAccent, muted = defMuted, danger = defDanger, warning = defWarning;
    bool clarity = false;
    int corner = 8;
    std::wstring font = L"Segoe UI";

    if (!ini.empty() && fileExists(ini)) {
        std::wstring palette = safe::lower(readIniString(ini, L"appearance", L"palette", L"custom"));
        clarity = palette == L"clarity";
        skin::Palette pal{};
        if (skin::resolve(palette, pal)) {
            bg = pal.bg;
            fg = pal.fg;
            accent = pal.accent;
            muted = pal.muted;
        } else {
            bg = parseHexColor(readIniString(ini, L"appearance", L"background", L"181B24"), defBg);
            fg = parseHexColor(readIniString(ini, L"appearance", L"foreground", L"C6D0F5"), defFg);
            accent = parseHexColor(readIniString(ini, L"appearance", L"accent", L"8CAAEE"), defAccent);
            muted = parseHexColor(readIniString(ini, L"appearance", L"muted", L"8B91AD"), defMuted);
        }
        if (safe::lower(readIniString(ini, L"appearance", L"accentFrom", L"theme")) == L"wallpaper") {
            accent = skin::wallpaperAccent(skin::readSeed(), bg);
        }
        danger = parseHexColor(readIniString(ini, L"appearance", L"danger", L"EB5C5C"), defDanger);
        warning = parseHexColor(readIniString(ini, L"appearance", L"warning", L"FAC24D"), defWarning);
        corner = std::clamp((int)GetPrivateProfileIntW(L"appearance", L"cornerRadius", 8, ini.c_str()), 0, 16);
        font = readIniString(ini, L"appearance", L"font", L"Segoe UI");
        if (font.empty()) font = L"Segoe UI";
    }

    auto roles = skin::readable({bg, fg, accent, muted, danger, warning});
    fg = roles.fg;
    accent = roles.accent;
    muted = roles.muted;
    danger = roles.danger;
    bool light = skin::isLight(bg);
    COLORREF chrome = light ? shadeRgb(bg, 93) : shadeRgb(bg, 78);
    COLORREF surface = blendRgb(bg, fg, 7);
    COLORREF surfaceHover = blendRgb(bg, fg, 14);
    COLORREF accentInk = skin::onAccent(accent);
    int radiusCard = clarity ? (int)std::lround(12.0 * corner / 8.0) : corner;
    int radiusBtn = clarity ? (int)std::lround(8.0 * corner / 8.0) : corner;

    char borderBuf[48];
    snprintf(borderBuf, sizeof(borderBuf), "rgba(%d,%d,%d,0.14)", (int)GetRValue(fg), (int)GetGValue(fg), (int)GetBValue(fg));

    return std::string("{\"bg\":\"") + hexCss(bg) +
           "\",\"chrome\":\"" + hexCss(chrome) +
           "\",\"surface\":\"" + hexCss(surface) +
           "\",\"surfaceHover\":\"" + hexCss(surfaceHover) +
           "\",\"fg\":\"" + hexCss(fg) +
           "\",\"muted\":\"" + hexCss(muted) +
           "\",\"accent\":\"" + hexCss(accent) +
           "\",\"accentInk\":\"" + hexCss(accentInk) +
           "\",\"danger\":\"" + hexCss(danger) +
           "\",\"border\":\"" + borderBuf +
           "\",\"radiusCard\":" + std::to_string(radiusCard) +
           ",\"radiusBtn\":" + std::to_string(radiusBtn) +
           ",\"font\":" + jsonEscapeW(font) +
           ",\"light\":" + (light ? "true" : "false") + "}";
}

bool isPasswordless(const State& state) {
    std::wstring ini = iniPathForSafe(state.vaultPath);
    if (ini.empty() || !fileExists(ini)) return false;
    return GetPrivateProfileIntW(L"safe", L"masterPassword", 1, ini.c_str()) == 0;
}

std::wstring resolveSafePath(const std::wstring& preferred = L"") {
    if (!preferred.empty()) return preferred;
    std::wstring roaming = appDataSafePath();
    std::wstring local = localSafePath();
    bool hasRoaming = !roaming.empty() && fileExists(roaming);
    bool hasLocal = fileExists(local);
    if (hasRoaming && hasLocal) {
        return fileModifiedTime(local) > fileModifiedTime(roaming) ? local : roaming;
    }
    if (hasLocal) return local;
    if (hasRoaming) return roaming;
    // Prefer portable local safe next to build/ if notnow.ini is there without notnow.package.
    std::wstring marker = exeDirectory() + L"\\notnow.package";
    if (!fileExists(marker) && fileExists(exeDirectory() + L"\\notnow.ini")) return local;
    return roaming.empty() ? local : roaming;
}

std::string readAllBytes(const std::wstring& file) {
    std::string bytes;
    HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (64LL << 20)) {
        bytes.resize((size_t)size.QuadPart);
        DWORD got = 0;
        if (!ReadFile(f, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(f);
    return bytes;
}

bool writeAtomicBytes(const std::wstring& file, const std::string& bytes) {
    auto slash = file.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring parent = file.substr(0, slash);
        CreateDirectoryW(parent.c_str(), nullptr);
    }
    std::wstring temp = file + L".tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &put, nullptr) && put == bytes.size();
    ok = ok && FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(temp.c_str());
        return false;
    }
    if (!MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

ULONGLONG fileTimeNow() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

void lockState(State& s) {
    for (auto& r : s.records) {
        safe::wipe(r.password);
        safe::wipe(r.user);
        safe::wipe(r.note);
    }
    s.records.clear();
    safe::wipe(s.master);
    s.unlocked = false;
    s.lastActivity = 0;
}

bool saveState(State& s) {
    if (!s.unlocked || s.vaultPath.empty()) return false;
    std::string plain = safe::serialize(s.records);
    std::string encrypted = safe::encrypt(plain, s.master);
    safe::wipe(plain);
    if (encrypted.empty()) return false;
    return writeAtomicBytes(s.vaultPath, encrypted);
}

// ---- Minimal strict UTF-8 JSON serializer/parser ----
std::string jsonEscape(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
                    out += buf;
                } else {
                    out += (char)c;
                }
        }
    }
    out += '"';
    return out;
}

std::string jsonEscapeW(const std::wstring& s) {
    return jsonEscape(safe::utf8(s));
}

void appendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out += (char)cp;
    } else if (cp <= 0x7FF) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

bool parseHex4(const std::string& s, size_t pos, uint32_t& out) {
    if (pos + 4 > s.size()) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

bool parseJsonString(const std::string& s, size_t& i, std::string& out) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c == '\\') {
            if (i >= s.size()) return false;
            char e = s[i++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parseHex4(s, i, cp)) return false;
                    i += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        uint32_t low = 0;
                        if (parseHex4(s, i + 2, low) && low >= 0xDC00 && low <= 0xDFFF) {
                            i += 6;
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                    }
                    appendUtf8Codepoint(out, cp);
                    break;
                }
                default: out += e; break;
            }
        } else {
            out += c;
        }
    }
    return false;
}

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

struct Request {
    std::map<std::string, std::string> strings;
    std::map<std::string, long long> ints;
    std::map<std::string, bool> bools;
    std::wstring getW(const char* k) const {
        auto it = strings.find(k);
        return it == strings.end() ? std::wstring() : safe::wide(it->second);
    }
    long long getInt(const char* k, long long def = 0) const {
        auto it = ints.find(k);
        return it == ints.end() ? def : it->second;
    }
    bool getBool(const char* k, bool def = false) const {
        auto it = bools.find(k);
        return it == bools.end() ? def : it->second;
    }
};

bool parseFlatJsonObject(const std::string& s, Request& req) {
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    skipWs(s, i);
    if (i < s.size() && s[i] == '}') return true;
    while (i < s.size()) {
        skipWs(s, i);
        std::string key;
        if (!parseJsonString(s, i, key)) return false;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        skipWs(s, i);
        if (i >= s.size()) return false;
        if (s[i] == '"') {
            std::string val;
            if (!parseJsonString(s, i, val)) return false;
            req.strings[key] = std::move(val);
        } else if (s.compare(i, 4, "true") == 0) {
            req.bools[key] = true;
            i += 4;
        } else if (s.compare(i, 5, "false") == 0) {
            req.bools[key] = false;
            i += 5;
        } else if (s.compare(i, 4, "null") == 0) {
            i += 4;
        } else if (s[i] == '-' || (s[i] >= '0' && s[i] <= '9')) {
            size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.')) ++i;
            req.ints[key] = std::strtoll(s.substr(start, i - start).c_str(), nullptr, 10);
        } else {
            return false;
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}') return true;
        return false;
    }
    return false;
}

bool readMessage(std::string& out) {
    uint32_t len = 0;
    if (fread(&len, 4, 1, stdin) != 1) return false;
    if (len == 0 || len > (4u << 20)) return false;
    out.resize(len);
    size_t got = 0;
    while (got < len) {
        size_t chunk = fread(out.data() + got, 1, len - got, stdin);
        if (!chunk) return false;
        got += chunk;
    }
    return true;
}

bool writeMessage(const std::string& json) {
    uint32_t len = (uint32_t)json.size();
    if (fwrite(&len, 4, 1, stdout) != 1) return false;
    if (len && fwrite(json.data(), 1, len, stdout) != len) return false;
    fflush(stdout);
    return true;
}

bool domainMatches(const std::wstring& pageHost, const std::wstring& entryHost) {
    if (pageHost.empty() || entryHost.empty()) return false;
    std::wstring a = safe::lower(pageHost);
    std::wstring b = safe::lower(entryHost);
    if (a == b) return true;
    if (a.size() > b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0 && a[a.size() - b.size() - 1] == L'.') return true;
    if (b.size() > a.size() && b.compare(b.size() - a.size(), a.size(), a) == 0 && b[b.size() - a.size() - 1] == L'.') return true;
    return false;
}

std::wstring canonicalHost(const std::wstring& url) {
    return safe::lower(safe::hostOf(url));
}

bool isExactDupRecord(const safe::Record& a, const safe::Record& b) {
    return canonicalHost(a.url) == canonicalHost(b.url) &&
           safe::lower(a.user) == safe::lower(b.user) &&
           a.password == b.password;
}

void maybeAutoLock(State& state) {
    if (state.unlocked && !(isPasswordless(state) && state.master.empty()) &&
        GetTickCount64() - state.lastActivity >= IdleLockMs) {
        lockState(state);
    }
}

std::string tryAutoOpenPasswordless(State& state) {
    if (state.unlocked || !isPasswordless(state)) return {};
    if (!fileExists(state.vaultPath)) {
        lockState(state);
        state.unlocked = true;
        state.lastActivity = GetTickCount64();
        if (!saveState(state)) {
            lockState(state);
            return "write_failed";
        }
        return {};
    }
    std::string file = readAllBytes(state.vaultPath);
    std::string plain;
    safe::Open st = safe::decrypt(file, L"", plain);
    if (st == safe::Open::Ok) {
        lockState(state);
        state.records = safe::parse(plain);
        safe::wipe(plain);
        state.unlocked = true;
        state.lastActivity = GetTickCount64();
        return {};
    }
    return st == safe::Open::Wrong ? "needs_password" : "damaged";
}

std::string handleCommand(State& state, const Request& req, const std::wstring& cliSafe) {
    maybeAutoLock(state);
    if (state.vaultPath.empty()) state.vaultPath = resolveSafePath(cliSafe);

    std::string op;
    if (auto it = req.strings.find("op"); it != req.strings.end()) op = it->second;
    std::wstring reqPath = req.getW("path");
    if (!reqPath.empty() && reqPath != state.vaultPath) {
        lockState(state);
        state.vaultPath = reqPath;
    }

    auto err = [&](const char* code, const char* msg) {
        return std::string("{\"ok\":false,\"error\":") + jsonEscape(code) + ",\"message\":" + jsonEscape(msg) +
               ",\"unlocked\":" + (state.unlocked ? "true" : "false") +
               ",\"exists\":" + (fileExists(state.vaultPath) ? "true" : "false") +
               ",\"path\":" + jsonEscapeW(state.vaultPath) + "}";
    };

    bool noPass = isPasswordless(state);
    if (op == "theme") {
        return std::string("{\"ok\":true,\"theme\":") + resolveThemeJson(state) + "}";
    }
    if (op == "status") {
        std::string autoErr = tryAutoOpenPasswordless(state);
        ULONGLONG idleLeft = 0;
        if (state.unlocked) {
            ULONGLONG elapsed = GetTickCount64() - state.lastActivity;
            idleLeft = elapsed < IdleLockMs ? (IdleLockMs - elapsed) / 1000 : 0;
        }
        return std::string("{\"ok\":true,\"unlocked\":") + (state.unlocked ? "true" : "false") +
               ",\"exists\":" + (fileExists(state.vaultPath) ? "true" : "false") +
               ",\"passwordless\":" + (noPass ? "true" : "false") +
               ",\"needsPassword\":" + (autoErr == "needs_password" ? "true" : "false") +
               ",\"damaged\":" + (autoErr == "damaged" ? "true" : "false") +
               ",\"count\":" + std::to_string(state.records.size()) +
               ",\"idleLeft\":" + std::to_string(idleLeft) +
               ",\"path\":" + jsonEscapeW(state.vaultPath) +
               ",\"theme\":" + resolveThemeJson(state) + "}";
    }

    if (op == "reset") {
        std::wstring backupPath;
        if (fileExists(state.vaultPath)) {
            std::wstring candidate = state.vaultPath + L".bak";
            if (!MoveFileExW(state.vaultPath.c_str(), candidate.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                return err("reset_failed", "Could not back up existing safe file.");
            }
            backupPath = candidate;
        }
        lockState(state);
        if (noPass) {
            state.unlocked = true;
            state.lastActivity = GetTickCount64();
            if (!saveState(state)) {
                lockState(state);
                return err("write_failed", "Could not create safe file.");
            }
        }
        return std::string("{\"ok\":true,\"unlocked\":") + (state.unlocked ? "true" : "false") +
               ",\"exists\":" + (fileExists(state.vaultPath) ? "true" : "false") +
               ",\"passwordless\":" + (noPass ? "true" : "false") +
               ",\"count\":0,\"backup\":" + jsonEscapeW(backupPath) +
               ",\"path\":" + jsonEscapeW(state.vaultPath) + "}";
    }

    if (op == "lock") {
        lockState(state);
        return std::string("{\"ok\":true,\"unlocked\":false,\"exists\":") +
               (fileExists(state.vaultPath) ? "true" : "false") + ",\"path\":" + jsonEscapeW(state.vaultPath) + "}";
    }

    if (op == "generate") {
        int len = (int)std::clamp<long long>(req.getInt("length", 20), 8, 64);
        bool symbols = req.getBool("symbols", true);
        std::wstring pwd = safe::generate(len, symbols);
        std::string res = std::string("{\"ok\":true,\"password\":") + jsonEscapeW(pwd) + "}";
        safe::wipe(pwd);
        return res;
    }

    if (op == "unlock") {
        std::wstring pw = req.getW("password");
        if (pw.empty()) return err("empty_password", "Master password is required.");
        if (!fileExists(state.vaultPath)) {
            safe::wipe(pw);
            return err("missing", "Safe file does not exist yet.");
        }
        std::string file = readAllBytes(state.vaultPath);
        std::string plain;
        safe::Open status = safe::decrypt(file, pw, plain);
        if (status == safe::Open::Wrong) {
            safe::wipe(pw);
            return err("wrong_password", "Wrong master password.");
        }
        if (status == safe::Open::Damaged) {
            safe::wipe(pw);
            return err("damaged", "Safe file is damaged or belongs to another Windows user.");
        }
        lockState(state);
        state.master = std::move(pw);
        state.records = safe::parse(plain);
        safe::wipe(plain);
        state.unlocked = true;
        state.lastActivity = GetTickCount64();
        return std::string("{\"ok\":true,\"unlocked\":true,\"exists\":true,\"count\":") +
               std::to_string(state.records.size()) + ",\"path\":" + jsonEscapeW(state.vaultPath) + "}";
    }

    if (op == "create") {
        std::wstring pw = req.getW("password");
        if (pw.size() < 8) {
            safe::wipe(pw);
            return err("short_password", "Master password must be at least 8 characters.");
        }
        if (fileExists(state.vaultPath)) {
            safe::wipe(pw);
            return err("exists", "Safe file already exists.");
        }
        lockState(state);
        state.master = std::move(pw);
        state.records.clear();
        state.unlocked = true;
        state.lastActivity = GetTickCount64();
        if (!saveState(state)) {
            lockState(state);
            return err("write_failed", "Could not create safe file.");
        }
        return std::string("{\"ok\":true,\"unlocked\":true,\"exists\":true,\"count\":0,\"path\":") +
               jsonEscapeW(state.vaultPath) + "}";
    }

    tryAutoOpenPasswordless(state);
    if (!state.unlocked) return err("locked", "Safe is locked.");
    state.lastActivity = GetTickCount64();

    if (op == "list") {
        std::wstring q = safe::lower(req.getW("query"));
        std::wstring domain = safe::hostOf(req.getW("domain"));
        struct Item {
            size_t idx;
            bool siteMatch;
            bool exactDup;
        };
        std::vector<Item> items;
        for (size_t i = 0; i < state.records.size(); ++i) {
            const auto& r = state.records[i];
            std::wstring host = safe::hostOf(r.url);
            bool siteMatch = !domain.empty() && domainMatches(domain, host);
            if (!q.empty()) {
                bool hit = safe::lower(r.title).find(q) != std::wstring::npos ||
                           safe::lower(r.user).find(q) != std::wstring::npos ||
                           safe::lower(r.url).find(q) != std::wstring::npos;
                if (!hit) continue;
            }
            items.push_back({i, siteMatch, false});
        }
        std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) {
            if (a.siteMatch != b.siteMatch) return a.siteMatch > b.siteMatch;
            return safe::lower(state.records[a.idx].title) < safe::lower(state.records[b.idx].title);
        });
        int dupCount = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                if (!items[j].exactDup && isExactDupRecord(state.records[items[i].idx], state.records[items[j].idx])) {
                    items[i].exactDup = true;
                    ++dupCount;
                    break;
                }
            }
        }
        std::string out = "{\"ok\":true,\"unlocked\":true,\"dupCount\":" + std::to_string(dupCount) +
                          ",\"path\":" + jsonEscapeW(state.vaultPath) + ",\"entries\":[";
        for (size_t k = 0; k < items.size(); ++k) {
            const auto& r = state.records[items[k].idx];
            if (k) out += ',';
            out += "{\"id\":" + std::to_string(r.id) +
                   ",\"title\":" + jsonEscapeW(r.title) +
                   ",\"user\":" + jsonEscapeW(r.user) +
                   ",\"url\":" + jsonEscapeW(r.url) +
                   ",\"host\":" + jsonEscapeW(safe::hostOf(r.url)) +
                   ",\"note\":" + jsonEscapeW(r.note) +
                   ",\"hasPassword\":" + (r.password.empty() ? "false" : "true") +
                   ",\"siteMatch\":" + (items[k].siteMatch ? "true" : "false") +
                   ",\"exactDup\":" + (items[k].exactDup ? "true" : "false") + "}";
        }
        out += "]}";
        return out;
    }

    if (op == "dedupe") {
        std::vector<safe::Record> kept;
        int removed = 0;
        // Iterate newest-first so most recently updated metadata survives cleanly.
        std::vector<size_t> order(state.records.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return state.records[a].time > state.records[b].time;
        });
        for (size_t idx : order) {
            auto& r = state.records[idx];
            bool dup = false;
            for (auto& k : kept) {
                if (isExactDupRecord(k, r)) {
                    if (k.title.empty() && !r.title.empty()) k.title = r.title;
                    if (k.note.empty() && !r.note.empty()) k.note = r.note;
                    dup = true;
                    break;
                }
            }
            if (dup) {
                safe::wipe(r.password);
                safe::wipe(r.user);
                safe::wipe(r.note);
                ++removed;
            } else {
                kept.push_back(std::move(r));
            }
        }
        std::stable_sort(kept.begin(), kept.end(), [](const safe::Record& a, const safe::Record& b) {
            return a.id < b.id;
        });
        state.records = std::move(kept);
        if (removed > 0 && !saveState(state)) return err("write_failed", "Could not save safe file.");
        return "{\"ok\":true,\"removed\":" + std::to_string(removed) +
               ",\"remaining\":" + std::to_string(state.records.size()) + "}";
    }

    if (op == "importCsv") {
        std::wstring csvText = req.getW("csv");
        auto imported = safe::importCsv(csvText);
        safe::wipe(csvText);
        if (!imported.known) return err("bad_csv", "CSV file has no password column.");
        int added = 0;
        int dupSkipped = 0;
        ULONGLONG now = fileTimeNow();
        for (auto& inc : imported.records) {
            bool dup = std::any_of(state.records.begin(), state.records.end(), [&](const safe::Record& e) {
                return isExactDupRecord(e, inc);
            });
            if (dup) {
                safe::wipe(inc.password);
                safe::wipe(inc.user);
                safe::wipe(inc.note);
                ++dupSkipped;
                continue;
            }
            inc.id = safe::nextId(state.records);
            inc.time = now;
            state.records.push_back(std::move(inc));
            ++added;
        }
        if (added > 0 && !saveState(state)) return err("write_failed", "Could not save safe file.");
        return "{\"ok\":true,\"added\":" + std::to_string(added) +
               ",\"skipped\":" + std::to_string(imported.skipped) +
               ",\"duplicates\":" + std::to_string(dupSkipped) +
               ",\"total\":" + std::to_string(state.records.size()) + "}";
    }

    if (op == "get") {
        unsigned long long id = (unsigned long long)req.getInt("id", 0);
        for (const auto& r : state.records) {
            if (r.id == id) {
                return "{\"ok\":true,\"entry\":{\"id\":" + std::to_string(r.id) +
                       ",\"title\":" + jsonEscapeW(r.title) +
                       ",\"user\":" + jsonEscapeW(r.user) +
                       ",\"password\":" + jsonEscapeW(r.password) +
                       ",\"url\":" + jsonEscapeW(r.url) +
                       ",\"note\":" + jsonEscapeW(r.note) + "}}";
            }
        }
        return err("not_found", "Entry not found.");
    }

    if (op == "save") {
        unsigned long long id = (unsigned long long)req.getInt("id", 0);
        std::wstring title = req.getW("title");
        std::wstring user = req.getW("user");
        std::wstring password = req.getW("password");
        std::wstring url = req.getW("url");
        std::wstring note = req.getW("note");
        if (title.empty()) title = safe::hostOf(url);
        if (title.empty()) title = user;
        if (title.empty() && password.empty()) {
            safe::wipe(password);
            return err("invalid_entry", "Title or password is required.");
        }
        bool updated = false;
        if (id) {
            for (auto& r : state.records) {
                if (r.id == id) {
                    r.title = title;
                    r.user = user;
                    if (!password.empty()) {
                        safe::wipe(r.password);
                        r.password = password;
                    }
                    r.url = url;
                    r.note = note;
                    r.time = fileTimeNow();
                    updated = true;
                    break;
                }
            }
        }
        if (!updated) {
            safe::Record r;
            r.id = safe::nextId(state.records);
            r.time = fileTimeNow();
            r.title = title;
            r.user = user;
            r.password = password;
            r.url = url;
            r.note = note;
            id = r.id;
            state.records.push_back(std::move(r));
        }
        safe::wipe(password);
        if (!saveState(state)) return err("write_failed", "Could not save safe file.");
        return "{\"ok\":true,\"id\":" + std::to_string(id) + "}";
    }

    if (op == "remove") {
        unsigned long long id = (unsigned long long)req.getInt("id", 0);
        size_t before = state.records.size();
        for (auto it = state.records.begin(); it != state.records.end();) {
            if (it->id == id) {
                safe::wipe(it->password);
                safe::wipe(it->user);
                safe::wipe(it->note);
                it = state.records.erase(it);
            } else {
                ++it;
            }
        }
        if (state.records.size() == before) return err("not_found", "Entry not found.");
        if (!saveState(state)) return err("write_failed", "Could not save safe file.");
        return "{\"ok\":true}";
    }

    return err("unknown_op", "Unknown command.");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::wstring cliSafe;
    for (int i = 1; i + 1 < argc; ++i) {
        if (!wcscmp(argv[i], L"--safe")) cliSafe = argv[++i];
    }

    State state;
    state.vaultPath = resolveSafePath(cliSafe);

    std::string raw;
    while (readMessage(raw)) {
        Request req;
        std::string reply;
        if (!parseFlatJsonObject(raw, req)) {
            safe::wipe(raw);
            reply = "{\"ok\":false,\"error\":\"bad_json\",\"message\":\"Malformed JSON request.\"}";
        } else {
            // Wipe incoming plaintext JSON request buffer once parsed and handled.
            reply = handleCommand(state, req, cliSafe);
            for (auto& kv : req.strings) safe::wipe(kv.second);
            safe::wipe(raw);
        }
        if (!writeMessage(reply)) {
            safe::wipe(reply);
            break;
        }
        safe::wipe(reply);
    }

    lockState(state);
    return 0;
}
