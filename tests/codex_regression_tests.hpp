#pragma once
#include "../src/archive_read.hpp"
#include "archive_tests.hpp"

// Small hostile inputs only: the TAR callback bounds the old non-progress loop,
// so this regression never needs a disk bomb or a killed test process.
template <class Check> void runCodexArchiveRegressions(Check check) {
    using namespace archive;
    uint8_t buffer[16]{};
    int reads = 0;
    Source range{16, [&](uint64_t, uint8_t*, size_t) { ++reads; return true; }};
    check(!range.at(UINT64_MAX - 3, buffer, 8) && reads == 0, "range: overflow never reaches the reader");
    check(!range.at(17, buffer, 0) && reads == 0, "range: offset past end is refused even for an empty read");
    reads = 0;
    check(range.at(8, buffer, 8) && reads == 1, "range: exact end remains readable");
    check(range.at(16, buffer, 0) && reads == 2, "range: empty read at end remains valid");

    for (char type : {'L', 'K', 'x', 'g', '0'}) {
        std::vector<uint8_t> tar;
        archive_test::tarHeader(tar, "entry", 0, type);
        // base-256 UINT64_MAX-511 makes the old rounded next offset wrap to 0.
        memset(tar.data() + 124, 0, 12);
        tar[124] = 0x80;
        uint64_t size = UINT64_MAX - 511;
        for (int i = 0; i < 8; ++i) tar[135 - i] = (uint8_t)(size >> (8 * i));
        memset(tar.data() + 148, ' ', 8);
        unsigned sum = 0;
        for (auto byte : tar) sum += byte;
        snprintf((char*)tar.data() + 148, 8, "%06o", sum);
        tar[154] = 0;
        tar[155] = ' ';
        int calls = 0;
        Source src{tar.size(), [&](uint64_t at, uint8_t* out, size_t count) {
            if (++calls > 3 || at > tar.size() || count > tar.size() - at) return false;
            memcpy(out, tar.data() + at, count);
            return true;
        }};
        std::vector<Item> items;
        bool listed = listTar(src, items);
        check(!listed && calls == 1 && items.empty(), "tar: oversized payload is refused without revisiting a header");
    }
    std::vector<uint8_t> valid;
    archive_test::tarHeader(valid, "ok.txt", 1, '0');
    archive_test::tarData(valid, "x");
    std::vector<Item> items;
    check(listTar(archive_test::sourceOf(valid), items) && items.size() == 1 && items[0].size == 1,
          "tar: valid padded content still lists");
    valid.resize(512);
    check(listTar(archive_test::sourceOf(valid), items) && items.size() == 1 && items[0].size == 1,
          "tar: bounded gzip previews still list a header without its whole payload");

    for (unsigned flags : {0u, 8u, 16u, 24u, 28u, 30u}) {
        std::vector<uint8_t> gz{0x1f, 0x8b, 8, (uint8_t)flags, 0, 0, 0, 0, 0, 0};
        if (flags & 4) gz.insert(gz.end(), {2, 0, 'e', 'x'});
        if (flags & 8) gz.insert(gz.end(), {'n', 0});
        if (flags & 16) gz.insert(gz.end(), {'c', 'o', 'm', 'm', 'e', 'n', 't', 0});
        if (flags & 2) gz.insert(gz.end(), {0, 0}); // header CRC is not validated by the preview reader
        gz.insert(gz.end(), archive_test::hello.begin(), archive_test::hello.end());
        gz.resize(gz.size() + 8); // trailer, not validated for partial previews
        std::vector<uint8_t> out;
        check(gunzip(gz.data(), gz.size(), 1000, out) && std::string(out.begin(), out.end()) == "hello hello hello hello hello hello",
              "gzip: optional header fields leave the deflate stream aligned");
    }
    for (unsigned flags : {8u, 16u}) {
        std::vector<uint8_t> gz{0x1f, 0x8b, 8, (uint8_t)flags, 0, 0, 0, 0, 0, 0, 0};
        gz.insert(gz.end(), archive_test::hello.begin(), archive_test::hello.end());
        gz.resize(gz.size() + 8);
        std::vector<uint8_t> out;
        check(gunzip(gz.data(), gz.size(), 1000, out) && out.size() == 35, "gzip: empty name or comment consumes its NUL");
    }
    for (unsigned flags : {8u, 16u, 4u | 8u, 0x20u}) {
        std::vector<uint8_t> bad(18, 'x');
        bad[0] = 0x1f; bad[1] = 0x8b; bad[2] = 8; bad[3] = (uint8_t)flags;
        if (flags & 4) { bad[10] = 0xff; bad[11] = 0xff; }
        std::vector<uint8_t> out;
        check(!gunzip(bad.data(), bad.size(), 100, out), "gzip: unterminated or oversized optional fields and reserved flags are refused");
    }
}

