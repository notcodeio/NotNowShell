#pragma once
// Screen recording of a rectangle (NotNowSnip.exe, the "GIF" and "Video" buttons of the screenshot toolbar): a capture loop on its
// own thread (GDI BitBlt with the mouse pointer drawn in) feeding one of two encoders that Windows already has, so nothing is
// bundled: an H.264 MP4 through Media Foundation (IMFSinkWriter; the colour conversion is done by the sink writer) or a GIF through
// WIC (a palette of its own for every frame). The pure helpers are tested in tests/record_tests.hpp; the encoders are fed
// synthetic frames there.
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>
namespace rec {
enum class Format { Gif, Mp4 };
struct Size {
    int w = 0, h = 0;
};
inline int evenDown(int v) { return std::max(2, v & ~1); } // H.264 wants even sides
// `region` scaled down to at most `maxWidth` wide (never up), sides made even.
inline Size fit(int w, int h, int maxWidth) {
    if (w <= maxWidth || maxWidth < 2) return {evenDown(w), evenDown(h)};
    double k = maxWidth / (double)w;
    return {evenDown(maxWidth), evenDown((int)std::lround(h * k))};
}
inline unsigned bitrate(int w, int h, int fps) { // bits per second: about 0.1 bit per pixel and frame, within 1.5..20 Mbit
    double bits = (double)w * h * fps * 0.10;
    return (unsigned)std::llround(std::clamp(bits, 1.5e6, 20e6));
}
// "NotNow-2026-10-22-193005.mp4"
inline std::wstring fileName(int year, int month, int day, int hour, int minute, int second, Format format) {
    wchar_t text[64];
    swprintf(text, 64, L"NotNow-%04d-%02d-%02d-%02d%02d%02d.%ls", year, month, day, hour, minute, second, format == Format::Gif ? L"gif" : L"mp4");
    return text;
}
inline std::wstring clockText(long long seconds) { // 0:07, 12:30, 1:02:03
    wchar_t text[32];
    if (seconds >= 3600) swprintf(text, 32, L"%lld:%02lld:%02lld", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else swprintf(text, 32, L"%lld:%02lld", seconds / 60, seconds % 60);
    return text;
}
constexpr int GifMaxWidth = 960, GifFps = 10, Mp4Fps = 30;
constexpr long long GifMaxSeconds = 45; // a GIF keeps every frame as a picture: it is stopped here to keep the file reasonable
// ---- Encoders (frames are top-down BGRX, `size` wide and high) ------------------------------------------------------------------
struct Encoder {
    virtual ~Encoder() = default;
    virtual bool add(const uint32_t* pixels, long long timeHns, long long durationHns) = 0;
    virtual bool finish() = 0;
};
template <class T> inline void releaseCom(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
// ---- Sound ------------------------------------------------------------------------------------------------------------------
constexpr int SoundRate = 48000;
// Stereo float frames (L, R interleaved) from `channels` interleaved samples of any count; mono is doubled, extra channels dropped.
inline void toStereo(const float* in, size_t frames, int channels, std::vector<float>& out) {
    for (size_t i = 0; i < frames; ++i) {
        float l = in[i * channels], r = channels > 1 ? in[i * channels + 1] : l;
        out.push_back(l);
        out.push_back(r);
    }
}
// Linear resampling of a stereo float stream to SoundRate, chunk after chunk (the position carries over).
class Resampler {
  public:
    explicit Resampler(int sourceRate) : step(sourceRate / (double)SoundRate), same(sourceRate == SoundRate) {}
    void push(const std::vector<float>& frames, std::vector<float>& out) {
        if (same) {
            out.insert(out.end(), frames.begin(), frames.end());
            return;
        }
        if (frames.empty()) return;
        if (carry.empty()) carry.assign(frames.begin(), frames.begin() + 2); // the first frame stands for the one before it
        std::vector<float> v = carry;
        v.insert(v.end(), frames.begin(), frames.end());
        size_t count = v.size() / 2;
        while (pos + 1 < (double)count) {
            size_t i = (size_t)pos;
            float f = (float)(pos - (double)i);
            out.push_back(v[2 * i] * (1 - f) + v[2 * i + 2] * f);
            out.push_back(v[2 * i + 1] * (1 - f) + v[2 * i + 3] * f);
            pos += step;
        }
        pos -= (double)(count - 1);
        carry.assign(v.end() - 2, v.end());
    }

  private:
    double step, pos = 0;
    bool same;
    std::vector<float> carry;
};
// The next `frames` stereo frames from each queue added together (a queue that is short is padded with silence), as 16-bit samples.
// A queue holding more than `keep` frames after that loses its oldest ones: a source that delivered a backlog must not drag behind.
inline std::vector<int16_t> mixChunk(std::vector<std::vector<float>*> queues, size_t frames, size_t keep = SoundRate / 2) {
    std::vector<float> sum(frames * 2, 0.f);
    for (auto* q : queues) {
        size_t have = q->size() / 2, take = std::min(have, frames);
        for (size_t i = 0; i < take * 2; ++i) sum[i] += (*q)[i];
        q->erase(q->begin(), q->begin() + take * 2);
        if (q->size() / 2 > keep) q->erase(q->begin(), q->end() - keep * 2);
    }
    std::vector<int16_t> out(frames * 2);
    for (size_t i = 0; i < out.size(); ++i) out[i] = (int16_t)std::lround(std::clamp(sum[i], -1.f, 1.f) * 32767.f);
    return out;
}
// One shared-mode WASAPI stream of the default device: `microphone` false = what the speakers play (loopback), true = the default
// microphone. Packets are read on demand (`drain`), converted to stereo float at SoundRate. The audio engine sends no packets while
// nothing plays on a loopback, so the caller fills such gaps with silence by the clock.
class SoundSource {
  public:
    ~SoundSource() { close(); }
    bool open(bool microphone) {
        IMMDeviceEnumerator* enumerator = nullptr;
        IMMDevice* device = nullptr;
        bool ok = SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), (void**)&enumerator)) &&
                  SUCCEEDED(enumerator->GetDefaultAudioEndpoint(microphone ? eCapture : eRender, eConsole, &device)) &&
                  SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client)) && SUCCEEDED(client->GetMixFormat(&format));
        if (ok) {
            // the shared-mode mix format is 32-bit float on current Windows; 16-bit integer is handled as well
            WORD tag = format->wFormatTag, bits = format->wBitsPerSample;
            if (tag == WAVE_FORMAT_EXTENSIBLE && format->cbSize >= 22) {
                auto* extension = (WAVEFORMATEXTENSIBLE*)format;
                isFloat = extension->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT;
            } else
                isFloat = tag == WAVE_FORMAT_IEEE_FLOAT;
            ok = (isFloat && bits == 32) || (!isFloat && bits == 16);
            ok = ok && format->nChannels >= 1;
        }
        ok = ok && SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, microphone ? 0 : AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, format, nullptr)) &&
             SUCCEEDED(client->GetService(__uuidof(IAudioCaptureClient), (void**)&capture)) && SUCCEEDED(client->Start());
        releaseCom(device);
        releaseCom(enumerator);
        if (!ok) {
            close();
            return false;
        }
        resampler = std::make_unique<Resampler>((int)format->nSamplesPerSec);
        return true;
    }
    void drain(std::vector<float>& out) {
        if (!capture) return;
        UINT32 packet = 0;
        std::vector<float> stereo, converted;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            int channels = format->nChannels;
            converted.assign((size_t)frames * channels, 0.f);
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                if (isFloat) memcpy(converted.data(), data, converted.size() * sizeof(float));
                else
                    for (size_t i = 0; i < converted.size(); ++i) converted[i] = ((const int16_t*)data)[i] / 32768.f;
            }
            capture->ReleaseBuffer(frames);
            stereo.clear();
            toStereo(converted.data(), frames, channels, stereo);
            resampler->push(stereo, out);
        }
    }
    void close() {
        if (client) client->Stop();
        releaseCom(capture);
        releaseCom(client);
        if (format) CoTaskMemFree(format);
        format = nullptr;
        resampler.reset();
    }

  private:
    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    WAVEFORMATEX* format = nullptr;
    bool isFloat = true;
    std::unique_ptr<Resampler> resampler;
};
// The Media Foundation GUIDs live in mfuuid.lib, which the toolchain here does not have: the ones used are spelled out.
namespace mf {
constexpr GUID MajorType = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
constexpr GUID Subtype = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
constexpr GUID AvgBitrate = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
constexpr GUID InterlaceMode = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
constexpr GUID FrameSize = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
constexpr GUID FrameRate = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
constexpr GUID PixelAspect = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}};
constexpr GUID DefaultStride = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
constexpr GUID Video = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID H264 = {0x34363248, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID Rgb32 = {0x00000016, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID EnableHardware = {0xa634a91c, 0x822b, 0x41b9, {0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0}};
constexpr GUID DisableThrottling = {0x08b845d8, 0x2b74, 0x4afe, {0x9d, 0x53, 0xbe, 0x16, 0xd2, 0xd5, 0xae, 0x4f}};
constexpr GUID Audio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID Aac = {0x00001610, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID Pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID AudioChannels = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}};
constexpr GUID AudioRate = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}};
constexpr GUID AudioBits = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}};
constexpr GUID AudioBytesPerSecond = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}};
constexpr GUID AudioBlockAlign = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}};
constexpr GUID AacPayload = {0xbfbabe79, 0x7434, 0x4d1c, {0x94, 0xf0, 0x72, 0xa3, 0xb9, 0xe1, 0x71, 0x88}};
constexpr GUID AacProfile = {0x7632f0e6, 0x9538, 0x4d61, {0xac, 0xda, 0xea, 0x29, 0xc8, 0xc1, 0x44, 0x56}};
inline UINT64 pack(UINT32 high, UINT32 low) { return ((UINT64)high << 32) | low; }
} // namespace mf
class Mp4Encoder : public Encoder {
  public:
    ~Mp4Encoder() override {
        releaseCom(writer);
        if (started) MFShutdown();
    }
    // `sound`: also an AAC stream (48 kHz, 16 bit, stereo, 128 kbit); if that stream cannot be set up the video goes on without it.
    bool open(const std::wstring& path, Size size, int fps, bool sound = false) {
        if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return false;
        started = true;
        w = size.w;
        h = size.h;
        IMFAttributes* attributes = nullptr;
        if (SUCCEEDED(MFCreateAttributes(&attributes, 2))) {
            attributes->SetUINT32(mf::EnableHardware, TRUE);
            attributes->SetUINT32(mf::DisableThrottling, TRUE);
        }
        HRESULT hr = MFCreateSinkWriterFromURL(path.c_str(), nullptr, attributes, &writer);
        releaseCom(attributes);
        if (FAILED(hr) || !writer) return false;
        IMFMediaType* out = nullptr;
        IMFMediaType* in = nullptr;
        bool ok = SUCCEEDED(MFCreateMediaType(&out)) && SUCCEEDED(MFCreateMediaType(&in));
        if (ok) {
            out->SetGUID(mf::MajorType, mf::Video);
            out->SetGUID(mf::Subtype, mf::H264);
            out->SetUINT32(mf::AvgBitrate, bitrate(w, h, fps));
            out->SetUINT32(mf::InterlaceMode, MFVideoInterlace_Progressive);
            out->SetUINT64(mf::FrameSize, mf::pack(w, h));
            out->SetUINT64(mf::FrameRate, mf::pack(fps, 1));
            out->SetUINT64(mf::PixelAspect, mf::pack(1, 1));
            in->SetGUID(mf::MajorType, mf::Video);
            in->SetGUID(mf::Subtype, mf::Rgb32);
            in->SetUINT32(mf::InterlaceMode, MFVideoInterlace_Progressive);
            in->SetUINT64(mf::FrameSize, mf::pack(w, h));
            in->SetUINT64(mf::FrameRate, mf::pack(fps, 1));
            in->SetUINT64(mf::PixelAspect, mf::pack(1, 1));
            in->SetUINT32(mf::DefaultStride, (UINT32)(w * 4)); // positive: the rows run top-down
            ok = SUCCEEDED(writer->AddStream(out, &stream)) && SUCCEEDED(writer->SetInputMediaType(stream, in, nullptr));
        }
        if (ok && sound) hasSound = addSoundStream();
        ok = ok && SUCCEEDED(writer->BeginWriting());

        releaseCom(out);
        releaseCom(in);
        return ok;
    }
    bool add(const uint32_t* pixels, long long timeHns, long long durationHns) override {
        if (!writer) return false;
        DWORD bytes = (DWORD)(w * h * 4);
        IMFMediaBuffer* buffer = nullptr;
        IMFSample* sample = nullptr;
        bool ok = SUCCEEDED(MFCreateMemoryBuffer(bytes, &buffer));
        BYTE* data = nullptr;
        if (ok && SUCCEEDED(buffer->Lock(&data, nullptr, nullptr))) {
            memcpy(data, pixels, bytes);
            buffer->Unlock();
            buffer->SetCurrentLength(bytes);
        } else
            ok = false;
        ok = ok && SUCCEEDED(MFCreateSample(&sample)) && SUCCEEDED(sample->AddBuffer(buffer)) && SUCCEEDED(sample->SetSampleTime(timeHns)) &&
             SUCCEEDED(sample->SetSampleDuration(durationHns)) && SUCCEEDED(writer->WriteSample(stream, sample));
        releaseCom(sample);
        releaseCom(buffer);
        return ok;
    }
    bool finish() override { return writer && SUCCEEDED(writer->Finalize()); }
    bool withSound() const { return hasSound; }
    // `frames` stereo frames of 16-bit samples at SoundRate, starting `timeHns` after the start of the video.
    bool addSound(const int16_t* samples, long long frames, long long timeHns) {
        if (!writer || !hasSound || frames <= 0) return false;
        DWORD bytes = (DWORD)(frames * 4);
        IMFMediaBuffer* buffer = nullptr;
        IMFSample* sample = nullptr;
        bool ok = SUCCEEDED(MFCreateMemoryBuffer(bytes, &buffer));
        BYTE* data = nullptr;
        if (ok && SUCCEEDED(buffer->Lock(&data, nullptr, nullptr))) {
            memcpy(data, samples, bytes);
            buffer->Unlock();
            buffer->SetCurrentLength(bytes);
        } else
            ok = false;
        ok = ok && SUCCEEDED(MFCreateSample(&sample)) && SUCCEEDED(sample->AddBuffer(buffer)) && SUCCEEDED(sample->SetSampleTime(timeHns)) &&
             SUCCEEDED(sample->SetSampleDuration(frames * 10000000LL / SoundRate)) && SUCCEEDED(writer->WriteSample(soundStream, sample));
        releaseCom(sample);
        releaseCom(buffer);
        return ok;
    }

  private:
    bool addSoundStream() {
        IMFMediaType* out = nullptr;
        IMFMediaType* in = nullptr;
        bool ok = SUCCEEDED(MFCreateMediaType(&out)) && SUCCEEDED(MFCreateMediaType(&in));
        if (ok) {
            out->SetGUID(mf::MajorType, mf::Audio);
            out->SetGUID(mf::Subtype, mf::Aac);
            out->SetUINT32(mf::AudioBits, 16);
            out->SetUINT32(mf::AudioRate, SoundRate);
            out->SetUINT32(mf::AudioChannels, 2);
            out->SetUINT32(mf::AudioBytesPerSecond, 16000); // 128 kbit
            out->SetUINT32(mf::AacPayload, 0);              // raw AAC, as MP4 wants it
            out->SetUINT32(mf::AacProfile, 0x29);
            in->SetGUID(mf::MajorType, mf::Audio);
            in->SetGUID(mf::Subtype, mf::Pcm);
            in->SetUINT32(mf::AudioBits, 16);
            in->SetUINT32(mf::AudioRate, SoundRate);
            in->SetUINT32(mf::AudioChannels, 2);
            in->SetUINT32(mf::AudioBlockAlign, 4);
            in->SetUINT32(mf::AudioBytesPerSecond, SoundRate * 4);
            ok = SUCCEEDED(writer->AddStream(out, &soundStream)) && SUCCEEDED(writer->SetInputMediaType(soundStream, in, nullptr));
        }
        releaseCom(out);
        releaseCom(in);
        return ok;
    }
    IMFSinkWriter* writer = nullptr;
    DWORD stream = 0, soundStream = 0;
    int w = 0, h = 0;
    bool started = false, hasSound = false;

};
class GifEncoder : public Encoder {
  public:
    ~GifEncoder() override {
        releaseCom(encoder);
        releaseCom(stream);
        releaseCom(factory);
    }
    bool open(const std::wstring& path, Size size) {
        w = size.w;
        h = size.h;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&factory))) return false;
        if (FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatGif, nullptr, &encoder)) || FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) return false;
        IWICMetadataQueryWriter* meta = nullptr; // the Netscape extension that makes it loop
        if (SUCCEEDED(encoder->GetMetadataQueryWriter(&meta)) && meta) {
            static BYTE application[] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
            static BYTE loop[] = {3, 1, 0, 0};
            setBytes(meta, L"/appext/Application", application, sizeof(application));
            setBytes(meta, L"/appext/Data", loop, sizeof(loop));
            meta->Release();
        }
        return true;
    }
    bool add(const uint32_t* pixels, long long, long long durationHns) override {
        if (!encoder) return false;
        IWICBitmapFrameEncode* frame = nullptr;
        IPropertyBag2* options = nullptr;
        IWICBitmap* bitmap = nullptr;
        IWICPalette* palette = nullptr;
        IWICFormatConverter* converter = nullptr;
        bool ok = SUCCEEDED(encoder->CreateNewFrame(&frame, &options)) && SUCCEEDED(frame->Initialize(options)) && SUCCEEDED(frame->SetSize(w, h));
        WICPixelFormatGUID format = GUID_WICPixelFormat8bppIndexed;
        ok = ok && SUCCEEDED(frame->SetPixelFormat(&format));
        ok = ok && SUCCEEDED(factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGR, w * 4, (UINT)(w * h * 4), (BYTE*)pixels, &bitmap));
        ok = ok && SUCCEEDED(factory->CreatePalette(&palette)) && SUCCEEDED(palette->InitializeFromBitmap(bitmap, 256, FALSE));
        ok = ok && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
             SUCCEEDED(converter->Initialize(bitmap, GUID_WICPixelFormat8bppIndexed, WICBitmapDitherTypeErrorDiffusion, palette, 0, WICBitmapPaletteTypeCustom));
        ok = ok && SUCCEEDED(frame->SetPalette(palette));
        if (ok) {
            IWICMetadataQueryWriter* meta = nullptr;
            if (SUCCEEDED(frame->GetMetadataQueryWriter(&meta)) && meta) {
                PROPVARIANT delay{};
                delay.vt = VT_UI2;
                delay.uiVal = (USHORT)std::clamp<long long>((durationHns + 50000) / 100000, 2, 500); // hundredths of a second
                meta->SetMetadataByName(L"/grctlext/Delay", &delay);
                meta->Release();
            }
            ok = SUCCEEDED(frame->WriteSource(converter, nullptr)) && SUCCEEDED(frame->Commit());
        }
        releaseCom(converter);
        releaseCom(palette);
        releaseCom(bitmap);
        releaseCom(options);
        releaseCom(frame);
        return ok;
    }
    bool finish() override { return encoder && SUCCEEDED(encoder->Commit()); }

  private:
    static void setBytes(IWICMetadataQueryWriter* meta, const wchar_t* name, BYTE* bytes, ULONG count) {
        PROPVARIANT value{};
        value.vt = VT_UI1 | VT_VECTOR;
        value.caub.cElems = count;
        value.caub.pElems = bytes;
        meta->SetMetadataByName(name, &value);
    }
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    int w = 0, h = 0;
};
// ---- Capture ----------------------------------------------------------------------------------------------------------------
// One recording: `start` opens the file and the capture thread, `stop` ends it and reports how it went. Everything runs on the thread
// except the two atomics and `seconds()`.
class Recorder {
  public:
    ~Recorder() { stop(); }
    // `system`: the sound the speakers play; `microphone`: the default microphone (both only for MP4).
    bool start(RECT region, Format format, const std::wstring& path, bool system = true, bool microphone = false) {
        if (thread.joinable()) return false;
        this->region = region;
        this->format = format;
        this->path = path;
        wantSystem = system;
        wantMic = microphone;
        ok = true;
        reason = 0;
        halt = false;
        frames = 0;
        began = GetTickCount64();
        thread = std::thread([this] { run(); });
        return true;
    }
    // Ends the recording and waits for the file to be finished. False: the file could not be written (it is deleted).
    bool stop() {
        halt = true;
        if (thread.joinable()) thread.join();
        return ok && frames > 0;
    }
    long long seconds() const { return (long long)((GetTickCount64() - began) / 1000); }
    bool finished() const { return done; } // the thread ended by itself (the GIF time limit, an encoder error)
    bool failed() const { return !ok; }
    // Why it failed: nothing known, no encoder for this format, or the file could not be created or written (folder, rights, full disk).
    enum class Why { Unknown, NoEncoder, File };
    Why why() const { return (Why)reason.load(); }
    const std::wstring& file() const { return path; }

  private:
    void run() {
        HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        int w = region.right - region.left, h = region.bottom - region.top;
        Size out = format == Format::Gif ? fit(w, h, GifMaxWidth) : fit(w, h, 1 << 30);
        int fps = format == Format::Gif ? GifFps : Mp4Fps;
        Mp4Encoder mp4;
        GifEncoder gif;
        Encoder* encoder = nullptr;
        bool wantSound = format == Format::Mp4 && (wantSystem || wantMic);
        if (format == Format::Mp4) encoder = mp4.open(path, out, fps, wantSound) ? &mp4 : nullptr;
        else encoder = gif.open(path, out) ? &gif : nullptr;
        HDC screen = GetDC(nullptr);
        HDC memory = CreateCompatibleDC(screen);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), out.w, -out.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        uint32_t* pixels = nullptr;
        HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
        if (!encoder || !dib || !pixels) ok = false;
        if (!encoder) { // an encoder that will not open: is the file itself the problem?
            HANDLE probe = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (probe == INVALID_HANDLE_VALUE) reason = (int)Why::File;
            else {
                CloseHandle(probe);
                reason = (int)Why::NoEncoder;
            }
        }
        HGDIOBJ old = dib ? SelectObject(memory, dib) : nullptr;
        if (ok) SetStretchBltMode(memory, HALFTONE);
        LARGE_INTEGER frequency, start;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        auto nowHns = [&] {
            LARGE_INTEGER t;
            QueryPerformanceCounter(&t);
            return (long long)((t.QuadPart - start.QuadPart) * 10000000LL / frequency.QuadPart);
        };
        long long step = 10000000LL / fps, next = 0, last = 0;
        // Sound: each source is read on demand into a queue; every pass the frames that are due by the clock are cut from the queues
        // (silence where a source delivered nothing) and written with the timestamps of the video clock.
        SoundSource systemSource, micSource;
        std::vector<float> systemQueue, micQueue;
        long long soundWritten = 0;
        bool sound = encoder == &mp4 && mp4.withSound();
        if (sound) {
            if (!(wantSystem && systemSource.open(false))) wantSystem = false;
            if (!(wantMic && micSource.open(true))) wantMic = false;
        }
        auto pumpSound = [&](long long upTo, bool flush) {
            if (!sound) return;
            if (wantSystem) systemSource.drain(systemQueue);
            if (wantMic) micSource.drain(micQueue);
            long long due = upTo * SoundRate / 10000000LL - soundWritten;
            if (due < (flush ? 1 : SoundRate / 50)) return; // chunks of 20 ms or more
            auto chunk = mixChunk({&systemQueue, &micQueue}, (size_t)due);
            mp4.addSound(chunk.data(), due, soundWritten * 10000000LL / SoundRate);
            soundWritten += due;
        };
        while (ok && !halt) {
            long long now = nowHns();
            pumpSound(now, false);
            if (now < next) {
                Sleep((DWORD)std::max<long long>(1, (next - now) / 10000 - 1));
                continue;
            }
            if (out.w == w && out.h == h) BitBlt(memory, 0, 0, w, h, screen, region.left, region.top, SRCCOPY | CAPTUREBLT);
            else StretchBlt(memory, 0, 0, out.w, out.h, screen, region.left, region.top, w, h, SRCCOPY | CAPTUREBLT);
            drawPointer(memory, out.w / (double)w);
            long long at = nowHns();
            // the duration of a frame is the time until the next one, known one frame late; the first frame just waits
            if (frames > 0 && !encoder->add(previous.data(), last, at - last)) ok = false, reason = (int)Why::File;
            previous.assign(pixels, pixels + (size_t)out.w * out.h);
            last = at;
            ++frames;
            next = std::max(next + step, now); // a slow frame does not make the next ones race to catch up
            if (format == Format::Gif && at > GifMaxSeconds * 10000000LL) break;
        }
        if (ok && frames > 0) { // the last frame lasts one step
            long long at = nowHns();
            if (!encoder->add(previous.data(), last, std::max(step, at - last))) ok = false;
        }
        pumpSound(nowHns(), true);
        if (encoder && !encoder->finish()) ok = false, reason = (int)Why::File;
        if (old) SelectObject(memory, old);
        if (dib) DeleteObject(dib);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        if (!ok || frames == 0) DeleteFileW(path.c_str());
        done = true;
        if (SUCCEEDED(com)) CoUninitialize();
    }
    void drawPointer(HDC memory, double scale) {
        CURSORINFO cursor{sizeof(cursor)};
        if (!GetCursorInfo(&cursor) || !(cursor.flags & CURSOR_SHOWING)) return;
        ICONINFO icon{};
        if (!GetIconInfo(cursor.hCursor, &icon)) return;
        int x = (int)std::lround((cursor.ptScreenPos.x - icon.xHotspot - region.left) * scale);
        int y = (int)std::lround((cursor.ptScreenPos.y - icon.yHotspot - region.top) * scale);
        DrawIconEx(memory, x, y, cursor.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
        if (icon.hbmMask) DeleteObject(icon.hbmMask);
        if (icon.hbmColor) DeleteObject(icon.hbmColor);
    }
    std::thread thread;
    std::atomic<bool> halt{false}, done{false};
    std::atomic<bool> ok{true};
    std::atomic<int> reason{0};
    std::atomic<long long> frames{0};
    ULONGLONG began = 0;
    RECT region{};
    Format format = Format::Mp4;
    std::wstring path;
    bool wantSystem = true, wantMic = false;
    std::vector<uint32_t> previous;
};
} // namespace rec
