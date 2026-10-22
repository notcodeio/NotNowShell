#pragma once
// System media sessions (SMTC, Windows.Media.Control) without an SDK projection: the WinRT interfaces are declared by hand
// through vtable slots, as in radios.hpp. Any program that registers with the system media controls (browsers, Spotify, VLC,
// the video apps) shows up here. `Service` polls on its own thread (the calls can wait on a slow player) and keeps the last
// Snapshot; callers read it from the UI thread and send commands that the thread carries out.
#include "media_model.hpp"
#include "radios.hpp"
#include <atomic>
#include <mutex>
#include <thread>
#include <wincodec.h>
namespace media {
namespace detail {
using radios::slot;
using radios::release;
using radios::HSTR;
inline std::wstring text(HSTR value) {
    std::wstring out;
    if (!value) return out;
    UINT32 length = 0;
    if (auto characters = radios::combase().buffer(value, &length)) out.assign(characters, length);
    radios::combase().destroy(value);
    return out;
}
inline HRESULT call0(void* object, int index, void** out) { return ((HRESULT(STDMETHODCALLTYPE*)(void*, void**))slot(object, index))(object, out); }
inline std::wstring getString(void* object, int index) {
    HSTR value = nullptr;
    if (!object || FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, HSTR*))slot(object, index))(object, &value))) return L"";
    return text(value);
}
inline bool getBool(void* object, int index) {
    BYTE value = 0;
    if (!object) return false;
    ((HRESULT(STDMETHODCALLTYPE*)(void*, BYTE*))slot(object, index))(object, &value);
    return value != 0;
}
inline long long getTicks(void* object, int index) {
    long long value = 0;
    if (!object) return 0;
    ((HRESULT(STDMETHODCALLTYPE*)(void*, long long*))slot(object, index))(object, &value);
    return value;
}
// The statics of a runtime class: ask for IActivationFactory, then take the one interface it lists (IInspectable::GetIids).
inline void* statics(const wchar_t* className) {
    auto& c = radios::combase();
    if (!c.ok()) return nullptr;
    c.initialize(1);
    HSTR name = nullptr;
    if (FAILED(c.create(className, (UINT32)wcslen(className), &name))) return nullptr;
    static const GUID iidFactory = {0x00000035, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    void* factory = nullptr;
    HRESULT hr = c.factory(name, iidFactory, &factory);
    c.destroy(name);
    if (FAILED(hr) || !factory) return nullptr;
    ULONG count = 0;
    IID* iids = nullptr;
    void* result = nullptr;
    if (SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, ULONG*, IID**))slot(factory, 3))(factory, &count, &iids)) && iids) {
        for (ULONG i = 0; i < count && !result; ++i) {
            if (iids[i].Data1 == 0x00000035) continue; // IActivationFactory itself
            if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, REFIID, void**))slot(factory, 0))(factory, iids[i], &result))) result = nullptr;
        }
        CoTaskMemFree(iids);
    }
    release(factory);
    return result;
}
// Album art: IRandomAccessStreamReference.OpenReadAsync (slot 6) -> a stream, shcore turns it into an IStream, WIC decodes and
// scales it to at most `side` pixels.
inline bool readArt(void* reference, int side, Snapshot& out) {
    if (!reference) return false;
    void* operation = nullptr;
    void* stream = nullptr;
    bool ok = SUCCEEDED(call0(reference, 6, &operation)) && radios::await(operation, &stream, 2500);
    release(operation);
    if (!ok || !stream) return false;
    using CreateStream = HRESULT(WINAPI*)(IUnknown*, REFIID, void**);
    static CreateStream create = [] {
        auto dll = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll ? (CreateStream)GetProcAddress(dll, "CreateStreamOverRandomAccessStream") : nullptr;
    }();
    IStream* bytes = nullptr;
    if (create) create((IUnknown*)stream, IID_IStream, (void**)&bytes);
    release(stream);
    if (!bytes) return false;
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool done = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromStream(bytes, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        if (w && h && w < 16384 && h < 16384) {
            double scale = std::min(1.0, (double)side / std::max(w, h));
            UINT tw = std::max(1u, (UINT)(w * scale)), th = std::max(1u, (UINT)(h * scale));
            if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(frame, tw, th, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ) {
                out.art.assign((size_t)tw * th, 0);
                if (SUCCEEDED(converter->CopyPixels(nullptr, tw * 4, (UINT)(out.art.size() * 4), (BYTE*)out.art.data()))) {
                    out.artWidth = (int)tw;
                    out.artHeight = (int)th;
                    done = true;
                } else
                    out.art.clear();
            }
        }
    }
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    bytes->Release();
    return done;
}
} // namespace detail
// One reading of the system media sessions. Not thread safe: use from the thread that called CoInitializeEx.
// IGlobalSystemMediaTransportControlsSessionManager: 6 GetCurrentSession, 7 GetSessions (IVectorView: 6 GetAt, 7 get_Size).
// IGlobalSystemMediaTransportControlsSession: 6 get_SourceAppUserModelId, 7 TryGetMediaPropertiesAsync, 8 GetTimelineProperties,
// 9 GetPlaybackInfo, 10 TryPlayAsync, 11 TryPauseAsync, 16 TrySkipNextAsync, 17 TrySkipPreviousAsync, 20 TryTogglePlayPauseAsync
// (the events come after the methods; checked live: slot 20 toggles, 16 skips to the next track).
// MediaProperties: 6 Title, 7 Subtitle, 9 Artist, 15 Thumbnail. PlaybackInfo: 6 Controls, 7 PlaybackStatus (4 playing, 5 paused).
// PlaybackControls (bool): 7 IsPlayEnabled, 8 IsPauseEnabled, 13 IsNextEnabled, 14 IsPreviousEnabled.
// TimelineProperties (TimeSpan, 100 ns): 6 StartTime, 7 EndTime, 10 Position, 11 LastUpdatedTime (a FILETIME).
class Reader {
  public:
    ~Reader() { close(); }
    void close() {
        detail::release(manager_);
        detail::release(session_);
        manager_ = session_ = nullptr;
    }
    // Fills `out` from the session worth showing; `out.status` is None when there is none (or WinRT is unavailable).
    bool read(Snapshot& out, int artSide) {
        out = Snapshot{};
        if (!open()) return false;
        void* list = nullptr;
        void* current = nullptr;
        detail::call0(manager_, 6, &current);
        std::wstring currentId = current ? detail::getString(current, 6) : std::wstring();
        std::vector<void*> sessions;
        std::vector<Status> statuses;
        int currentIndex = -1;
        if (SUCCEEDED(detail::call0(manager_, 7, &list)) && list) {
            UINT32 count = 0;
            ((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*))detail::slot(list, 7))(list, &count);
            for (UINT32 i = 0; i < count && i < 16; ++i) {
                void* item = nullptr;
                if (FAILED(((HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, void**))detail::slot(list, 6))(list, i, &item)) || !item) continue;
                sessions.push_back(item);
                statuses.push_back(statusOf(item));
                if (!currentId.empty() && detail::getString(item, 6) == currentId) currentIndex = (int)sessions.size() - 1;
            }
            detail::release(list);
        }
        detail::release(current);
        int chosen = pick(statuses, currentIndex);
        detail::release(session_);
        session_ = nullptr;
        if (chosen >= 0) {
            session_ = sessions[chosen];
            sessions[chosen] = nullptr;
        }
        for (auto s : sessions) detail::release(s);
        if (!session_) return true;
        out.status = statuses[chosen];
        out.app = prettyApp(detail::getString(session_, 6));
        void* operation = nullptr;
        void* properties = nullptr;
        if (SUCCEEDED(detail::call0(session_, 7, &operation)) && radios::await(operation, &properties, 2500) && properties) {
            out.title = detail::getString(properties, 6);
            out.artist = detail::getString(properties, 9);
            if (out.artist.empty()) out.artist = detail::getString(properties, 7);
            if (artSide > 0) {
                void* thumbnail = nullptr;
                if (SUCCEEDED(detail::call0(properties, 15, &thumbnail)) && thumbnail) {
                    detail::readArt(thumbnail, artSide, out);
                    detail::release(thumbnail);
                }
            }
        }
        detail::release(operation);
        detail::release(properties);
        void* info = nullptr;
        if (SUCCEEDED(detail::call0(session_, 9, &info)) && info) {
            void* controls = nullptr;
            if (SUCCEEDED(detail::call0(info, 6, &controls)) && controls) {
                out.canPlayPause = detail::getBool(controls, 7) || detail::getBool(controls, 8);
                out.canNext = detail::getBool(controls, 13);
                out.canPrevious = detail::getBool(controls, 14);
                detail::release(controls);
            }
            detail::release(info);
        }
        void* timeline = nullptr;
        if (SUCCEEDED(detail::call0(session_, 8, &timeline)) && timeline) {
            long long start = detail::getTicks(timeline, 6), end = detail::getTicks(timeline, 7);
            out.duration = end > start ? (double)(end - start) / 1e7 : 0.0;
            out.position = std::max(0.0, (double)(detail::getTicks(timeline, 10) - start) / 1e7);
            out.stamp = (uint64_t)detail::getTicks(timeline, 11);
            detail::release(timeline);
        }
        return true;
    }
    // Moves the track to `seconds` (TryChangePlaybackPositionAsync, slot 24; works although IsPlaybackPositionEnabled can read false).
    bool seek(double seconds) {
        if (!session_) return false;
        void* operation = nullptr;
        bool ok = SUCCEEDED(((HRESULT(STDMETHODCALLTYPE*)(void*, long long, void**))detail::slot(session_, 24))(session_, (long long)(std::max(0.0, seconds) * 1e7), &operation));
        detail::release(operation);
        return ok;
    }
    // Sends a command to the session shown by the last read().
    bool send(Command command) {
        if (!session_) return false;
        int index = command == Command::PlayPause ? 20 : command == Command::Next ? 16 : 17;
        void* operation = nullptr;
        bool ok = SUCCEEDED(detail::call0(session_, index, &operation));
        detail::release(operation); // the request goes on without us
        return ok;
    }

  private:
    bool open() {
        if (manager_) return true;
        void* factory = detail::statics(L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager");
        if (!factory) return false;
        void* operation = nullptr;
        bool ok = SUCCEEDED(detail::call0(factory, 6, &operation)) && radios::await(operation, &manager_, 3000);
        detail::release(operation);
        detail::release(factory);
        return ok && manager_;
    }
    static Status statusOf(void* session) {
        void* info = nullptr;
        int status = 0;
        if (SUCCEEDED(detail::call0(session, 9, &info)) && info) {
            ((HRESULT(STDMETHODCALLTYPE*)(void*, int*))detail::slot(info, 7))(info, &status);
            detail::release(info);
        }
        return status == 4 ? Status::Playing : status == 5 ? Status::Paused : Status::Stopped;
    }
    void* manager_ = nullptr;
    void* session_ = nullptr;
};
// The polling thread. `notify` gets `message` (no parameters) whenever the Snapshot changed. Commands are queued and carried out
// at once; the next reading follows within a few hundred ms.
class Service {
  public:
    ~Service() { stop(); }
    void start(HWND notify, UINT message, int artSide = 0) {
        if (thread_.joinable()) return;
        notify_ = notify;
        message_ = message;
        artSide_ = artSide;
        quit_ = false;
        wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        thread_ = std::thread([this] { run(); });
    }
    void stop() {
        if (!thread_.joinable()) return;
        quit_ = true;
        SetEvent(wake_);
        thread_.join();
        CloseHandle(wake_);
        wake_ = nullptr;
    }
    Snapshot snapshot() {
        std::lock_guard<std::mutex> lock(mutex_);
        return last_;
    }
    void send(Command command) {
        pending_.store((int)command + 1);
        if (wake_) SetEvent(wake_);
    }
    void seek(double seconds) {
        pendingSeek_.store((long long)(std::max(0.0, seconds) * 1000));
        if (wake_) SetEvent(wake_);
    }
    void refresh() {
        if (wake_) SetEvent(wake_);
    }
    void setNotify(HWND notify, UINT message) { // the window that gets the messages changed (panels were rebuilt)
        notify_ = notify;
        message_ = message;
    }

  private:
    void run() {
        auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Reader reader;
        while (!quit_) {
            Snapshot now;
            reader.read(now, artSide_);
            if (long long ms = pendingSeek_.exchange(-1); ms >= 0) {
                reader.seek(ms / 1000.0);
                Sleep(150);
                reader.read(now, artSide_);
            }
            if (int command = pending_.exchange(0)) {
                reader.send((Command)(command - 1));
                Sleep(150); // let the player act, then look again
                reader.read(now, artSide_);
            }
            bool changed;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                changed = !(now == last_);
                last_ = std::move(now);
            }
            if (changed && notify_ && IsWindow(notify_)) PostMessageW(notify_, message_, 0, 0);
            WaitForSingleObject(wake_, 1000);
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }
    std::thread thread_;
    std::mutex mutex_;
    Snapshot last_;
    std::atomic<int> pending_{0};
    std::atomic<long long> pendingSeek_{-1};
    std::atomic<bool> quit_{false};
    HANDLE wake_ = nullptr;
    HWND notify_ = nullptr;
    UINT message_ = 0;
    int artSide_ = 0;
};
// The placement chosen in the INI (`[media] mode=icon|center|off`, default icon); a panel on the left or right has no middle: icon.
inline Placement placement(const wchar_t* config) {
    wchar_t mode[32]{}, position[32]{};
    GetPrivateProfileStringW(L"media", L"mode", L"icon", mode, 32, config);
    GetPrivateProfileStringW(L"appearance", L"panelPosition", L"top", position, 32, config);
    bool vertical = !_wcsicmp(position, L"left") || !_wcsicmp(position, L"right");
    return parsePlacement(mode, vertical);
}
} // namespace media
