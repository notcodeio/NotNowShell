#include "archive_tests.hpp"
#include "batch2_deadline.hpp"
static void number(std::vector<uint8_t>& bytes, uint64_t value) {
    if (value < 128) bytes.push_back((uint8_t)value);
    else { bytes.push_back(0xff); archive_test::put64(bytes, value); }
}
static std::vector<uint8_t> seven(const std::vector<uint8_t>& header) {
    std::vector<uint8_t> bytes(32, 0);
    const uint8_t signature[] = {'7', 'z', 0xbc, 0xaf, 0x27, 0x1c};
    memcpy(bytes.data(), signature, sizeof(signature));
    uint64_t size = header.size();
    for (int i = 0; i < 8; ++i) bytes[20 + i] = (uint8_t)(size >> (i * 8));
    bytes.insert(bytes.end(), header.begin(), header.end());
    return bytes;
}
static std::vector<uint8_t> names(uint64_t count, int actual) {
    std::vector<uint8_t> payload{0}, header{1, 5};
    number(header, count);
    for (int i = 0; i < actual; ++i) { archive_test::put16(payload, 'a' + i); archive_test::put16(payload, 0); }
    header.push_back(0x11);
    number(header, payload.size());
    header.insert(header.end(), payload.begin(), payload.end());
    header.push_back(0);
    header.push_back(0);
    return seven(header);
}
static std::vector<uint8_t> streamed(uint64_t unpacked, uint64_t count, uint64_t first, uint64_t second) {
    std::vector<uint8_t> h{1, 4, 7, 0x0b, 1, 0, 1, 1, 0, 0x0c};
    number(h, unpacked);
    h.insert(h.end(), {0, 8, 0x0d});
    number(h, count);
    h.push_back(9);
    number(h, first);
    number(h, second);
    h.insert(h.end(), {0, 0});
    auto footer = names(3, 3);
    h.insert(h.end(), footer.begin() + 33, footer.end());
    return seven(h);
}
int main(int argc, char**) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc == 1) {
        auto result = batch2Child(L"--bounds");
        printf("7z child: exited=%d code=%lu elapsed=%llu ms peak=%zu bytes\n", result.exited, result.code, result.elapsed, result.peakBytes);
        return result.exited && result.code == 0 && result.peakBytes <= (256u << 20) ? 0 : 1;
    }
    int checks = 0, failed = 0;
    auto check = [&](bool ok, const char* text) { ++checks; if (!ok) { ++failed; printf("FAIL %s\n", text); } };
    std::vector<archive::Item> items;
    auto tooMany = names(1, 2), original = tooMany;
    check(!archive::listSevenZip(archive_test::sourceOf(tooMany), items) && items.empty(), "7z names cannot exceed declared file count");
    check(tooMany == original, "7z source is unchanged");
#ifdef SHELLARCHY_SEVEN_BUDGETS
    auto ordinary = names(2, 2);
    check(archive::listSevenZip(archive_test::sourceOf(ordinary), items) && items.size() == 2, "ordinary 7z still lists its names");
    for (const auto& bytes : {names(archive::MaxItems + 1, 1), names(2, 1), seven({1, 5, 0xff}), seven({1})})
        check(!archive::listSevenZip(archive_test::sourceOf(bytes), items) && items.empty(), "7z truncated counts or mismatched names rejected");
    auto overflowing = std::vector<uint8_t>{1, 5, 1, 0x11};
    number(overflowing, UINT64_MAX);
    overflowing.push_back(0);
    overflowing.push_back(0);
    auto badLength = seven(overflowing);
    check(!archive::listSevenZip(archive_test::sourceOf(badLength), items) && items.empty(), "7z property length cannot wrap cursor");
    auto badOffset = ordinary;
    for (int i = 0; i < 8; ++i) badOffset[12 + i] = 0xff;
    check(!archive::listSevenZip(archive_test::sourceOf(badOffset), items), "7z next-header offset cannot wrap source");
    for (auto limits : {archive::SevenLimits{}, archive::SevenLimits{}, archive::SevenLimits{}, archive::SevenLimits{}}) {
        static int kind = 0;
        if (kind == 0) limits.nameBytes = 1;
        if (kind == 1) limits.operations = 1;
        if (kind == 2) limits.headerBytes = 1;
        if (kind == 3) limits.timeoutMs = 0;
        ++kind;
        check(!archive::listSevenZip(archive_test::sourceOf(ordinary), items, nullptr, limits) && items.empty(), "artificial 7z resource limit refuses file");
    }
    auto external = seven({1, 5, 1, 0x11, 5, 1, 'a', 0, 0, 0, 0, 0});
    check(!archive::listSevenZip(archive_test::sourceOf(external), items), "7z external names are not guessed");
    auto odd = seven({1, 5, 1, 0x11, 2, 0, 'a', 0, 0});
    check(!archive::listSevenZip(archive_test::sourceOf(odd), items), "7z odd UTF16 name payload rejected");
    auto validStreams = streamed(10, 3, 1, 2);
    check(archive::listSevenZip(archive_test::sourceOf(validStreams), items) && items.size() == 3 &&
          items[0].size == 1 && items[1].size == 2 && items[2].size == 7, "ordinary 7z substream sizes remain correct");
    auto streamOverflow = streamed(UINT64_MAX, 3, UINT64_MAX, 1);
    check(!archive::listSevenZip(archive_test::sourceOf(streamOverflow), items), "7z substream sum cannot overflow");
    auto streamBomb = streamed(10, UINT64_MAX, 1, 2);
    check(!archive::listSevenZip(archive_test::sourceOf(streamBomb), items), "7z substream count cannot force unbounded allocation");
    archive::SevenLimits oneStream;
    oneStream.streams = 1;
    check(!archive::listSevenZip(archive_test::sourceOf(validStreams), items, nullptr, oneStream), "artificial 7z stream budget enforced");
    std::vector<uint8_t> encoded{0x17, 6};
    number(encoded, UINT64_MAX);
    encoded.insert(encoded.end(), {1, 9, 5, 0, 7, 0x0b, 1, 0, 1, 0x23, 3, 1, 1, 5, 0x5d, 0, 0, 0x80, 0, 0x0c, 1, 0, 0});
    auto packedOffset = seven(encoded);
    check(!archive::listSevenZip(archive_test::sourceOf(packedOffset), items), "7z packed-header offset cannot wrap source");
    for (size_t length = 0; length < ordinary.size() - 32; ++length) {
        std::vector<uint8_t> prefix(ordinary.begin() + 32, ordinary.begin() + 32 + length);
        auto truncated = seven(prefix);
        if (prefix.empty()) continue; // size=0 denotes an empty archive
        check(!archive::listSevenZip(archive_test::sourceOf(truncated), items) && items.empty(), "every truncated plain 7z header rejected");
    }
    uint8_t props[] = {0x5d, 0, 0, 0x80, 0}, packed[] = {0, 0, 0, 0, 0};
    std::vector<uint8_t> output;
    lzma::Limits small;
    small.outputBytes = 1;
    check(!lzma::decode(props, packed, sizeof(packed), 2, output, small) && output.empty(), "LZMA output budget checked before allocation");
    small = {};
    small.probabilityBytes = 1;
    check(!lzma::decode(props, packed, sizeof(packed), 2, output, small), "LZMA probability budget checked before allocation");
    small = {};
    small.operations = 1;
    check(!lzma::decode(props, packed, sizeof(packed), 2, output, small), "LZMA operation budget enforced");
    small = {};
    small.timeoutMs = 0;
    check(!lzma::decode(props, packed, sizeof(packed), 2, output, small), "LZMA zero deadline refuses work");
    uint32_t seed = 0x9713;
    bool invariant = true;
    for (int i = 0; i < 4096; ++i) {
        auto bytes = ordinary;
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        bytes[seed % bytes.size()] ^= (uint8_t)(seed >> 8);
        auto before = bytes;
        bool ok = archive::listSevenZip(archive_test::sourceOf(bytes), items);
        invariant = invariant && bytes == before && items.size() <= archive::MaxItems && (ok || items.empty());
    }
    check(invariant, "4096 deterministic header mutations retain bounds and unchanged sources");
    runArchiveTests(check); // includes real LZMA-encoded 7z and ordinary ZIP/TAR/RAR
#endif
    printf("%d/%d batch2 7z checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
