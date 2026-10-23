#pragma once
// Unit checks for actions_model.hpp (Shellarchy Actions, stage 0).
#include "../src/actions_model.hpp"
#include <set>

template <class Check> void runActionsTests(Check check) {
    using namespace actions;
    auto kind = [](const char* bytes, size_t n) { return detectKind((const unsigned char*)bytes, n); };
    check(kind("\x89PNG\r\n\x1a\n\0\0", 10) == FileKind::Png && kind("\xFF\xD8\xFF\xE0", 4) == FileKind::Jpeg && kind("GIF89a", 6) == FileKind::Gif && kind("GIF87a", 6) == FileKind::Gif &&
              kind("BM\0\0\0\0\0\0\0\0\0\0\0\0", 14) == FileKind::Bmp && kind("II*\0", 4) == FileKind::Tiff && kind("MM\0*", 4) == FileKind::Tiff &&
              kind("RIFF\0\0\0\0WEBPVP8 ", 16) == FileKind::WebP,
          "actions: file kind by magic bytes");
    check(kind("RIFF\0\0\0\0WAVEfmt ", 16) == FileKind::Unknown && kind("%PDF-1.7", 8) == FileKind::Unknown && kind("PK\3\4", 4) == FileKind::Unknown && kind("", 0) == FileKind::Unknown &&
              kind("\x89PNG", 4) == FileKind::Unknown && detectKind(nullptr, 5) == FileKind::Unknown && kind("BM", 2) == FileKind::Unknown,
          "actions: other, short or truncated data is unknown");
    check(kindFromExtension(L"C:\\x\\A.PNG") == FileKind::Png && kindFromExtension(L"a.jpeg") == FileKind::Jpeg && kindFromExtension(L"a.jpg") == FileKind::Jpeg && kindFromExtension(L"a.tif") == FileKind::Tiff &&
              kindFromExtension(L"a.txt") == FileKind::Unknown && kindFromExtension(L"noext") == FileKind::Unknown,
          "actions: kind guessed from the extension");
    auto ids = [](const std::vector<const Action*>& v) {
        std::wstring s;
        for (auto* a : v) s += std::wstring(a->id) + L" ";
        return s;
    };
    check(ids(availableActions({FileKind::Png})) == L"convert.jpeg convert.webp convert.bmp convert.tiff compress resize ", "actions: a PNG selection does not offer PNG");
    check(ids(availableActions({FileKind::Png, FileKind::Png, FileKind::Png})) == L"convert.jpeg convert.webp convert.bmp convert.tiff compress resize ", "actions: three PNGs: still no PNG");
    check(ids(availableActions({FileKind::Png, FileKind::Jpeg})) == L"convert.png convert.jpeg convert.webp convert.bmp convert.tiff compress resize ", "actions: a mixed selection offers every target");
    check(ids(availableActions({FileKind::Jpeg})) == L"convert.png convert.webp convert.bmp convert.tiff compress resize ", "actions: a JPEG selection does not offer JPEG");
    check(ids(availableActions({FileKind::Png, FileKind::Gif})) == L"convert.png convert.jpeg convert.webp convert.bmp convert.tiff resize ", "actions: GIF in the selection: no Compress");
    check(byId(L"compress") && byId(L"compress")->op == Op::Compress && !byId(L"nope") && convertByExtension(L"webp") == byId(L"convert.webp") && !convertByExtension(L"min"),
          "actions: lookup by id and by extension");
    check(outputKind(*byId(L"resize"), FileKind::Gif) == FileKind::Png && outputKind(*byId(L"compress"), FileKind::Jpeg) == FileKind::Jpeg && outputKind(*byId(L"convert.webp"), FileKind::Png) == FileKind::WebP &&
              std::wstring(extensionFor(FileKind::WebP)) == L".webp",
          "actions: output kind per action");
    uint32_t w = 0, h = 0;
    resized(4000, 3000, 1920, w, h);
    bool landscape = w == 1920 && h == 1440;
    resized(3000, 4000, 1280, w, h);
    bool portrait = w == 960 && h == 1280;
    resized(800, 600, 1920, w, h);
    bool small = w == 800 && h == 600;
    resized(1001, 3, -50, w, h);
    bool half = w == 501 && h == 2;
    check(landscape && portrait && small && half, "actions: resize by the long side or a percentage, never larger");
    check(outputStem(L"photo", *byId(L"compress"), 0) == L"photo-min" && outputStem(L"photo", *byId(L"resize"), 1920) == L"photo-1920px" && outputStem(L"photo", *byId(L"resize"), -50) == L"photo-50%" &&
              outputStem(L"photo", *byId(L"convert.png"), 0) == L"photo",
          "actions: output names of Compress and Resize");
    check(sizeText(980, false) == L"980 B" && sizeText(12400000, false) == L"11.8 MB" && sizeText(12400000, true) == L"11,8 МБ" && sizeText(150ull << 20, false) == L"150 MB",
          "actions: sizes in both languages");
    check(estimateTotal(1000, 250, 8000) == 2000 && estimateTotal(0, 0, 500) == 500, "actions: the estimate scales the sample");
    check(budgetBytes(16ull << 30, 0) == 2ull << 30 && budgetBytes(4ull << 30, 0) == 1ull << 30 && budgetBytes(16ull << 30, 300) == 300ull << 20 && budgetBytes(0, 0) == 64ull << 20,
          "actions: memory budget min(25% free, 2 GB, memoryMb)");
    check(admit(0, 5ull << 30, 1ull << 30, 0) && !admit(900, 200, 1000, 1) && admit(700, 300, 1000, 2), "actions: a job waits for the budget, one too large runs alone");
    check(workerCount(16, 200) == 4 && workerCount(4, 200) == 2 && workerCount(1, 200) == 1 && workerCount(16, 2) == 2 && workerCount(16, 0) == 1, "actions: min(cores/2, 4) workers");
    check(availableActions({}).empty() && availableActions({FileKind::Png, FileKind::Unknown}).empty() && availableActions({FileKind::WebP}).empty(),
          "actions: nothing for an empty selection or a file that cannot be read");
    check(convertByExtension(L"jpg") && convertByExtension(L".JPEG") == convertByExtension(L"jpg") && convertByExtension(L"tif") == convertByExtension(L"tiff") && convertByExtension(L"png") &&
              convertByExtension(L"bmp") && !convertByExtension(L"gif") && !convertByExtension(L""),
          "actions: --convert extension names");
    std::set<std::wstring> taken;
    auto exists = [&](const std::wstring& n) { return taken.count(n) > 0; };
    check(planOutputName(L"photo", L".jpg", exists) == L"photo.jpg", "actions: free name is used as is");
    taken = {L"photo.jpg"};
    check(planOutputName(L"photo", L".jpg", exists) == L"photo (2).jpg", "actions: a taken name gets (2)");
    taken = {L"photo.jpg", L"photo (2).jpg"};
    check(planOutputName(L"photo", L".jpg", exists) == L"photo (3).jpg" && planOutputName(L"photo", L".jpg", exists, 4) == L"photo (4).jpg", "actions: then (3)");
    check(stemOf(L"a.b.png") == L"a.b" && stemOf(L".hidden") == L".hidden" && stemOf(L"noext") == L"noext" && leafOf(L"C:\\a\\b.png") == L"b.png" && candidateName(L"x", L".png", 1) == L"x.png",
          "actions: stems and leaves");
    check(canMove(JobState::Queued, JobState::Running) && canMove(JobState::Running, JobState::Done) && canMove(JobState::Running, JobState::Cancelling) && canMove(JobState::Cancelling, JobState::Cancelled) &&
              !canMove(JobState::Done, JobState::Running) && !canMove(JobState::Failed, JobState::Done) && !canMove(JobState::Queued, JobState::Done) && finished(JobState::Skipped) && !finished(JobState::Cancelling),
          "actions: job states move forward only");
    check(estimateBytes(1000, 1000) == 10000000ull && !tooLarge(8000, 8000) && tooLarge(16000, 16000) && tooLarge(0, 5) && !tooLarge(10000, 10000),
          "actions: pixel estimate w*h*4*2.5 and the 1 GB refusal");
    auto blob = joinList({L"C:\\a.png", L"", L"D:\\тест картинка.png"});
    auto back = splitList(blob);
    check(back.size() == 2 && back[0] == L"C:\\a.png" && back[1] == L"D:\\тест картинка.png" && splitList(L"").empty() && splitList(std::wstring(3, L'\0')).empty(), "actions: the pipe list round-trips");
    check(countText(1, true, false) == L"1 image" && countText(20, true, false) == L"20 images" && countText(1, true, true) == L"1 изображение" && countText(3, true, true) == L"3 изображения" &&
              countText(11, true, true) == L"11 изображений" && countText(21, true, true) == L"21 изображение" && countText(2, false, false) == L"2 files",
          "actions: counts in both languages");
}
