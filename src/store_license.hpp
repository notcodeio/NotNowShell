#pragma once
// The licence of the Microsoft Store copy (paid, with a 7-day free trial: docs/DECISIONS.md, 14.11.2026).
// Only the copy with the Store identity asks (package family NotNow.NotNowShell_n8qzvpev0sh7j); the dev-identity package,
// the setup installer and build/ runs never do. Windows itself keeps an expired trial from starting ("If the trial expires
// before the user launches the app, your app won't launch", learn.microsoft.com/windows/uwp/monetize/implement-a-trial-version-of-your-app);
// this check covers a trial that ends while the shell runs (it runs for days) and anything Windows lets through.
// Every error, no Store, no network or an unknown licence = run normally (fail open), one line in <ini>.log.
// Windows.Services.Store is declared by hand like radios.hpp (no SDK projection; clang ignores __declspec(uuid)).
// NOTNOW_FAKE_LICENSE=expired|trial:<days>|full pretends a licence for tests and screenshots. It can only make things look
// stricter than the real licence (the stricter of the two wins), so it never grants anything.
#include "radios.hpp"
#include "store_package.hpp"
#include <cwchar>
#include <string>
namespace license {
inline const wchar_t* StoreFamily = L"NotNow.NotNowShell_n8qzvpev0sh7j";
inline const wchar_t* StoreId = L"9NJM75WF4LQM";
inline const wchar_t* StorePage = L"ms-windows-store://pdp/?ProductId=9NJM75WF4LQM";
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
// StoreAppLicense -> Info. `remaining` = TrialTimeRemaining, `expiration` and `now` in FILETIME ticks (the DateTime of WinRT).
// An inactive licence without a SKU is no answer of the Store (a sideloaded package, a cache never filled): unknown.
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
// The check runs at all: the Store copy, or a test fake.
inline bool wanted() {
    Info ignored;
    return storeIdentity() || fake(ignored);
}
// The source of the licence for the trial-ended flow (tests pass a fake).
struct Provider {
    virtual ~Provider() = default;
    virtual Info read() = 0;
    virtual int purchase() = 0; // StorePurchaseStatus: 0 Succeeded, 1 AlreadyPurchased, 2 NotPurchased, 3 NetworkError, 4 ServerError; -1 no Store
    virtual void openPage() = 0; // the product page in the Store app
};
enum class Next { Resume, Quit };
// The "Your free trial has ended" card: `ask` shows it and returns true for Buy. Bought (or already owned) = go on. A Store
// that cannot sell from here opens the product page; the card comes back, and a licence bought meanwhile (or unknown) goes on.
template <class Ask> Next trialEnded(Provider& provider, Ask&& ask) {
    for (int round = 0;; ++round) {
        if (round > 0 && decide(provider.read()) != Action::Ended) return Next::Resume;
        if (!ask()) return Next::Quit;
        int status = provider.purchase();
        if (status == 0 || status == 1) return Next::Resume;
        if (status < 0) provider.openPage();
    }
}

// ---- Windows.Services.Store (WinRT ABI by hand) ----
// IStoreContextStatics {9C06EE5F-15C0-4E72-9330-D6191CEBD19C}: 6 GetDefault, 7 GetForUser.
// IStoreContext {AC98B6BE-F4FD-4912-BABD-5035E5E8BCAB}: 11 GetAppLicenseAsync, 21 RequestPurchaseAsync(storeId).
// IStoreAppLicense {F389F9DE-73C0-45CE-9BAB-B2FE3E5EAFD3}: 6 SkuStoreId, 7 IsActive, 8 IsTrial, 9 ExpirationDate, 12 TrialTimeRemaining.
// IStorePurchaseResult {ADD28552-F96A-463D-A7BB-C20B4FCA6952}: 6 Status, 7 ExtendedError.
// IInitializeWithWindow {3E68D4BD-7135-4D10-8018-9FB6D9F33FA1}: 3 Initialize(HWND) (a desktop app names its window).
// IAsyncOperation<T> is awaited here, not with radios::await: the purchase can take minutes and its owner window must keep
// answering messages (`pump`), and the licence may need more than 4 s on a slow network.
inline bool awaitOperation(void* operation, void** result, DWORD timeoutMs, bool pump, std::wstring& note) {
    using radios::slot, radios::release;
    if (!operation) return false;
    static const GUID iidAsyncInfo = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    void* info = nullptr;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(operation, 0))(operation, iidAsyncInfo, &info)) || !info) {
        note = L"no IAsyncInfo";
        return false;
    }
    int status = 0;
    ULONGLONG started = GetTickCount64();
    while (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, int*))slot(info, 7))(info, &status)) && status == 0 &&
           GetTickCount64() - started < timeoutMs) {
        if (!pump) {
            Sleep(20);
            continue;
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    if (status != 1) {
        HRESULT code = 0; // IAsyncInfo: 8 get_ErrorCode
        if (status == 3) ((HRESULT(STDMETHODCALLTYPE*)(void*, HRESULT*))slot(info, 8))(info, &code);
        wchar_t text[64];
        swprintf(text, 64, status == 0 ? L"timed out" : L"async status %d, 0x%08lX", status, (unsigned long)code);
        note = text;
    }
    release(info);
    if (status != 1) return false;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(operation, 8))(operation, result)) || !*result) {
        note = L"GetResults failed";
        return false;
    }
    return true;
}
// StoreContext.GetDefault(), tied to `window`. Null with `note` set when WinRT refuses. The caller called RoInitialize.
inline void* storeContext(HWND window, std::wstring& note) {
    using radios::slot, radios::release;
    auto& c = radios::combase();
    if (!c.ok()) {
        note = L"combase.dll unavailable";
        return nullptr;
    }
    static const GUID iidStatics = {0x9C06EE5F, 0x15C0, 0x4E72, {0x93, 0x30, 0xD6, 0x19, 0x1C, 0xEB, 0xD1, 0x9C}};
    static const GUID iidInitialize = {0x3E68D4BD, 0x7135, 0x4D10, {0x80, 0x18, 0x9F, 0xB6, 0xD9, 0xF3, 0x3F, 0xA1}};
    const wchar_t* classText = L"Windows.Services.Store.StoreContext";
    radios::HSTR className = nullptr;
    if (FAILED(c.create(classText, (UINT32)wcslen(classText), &className))) {
        note = L"WindowsCreateString failed";
        return nullptr;
    }
    void* statics = nullptr;
    HRESULT hr = c.factory(className, iidStatics, &statics);
    c.destroy(className);
    if (FAILED(hr) || !statics) {
        wchar_t text[64];
        swprintf(text, 64, L"no StoreContext factory 0x%08lX", (unsigned long)hr);
        note = text;
        return nullptr;
    }
    void* context = nullptr;
    hr = ((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(statics, 6))(statics, &context);
    release(statics);
    if (FAILED(hr) || !context) {
        note = L"GetDefault failed";
        return nullptr;
    }
    void* initialize = nullptr;
    if (window && SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(context, 0))(context, iidInitialize, &initialize)) && initialize) {
        ((HRESULT(STDMETHODCALLTYPE*)(void*, HWND))slot(initialize, 3))(initialize, window);
        release(initialize);
    }
    return context;
}
// The licence from the Store (cached offline by Windows). Unknown with a note on any failure. `pump`: called on a UI
// (single-threaded apartment) thread, which keeps answering its messages meanwhile.
inline Info query(HWND window, DWORD timeoutMs = 30000, bool pump = false) {
    using radios::slot, radios::release;
    Info info;
    auto& c = radios::combase();
    if (c.ok()) c.initialize(1); // multithreaded; an apartment set up before stays as it is
    void* context = storeContext(window, info.note);
    if (!context) return info;
    void* operation = nullptr;
    void* licence = nullptr;
    if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(context, 11))(context, &operation)) || !operation) info.note = L"GetAppLicenseAsync failed";
    else if (awaitOperation(operation, &licence, timeoutMs, pump, info.note)) {
        unsigned char active = 0, trial = 0;
        long long expiration = 0, remaining = 0;
        radios::HSTR sku = nullptr;
        bool ok = SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, unsigned char*))slot(licence, 7))(licence, &active)) &&
                  SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, unsigned char*))slot(licence, 8))(licence, &trial));
        ((HRESULT(STDMETHODCALLTYPE*)(void*, radios::HSTR*))slot(licence, 6))(licence, &sku);
        ((HRESULT(STDMETHODCALLTYPE*)(void*, long long*))slot(licence, 9))(licence, &expiration);
        ((HRESULT(STDMETHODCALLTYPE*)(void*, long long*))slot(licence, 12))(licence, &remaining);
        UINT32 skuLength = 0;
        if (sku) c.buffer(sku, &skuLength);
        if (sku) c.destroy(sku);
        if (ok) {
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            info = fromStore(active != 0, trial != 0, skuLength > 0, remaining, expiration,
                             (long long)(((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime));
        } else info.note = L"licence properties unreadable";
    }
    release(licence);
    release(operation);
    release(context);
    return info;
}
// RequestPurchaseAsync for this app, its dialog owned by `window` (pumped while it is open). StorePurchaseStatus, -1 = no Store.
inline int purchase(HWND window, std::wstring& note) {
    using radios::slot, radios::release;
    auto& c = radios::combase();
    if (c.ok()) c.initialize(1);
    void* context = storeContext(window, note);
    if (!context) return -1;
    int result = -1;
    radios::HSTR id = nullptr;
    if (SUCCEEDED(c.create(StoreId, (UINT32)wcslen(StoreId), &id))) {
        void* operation = nullptr;
        void* answer = nullptr;
        if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, radios::HSTR, void**))slot(context, 21))(context, id, &operation)) || !operation) note = L"RequestPurchaseAsync failed";
        else if (awaitOperation(operation, &answer, 30 * 60 * 1000, true, note)) {
            int status = -1;
            if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, int*))slot(answer, 6))(answer, &status))) result = status;
        }
        release(answer);
        release(operation);
        c.destroy(id);
    }
    release(context);
    return result;
}
inline const wchar_t* name(State state) {
    return state == State::Full ? L"full" : state == State::Trial ? L"trial" : state == State::Expired ? L"expired" : L"unknown";
}
} // namespace license
