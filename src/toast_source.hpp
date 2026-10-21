#pragma once
// Windows toasts, read where Windows keeps them. Every toast an application shows is a row of the notification platform's
// database (%LOCALAPPDATA%\Microsoft\Windows\Notifications\wpndatabase.db, SQLite through the system's winsqlite3.dll,
// opened read-only); the same toast can be taken back from Windows with UserNotificationListener.RemoveNotification (the
// banner disappears with it). The WinRT interfaces are declared by hand like in radios.hpp (IIDs and vtable slots were read from
// the running system with IInspectable::GetIids). Use from one worker thread that called RoInitialize.
#include "radios.hpp"
#include <shlobj.h>
namespace toastsrc {
struct Item {
    long long order = 0;
    unsigned id = 0;            // the id the listener knows the notification by
    unsigned long long arrival = 0;
    std::wstring aumid;         // application user model id of the sender
    std::string payload;        // the toast XML, UTF-8
};
class Source {
    struct Sqlite {
        HMODULE dll = nullptr;
        int(__cdecl* open)(const char*, void**, int, const char*) = nullptr;
        int(__cdecl* close)(void*) = nullptr;
        int(__cdecl* prepare)(void*, const char*, int, void**, const char**) = nullptr;
        int(__cdecl* step)(void*) = nullptr;
        int(__cdecl* reset)(void*) = nullptr;
        int(__cdecl* finalize)(void*) = nullptr;
        int(__cdecl* bindInt64)(void*, int, long long) = nullptr;
        long long(__cdecl* columnInt64)(void*, int) = nullptr;
        const unsigned char*(__cdecl* columnText)(void*, int) = nullptr;
        const void*(__cdecl* columnBlob)(void*, int) = nullptr;
        int(__cdecl* columnBytes)(void*, int) = nullptr;
        int(__cdecl* busyTimeout)(void*, int) = nullptr;
    } sql;
    void* db = nullptr;
    void* query = nullptr;
    void* listener = nullptr; // IUserNotificationListener
    long long cursor = 0;
    static std::string utf8(const std::wstring& s) {
        int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
        std::string out((size_t)std::max(n, 0), '\0');
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
        return out;
    }
    bool loadSqlite() {
        sql.dll = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!sql.dll) return false;
        auto get = [&](auto& slot, const char* name) { slot = (std::remove_reference_t<decltype(slot)>)GetProcAddress(sql.dll, name); return slot != nullptr; };
        return get(sql.open, "sqlite3_open_v2") && get(sql.close, "sqlite3_close") && get(sql.prepare, "sqlite3_prepare_v2") && get(sql.step, "sqlite3_step") &&
               get(sql.reset, "sqlite3_reset") && get(sql.finalize, "sqlite3_finalize") && get(sql.bindInt64, "sqlite3_bind_int64") &&
               get(sql.columnInt64, "sqlite3_column_int64") && get(sql.columnText, "sqlite3_column_text") && get(sql.columnBlob, "sqlite3_column_blob") &&
               get(sql.columnBytes, "sqlite3_column_bytes") && get(sql.busyTimeout, "sqlite3_busy_timeout");
    }
    bool openListener() {
        auto& cb = radios::combase();
        if (!cb.ok()) return false;
        static const GUID inspectable = {0xAF86E2E0, 0xB12D, 0x4C6A, {0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90}};
        static const GUID statics = {0xFF6123CF, 0x4386, 0x4AA3, {0xB7, 0x3D, 0xB8, 0x04, 0xE5, 0xB6, 0x3B, 0x23}};
        static const GUID iidListener = {0x62553E41, 0x8A06, 0x4CEF, {0x82, 0x15, 0x60, 0x33, 0xA5, 0xBE, 0x4B, 0x03}};
        static const wchar_t name[] = L"Windows.UI.Notifications.Management.UserNotificationListener";
        radios::HSTR cls = nullptr;
        if (FAILED(cb.create(name, (UINT32)wcslen(name), &cls))) return false;
        void* factory = nullptr;
        HRESULT hr = cb.factory(cls, inspectable, &factory);
        cb.destroy(cls);
        if (FAILED(hr) || !factory) return false;
        void* s = nullptr;
        bool ok = false;
        if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))radios::slot(factory, 0))(factory, statics, &s)) && s) {
            void* current = nullptr; // IUserNotificationListenerStatics: 6 get_Current
            if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))radios::slot(s, 6))(s, &current)) && current) {
                ok = SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))radios::slot(current, 0))(current, iidListener, &listener)) && listener;
                radios::release(current);
            }
            radios::release(s);
        }
        radios::release(factory);
        if (!ok) return false;
        // IUserNotificationListener: 6 RequestAccessAsync, 7 GetAccessStatus (0 unspecified, 1 allowed, 2 denied)
        int status = 0;
        if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, int*))radios::slot(listener, 7))(listener, &status))) return false;
        if (status != 1) {
            void* op = nullptr;
            if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, void**))radios::slot(listener, 6))(listener, &op)) && op) {
                void* ignored = nullptr;
                radios::await(op, &ignored, 6000);
                radios::release(op);
            }
            ((HRESULT(STDMETHODCALLTYPE*)(void*, int*))radios::slot(listener, 7))(listener, &status);
        }
        return status == 1;
    }
    long long maxOrder() {
        void* st = nullptr;
        long long value = 0;
        if (sql.prepare(db, "SELECT COALESCE(MAX(\"Order\"), 0) FROM Notification", -1, &st, nullptr) == 0 && st) {
            if (sql.step(st) == 100) value = sql.columnInt64(st, 0);
            sql.finalize(st);
        }
        return value;
    }
public:
    ~Source() { close(); }
    // False when the platform database or the listener is not there (older Windows, access denied): the caller then leaves
    // Windows to show its own banners.
    bool open() {
        close();
        wchar_t base[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return false;
        auto path = utf8(std::wstring(base) + L"\\Microsoft\\Windows\\Notifications\\wpndatabase.db");
        if (!loadSqlite()) return false;
        if (sql.open(path.c_str(), &db, 1 /* SQLITE_OPEN_READONLY */, nullptr) != 0) {
            close();
            return false;
        }
        sql.busyTimeout(db, 100);
        if (sql.prepare(db,
                        "SELECT n.\"Order\", n.Id, n.ArrivalTime, h.PrimaryId, n.Payload FROM Notification n JOIN NotificationHandler h ON h.RecordId = n.HandlerId "
                        "WHERE n.\"Order\" > ?1 AND n.Type = 'toast' ORDER BY n.\"Order\"",
                        -1, &query, nullptr) != 0) {
            close();
            return false;
        }
        cursor = maxOrder(); // only what arrives from now on
        if (!openListener()) {
            close();
            return false;
        }
        return true;
    }
    void close() {
        if (query) sql.finalize(query);
        query = nullptr;
        if (db) sql.close(db);
        db = nullptr;
        radios::release(listener);
        listener = nullptr;
        if (sql.dll) FreeLibrary(sql.dll);
        sql = Sqlite{};
    }
    bool isOpen() const { return db && listener; }
    // Toasts that arrived since the last call.
    std::vector<Item> poll() {
        std::vector<Item> out;
        if (!query) return out;
        long long latest = maxOrder();
        if (latest < cursor) cursor = latest; // the database was rebuilt
        if (latest == cursor) return out;
        sql.reset(query);
        sql.bindInt64(query, 1, cursor);
        while (sql.step(query) == 100) {
            Item item;
            item.order = sql.columnInt64(query, 0);
            item.id = (unsigned)sql.columnInt64(query, 1);
            item.arrival = (unsigned long long)sql.columnInt64(query, 2);
            if (auto text = sql.columnText(query, 3)) {
                int n = MultiByteToWideChar(CP_UTF8, 0, (const char*)text, -1, nullptr, 0);
                if (n > 1) {
                    item.aumid.resize((size_t)n - 1);
                    MultiByteToWideChar(CP_UTF8, 0, (const char*)text, -1, item.aumid.data(), n);
                }
            }
            if (auto blob = sql.columnBlob(query, 4)) item.payload.assign((const char*)blob, (size_t)std::max(0, sql.columnBytes(query, 4)));
            cursor = std::max(cursor, item.order);
            out.push_back(std::move(item));
        }
        sql.reset(query);
        cursor = std::max(cursor, latest);
        return out;
    }
    // IUserNotificationListener: 10 GetNotificationsAsync, 11 GetNotification, 12 ClearNotifications, 13 RemoveNotification(uint)
    bool remove(unsigned id) {
        if (!listener) return false;
        return SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32))radios::slot(listener, 13))(listener, id));
    }
};
} // namespace toastsrc
