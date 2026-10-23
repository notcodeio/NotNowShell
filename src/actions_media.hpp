#pragma once
// Video / audio jobs of Shellarchy Actions on Windows' own Media Foundation (no codec library of ours, no new license): "Convert to MP4 (H.264 + AAC)",
// "Extract audio (M4A)" and "Trim video" are one pipeline: Source Reader (decode) -> Sink Writer (encode). Media Foundation is LOADED AT RUN TIME
// (LoadLibrary): Windows N editions without the Media Feature Pack lack it, and a static import would stop the whole exe from starting there.
// The result goes to a hidden temp file with the right extension (the sink picks its container by it) and is moved into place without replacing
// anything. What the machine can decode is what Windows can decode (H.264 always; HEVC/AV1/VP9 need the Store extensions). COM must be initialised.
// shortcut: re-encodes every time (no lossless cut), no rotation metadata (a phone video recorded turned plays turned), no progress inside one file,
// odd frame sizes are refused, 5.1 sound becomes stereo; upgrade when asked.
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include "actions_image.hpp"
namespace actionsmedia {
using actionsimage::Ptr;
using actionsimage::Result;
using actionsimage::fail;
using actionsimage::longPath;
constexpr GUID kMajor = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}}, kSub = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}},
                kFrameSize = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}}, kFrameRate = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}},
                kAspect = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}}, kInterlace = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}},
                kBitrate = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}}, kChannels = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}},
                kRate = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}}, kBits = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}},
                kBytesPerSecond = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}}, kBlockAlign = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}},
                kVideo = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}}, kAudio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}},
                kH264 = {0x34363248, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}}, kNv12 = {0x3231564E, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}},
                kRgb32 = {0x00000016, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}}, kPcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}},
                kAac = {0x00001610, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}}, kVideoProcessing = {0xfb394f3d, 0xccf1, 0x42ee, {0xbb, 0xb3, 0xf9, 0xb8, 0x45, 0xd5, 0x68, 0x1d}},
                kHardware = {0xa634a91c, 0x822b, 0x41b9, {0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0}}, kNoThrottle = {0x08b845d8, 0x2b74, 0x4afe, {0x9d, 0x53, 0xbe, 0x16, 0xd2, 0xd5, 0xae, 0x4f}},
                kDuration = {0x6c990d33, 0xbb8e, 0x477a, {0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a}}, kNone = {};
struct Api {
    HMODULE plat = nullptr, reader = nullptr;
    HRESULT(WINAPI* startup)(ULONG, DWORD) = nullptr;
    HRESULT(WINAPI* shutdown)() = nullptr;
    HRESULT(WINAPI* attributes)(IMFAttributes**, UINT32) = nullptr;
    HRESULT(WINAPI* mediaType)(IMFMediaType**) = nullptr;
    HRESULT(WINAPI* sample)(IMFSample**) = nullptr;
    HRESULT(WINAPI* buffer)(DWORD, IMFMediaBuffer**) = nullptr;
    HRESULT(WINAPI* openReader)(LPCWSTR, IMFAttributes*, IMFSourceReader**) = nullptr;
    HRESULT(WINAPI* openWriter)(LPCWSTR, IMFByteStream*, IMFAttributes*, IMFSinkWriter**) = nullptr;
    bool ok() const { return openReader && openWriter && startup; }
};
inline Api& api() {
    static Api a = [] {
        Api x;
        x.plat = LoadLibraryW(L"mfplat.dll");
        x.reader = LoadLibraryW(L"mfreadwrite.dll");
        if (!x.plat || !x.reader) return x;
        x.startup = (decltype(x.startup))GetProcAddress(x.plat, "MFStartup");
        x.shutdown = (decltype(x.shutdown))GetProcAddress(x.plat, "MFShutdown");
        x.attributes = (decltype(x.attributes))GetProcAddress(x.plat, "MFCreateAttributes");
        x.mediaType = (decltype(x.mediaType))GetProcAddress(x.plat, "MFCreateMediaType");
        x.sample = (decltype(x.sample))GetProcAddress(x.plat, "MFCreateSample");
        x.buffer = (decltype(x.buffer))GetProcAddress(x.plat, "MFCreateMemoryBuffer");
        x.openReader = (decltype(x.openReader))GetProcAddress(x.reader, "MFCreateSourceReaderFromURL");
        x.openWriter = (decltype(x.openWriter))GetProcAddress(x.reader, "MFCreateSinkWriterFromURL");
        return x;
    }();
    return a;
}
// Media Foundation started for the life of the scope.
struct Session {
    bool ok = false;
    Session() { auto& a = api(); ok = a.ok() && SUCCEEDED(a.startup(0x00020070, 0)); }
    ~Session() { if (ok) api().shutdown(); }
};
inline UINT64 pack(UINT32 hi, UINT32 lo) { return (UINT64)hi << 32 | lo; }
inline std::wstring errorText(HRESULT hr) {
    if (hr == (HRESULT)0xC00D36C4 || hr == (HRESULT)0xC00D5212 || hr == (HRESULT)0xC00D36B4)
        return tr::pick(L"Windows cannot read this video (its format or codec is not installed)", L"Windows не может прочитать это видео (нет нужного формата или кодека)");
    if (hr == (HRESULT)0x80070020 || hr == (HRESULT)0x80070005) return tr::pick(L"Cannot open the file (in use or no access)", L"Не удалось открыть файл (занят или нет доступа)");
    wchar_t code[32];
    swprintf(code, 32, L" (0x%08lX)", (unsigned long)hr);
    return std::wstring(tr::pick(L"Windows could not process this file", L"Windows не смогла обработать этот файл")) + code;
}
// Length of a media file in milliseconds (-1 when unknown).
inline long long durationMs(const std::wstring& path) {
    Session s;
    if (!s.ok) return -1;
    Ptr<IMFSourceReader> reader;
    if (FAILED(api().openReader(path.c_str(), nullptr, &reader))) return -1;
    PROPVARIANT v;
    PropVariantInit(&v);
    long long ms = -1;
    if (SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, kDuration, &v)) && v.vt == VT_UI8) ms = (long long)(v.uhVal.QuadPart / 10000);
    PropVariantClear(&v);
    return ms;
}
enum class Mode { Mp4, Audio, Trim };
// shortcut note above. `startMs`/`endMs`: the cut (endMs < 0: to the end); Mode::Audio keeps only the sound.
inline Result transcode(const std::wstring& source, Mode mode, long long startMs, long long endMs, const std::atomic<bool>& cancel, const std::wstring& outFolder) {
    Result result;
    if (cancel) { result.cancelled = true; return result; }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(longPath(source).c_str(), GetFileExInfoStandard, &data)) result.before = (uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow;
    Session session;
    if (!session.ok) return fail(tr::pick(L"This Windows has no Media Foundation (Media Feature Pack)", L"В этой Windows нет Media Foundation (Media Feature Pack)"));
    auto& a = api();
    bool wantVideo = mode != Mode::Audio;
    Ptr<IMFAttributes> readerAttributes;
    a.attributes(&readerAttributes, 2);
    readerAttributes->SetUINT32(kVideoProcessing, TRUE); // lets the reader hand over NV12 whatever the file holds
    readerAttributes->SetUINT32(kHardware, TRUE);
    Ptr<IMFSourceReader> reader;
    HRESULT hr = a.openReader(source.c_str(), readerAttributes, &reader);
    if (FAILED(hr)) return fail(errorText(hr));
    const DWORD videoIndex = MF_SOURCE_READER_FIRST_VIDEO_STREAM, audioIndex = MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    // ---- what the file holds ----
    Ptr<IMFMediaType> videoIn, audioIn, videoOut, audioOut;
    UINT32 w = 0, h = 0, fpsNum = 30, fpsDen = 1, channels = 2, rate = 48000;
    bool hasVideo = false, hasAudio = false;
    if (wantVideo) {
        Ptr<IMFMediaType> native;
        if (SUCCEEDED(reader->GetNativeMediaType(videoIndex, 0, &native))) {
            UINT64 size = 0, fps = 0;
            native->GetUINT64(kFrameSize, &size);
            if (SUCCEEDED(native->GetUINT64(kFrameRate, &fps)) && (UINT32)fps) fpsNum = (UINT32)(fps >> 32), fpsDen = (UINT32)fps;
            w = (UINT32)(size >> 32), h = (UINT32)size;
            Ptr<IMFMediaType> want;
            a.mediaType(&want);
            want->SetGUID(kMajor, kVideo);
            want->SetGUID(kSub, kNv12);
            hasVideo = SUCCEEDED(reader->SetCurrentMediaType(videoIndex, nullptr, want)) && SUCCEEDED(reader->GetCurrentMediaType(videoIndex, &videoIn));
            if (hasVideo) {
                UINT64 now = 0;
                if (SUCCEEDED(videoIn->GetUINT64(kFrameSize, &now)) && now) w = (UINT32)(now >> 32), h = (UINT32)now;
            }
        }
        if (!hasVideo) return fail(tr::pick(L"No video that Windows can read in this file", L"В файле нет видео, которое Windows умеет читать"));
        if (!w || !h || (w & 1) || (h & 1)) return fail(tr::pick(L"This video size cannot be converted (odd width or height)", L"Такой размер видео нельзя преобразовать (нечётная ширина или высота)"));
        if ((uint64_t)w * h > 4096ull * 2304ull) return fail(tr::pick(L"The video is larger than 4K: not supported", L"Видео больше 4K: не поддерживается"));
    }
    {
        Ptr<IMFMediaType> native;
        if (SUCCEEDED(reader->GetNativeMediaType(audioIndex, 0, &native))) {
            UINT32 value = 0;
            if (SUCCEEDED(native->GetUINT32(kChannels, &value)) && value) channels = std::min<UINT32>(value, 2);
            if (SUCCEEDED(native->GetUINT32(kRate, &value)) && value) rate = (value == 44100 || value == 48000) ? value : 48000;
            Ptr<IMFMediaType> want;
            a.mediaType(&want);
            want->SetGUID(kMajor, kAudio);
            want->SetGUID(kSub, kPcm);
            want->SetUINT32(kChannels, channels);
            want->SetUINT32(kRate, rate);
            want->SetUINT32(kBits, 16);
            want->SetUINT32(kBlockAlign, channels * 2);
            want->SetUINT32(kBytesPerSecond, rate * channels * 2);
            hasAudio = SUCCEEDED(reader->SetCurrentMediaType(audioIndex, nullptr, want)) && SUCCEEDED(reader->GetCurrentMediaType(audioIndex, &audioIn));
        }
        if (!hasAudio && !wantVideo) return fail(tr::pick(L"No sound in this file", L"В файле нет звука"));
    }
    // ---- the writer ----
    std::wstring folder = actionsimage::folderFor(source, outFolder), temp, stem = actions::stemOf(actions::leafOf(source));
    const wchar_t* ext = mode == Mode::Audio ? L".m4a" : L".mp4";
    HANDLE t = actionsimage::createTemp(folder, temp);
    if (t == INVALID_HANDLE_VALUE) return fail(tr::pick(L"Cannot write next to the original (read-only folder?)", L"Не удалось записать рядом с оригиналом (папка только для чтения?)"));
    CloseHandle(t);
    DeleteFileW(longPath(temp).c_str());
    temp += ext; // the sink chooses the container by the extension
    Ptr<IMFSinkWriter> writer;
    auto closeWriter = [&] { if (writer.p) writer.p->Release(), writer.p = nullptr; }; // the file is locked until the writer is gone
    auto drop = [&] { closeWriter(); DeleteFileW(longPath(temp).c_str()); };
    Ptr<IMFAttributes> writerAttributes;
    a.attributes(&writerAttributes, 2);
    writerAttributes->SetUINT32(kHardware, TRUE);
    writerAttributes->SetUINT32(kNoThrottle, TRUE);
    hr = a.openWriter(temp.c_str(), nullptr, writerAttributes, &writer);
    if (FAILED(hr)) { drop(); return fail(errorText(hr)); }
    DWORD videoStream = 0, audioStream = 0;
    if (hasVideo) {
        a.mediaType(&videoOut);
        videoOut->SetGUID(kMajor, kVideo);
        videoOut->SetGUID(kSub, kH264);
        videoOut->SetUINT32(kBitrate, (UINT32)std::clamp<uint64_t>((uint64_t)w * h * 30 / 14, 800000, 16000000)); // ~0.07 bit per pixel at 30 fps
        videoOut->SetUINT32(kInterlace, 2);
        videoOut->SetUINT64(kFrameSize, pack(w, h));
        videoOut->SetUINT64(kFrameRate, pack(fpsNum, fpsDen));
        videoOut->SetUINT64(kAspect, pack(1, 1));
        hr = writer->AddStream(videoOut, &videoStream);
        if (SUCCEEDED(hr)) hr = writer->SetInputMediaType(videoStream, videoIn, nullptr);
        if (FAILED(hr)) { drop(); return fail(errorText(hr)); }
    }
    if (hasAudio) {
        a.mediaType(&audioOut);
        audioOut->SetGUID(kMajor, kAudio);
        audioOut->SetGUID(kSub, kAac);
        audioOut->SetUINT32(kBits, 16);
        audioOut->SetUINT32(kRate, rate);
        audioOut->SetUINT32(kChannels, channels);
        audioOut->SetUINT32(kBytesPerSecond, 16000); // 128 kbit/s
        hr = writer->AddStream(audioOut, &audioStream);
        if (SUCCEEDED(hr)) hr = writer->SetInputMediaType(audioStream, audioIn, nullptr);
        if (FAILED(hr)) { drop(); return fail(errorText(hr)); }
    }
    if (hasVideo) reader->SetStreamSelection(videoIndex, TRUE);
    if (hasAudio) reader->SetStreamSelection(audioIndex, TRUE);
    hr = writer->BeginWriting();
    if (FAILED(hr)) { drop(); return fail(errorText(hr)); }
    // ---- the cut ----
    long long startTicks = std::max(0ll, startMs) * 10000, endTicks = endMs < 0 ? -1 : endMs * 10000;
    if (startTicks > 0) {
        PROPVARIANT position;
        PropVariantInit(&position);
        position.vt = VT_I8;
        position.hVal.QuadPart = startTicks;
        reader->SetCurrentPosition(kNone, position);
    }
    bool videoDone = !hasVideo, audioDone = !hasAudio, wrote = false;
    while ((!videoDone || !audioDone) && !cancel) {
        DWORD actual = 0, flags = 0;
        LONGLONG stamp = 0;
        Ptr<IMFSample> sample;
        hr = reader->ReadSample(MF_SOURCE_READER_ANY_STREAM, 0, &actual, &flags, &stamp, &sample);
        if (FAILED(hr)) { writer->Finalize(); drop(); return fail(errorText(hr)); }
        // stream indexes come back as real indexes: tell them apart by the media type
        bool video = false;
        {
            Ptr<IMFMediaType> current;
            GUID major{};
            if (SUCCEEDED(reader->GetCurrentMediaType(actual, &current)) && SUCCEEDED(current->GetGUID(kMajor, &major))) video = major == kVideo;
        }
        auto finish = [&] { (video ? videoDone : audioDone) = true; reader->SetStreamSelection(actual, FALSE); };
        if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) { finish(); continue; }
        if (!sample) continue;
        if (stamp < startTicks) continue; // decoded from the key frame before the cut: those frames are dropped
        if (endTicks >= 0 && stamp >= endTicks) { finish(); continue; }
        sample->SetSampleTime(stamp - startTicks);
        hr = writer->WriteSample(video ? videoStream : audioStream, sample);
        if (FAILED(hr)) { writer->Finalize(); drop(); return fail(errorText(hr)); }
        wrote = true;
    }
    if (cancel) { writer->Finalize(); drop(); result.cancelled = true; return result; }
    if (!wrote) { writer->Finalize(); drop(); return fail(tr::pick(L"Nothing to write: the cut is outside the file", L"Нечего записывать: отрезок вне файла")); }
    hr = writer->Finalize();
    closeWriter();
    if (FAILED(hr)) { drop(); return fail(errorText(hr)); }
    stem += mode == Mode::Trim ? L"-trim" : L"";
    uint64_t before = result.before;
    result = actionsimage::placeTemp(temp, folder, stem, ext, cancel);
    result.before = before;
    WIN32_FILE_ATTRIBUTE_DATA out{};
    if (result.ok && GetFileAttributesExW(longPath(result.output).c_str(), GetFileExInfoStandard, &out)) result.after = (uint64_t)out.nFileSizeHigh << 32 | out.nFileSizeLow;
    return result;
}
} // namespace actionsmedia
