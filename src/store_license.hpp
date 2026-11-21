#pragma once
// The licence and trial system for NotNow Shell.
// Proprietary commercial build: supports a local offline 3-day trial encrypted via Windows DPAPI.
// After the 3-day trial expires, NotNow shows the trial-ended window with Telegram purchase info.
// In the full version (-DNOTNOW_FULL_VERSION), the trial check is disabled and the app runs without limits.
// NOTNOW_FAKE_LICENSE=expired|trial:<days>|full allows simulating license states for tests.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <cwchar>
#include <string>
#include <vector>
#include <cstdint>
#include "store_package.hpp"

namespace license {
inline const wchar_t* StoreFamily = L"NotNow.NotNowShell_n8qzvpev0sh7j";
inline const wchar_t* StoreId = L"9NJM75WF4LQM";
inline const wchar_t* StorePage = L"https://t.me/notnowshell";
inline const wchar_t* Prop = L"NotNow.Licence"; // on NotNow.Controller: encode(Info), read by the About page
inline const wchar_t* FakeVariable = L"NOTNOW_FAKE_LICENSE";
constexpr int QuitCode = 17; // exit code of `NotNowOnboarding.exe --trial-ended` when the user chose Exit; anything else = go on
enum class State { Unknown, Full, Trial, Expired };
enum class Action { Nothing, TrialLine, Ended };
struct Info {
    State state = State::Unknown;
    int days = 0;      // whole days left of the trial (at least 1 while it runs)
    std::wstring note; // why the licence is unknown, for the log
};

inline Action decide(const Info& info) {
    switch (info.state) {
        case State::Trial: return Action::TrialLine;
        case State::Expired: return Action::Ended;
        default: return Action::Nothing; // a full licence, or unknown: fail open
    }
}

constexpr long long Day = 864000000000LL; // 100 ns ticks
constexpr int DefaultTrialDays = 3;

inline std::wstring buyUrl(const std::wstring& configPath = L"") {
    if (!configPath.empty()) {
        wchar_t buf[1024]{};
        GetPrivateProfileStringW(L"general", L"buyUrl", L"", buf, 1024, configPath.c_str());
        if (buf[0]) return buf;
    }
    return L"https://t.me/notnowshell";
}

// StoreAppLicense -> Info (kept for unit test compatibility)
inline Info fromStore(bool active, bool trial, bool hasSku, long long remaining, long long expiration, long long now) {
    Info info;
    if (active && !trial) info.state = State::Full;
    else if (active) {
        info.state = State::Trial;
        long long left = remaining > 0 ? remaining : expiration > now ? expiration - now : 0;
        info.days = (int)((left + Day - 1) / Day);
        if (info.days < 1) info.days = 1;
    } else if (hasSku) info.state = State::Expired;
    else info.note = L"inactive licence without a SKU";
    return info;
}

inline int rank(const Info& info) {
    return info.state == State::Expired ? 3 : info.state == State::Trial ? 2 : info.state == State::Full ? 1 : 0;
}

// The real licence and the test fake: the stricter one (fewer trial days among two trials).
inline Info stricter(const Info& real, const Info& fake) {
    if (rank(fake) > rank(real)) return fake;
    if (rank(fake) == rank(real) && fake.state == State::Trial && fake.days < real.days) return fake;
    return real;
}

inline bool parseFake(const std::wstring& text, Info& out) {
    out = Info{};
    if (text == L"expired") out.state = State::Expired;
    else if (text == L"full") out.state = State::Full;
    else if (text.rfind(L"trial:", 0) == 0) {
        int days = _wtoi(text.c_str() + 6);
        if (days < 1) return false;
        out.state = State::Trial;
        out.days = days;
    } else return false;
    return true;
}

inline bool fake(Info& out) {
    wchar_t text[32]{};
    DWORD got = GetEnvironmentVariableW(FakeVariable, text, 32);
    return got && got < 32 && parseFake(text, out);
}

// Encoded for a window property (0 = nothing known): 1 full, 2 expired, 0x100 + days a running trial.
inline LONG_PTR encode(const Info& info) {
    if (info.state == State::Full) return 1;
    if (info.state == State::Expired) return 2;
    if (info.state == State::Trial) return 0x100 + (info.days > 0xFFFF ? 0xFFFF : info.days);
    return 0;
}

inline Info decode(LONG_PTR value) {
    Info info;
    if (value == 1) info.state = State::Full;
    else if (value == 2) info.state = State::Expired;
    else if (value >= 0x101) {
        info.state = State::Trial;
        info.days = (int)(value - 0x100);
    }
    return info;
}

inline std::wstring familyName() {
    if (!storepkg::packaged()) return L"";
    using Fn = LONG(WINAPI*)(UINT32*, PWSTR);
    auto fn = (Fn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFamilyName");
    wchar_t family[256]{};
    UINT32 length = 256;
    return fn && fn(&length, family) == ERROR_SUCCESS ? family : L"";
}

inline bool storeIdentity() { return familyName() == StoreFamily; }

inline bool isFull() {
#ifdef NOTNOW_FULL_VERSION
    return true;
#else
    return false;
#endif
}

inline bool wanted() {
    Info ignored;
    if (fake(ignored)) return true;
    if (isFull()) return false;
    return true;
}

// Local offline trial storage protected with DPAPI
#pragma pack(push, 1)
struct LocalTrialRecord {
    uint32_t magic;         // 0x544E4E54 'NNTR'
    uint32_t version;       // 1
    uint64_t firstRunTime;  // FILETIME ticks
    uint64_t lastSeenTime;  // FILETIME ticks
    uint64_t checksum;      // firstRunTime ^ lastSeenTime ^ 0xA55A3C4D5E6F1029ULL
};
#pragma pack(pop)

inline std::wstring localTrialPath() {
    wchar_t localAppData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData))) {
        std::wstring dir = std::wstring(localAppData) + L"\\NotNow";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\trial.dat";
    }
    return L"";
}

inline bool saveTrialRecord(const LocalTrialRecord& rec) {
    DATA_BLOB inBlob{(DWORD)sizeof(rec), (BYTE*)&rec};
    BYTE entropyBytes[] = "NotNow.Shell.License.v1";
    DATA_BLOB entropy{(DWORD)(sizeof(entropyBytes) - 1), entropyBytes};

    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"NotNowTrial", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }

    std::wstring path = localTrialPath();
    if (!path.empty()) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, outBlob.pbData, outBlob.cbData, &written, nullptr);
            CloseHandle(file);
        }
    }

    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\NotNow", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, L"TrialData", 0, REG_BINARY, outBlob.pbData, outBlob.cbData);
        RegCloseKey(key);
    }

    LocalFree(outBlob.pbData);
    return true;
}

inline bool loadTrialRecord(LocalTrialRecord& outRec) {
    std::vector<BYTE> encrypted;

    std::wstring path = localTrialPath();
    if (!path.empty()) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD size = GetFileSize(file, nullptr);
            if (size > 0 && size < 4096) {
                encrypted.resize(size);
                DWORD read = 0;
                if (!ReadFile(file, encrypted.data(), size, &read, nullptr) || read != size) {
                    encrypted.clear();
                }
            }
            CloseHandle(file);
        }
    }

    if (encrypted.empty()) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\NotNow", 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
            DWORD type = 0, size = 0;
            if (RegQueryValueExW(key, L"TrialData", nullptr, &type, nullptr, &size) == ERROR_SUCCESS && type == REG_BINARY && size > 0 && size < 4096) {
                encrypted.resize(size);
                if (RegQueryValueExW(key, L"TrialData", nullptr, &type, encrypted.data(), &size) != ERROR_SUCCESS) {
                    encrypted.clear();
                }
            }
            RegCloseKey(key);
        }
    }

    if (encrypted.empty()) return false;

    DATA_BLOB inBlob{(DWORD)encrypted.size(), encrypted.data()};
    BYTE entropyBytes[] = "NotNow.Shell.License.v1";
    DATA_BLOB entropy{(DWORD)(sizeof(entropyBytes) - 1), entropyBytes};

    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }

    if (outBlob.cbData != sizeof(LocalTrialRecord)) {
        LocalFree(outBlob.pbData);
        return false;
    }

    LocalTrialRecord rec{};
    memcpy(&rec, outBlob.pbData, sizeof(rec));
    LocalFree(outBlob.pbData);

    if (rec.magic != 0x544E4E54 || rec.version != 1) return false;
    if (rec.checksum != (rec.firstRunTime ^ rec.lastSeenTime ^ 0xA55A3C4D5E6F1029ULL)) return false;

    outRec = rec;
    return true;
}

inline Info evaluateLocalTrial(int trialDays = DefaultTrialDays) {
    Info info;
    FILETIME ftNow{};
    GetSystemTimeAsFileTime(&ftNow);
    uint64_t now = (((uint64_t)ftNow.dwHighDateTime) << 32) | ftNow.dwLowDateTime;

    LocalTrialRecord rec{};
    if (!loadTrialRecord(rec)) {
        rec.magic = 0x544E4E54;
        rec.version = 1;
        rec.firstRunTime = now;
        rec.lastSeenTime = now;
        rec.checksum = rec.firstRunTime ^ rec.lastSeenTime ^ 0xA55A3C4D5E6F1029ULL;
        saveTrialRecord(rec);

        info.state = State::Trial;
        info.days = trialDays;
        info.note = L"first run, trial started";
        return info;
    }

    if (now + 3600ULL * 10000000ULL < rec.lastSeenTime) {
        now = rec.lastSeenTime;
    }
    if (now > rec.lastSeenTime) {
        rec.lastSeenTime = now;
        rec.checksum = rec.firstRunTime ^ rec.lastSeenTime ^ 0xA55A3C4D5E6F1029ULL;
        saveTrialRecord(rec);
    }

    uint64_t elapsed = (rec.lastSeenTime > rec.firstRunTime) ? (rec.lastSeenTime - rec.firstRunTime) : 0;
    uint64_t totalTrialTicks = (uint64_t)trialDays * Day;

    if (elapsed >= totalTrialTicks) {
        info.state = State::Expired;
        info.days = 0;
        info.note = L"trial expired";
    } else {
        info.state = State::Trial;
        uint64_t left = totalTrialTicks - elapsed;
        int days = (int)((left + Day - 1) / Day);
        if (days < 1) days = 1;
        info.days = days;
        info.note = L"trial active";
    }
    return info;
}

// The source of the licence for the trial-ended flow (tests pass a fake).
struct Provider {
    virtual ~Provider() = default;
    virtual Info read() = 0;
    virtual int purchase() = 0; // -1 opens external purchase page
    virtual void openPage() = 0; // opens the purchase link (e.g. Telegram)
};

enum class Next { Resume, Quit };

// The "Your free trial has ended" card: `ask` shows it and returns true for Buy.
template <class Ask> Next trialEnded(Provider& provider, Ask&& ask) {
    for (int round = 0;; ++round) {
        if (round > 0 && decide(provider.read()) != Action::Ended) return Next::Resume;
        if (!ask()) return Next::Quit;
        int status = provider.purchase();
        if (status == 0 || status == 1) return Next::Resume;
        if (status < 0) provider.openPage();
    }
}

inline Info query(HWND window = nullptr, DWORD timeoutMs = 30000, bool pump = false) {
    (void)window; (void)timeoutMs; (void)pump;
    if (isFull()) {
        Info info;
        info.state = State::Full;
        return info;
    }
    return evaluateLocalTrial(DefaultTrialDays);
}

inline int purchase(HWND window, std::wstring& note) {
    (void)window;
    note = L"redirect to telegram purchase";
    return -1;
}

inline const wchar_t* name(State state) {
    return state == State::Full ? L"full" : state == State::Trial ? L"trial" : state == State::Expired ? L"expired" : L"unknown";
}
} // namespace license
