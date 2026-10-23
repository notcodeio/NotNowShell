#pragma once
// Unit checks for actions_model.hpp (Shellarchy Actions, stage 0).
#include "../src/actions_model.hpp"
#include "../src/actions_rename.hpp"
#include "../src/actions_pdf.hpp"
#include "../src/actions_clean.hpp"
#include <set>

template <class Check> void runActionsTests(Check check) {
    using namespace actions;
    auto kind = [](const char* bytes, size_t n) { return detectKind((const unsigned char*)bytes, n); };
    check(kind("\x89PNG\r\n\x1a\n\0\0", 10) == FileKind::Png && kind("\xFF\xD8\xFF\xE0", 4) == FileKind::Jpeg && kind("GIF89a", 6) == FileKind::Gif && kind("GIF87a", 6) == FileKind::Gif &&
              kind("BM\0\0\0\0\0\0\0\0\0\0\0\0", 14) == FileKind::Bmp && kind("II*\0", 4) == FileKind::Tiff && kind("MM\0*", 4) == FileKind::Tiff &&
              kind("RIFF\0\0\0\0WEBPVP8 ", 16) == FileKind::WebP,
          "actions: file kind by magic bytes");
    check(kind("RIFF\0\0\0\0WAVEfmt ", 16) == FileKind::Unknown && kind("PK\3\4", 4) == FileKind::Zip && kind("PK\3", 3) == FileKind::Unknown && kind("", 0) == FileKind::Unknown &&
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
    check(ids(availableActions({FileKind::Png})) == L"convert.jpeg convert.webp convert.bmp convert.tiff compress resize pdf zip pack.7z pack.targz clean ocr qr inspect rename ", "actions: a PNG selection does not offer PNG");
    check(ids(availableActions({FileKind::Png, FileKind::Png, FileKind::Png})) == L"convert.jpeg convert.webp convert.bmp convert.tiff compress resize pdf zip pack.7z pack.targz clean ocr qr inspect organize rename ", "actions: three PNGs: still no PNG");
    check(ids(availableActions({FileKind::Png, FileKind::Jpeg})) == L"convert.png convert.jpeg convert.webp convert.bmp convert.tiff compress resize pdf zip pack.7z pack.targz clean ocr qr inspect organize rename ", "actions: a mixed selection offers every target");
    check(ids(availableActions({FileKind::Jpeg})) == L"convert.png convert.webp convert.bmp convert.tiff compress resize pdf zip pack.7z pack.targz clean ocr qr inspect rename ", "actions: a JPEG selection does not offer JPEG");
    check(ids(availableActions({FileKind::Png, FileKind::Gif})) == L"convert.png convert.jpeg convert.webp convert.bmp convert.tiff resize pdf zip pack.7z pack.targz ocr qr inspect organize rename ", "actions: GIF in the selection: no Compress");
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
    check(availableActions({}).empty() && ids(availableActions({FileKind::Png, FileKind::Unknown})) == L"zip pack.7z pack.targz inspect organize rename " && ids(availableActions({FileKind::WebP})) == L"zip pack.7z pack.targz inspect rename ",
          "actions: nothing for an empty selection; a file that cannot be read only gets Rename");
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
    {
        auto none = [](const std::wstring&) { return false; };
        auto plan = [&](std::vector<std::wstring> p, RenameSpec s, std::function<bool(const std::wstring&)> e = nullptr) { return planRename(p, s, e ? e : none); };
        RenameSpec s;
        s.tmpl = L"trip_{n:3}";
        auto a = plan({L"C:\\p\\a.JPG", L"C:\\p\\b.png"}, s);
        check(a[0].to == L"C:\\p\\trip_001.JPG" && a[1].to == L"C:\\p\\trip_002.png" && renameStartable(a), "rename: template with a padded counter keeps the extension");
        s.tmpl = L"{name}-x";
        s.find = L"(\\d+)";
        s.replace = L"<$1>";
        check(plan({L"C:\\p\\img12.png"}, s)[0].status == RenameStatus::Invalid, "rename: a name with < > is refused");
        s.replace = L"_$1";
        check(plan({L"C:\\p\\img12.png"}, s)[0].to == L"C:\\p\\img_12-x.png", "rename: regular expression with a group, then the template");
        s.find = L"(";
        check(plan({L"C:\\p\\a.png"}, s)[0].status == RenameStatus::BadPattern && !renameStartable(plan({L"C:\\p\\a.png"}, s)), "rename: a broken pattern blocks the start");
        s = RenameSpec();
        check(plan({L"C:\\p\\a.png"}, s)[0].status == RenameStatus::Same && !renameStartable(plan({L"C:\\p\\a.png"}, s)), "rename: nothing to change is not startable");
        s.tmpl = L"same";
        auto d = plan({L"C:\\p\\a.png", L"C:\\p\\A.PNG"}, s);
        check(d[0].status == RenameStatus::Ok && d[1].status == RenameStatus::Duplicate && !renameStartable(d), "rename: two files to one name (case-insensitive) is refused");
        s.tmpl = L"b";
        auto ex = [](const std::wstring& p) { return p == L"C:\\p\\b.png"; };
        check(plan({L"C:\\p\\a.png"}, s, ex)[0].status == RenameStatus::Exists, "rename: a name taken by another file is refused");
        s.tmpl = L"{n}";
        s.start = 2;
        auto shift = plan({L"C:\\p\\1.png", L"C:\\p\\2.png"}, s, [](const std::wstring& p) { return p == L"C:\\p\\1.png" || p == L"C:\\p\\2.png"; });
        check(shift[0].to == L"C:\\p\\2.png" && shift[1].to == L"C:\\p\\3.png" && renameStartable(shift), "rename: a name freed by the same batch is allowed");
        check(!validFileName(L"a:b") && !validFileName(L"con.txt") && !validFileName(L"x.") && !validFileName(L"") && validFileName(L"com10.txt") && !validFileName(L"LPT1.png") && validFileName(L"фото 1.png"),
              "rename: valid Windows file names");
        check(applyTemplate(L"{name}{x}{n:2}{", L"a", 5) == L"a{x}05{" && applyTemplate(L"{n:0}", L"a", 5) == L"5", "rename: unknown braces stay as typed");
        auto pins = arrange(availableActions({FileKind::Png}), [](const Action& x) { return std::wstring(x.id) == L"compress" ? Pin::Favorite : std::wstring(x.id) == L"convert.jpeg" ? Pin::Hidden : Pin::Normal; });
        check(pins.size() == 14 && std::wstring(pins[0]->id) == L"compress" && std::wstring(pins[1]->id) == L"convert.webp", "actions: favorites first, hidden left out");
        HistoryEntry h;
        h.when = 1700000000;
        h.id = L"compress";
        h.count = 20;
        h.ok = 19;
        h.failed = 1;
        h.first = L"фото 1.png";
        HistoryEntry back;
        check(parseHistoryLine(historyLine(h), back) && back.id == L"compress" && back.ok == 19 && back.first == h.first && !parseHistoryLine(L"x\ty", back) && !parseHistoryLine(L"", back),
              "actions: history line round-trips");
        std::vector<HistoryEntry> hist;
        for (int i = 0; i < 60; ++i) {
            h.count = i;
            hist = addHistory(hist, h);
        }
        check(hist.size() == HistoryLimit && hist[0].count == 59, "actions: history keeps the last 50, newest first");
    }
    {
        using namespace actionspdf;
        auto chunk = [](const char* type, std::vector<uint8_t> body) {
            std::vector<uint8_t> c = {0, 0, 0, (uint8_t)body.size(), (uint8_t)type[0], (uint8_t)type[1], (uint8_t)type[2], (uint8_t)type[3]};
            c.insert(c.end(), body.begin(), body.end());
            c.insert(c.end(), {0, 0, 0, 0});
            return c;
        };
        std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        for (auto part : {chunk("IHDR", {0, 0, 0, 5, 0, 0, 0, 3, 8, 2, 0, 0, 0}), chunk("IDAT", {1, 2}), chunk("IDAT", {3}), chunk("IEND", {})}) png.insert(png.end(), part.begin(), part.end());
        Image a, b;
        check(parsePng(png, a) && a.w == 5 && a.h == 3 && !a.jpeg && a.data == std::vector<uint8_t>({1, 2, 3}), "actions pdf: PNG size and joined IDAT data");
        std::vector<uint8_t> rgba = png;
        rgba[8 + 8 + 9] = 6; // colour type 6: not RGB
        std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE0, 0, 4, 'J', 'F', 0xFF, 0xC0, 0, 17, 8, 0, 7, 0, 9, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
        check(!parsePng(rgba, a) && !parsePng({1, 2, 3}, a) && parseJpeg(jpeg, b) && b.w == 9 && b.h == 7 && b.jpeg && !parseJpeg({0xFF, 0xD8}, a),
              "actions pdf: JPEG size from its frame header; other PNG types and junk are refused");
        std::string out;
        Writer pdf([&](const void* p, size_t n) { out.append((const char*)p, n); return true; });
        check(pdf.begin() && pdf.addPage(a) && pdf.addPage(b) && pdf.finish() && pdf.pages() == 2 && pdf.size() == out.size(), "actions pdf: two pages written");
        bool sound = out.compare(0, 5, "%PDF-") == 0 && out.compare(out.size() - 6, 6, "%%EOF\n") == 0;
        size_t start = out.rfind("startxref\n"), table = std::strtoull(out.c_str() + start + 10, nullptr, 10);
        sound = sound && out.compare(table, 4, "xref") == 0;
        const char* line = out.c_str() + out.find('\n', out.find('\n', table) + 1) + 1 + 20; // skip the free entry
        for (int id = 1; id <= 8; ++id, line += 20) {
            size_t at = std::strtoull(line, nullptr, 10);
            sound = sound && out.compare(at, std::to_string(id).size() + 6, std::to_string(id) + " 0 obj") == 0;
        }
        check(sound && out.find("/Count 2") != std::string::npos && out.find("/DCTDecode") != std::string::npos && out.find("/Predictor 15") != std::string::npos, "actions pdf: every xref entry points at its object");
    }
    {
        auto ids2 = [](const std::vector<const Action*>& v) {
            std::wstring s;
            for (auto* a : v) s += std::wstring(a->id) + L" ";
            return s;
        };
        check(detectKind((const unsigned char*)"%PDF-1.7", 8) == FileKind::Pdf && kindFromExtension(L"a.PDF") == FileKind::Pdf && !readable(FileKind::Pdf), "actions pdf: a PDF is recognised and is not a picture");
        check(ids2(availableActions({FileKind::Pdf})) == L"pdf.extract pdf.split zip pack.7z pack.targz inspect rename " && ids2(availableActions({FileKind::Pdf, FileKind::Pdf})) == L"pdf.merge pdf.extract pdf.split zip pack.7z pack.targz inspect organize rename " &&
                  ids2(availableActions({FileKind::Pdf, FileKind::Png})) == L"zip pack.7z pack.targz inspect organize rename ",
              "actions pdf: Merge needs two PDFs; a PDF mixed with a picture only gets Rename");
        auto pages = [](const wchar_t* text, int total) {
            std::vector<int> out;
            std::wstring s;
            if (resolvePages(parsePageRanges(text), total, out))
                for (int p : out) s += std::to_wstring(p) + L",";
            return s;
        };
        check(pages(L"1-3, 5", 9) == L"1,2,3,5," && pages(L"8-", 10) == L"8,9,10," && pages(L"2;1 , 2", 3) == L"2,1,2," && pages(L" 7 ", 7) == L"7,", "actions pdf: page lists");
        check(pages(L"", 5).empty() && pages(L"0", 5).empty() && pages(L"3-1", 5).empty() && pages(L"a", 5).empty() && pages(L"-3", 5).empty() && pages(L"6", 5).empty() && pages(L"4-6", 5).empty() &&
                  !parsePageRanges(L"1-3,x").ok && parsePageRanges(L"1-").ok,
              "actions pdf: bad page lists are refused, a list past the last page does not resolve");
    }
    {
        auto ids3 = [](const std::vector<const Action*>& v) {
            std::wstring s;
            for (auto* a : v) s += std::wstring(a->id) + L" ";
            return s;
        };
        check(detectKind((const unsigned char*)"PK\x03\x04xxxx", 8) == FileKind::Zip && detectKind((const unsigned char*)"PK\x05\x06xxxx", 8) == FileKind::Zip && kindFromExtension(L"a.ZIP") == FileKind::Zip,
              "actions zip: a ZIP is recognised by its first bytes");
        check(ids3(availableActions({FileKind::Zip})) == L"zip zip.extract pack.7z pack.targz inspect rename " && ids3(availableActions({FileKind::Zip, FileKind::Zip})) == L"zip zip.extract pack.7z pack.targz inspect organize rename " &&
                  ids3(availableActions({FileKind::Zip, FileKind::Pdf})) == L"zip pack.7z pack.targz inspect organize rename ",
              "actions zip: Extract needs ZIPs only, Add to ZIP takes any files");
        check(detectKind((const unsigned char*)"7z\xBC\xAF\x27\x1C\0\4", 8) == FileKind::Archive && detectKind((const unsigned char*)"Rar!\x1A\x07\1\0", 8) == FileKind::Archive && detectKind((const unsigned char*)"\x1F\x8B\x08\0", 4) == FileKind::Archive &&
                  detectKind((const unsigned char*)"BZh9", 4) == FileKind::Archive && detectKind((const unsigned char*)"BZhx", 4) == FileKind::Unknown && kindFromExtension(L"a.TAR") == FileKind::Archive && kindFromExtension(L"a.tar.gz") == FileKind::Archive &&
                  kindFromExtension(L"a.7z") == FileKind::Archive,
              "actions tar: 7z, RAR, gzip, bzip2 by bytes; tar family by extension");
        check(ids3(availableActions({FileKind::Archive})) == L"zip pack.7z pack.targz archive.extract inspect rename " && ids3(availableActions({FileKind::Archive, FileKind::Zip})) == L"zip pack.7z pack.targz inspect organize rename " &&
                  ids3(availableActions({FileKind::Archive}, false)) == L"zip inspect rename " && availableActions({FileKind::Archive}, false).size() == 3,
              "actions tar: Extract archive needs archives only; without Windows tar.exe the 7z/TAR actions are not offered");
        auto safe = [](const wchar_t* raw) {
            std::wstring out;
            bool folder = false;
            return safeEntryPath(raw, out, folder) ? out + (folder ? L"|dir" : L"") : std::wstring(L"!");
        };
        check(safe(L"a.txt") == L"a.txt" && safe(L"dir/sub/b.txt") == L"dir\\sub\\b.txt" && safe(L"dir/") == L"dir|dir" && safe(L"./x//y.txt") == L"x\\y.txt" && safe(L"Папка/файл.txt") == L"Папка\\файл.txt",
              "actions zip: ordinary entry names pass");
        check(safe(L"../evil.txt") == L"!" && safe(L"a/../../evil.txt") == L"!" && safe(L"/abs.txt") == L"!" && safe(L"\\abs.txt") == L"!" && safe(L"C:/x.txt") == L"!" && safe(L"a/b:stream") == L"!" &&
                  safe(L"nul") == L"!" && safe(L"dir/COM1.txt") == L"!" && safe(L"a/b.") == L"!" && safe(L"bad|name") == L"!" && safe(L"") == L"!" && safe(L"..\\..\\x") == L"!",
              "actions zip: unsafe entry names are refused (zip slip, drives, streams, device names)");
        check(!zipBomb(1 << 20, 100ull << 20) && !zipBomb(10ull << 20, 5ull << 30) && zipBomb(1 << 20, 2ull << 30) && zipBomb(100ull << 30, 17ull << 30), "actions zip: bomb limits");
    }
    {
        using namespace actionsclean;
        auto sha = [](const std::string& s) { Sha256 h; h.update(s.data(), s.size()); return h.hex(); };
        check(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" && sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" &&
                  sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
              "actions inspect: SHA-256 known vectors");
        std::string million(1000000, 'a');
        Sha256 pieces;
        for (size_t at = 0; at < million.size(); at += 777) pieces.update(million.data() + at, std::min<size_t>(777, million.size() - at));
        check(pieces.hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "actions inspect: SHA-256 of a million 'a' fed in odd pieces");
        // a big-endian Exif: Make "Canon", Orientation 6, a GPS IFD with a latitude
        std::vector<uint8_t> tiff;
        auto p16 = [&](unsigned v) { tiff.push_back((uint8_t)(v >> 8)), tiff.push_back((uint8_t)v); };
        auto p32 = [&](uint32_t v) { p16(v >> 16), p16(v & 0xFFFF); };
        tiff = {'M', 'M'};
        p16(42), p32(8), p16(3);
        p16(0x010F), p16(2), p32(6), p32(50);
        p16(0x0112), p16(3), p32(1), p16(6), p16(0);
        p16(0x8825), p16(4), p32(1), p32(56);
        p32(0);
        for (char c : std::string("Canon")) tiff.push_back((uint8_t)c);
        tiff.push_back(0);
        p16(1), p16(2), p16(5), p32(3), p32(0), p32(0);
        auto exif = readExif(tiff.data(), tiff.size());
        check(exif.valid && exif.make == "Canon" && exif.orientation == 6 && exif.gps && readExif(tiff.data(), 5).valid == false, "actions clean: Exif make, orientation and GPS are read");
        // a JPEG: SOI, JFIF, Exif, XMP-like APP1, comment, ICC profile, quantisation table, SOF, scan, end
        auto seg = [](uint8_t marker, const std::string& body) {
            std::vector<uint8_t> s{0xFF, marker, (uint8_t)((body.size() + 2) >> 8), (uint8_t)(body.size() + 2)};
            s.insert(s.end(), body.begin(), body.end());
            return s;
        };
        std::vector<uint8_t> jpeg{0xFF, 0xD8};
        auto add = [&](const std::vector<uint8_t>& v) { jpeg.insert(jpeg.end(), v.begin(), v.end()); };
        add(seg(0xE0, std::string("JFIF\0\1\1\0\0\1\0\1\0\0", 14)));
        add(seg(0xE1, std::string("Exif\0\0", 6) + std::string(tiff.begin(), tiff.end())));
        add(seg(0xE1, "http://ns.adobe.com/xap/1.0/ <x:xmpmeta/>"));
        add(seg(0xFE, "made by someone"));
        add(seg(0xE2, std::string("ICC_PROFILE\0\1\1", 14) + "profile-bytes"));
        add(seg(0xDB, std::string(65, '\3')));
        add(seg(0xC0, std::string("\x08\x00\x10\x00\x20\x03\x01\x11\x00\x02\x11\x01\x03\x11\x01", 15)));
        std::vector<uint8_t> scan{0xFF, 0xDA, 0, 8, 3, 1, 0, 0, 0x3F, 0, 0x12, 0x34, 0xFF, 0x00, 0x56, 0xFF, 0xD9};
        add(scan);
        std::vector<uint8_t> clean;
        Exif found;
        bool ok = stripJpeg(jpeg, clean, found);
        Exif again;
        uint32_t w = 0, h = 0;
        bool reread = jpegInfo(clean.data(), clean.size(), again, w, h);
        auto has = [](const std::vector<uint8_t>& v, const std::string& s) { return std::search(v.begin(), v.end(), s.begin(), s.end()) != v.end(); };
        check(ok && found.gps && found.make == "Canon" && clean.size() < jpeg.size() && !has(clean, "xmpmeta") && !has(clean, "made by someone") && !has(clean, "Canon") && has(clean, "JFIF") && has(clean, "profile-bytes"),
              "actions clean: a JPEG loses Exif/XMP/comment, keeps JFIF and the colour profile");
        check(reread && again.valid && again.orientation == 6 && !again.gps && again.make.empty() && w == 32 && h == 16 && std::equal(scan.begin(), scan.end(), clean.end() - scan.size()),
              "actions clean: only the orientation is written back, the scan is bit-identical, the picture size is read");
        std::vector<uint8_t> twice;
        Exif none;
        check(stripJpeg(clean, twice, none) && twice == clean && !stripJpeg(std::vector<uint8_t>{1, 2, 3, 4, 5}, twice, none), "actions clean: cleaning a clean JPEG changes nothing; a non-JPEG is refused");
        // a PNG with a text chunk, eXIf and tIME between the real chunks
        std::vector<uint8_t> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        auto chunk = [&](const char* type, const std::string& body) {
            uint32_t n = (uint32_t)body.size();
            for (int i = 3; i >= 0; --i) png.push_back((uint8_t)(n >> (8 * i)));
            png.insert(png.end(), type, type + 4);
            png.insert(png.end(), body.begin(), body.end());
            png.insert(png.end(), {0xAA, 0xBB, 0xCC, 0xDD}); // the CRC is only copied
        };
        chunk("IHDR", std::string("\0\0\0\x05\0\0\0\x07\x08\x02\0\0\0", 13));
        chunk("tEXt", "Author someone");
        chunk("eXIf", std::string(tiff.begin(), tiff.end()));
        chunk("tIME", std::string(7, '\1'));
        chunk("IDAT", "pixels");
        chunk("IEND", "");
        std::vector<uint8_t> pngClean;
        Exif pngFound;
        uint32_t pw = 0, ph = 0;
        check(stripPng(png, pngClean, pngFound) && pngFound.gps && !has(pngClean, "someone") && !has(pngClean, "eXIf") && !has(pngClean, "tIME") && has(pngClean, "pixels") && has(pngClean, "IHDR") &&
                  pngClean.size() < png.size() && pngSize(pngClean.data(), pngClean.size(), pw, ph) && pw == 5 && ph == 7,
              "actions clean: a PNG loses text, Exif and time chunks and keeps the pixels");
    }
    {
        auto ticks = [](uint64_t unix) { return (unix + 11644473600ull) * 10000000ull; };
        auto month = [&](uint64_t unix) { return organizeFolder(1, L"x", ticks(unix), false); };
        check(month(1715904000) == L"2024-05" && month(946684800) == L"2000-01" && month(946598400) == L"1999-12" && month(951782400) == L"2000-02" && month(951868800) == L"2000-03" && month(1709164800) == L"2024-02" &&
                  month(1709251200) == L"2024-03" && month(1709337600) == L"2024-03",
              "actions organize: month folders from FILETIME (leap days, year ends)");
        check(organizeFolder(0, L"a.JPG", 0, false) == L"Pictures" && organizeFolder(0, L"a.mp3", 0, true) == L"Аудио" && organizeFolder(0, L"a.xyz", 0, false) == L"Other" && organizeFolder(0, L"noext", 0, false) == L"Other" &&
                  organizeFolder(0, L"setup.exe", 0, false) == L"Programs" && organizeFolder(0, L"a.tar.gz", 0, false) == L"Archives" && organizeFolder(2, L"photo.jpeg", 0, false) == L"JPEG" &&
                  organizeFolder(2, L"README", 0, false) == L"No extension" && organizeFolder(2, L"a. ", 0, true) == L"Без расширения" && organizeFolder(2, L".gitignore", 0, false) == L"No extension",
              "actions organize: folders by kind and by extension");
        auto counts = organizeCounts(0, {L"a.png", L"b.jpg", L"c.PDF", L"d.png", L"e.zzz"}, {}, false);
        check(counts.size() == 3 && counts[0].folder == L"Pictures" && counts[0].count == 3 && counts[1].count == 1 && organizeCounts(2, {L"a.png", L"b.PNG"}, {}, false).size() == 1,
              "actions organize: the preview counts folders, biggest first, case-insensitively");
        check(byId(L"organize") && ids(availableActions({FileKind::Png})).find(L"organize") == std::wstring::npos && ids(availableActions({FileKind::Png, FileKind::Png})).find(L"organize") != std::wstring::npos,
              "actions organize: offered for two files or more");
    }
    {
        auto range = [](const wchar_t* text) {
            auto r = parseTimeRange(text);
            return r.ok ? std::to_wstring(r.startMs) + L"," + std::to_wstring(r.endMs) : std::wstring(L"!");
        };
        check(range(L"0:10-0:25") == L"10000,25000" && range(L"10-25") == L"10000,25000" && range(L" 1:02:03.5 - ") == L"3723500,-1" && range(L"-30") == L"0,30000" && range(L"0.5-1,25") == L"500,1250" &&
                  range(L"1:30-") == L"90000,-1",
              "actions video: time ranges (minutes:seconds, fractions, open ends)");
        check(range(L"") == L"!" && range(L"10") == L"!" && range(L"25-10") == L"!" && range(L"5-5") == L"!" && range(L"a-b") == L"!" && range(L"-") == L"!" && range(L"1:2:3:4-9") == L"!" && range(L"1..5-9") == L"!",
              "actions video: bad ranges are refused");
        auto kindOf = [](const char* bytes, size_t n) { return detectKind((const unsigned char*)bytes, n); };
        check(kindOf("\0\0\0\x18" "ftypmp42xxxx", 16) == FileKind::Video && kindOf("\0\0\0\x18" "ftypheic", 16) == FileKind::Unknown && kindOf("\0\0\0\x18" "ftypavif", 16) == FileKind::Unknown &&
                  kindOf("\x1A\x45\xDF\xA3xxxx", 8) == FileKind::Video && kindOf("RIFF\0\0\0\0AVI LIST", 16) == FileKind::Video && kindFromExtension(L"a.MKV") == FileKind::Video,
              "actions video: video containers by bytes, HEIC/AVIF pictures are not video");
        auto ids4 = [](const std::vector<const Action*>& v) {
            std::wstring s;
            for (auto* a : v) s += std::wstring(a->id) + L" ";
            return s;
        };
        check(ids4(availableActions({FileKind::Video})) == L"zip pack.7z pack.targz inspect video.mp4 video.audio video.trim rename " && ids4(availableActions({FileKind::Video}, true, false)).find(L"video.") == std::wstring::npos &&
                  ids4(availableActions({FileKind::Video, FileKind::Png})).find(L"video.") == std::wstring::npos,
              "actions video: offered for videos only, and only when Media Foundation exists");
    }
    check(countText(1, true, false) == L"1 image" && countText(20, true, false) == L"20 images" && countText(1, true, true) == L"1 изображение" && countText(3, true, true) == L"3 изображения" &&
              countText(11, true, true) == L"11 изображений" && countText(21, true, true) == L"21 изображение" && countText(2, false, false) == L"2 files",
          "actions: counts in both languages");
}
