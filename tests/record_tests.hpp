#pragma once
#include "../src/record.hpp"
#include <cstdio>
// Pure helpers of the screen recorder and both encoders fed with synthetic frames. The MP4 part is skipped (and says so) when
// the machine has no H.264 encoder (Windows N editions without the Media Feature Pack).
template <class Check> void runRecordTests(Check check) {
    using namespace rec;
    check(evenDown(101) == 100 && evenDown(100) == 100 && evenDown(1) == 2, "record: sides are made even, never below 2");
    auto big = fit(1920, 1080, 960);
    check(big.w == 960 && big.h == 540, "record: a wide region is scaled down keeping its shape");
    auto odd = fit(1001, 563, 4000);
    check(odd.w == 1000 && odd.h == 562, "record: a small region keeps its size (made even)");
    check(bitrate(1920, 1080, 30) == 6220800 && bitrate(100, 100, 30) == 1500000 && bitrate(7680, 4320, 60) == 20000000, "record: bitrate follows the area within 1.5..20 Mbit");
    check(fileName(2026, 10, 22, 19, 30, 5, Format::Mp4) == L"Shellarchy-2026-10-22-193005.mp4" && fileName(2026, 1, 2, 3, 4, 5, Format::Gif) == L"Shellarchy-2026-01-02-030405.gif", "record: file names carry the date and the format");
    check(clockText(7) == L"0:07" && clockText(750) == L"12:30" && clockText(3723) == L"1:02:03", "record: the clock text");
    constexpr int W = 320, H = 180, Frames = 24;
    std::vector<uint32_t> pixels((size_t)W * H);
    auto paint = [&](int n) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) pixels[(size_t)y * W + x] = 0xFF000000u | ((uint32_t)((x + n * 8) & 255) << 16) | ((uint32_t)(y & 255) << 8) | (uint32_t)((x * y / 64 + n) & 255);
    };
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {   // GIF
        std::wstring path = std::wstring(temp) + L"aui-record-test.gif";
        {   // the encoder is closed before the file is read back
        GifEncoder gif;
        bool ok = gif.open(path, {W, H});
        for (int i = 0; ok && i < Frames; ++i) {
            paint(i);
            ok = gif.add(pixels.data(), i * 1000000LL, 1000000);
        }
        ok = ok && gif.finish();
        check(ok, "record: the GIF encoder writes 24 frames");
        }
        FILE* file = _wfopen(path.c_str(), L"rb");
        char head[6]{};
        long size = 0;
        if (file) {
            fread(head, 1, 6, file);
            fseek(file, 0, SEEK_END);
            size = ftell(file);
            fclose(file);
        }
        check(!memcmp(head, "GIF89a", 6) && size > 2000, "record: the file is a GIF with content");
        IWICImagingFactory* factory = nullptr;
        IWICBitmapDecoder* decoder = nullptr;
        UINT count = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&factory)) &&
            SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)))
            decoder->GetFrameCount(&count);
        printf("gif frames decoded: %u\n", count);
        check(count == (UINT)Frames, "record: the GIF decodes back with all its frames");
        releaseCom(decoder);
        releaseCom(factory);
        DeleteFileW(path.c_str());
    }
    {   // MP4
        std::wstring path = std::wstring(temp) + L"aui-record-test.mp4";
        Mp4Encoder mp4;
        if (!mp4.open(path, {W, H}, 30)) {
            printf("record: no H.264 encoder here, the MP4 check is skipped\n");
        } else {
            bool ok = true;
            for (int i = 0; ok && i < 30; ++i) {
                paint(i);
                ok = mp4.add(pixels.data(), i * 333333LL, 333333);
            }
            ok = ok && mp4.finish();
            check(ok, "record: the MP4 encoder writes 30 frames");
            FILE* file = _wfopen(path.c_str(), L"rb");
            char head[12]{};
            long size = 0;
            if (file) {
                fread(head, 1, 12, file);
                fseek(file, 0, SEEK_END);
                size = ftell(file);
                fclose(file);
            }
            check(!memcmp(head + 4, "ftyp", 4) && size > 3000, "record: the file is an MP4 with content");
        }
        DeleteFileW(path.c_str());
    }
    {   // sound: conversion, resampling, mixing
        std::vector<float> mono = {0.5f, -0.25f}, stereo;
        toStereo(mono.data(), 2, 1, stereo);
        check(stereo.size() == 4 && stereo[0] == 0.5f && stereo[1] == 0.5f && stereo[2] == -0.25f && stereo[3] == -0.25f, "record: a mono sound is doubled to stereo");
        std::vector<float> six = {1, 2, 3, 4, 5, 6}, two;
        toStereo(six.data(), 1, 6, two);
        check(two.size() == 2 && two[0] == 1 && two[1] == 2, "record: surround keeps the front pair");
        std::vector<float> tone(2 * 44100), out;
        for (int i = 0; i < 44100; ++i) tone[2 * i] = tone[2 * i + 1] = std::sin(i * 2 * 3.14159265f * 440 / 44100);
        Resampler resampler(44100);
        for (int part = 0; part < 10; ++part) { // chunk after chunk, as the packets arrive
            std::vector<float> piece(tone.begin() + part * 8820, tone.begin() + (part + 1) * 8820);
            resampler.push(piece, out);
        }
        check(out.size() / 2 >= 47990 && out.size() / 2 <= 48010, "record: one second at 44.1 kHz becomes one second at 48 kHz");
        float peak = 0;
        for (size_t i = 0; i < out.size(); ++i) peak = std::max(peak, std::fabs(out[i]));
        check(peak > 0.95f && peak <= 1.0f, "record: resampling keeps the level");
        std::vector<float> same, source = {0.1f, 0.2f, 0.3f, 0.4f};
        Resampler passthrough(SoundRate);
        passthrough.push(source, same);
        check(same == source, "record: 48 kHz passes through unchanged");
        std::vector<float> a = {0.5f, 0.5f, 0.5f, 0.5f}, b = {0.75f, 0.75f};
        auto mixed = mixChunk({&a, &b}, 3);
        check(mixed.size() == 6 && mixed[0] == 32767 && mixed[2] == 16384 && mixed[4] == 0 && a.empty() && b.empty(), "record: queues are added, clipped and padded with silence");
        std::vector<float> backlog(2 * 100000, 0.1f);
        mixChunk({&backlog}, 1000);
        check(backlog.size() / 2 == (size_t)SoundRate / 2, "record: a backlog is cut to half a second");
    }
    {   // MP4 with a sound track (skipped without an encoder)
        std::wstring path = std::wstring(temp) + L"aui-record-sound.mp4";
        {
            Mp4Encoder mp4;
            if (!mp4.open(path, {W, H}, 30, true)) {
                printf("record: no H.264 encoder here, the sound check is skipped\n");
            } else {
                check(mp4.withSound(), "record: the AAC stream is set up");
                bool ok = true;
                for (int i = 0; ok && i < 30; ++i) {
                    paint(i);
                    ok = mp4.add(pixels.data(), i * 333333LL, 333333);
                    std::vector<int16_t> chunk(1600 * 2); // 1/30 s of a 440 Hz tone
                    for (int k = 0; k < 1600; ++k) chunk[2 * k] = chunk[2 * k + 1] = (int16_t)(8000 * std::sin((i * 1600 + k) * 2 * 3.14159265 * 440 / SoundRate));
                    ok = ok && mp4.addSound(chunk.data(), 1600, (long long)i * 1600 * 10000000LL / SoundRate);
                }
                check(ok && mp4.finish(), "record: video and sound are written together");
            }
        }
        DeleteFileW(path.c_str());
    }

    if (SUCCEEDED(com)) CoUninitialize();
}
