#pragma once
// Unit checks for archive_read.hpp (deflate, archive lists, the text of packed documents).
#include "../src/archive_read.hpp"

namespace archive_test {
inline const std::vector<uint8_t> hello = {0xCB,0x48,0xCD,0xC9,0xC9,0x57,0xC8,0xC0,0x47,0x02,0x00}; // raw deflate of "hello hello hello hello hello hello"
inline const std::vector<uint8_t> text2000 = {0xED,0xCE,0x0B,0x09,0x00,0x51,0x08,0x04,0xC0,0x2A,0x56,0x13,0x5C,0x50,0x90,0x15,0xFC,0xF4,0xBF,0x04,0xD7,0xE0,0x4D,0x82,0x81,0x33,0xE8,0x98,0xDA,0xAD,0xD9,0x16,0x4A,0xAF,0x87,0x6A,0xB8,0xDA,0xC8,0x98,0x36,0xAB,0xD8,0x95,0x3E,0x9E,0x65,0x12,0x21,0x16,0xD7,0xDE,0x17,0x39,0xE4,0x24,0x61,0x6D,0xE0,0xB9,0x88,0x9F,0x6C,0x5A,0xAE,0xA0,0x67,0x1A,0xA3,0x97,0xA7,0xB3,0xE6,0x6E,0xEB,0x85,0x43,0xB9,0x66,0x77,0x6A,0xC7,0x62,0xA3,0xEB,0xCC,0xAE,0x8C,0xBA,0x4A,0x0B,0x64,0x22,0x52,0x4A,0x4B,0x92,0x7B,0xB7,0xBC,0x89,0x8A,0x39,0x51,0x40,0x05,0x2F,0xFA,0xA2,0x2F,0xFA,0xA2,0x2F,0xFA,0xA2,0x2F,0xFA,0x17,0xFD,0x00}; // raw deflate of the generated 2000 bytes below
inline std::vector<uint8_t> generated() {
    const char* alphabet = "etaoin shrdlu";
    std::vector<uint8_t> v(2000);
    for (int i = 0; i < 2000; ++i) v[(size_t)i] = (uint8_t)alphabet[((long long)i * i + 7 * i + i / 13) % 13];
    return v;
}
inline void put16(std::vector<uint8_t>& b, unsigned v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
inline void put32(std::vector<uint8_t>& b, uint32_t v) { put16(b, v & 0xFFFF); put16(b, v >> 16); }
inline void put64(std::vector<uint8_t>& b, uint64_t v) { put32(b, (uint32_t)v); put32(b, (uint32_t)(v >> 32)); }
inline void putText(std::vector<uint8_t>& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }
struct Entry {
    std::string name, data;
    bool deflated = false;
    std::vector<uint8_t> packed; // when deflated
};
inline std::vector<uint8_t> makeZip(const std::vector<Entry>& entries) {
    std::vector<uint8_t> out, central;
    for (auto& e : entries) {
        uint32_t offset = (uint32_t)out.size();
        size_t packedSize = e.deflated ? e.packed.size() : e.data.size();
        put32(out, 0x04034B50); put16(out, 20); put16(out, 0x0800); put16(out, e.deflated ? 8 : 0); put32(out, 0); put32(out, 0);
        put32(out, (uint32_t)packedSize); put32(out, (uint32_t)e.data.size()); put16(out, (unsigned)e.name.size()); put16(out, 0);
        putText(out, e.name);
        if (e.deflated) out.insert(out.end(), e.packed.begin(), e.packed.end()); else putText(out, e.data);
        put32(central, 0x02014B50); put16(central, 20); put16(central, 20); put16(central, 0x0800); put16(central, e.deflated ? 8 : 0); put32(central, 0); put32(central, 0);
        put32(central, (uint32_t)packedSize); put32(central, (uint32_t)e.data.size()); put16(central, (unsigned)e.name.size()); put16(central, 0); put16(central, 0);
        put16(central, 0); put16(central, 0); put32(central, 0); put32(central, offset);
        putText(central, e.name);
    }
    uint32_t directoryAt = (uint32_t)out.size();
    out.insert(out.end(), central.begin(), central.end());
    put32(out, 0x06054B50); put16(out, 0); put16(out, 0); put16(out, (unsigned)entries.size()); put16(out, (unsigned)entries.size());
    put32(out, (uint32_t)central.size()); put32(out, directoryAt); put16(out, 0);
    return out;
}
inline archive::Source sourceOf(const std::vector<uint8_t>& bytes) {
    archive::Source s;
    s.size = bytes.size();
    s.read = [&bytes](uint64_t at, uint8_t* buffer, size_t count) {
        if (at + count > bytes.size()) return false;
        memcpy(buffer, bytes.data() + at, count);
        return true;
    };
    return s;
}
inline void tarHeader(std::vector<uint8_t>& out, const std::string& name, uint64_t size, char type, const std::string& prefix = "") {
    uint8_t block[512] = {};
    memcpy(block, name.data(), std::min<size_t>(name.size(), 100));
    snprintf((char*)block + 124, 12, "%011llo", (unsigned long long)size);
    block[156] = (uint8_t)type;
    memcpy(block + 257, "ustar", 5);
    memcpy(block + 345, prefix.data(), std::min<size_t>(prefix.size(), 155));
    memset(block + 148, ' ', 8);
    unsigned sum = 0;
    for (int i = 0; i < 512; ++i) sum += block[i];
    snprintf((char*)block + 148, 8, "%06o", sum);
    block[154] = 0;
    block[155] = ' ';
    out.insert(out.end(), block, block + 512);
}
inline void tarData(std::vector<uint8_t>& out, const std::string& data) {
    out.insert(out.end(), data.begin(), data.end());
    out.insert(out.end(), (512 - data.size() % 512) % 512, 0);
}
} // namespace archive_test

template <class Check> void runArchiveTests(Check check) {
    using namespace archive;
    using namespace archive_test;
    std::vector<uint8_t> out;
    check(inflate(hello.data(), hello.size(), 1000, out) && std::string(out.begin(), out.end()) == "hello hello hello hello hello hello", "archive: inflate of a fixed-Huffman block");
    auto expected = generated();
    check(inflate(text2000.data(), text2000.size(), 100000, out) && out == expected, "archive: inflate of a dynamic-Huffman block with back references");
    check(inflate(text2000.data(), text2000.size(), 37, out) && out.size() == 37 && std::equal(out.begin(), out.end(), expected.begin()), "archive: the output limit stops quietly");
    const uint8_t stored[] = {0x01, 0x05, 0x00, 0xFA, 0xFF, 'h', 'e', 'l', 'l', 'o'};
    check(inflate(stored, sizeof(stored), 100, out) && std::string(out.begin(), out.end()) == "hello", "archive: a stored block");
    const uint8_t badStored[] = {0x01, 0x05, 0x00, 0xFB, 0xFF, 'h', 'e', 'l', 'l', 'o'};
    check(!inflate(badStored, sizeof(badStored), 100, out), "archive: a stored block with a wrong length check is refused");
    auto broken = text2000;
    broken.resize(broken.size() / 2);
    check(!inflate(broken.data(), broken.size(), 100000, out), "archive: a truncated stream is refused");
    std::vector<uint8_t> noise(300);
    for (size_t i = 0; i < noise.size(); ++i) noise[i] = (uint8_t)(i * 37 + 11);
    inflate(noise.data(), noise.size(), 1000, out); // must simply return, whatever it says
    check(out.size() <= 1000, "archive: random bytes never run away");

    // ZIP
    Entry folder{"docs/", "", false, {}};
    Entry plain{"docs/readme.txt", "plain text", false, {}};
    Entry packed{"docs/hello.txt", "hello hello hello hello hello hello", true, hello};
    Entry unicode{"\xD0\x9F\xD0\xB0\xD0\xBF\xD0\xBA\xD0\xB0/\xD1\x84.txt", "x", false, {}};
    auto zip = makeZip({folder, plain, packed, unicode});
    std::vector<Item> items;
    check(listZip(sourceOf(zip), items) && items.size() == 4 && items[0].name == L"docs/" && items[0].directory && items[1].name == L"docs/readme.txt" && items[1].size == 10 &&
              !items[1].directory && items[2].method == 8 && items[2].size == 35 && items[3].name == L"Папка/ф.txt",
          "archive: zip file list, folders, sizes, methods and UTF-8 names");
    check(readZipEntry(sourceOf(zip), items[1], 100, out) && std::string(out.begin(), out.end()) == "plain text", "archive: a stored zip entry is read");
    check(readZipEntry(sourceOf(zip), items[2], 100, out) && std::string(out.begin(), out.end()) == "hello hello hello hello hello hello", "archive: a deflated zip entry is read");
    check(readZipEntry(sourceOf(zip), items[2], 5, out) && out.size() == 5, "archive: a zip entry read is limited");
    auto cut = zip;
    cut.resize(cut.size() - 10);
    check(!listZip(sourceOf(cut), items), "archive: a zip without its end record is refused");
    std::vector<uint8_t> empty;
    check(!listZip(sourceOf(empty), items), "archive: an empty file is no zip");

    // Office Open XML and OpenDocument
    std::string word = "<w:document><w:body><w:p><w:r><w:t>Hello</w:t></w:r></w:p><w:p><w:r><w:t>A &amp; B</w:t></w:r><w:tab/><w:r><w:t>x</w:t></w:r><w:br/><w:r><w:t>&#1055;</w:t></w:r></w:p></w:body></w:document>";
    auto docx = makeZip({{"[Content_Types].xml", "<x/>", false, {}}, {"word/document.xml", word, false, {}}});
    check(listZip(sourceOf(docx), items) && docxText(sourceOf(docx), items) == L"Hello\nA & B\tx\nП\n", "archive: the text of a Word document");
    auto odt = makeZip({{"content.xml", "<office:text><text:h>Title</text:h><text:p>one</text:p><text:p>two<text:line-break/>three</text:p></office:text>", false, {}}});
    check(listZip(sourceOf(odt), items) && odfText(sourceOf(odt), items) == L"Title\none\ntwo\nthree\n", "archive: the text of an OpenDocument file");
    auto pptx = makeZip({{"ppt/slides/slide10.xml", "<p:sld><a:p><a:r><a:t>Ten</a:t></a:r></a:p></p:sld>", false, {}}, {"ppt/slides/slide2.xml", "<p:sld><a:p><a:r><a:t>Two</a:t></a:r></a:p></p:sld>", false, {}}});
    listZip(sourceOf(pptx), items);
    auto slides = pptxText(sourceOf(pptx), items, false);
    check(slides.find(L"Slide 2") != std::wstring::npos && slides.find(L"Two") != std::wstring::npos && slides.find(L"Slide 10") != std::wstring::npos && slides.find(L"Slide 2") < slides.find(L"Slide 10"),
          "archive: slides in numeric order with their text");
    std::string shared = "<sst><si><t>Name</t></si><si><t>Qty</t></si><si><r><t>Ap</t></r><r><t>ple</t></r></si></sst>";
    std::string sheet = "<worksheet><sheetData><row r=\"1\"><c r=\"A1\" t=\"s\"><v>0</v></c><c r=\"B1\" t=\"s\"><v>1</v></c></row><row r=\"2\"><c r=\"A2\" t=\"s\"><v>2</v></c><c r=\"B2\"><v>5</v></c><c r=\"D2\" t=\"inlineStr\"><is><t>z</t></is></c></row></sheetData></worksheet>";
    auto xlsx = makeZip({{"xl/sharedStrings.xml", shared, false, {}}, {"xl/worksheets/sheet1.xml", sheet, false, {}}});
    listZip(sourceOf(xlsx), items);
    check(xlsxText(sourceOf(xlsx), items) == L"Name   Qty\nApple  5      z\n", "archive: a spreadsheet as aligned columns, shared and inline strings");
    check(xmlText(L"<a>x &lt;y&gt; &quot;q&quot; &#x41;&#66;</a>", {}) == L"x <y> \"q\" AB", "archive: xml entities are decoded");

    // TAR and GZIP
    std::vector<uint8_t> tar;
    tarHeader(tar, "dir/", 0, '5');
    tarHeader(tar, "dir/a.txt", 5, '0');
    tarData(tar, "hello");
    tarHeader(tar, "b.txt", 600, '0', "long/prefix");
    tarData(tar, std::string(600, 'x'));
    tar.insert(tar.end(), 1024, 0);
    check(listTar(sourceOf(tar), items) && items.size() == 3 && items[0].directory && items[1].name == L"dir/a.txt" && items[1].size == 5 && items[2].name == L"long/prefix/b.txt" && items[2].size == 600,
          "archive: tar list with a folder, sizes and a ustar prefix");
    auto badTar = tar;
    badTar[10] ^= 0x55;
    check(!listTar(sourceOf(badTar), items), "archive: a tar header with a wrong checksum is no tar");
    std::vector<uint8_t> gz = {0x1F, 0x8B, 8, 8, 0, 0, 0, 0, 0, 3, 'x', '.', 't', 'x', 't', 0};
    gz.insert(gz.end(), hello.begin(), hello.end());
    for (int i = 0; i < 8; ++i) gz.push_back(0);
    std::wstring original;
    check(gunzip(gz.data(), gz.size(), 100, out, &original) && std::string(out.begin(), out.end()) == "hello hello hello hello hello hello" && original == L"x.txt", "archive: gzip content and its stored name");
    check(!gunzip(noise.data(), noise.size(), 100, out), "archive: no gzip magic, no gzip");

    // RAR 5, RAR 4 and 7-Zip
    std::vector<uint8_t> rar5 = {'R', 'a', 'r', '!', 0x1A, 7, 1, 0};
    std::string name5 = "a/b.txt";
    std::vector<uint8_t> body5 = {2 /*type: file*/, 2 /*flags: data area*/, 3 /*data size*/, 0 /*file flags*/, 3 /*unpacked size*/, 0 /*attributes*/, 0 /*compression*/, 0 /*host os*/, (uint8_t)name5.size()};
    body5.insert(body5.end(), name5.begin(), name5.end());
    put32(rar5, 0); rar5.push_back((uint8_t)body5.size()); rar5.insert(rar5.end(), body5.begin(), body5.end()); rar5.insert(rar5.end(), {1, 2, 3});
    put32(rar5, 0); rar5.push_back(3); rar5.insert(rar5.end(), {5, 0, 0});
    check(listRar(sourceOf(rar5), items) && items.size() == 1 && items[0].name == L"a/b.txt" && items[0].size == 3, "archive: rar 5 file list");
    std::vector<uint8_t> rar4 = {'R', 'a', 'r', '!', 0x1A, 7, 0};
    std::string name4 = "old.txt";
    std::vector<uint8_t> h4;
    put16(h4, 0); h4.push_back(0x74); put16(h4, 0x8000); put16(h4, (unsigned)(32 + name4.size())); put32(h4, 4); put32(h4, 4); h4.push_back(2); put32(h4, 0); put32(h4, 0);
    h4.push_back(29); h4.push_back(0x30); put16(h4, (unsigned)name4.size()); put32(h4, 0); putText(h4, name4);
    rar4.insert(rar4.end(), h4.begin(), h4.end()); rar4.insert(rar4.end(), {9, 9, 9, 9});
    rar4.insert(rar4.end(), {0, 0, 0x7B, 0x00, 0x40, 7, 0});
    check(listRar(sourceOf(rar4), items) && items.size() == 1 && items[0].name == L"old.txt" && items[0].size == 4, "archive: rar 4 file list");
    std::vector<uint8_t> z7 = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C, 0, 4};
    std::vector<uint8_t> header7 = {0x01, 0x05, 2, 0x11};
    std::vector<uint8_t> names7 = {0};
    for (const char* n : {"a.txt", "b/c.txt"}) {
        for (const char* c = n; *c; ++c) { names7.push_back((uint8_t)*c); names7.push_back(0); }
        names7.push_back(0); names7.push_back(0);
    }
    header7.push_back((uint8_t)names7.size());
    header7.insert(header7.end(), names7.begin(), names7.end());
    header7.insert(header7.end(), {0x00, 0x00});
    put32(z7, 0); put64(z7, 0); put64(z7, header7.size()); put32(z7, 0);
    z7.insert(z7.end(), header7.begin(), header7.end());
    check(listSevenZip(sourceOf(z7), items) && items.size() == 2 && items[0].name == L"a.txt" && items[1].name == L"b/c.txt", "archive: 7z file list with a plain header");
    auto short7 = z7;
    short7.resize(33);
    std::fill(short7.begin() + 12, short7.begin() + 28, 0);
    short7[20] = 1;
    short7[32] = 1;
    check(!listSevenZip(sourceOf(short7), items) && items.empty(), "archive: a one-byte 7z header is refused before reading its next property");
    auto z7c = z7;
    z7c[32] = 0x17;
    bool compressed = false;
    check(!listSevenZip(sourceOf(z7c), items, &compressed) && compressed, "archive: a compressed 7z header is reported, not guessed");
    // A real archive written by Windows tar.exe (d/a.txt, d/sub/b.txt): its header is LZMA-compressed.
    static const uint8_t real7z[] = {
        0x37, 0x7a, 0xbc, 0xaf, 0x27, 0x1c, 0x00, 0x03, 0xc5, 0x17, 0x46, 0x7e,
        0xac, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x22, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0xa1, 0xd7, 0x3f, 0xc3, 0x00, 0x34, 0x19, 0x49,
        0xee, 0x8d, 0xe9, 0x56, 0x0c, 0x61, 0x2a, 0x6f, 0x6b, 0xd3, 0x05, 0xb4,
        0x43, 0x57, 0x6e, 0xca, 0x3b, 0x78, 0x5f, 0xd1, 0x76, 0xcf, 0x7b, 0x6b,
        0x3d, 0xa1, 0xdc, 0x94, 0x14, 0x5f, 0xff, 0xfd, 0xd5, 0xd0, 0x00, 0x00,
        0x00, 0x81, 0x33, 0x07, 0xae, 0x0f, 0xd0, 0x78, 0x9f, 0xfc, 0x9f, 0x3f,
        0x47, 0x41, 0x5c, 0xf6, 0x67, 0x1c, 0x16, 0x05, 0x35, 0xf5, 0xb2, 0x76,
        0xb4, 0x7e, 0x1d, 0xc7, 0x0d, 0x47, 0x62, 0x4b, 0x9a, 0xf4, 0x71, 0x13,
        0xfc, 0x78, 0xbc, 0x46, 0xca, 0x52, 0xac, 0x41, 0x54, 0x9b, 0x9e, 0x8a,
        0xbb, 0x8c, 0xa7, 0x7c, 0xe7, 0x41, 0x9f, 0xd7, 0xba, 0xc5, 0x51, 0x76,
        0xf0, 0x26, 0x4b, 0xcc, 0x0c, 0xac, 0x02, 0xa0, 0x51, 0xa5, 0xe8, 0x92,
        0xb7, 0xd9, 0x78, 0x98, 0x9f, 0x0a, 0x04, 0xf0, 0xb7, 0xb2, 0x0e, 0x1f,
        0x79, 0xb5, 0x89, 0x7a, 0x7d, 0x43, 0x57, 0xa1, 0x22, 0xbf, 0xab, 0x73,
        0x54, 0x5a, 0xc3, 0xa7, 0x27, 0xa0, 0x0e, 0xc3, 0xec, 0x02, 0x40, 0x27,
        0x3c, 0xd3, 0x6f, 0xe6, 0xf8, 0x03, 0x33, 0xc1, 0xeb, 0xbf, 0xee, 0x88,
        0x49, 0x9f, 0xa6, 0x04, 0x22, 0x0a, 0xff, 0xff, 0x17, 0x34, 0x00, 0x00,
        0x17, 0x06, 0x27, 0x01, 0x09, 0x80, 0x85, 0x00, 0x07, 0x0b, 0x01, 0x00,
        0x01, 0x23, 0x03, 0x01, 0x01, 0x05, 0x5d, 0x00, 0x00, 0x80, 0x00, 0x0c,
        0x80, 0xed, 0x0a, 0x01, 0x10, 0x81, 0xcc, 0x66, 0x00, 0x00
    };
    std::vector<uint8_t> z7r(real7z, real7z + sizeof(real7z));
    bool realOk = listSevenZip(sourceOf(z7r), items);
    std::wstring realNames; for (auto& i : items) realNames += i.name + L"|";
    check(realOk && realNames == L"d/a.txt|d/sub/b.txt|d/sub|d|" && items[0].size == 30 && items[1].size == 24 && !items[0].directory && items[2].directory, "archive: a real 7z with an LZMA header is listed");
    check(!listRar(sourceOf(zip), items) && !listSevenZip(sourceOf(zip), items) && !listTar(sourceOf(rar5), items), "archive: every reader refuses the other formats");
}
