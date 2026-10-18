#pragma once
#include <random>

static void memoryModelTests() {
    for (unsigned count = 1; count <= 40; ++count) {
        tiletree::Scene source;
        source.boards.push_back({L"device:test", {}, {-5000, 0, 5000, 4000}, 4});
        std::vector<tilememory::Binding> bindings;
        for (unsigned index = 0; index < count; ++index) {
            auto window = 10000 + index;
            check(source.boards.front().tree.insert(window, index ? window - 1 : 0,
                index % 2 ? tiletree::Axis::Vertical : tiletree::Axis::Horizontal, false, 3700), "build source topology");
            bindings.push_back({window, {L"c:\\apps\\app.exe", L"window-" + std::to_wstring(index)}});
        }
        auto document = tilememory::capture(source, bindings);
        check(document && tilememory::valid(*document), "capture unique app identities");
        auto encoded = tilememory::encode(*document);
        check(encoded.has_value(), "encode versioned template");
        auto decoded = tilememory::decode(*encoded);
        check(decoded && tilememory::encode(*decoded) == encoded, "canonical binary roundtrip");
        auto restored = tilememory::restore(*decoded, source, bindings);
        check(restored && same(source, *restored), "restore exact split axes and ratios");
        auto replacement = source;
        auto replacementBindings = bindings;
        auto structure = source.boards.front().tree.structure();
        for (auto& branch : structure) if (branch.window) branch.window += 50000;
        replacement.boards.front().tree = *tiletree::Tree::fromStructure(structure);
        for (auto& binding : replacementBindings) binding.window += 50000;
        auto fresh = tilememory::restore(*decoded, replacement, replacementBindings);
        check(fresh && same(*fresh, replacement), "rebind fresh lifetimes instead of saved IDs");
        auto missing = bindings;
        missing.pop_back();
        check(!tilememory::restore(*decoded, source, missing), "missing app rejects atomically");
        auto duplicate = bindings;
        duplicate.push_back({90000, bindings.front().selector});
        check(tilememory::capture(source, duplicate) && tilememory::restore(*decoded, source, duplicate), "bindings of windows outside the layout never block a template");
        if (count == 4) { // several windows of one app: slots are filled in current layout order, counts must agree
            tiletree::Scene twins;
            twins.boards.push_back({L"device:test", {}, {-5000, 0, 5000, 4000}, 4});
            std::vector<tilememory::Binding> twinBindings;
            for (unsigned index = 0; index < 3; ++index) {
                auto window = 20000 + index;
                check(twins.boards.front().tree.insert(window, index ? window - 1 : 0, index % 2 ? tiletree::Axis::Vertical : tiletree::Axis::Horizontal, false, 3700), "build identical-app topology");
                twinBindings.push_back({window, {L"c:\\apps\\browser.exe", index == 2 ? L"other" : L"same"}});
            }
            auto twinDocument = tilememory::capture(twins, twinBindings);
            check(twinDocument && tilememory::valid(*twinDocument) && std::count(twinDocument->selectors.begin(), twinDocument->selectors.end(), twinBindings[0].selector) == 2, "identical windows capture as separate slots");
            auto twinBytes = twinDocument ? tilememory::encode(*twinDocument) : std::nullopt;
            auto twinBack = twinBytes ? tilememory::decode(*twinBytes) : std::nullopt;
            check(twinBack && tilememory::encode(*twinBack) == twinBytes, "identical selectors survive the binary roundtrip");
            auto fresh = twins;
            auto freshBindings = twinBindings;
            for (auto& binding : freshBindings) binding.window += 1000;
            auto structure = fresh.boards.front().tree.structure();
            for (auto& branch : structure) if (branch.window) branch.window += 1000;
            fresh.boards.front().tree = *tiletree::Tree::fromStructure(structure);
            auto restoredTwins = twinBack ? tilememory::restore(*twinBack, fresh, freshBindings) : std::nullopt;
            check(restoredTwins && same(*restoredTwins, fresh), "identical windows receive slots in current layout order");
            auto extra = freshBindings;
            fresh.boards.front().tree.insert(30000, 21000, tiletree::Axis::Vertical, false, 5000);
            extra.push_back({30000, {L"c:\\apps\\browser.exe", L"same"}});
            check(twinBack && !tilememory::restore(*twinBack, fresh, extra), "an extra identical window makes the restore refuse instead of guess");
        }
        auto unavailable = source;
        unavailable.boards.front().monitor = L"different-port";
        check(!tilememory::restore(*decoded, unavailable, bindings), "monitor identity never guesses another port");
        for (std::size_t index = 0; index < encoded->size(); ++index) {
            auto corrupt = *encoded;
            corrupt[index] ^= 1;
            check(!tilememory::decode(corrupt), "checksum or version rejects every single-byte corruption");
        }
    }
    tiletree::Scene source;
    source.boards.push_back({L"display", {}, {0, 0, 5000, 4000}, 10});
    source.boards.front().tree.insert(501);
    source.boards.front().tree.insert(502, 501);
    std::vector<tilememory::Binding> bindings{{501, {L"c:\\one.exe", L"a"}}, {502, {L"c:\\two.exe", L"b"}}};
    auto document = *tilememory::capture(source, bindings);
    auto extra = source;
    extra.boards.front().tree.insert(503, 502);
    auto extended = bindings;
    extended.push_back({503, {L"c:\\three.exe", L"c"}});
    auto kept = tilememory::restore(document, extra, extended);
    check(kept && kept->owner(503) && kept->geometry().placements.size() == 3, "unrelated windows survive restore");
    auto tight = source;
    tiletree::Tree vertical;
    vertical.insert(501);
    vertical.insert(502, 501, tiletree::Axis::Vertical);
    vertical.setMinimum(501, {3000, 100}); vertical.setMinimum(502, {3000, 100});
    tight.boards.front().tree = vertical;
    tilememory::RestoreError error{};
    check(tight.valid() && !tilememory::restore(document, tight, bindings, &error) && error == tilememory::RestoreError::Constraints,
          "changed limits reject impossible split");
    auto encoded = *tilememory::encode(document);
    tilememory::Bytes reference{'1','2','3','4','5','6','7','8','9'};
    check(tilememory::checksum(reference, reference.size()) == 0xcbf43926, "CRC32 matches standard reference vector");
    auto unicode = document;
    unicode.selectors.front().image = L"c:\\Программы\\";
    unicode.selectors.front().image.push_back(wchar_t(0xd83d));
    unicode.selectors.front().image.push_back(wchar_t(0xde80));
    unicode.selectors.front().image += L".exe";
    auto unicodeBytes = tilememory::encode(unicode);
    auto unicodeDecoded = unicodeBytes ? tilememory::decode(*unicodeBytes) : std::nullopt;
    check(unicodeDecoded && unicodeDecoded->selectors.front().image == unicode.selectors.front().image,
          "UTF-16 non-ASCII and surrogate pair roundtrip");
    auto dormant = source;
    dormant.boards.front().tree.setActive(501, false);
    auto dormantRestored = tilememory::restore(document, dormant, bindings);
    check(dormantRestored && !dormantRestored->owner(501)->tree.leaf(501)->active &&
              dormantRestored->geometry().placements.size() == 1, "restore preserves current minimized or hidden activity");
    auto displays = source;
    displays.boards.front().tree.remove(502);
    displays.boards.push_back({L"second-display", {}, {-5000, 0, 5000, 4000}, 10});
    displays.boards.back().tree.insert(502);
    auto displayTemplate = tilememory::capture(displays, bindings);
    auto exchanged = displays;
    check(displayTemplate && exchanged.transfer(501, L"second-display", 502, tiletree::DropZone::Swap, {1,1}, {1,1}),
          "prepare changed multi-monitor ownership");
    auto returned = tilememory::restore(*displayTemplate, exchanged, bindings);
    check(returned && same(*returned, displays), "saved monitor identities restore pure cross-monitor placement");
    for (std::size_t length = 0; length < encoded.size(); ++length)
        check(!tilememory::decode(tilememory::Bytes(encoded.begin(), encoded.begin() + length)), "all truncations rejected");
    auto repair = [](tilememory::Bytes& bytes) {
        bytes.resize(bytes.size() - 4); tilememory::put(bytes, tilememory::checksum(bytes, bytes.size()));
    };
    auto hugeCount = encoded;
    for (int index = 8; index < 12; ++index) hugeCount[index] = 255;
    repair(hugeCount);
    check(!tilememory::decode(hugeCount), "checksum cannot bypass allocation bounds");
    auto trailing = encoded;
    trailing.insert(trailing.end() - 4, 0); repair(trailing);
    check(!tilememory::decode(trailing), "trailing payload rejected with valid checksum");
    auto invalidAxis = encoded;
    invalidAxis[encoded.size() - 4 - 36 + 4] = 255;
    repair(invalidAxis);
    check(!tilememory::decode(invalidAxis), "invalid axis rejected despite valid checksum");
    auto invalid = document;
    invalid.selectors[0].image.push_back(0);
    check(!tilememory::encode(invalid), "embedded NUL rejected");
    invalid = document;
    invalid.selectors[0].image = std::wstring(1, wchar_t(0xd800));
    check(!tilememory::encode(invalid), "unpaired UTF-16 surrogate rejected");
    invalid = document; invalid.selectors.push_back(invalid.selectors.front());
    check(!tilememory::encode(invalid), "selector without a slot rejected");
    check(!tiletree::Tree::fromStructure({{0, tiletree::Axis::Horizontal, 5000}, {1}}), "unfinished prefix tree rejected");
    check(!tiletree::Tree::fromStructure({{0}, {1}, {1}}), "duplicate tree window rejected");
    check(!tiletree::Tree::fromStructure(std::vector<tiletree::Branch>(512)), "oversized structure rejected");
    tiletree::Tree capacity;
    for (unsigned index = 1; index <= tiletree::Tree::capacity; ++index)
        check(capacity.insert(index, index > 1 ? index - 1 : 0), "build maximum bounded topology");
    auto capacityTree = tiletree::Tree::fromStructure(capacity.structure());
    check(capacityTree && capacityTree->size() == tiletree::Tree::capacity &&
              !capacityTree->insert(1000, 1), "maximum prefix tree restores without exceeding capacity");
    check(!tilememory::decode(tilememory::Bytes(tilememory::limitBytes + 1)), "file size bounded");
    std::mt19937 random(0x4c41594f);
    for (int sample = 0; sample < 1000; ++sample) {
        tilememory::Bytes garbage(random() % 1024);
        for (auto& byte : garbage) byte = std::uint8_t(random());
        check(!tilememory::decode(garbage), "random garbage rejected");
    }
}
