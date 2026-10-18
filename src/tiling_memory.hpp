#pragma once
#include "tiling_scene.hpp"
#include <map>

namespace tilememory {
constexpr std::size_t limitBytes = 256 * 1024;
struct Selector {
    std::wstring image, windowClass;
    bool operator==(const Selector& other) const { return image == other.image && windowClass == other.windowClass; }
};
struct Binding { tiletree::WindowId window; Selector selector; };
struct Board { std::wstring monitor; std::vector<tiletree::Branch> branches; };
struct Document { std::vector<Selector> selectors; std::vector<Board> boards; };
enum class RestoreError { Match, Monitor, Constraints };

inline bool textValid(const std::wstring& value, std::size_t limit) {
    if (value.empty() || value.size() > limit) return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        auto unit = std::uint32_t(value[index]);
        if (unit < 32 || unit > 0xffff || (unit >= 0xdc00 && unit <= 0xdfff)) return false;
        if (unit >= 0xd800 && unit <= 0xdbff) {
            if (++index == value.size() || value[index] < 0xdc00 || value[index] > 0xdfff) return false;
        }
    }
    return true;
}
inline bool valid(const Document& document) {
    if (document.selectors.empty() || document.selectors.size() > tiletree::Tree::capacity ||
        document.boards.empty() || document.boards.size() > 32) return false;
    for (std::size_t index = 0; index < document.selectors.size(); ++index) {
        const auto& selector = document.selectors[index];
        if (!textValid(selector.image, 4096) || !textValid(selector.windowClass, 256)) return false; // identical selectors are legal: several windows of one app
    }
    std::set<std::wstring> monitors;
    std::set<tiletree::WindowId> used;
    for (const auto& board : document.boards) {
        if (!textValid(board.monitor, 2048) || !monitors.insert(board.monitor).second) return false;
        auto tree = tiletree::Tree::fromStructure(board.branches);
        if (!tree || !tree->size()) return false;
        for (auto slot : tree->windows())
            if (slot > document.selectors.size() || !used.insert(slot).second) return false;
    }
    return used.size() == document.selectors.size();
}
inline std::optional<Document> capture(const tiletree::Scene& scene, const std::vector<Binding>& bindings) {
    if (!scene.valid()) return {};
    Document result;
    for (const auto& board : scene.boards) {
        if (!board.tree.size()) continue;
        Board stored{board.monitor, board.tree.structure()};
        for (auto& branch : stored.branches) if (branch.window) {
            auto binding = std::find_if(bindings.begin(), bindings.end(), [&](const auto& entry) { return entry.window == branch.window; });
            if (binding == bindings.end()) return {};
            result.selectors.push_back(binding->selector);
            branch.window = result.selectors.size();
        }
        result.boards.push_back(std::move(stored));
    }
    return valid(result) ? std::optional<Document>{std::move(result)} : std::nullopt;
}
inline std::optional<tiletree::Scene> restore(const Document& document, const tiletree::Scene& live,
                                             const std::vector<Binding>& bindings, RestoreError* error = nullptr) {
    if (error) *error = RestoreError::Match;
    if (!valid(document) || !live.valid()) return {};
    // Windows of the same app are interchangeable for the template: the Nth saved slot of a selector receives the Nth
    // live window of that selector in current layout order. The number of live windows must equal the number of saved
    // slots, otherwise it is unclear which windows belong to the layout and the restore is refused (Undo covers the rest).
    std::vector<tiletree::WindowId> order;
    for (const auto& board : live.boards) for (auto window : board.tree.windows()) order.push_back(window);
    auto rank = [&](tiletree::WindowId window) { return std::find(order.begin(), order.end(), window) - order.begin(); };
    std::vector<tiletree::WindowId> matches(document.selectors.size(), 0);
    std::vector<bool> assigned(document.selectors.size(), false);
    for (std::size_t first = 0; first < document.selectors.size(); ++first) {
        if (assigned[first]) continue;
        std::vector<std::size_t> slots;
        for (std::size_t slot = first; slot < document.selectors.size(); ++slot)
            if (document.selectors[slot] == document.selectors[first]) slots.push_back(slot);
        std::vector<tiletree::WindowId> candidates;
        for (const auto& binding : bindings)
            if (binding.selector == document.selectors[first] && live.owner(binding.window) &&
                std::find(candidates.begin(), candidates.end(), binding.window) == candidates.end()) candidates.push_back(binding.window);
        if (candidates.size() != slots.size()) return {};
        std::stable_sort(candidates.begin(), candidates.end(), [&](auto left, auto right) { return rank(left) < rank(right); });
        for (std::size_t index = 0; index < slots.size(); ++index) { matches[slots[index]] = candidates[index]; assigned[slots[index]] = true; }
    }
    {
        auto unique = matches;
        std::sort(unique.begin(), unique.end());
        if (std::adjacent_find(unique.begin(), unique.end()) != unique.end()) return {};
    }
    auto proposal = live;
    for (auto& board : proposal.boards) for (auto window : matches) board.tree.remove(window);
    for (const auto& stored : document.boards) {
        auto board = proposal.board(stored.monitor);
        if (!board) { if (error) *error = RestoreError::Monitor; return {}; }
        auto branches = stored.branches;
        for (auto& branch : branches) if (branch.window) branch.window = matches[branch.window - 1];
        auto tree = tiletree::Tree::fromStructure(branches);
        if (!tree) return {};
        if (board->tree.size()) {
            std::vector<tiletree::Branch> combined{{0, board->area.w >= board->area.h ? tiletree::Axis::Horizontal :
                tiletree::Axis::Vertical, std::clamp(int(10000 * tree->size() / (tree->size() + board->tree.size())), 100, 9900)}};
            combined.insert(combined.end(), branches.begin(), branches.end());
            auto extra = board->tree.structure();
            combined.insert(combined.end(), extra.begin(), extra.end());
            tree = tiletree::Tree::fromStructure(combined);
            if (!tree) { if (error) *error = RestoreError::Constraints; return {}; }
        }
        for (auto window : tree->windows()) {
            auto original = live.owner(window)->tree.leaf(window);
            tree->setMinimum(window, original->minimum);
            tree->setActive(window, original->active);
        }
        board->tree = std::move(*tree);
    }
    if (!proposal.valid()) { if (error) *error = RestoreError::Constraints; return {}; }
    return proposal;
}

using Bytes = std::vector<std::uint8_t>;
inline void put(Bytes& bytes, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(std::uint8_t(value >> shift));
}
inline std::uint32_t checksum(const Bytes& bytes, std::size_t length) {
    std::uint32_t result = 0xffffffff;
    for (std::size_t index = 0; index < length; ++index) {
        result ^= bytes[index];
        for (int bit = 0; bit < 8; ++bit) result = (result >> 1) ^ (0xedb88320u & (0u - (result & 1)));
    }
    return ~result;
}
inline void putText(Bytes& bytes, const std::wstring& text) {
    put(bytes, std::uint32_t(text.size()));
    for (auto unit : text) { bytes.push_back(std::uint8_t(unit)); bytes.push_back(std::uint8_t(std::uint32_t(unit) >> 8)); }
}
inline std::optional<Bytes> encode(const Document& document) {
    if (!valid(document)) return {};
    Bytes bytes{'A','U','I','L','A','Y','0','1'};
    put(bytes, std::uint32_t(document.selectors.size()));
    for (const auto& selector : document.selectors) { putText(bytes, selector.image); putText(bytes, selector.windowClass); }
    put(bytes, std::uint32_t(document.boards.size()));
    for (const auto& board : document.boards) {
        putText(bytes, board.monitor);
        put(bytes, std::uint32_t(board.branches.size()));
        for (const auto& branch : board.branches) {
            put(bytes, std::uint32_t(branch.window)); put(bytes, std::uint32_t(branch.axis)); put(bytes, std::uint32_t(branch.ratio));
        }
    }
    if (bytes.size() > limitBytes - 4) return {};
    put(bytes, checksum(bytes, bytes.size()));
    return bytes;
}
inline std::optional<Document> decode(const Bytes& bytes) {
    if (bytes.size() < 20 || bytes.size() > limitBytes ||
        !std::equal(bytes.begin(), bytes.begin() + 8, "AUILAY01")) return {};
    std::size_t cursor = 8;
    bool failed = false;
    auto get = [&]() -> std::uint32_t {
        if (cursor > bytes.size() - 4 || bytes.size() - 4 - cursor < 4) { failed = true; return 0; }
        std::uint32_t value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) value |= std::uint32_t(bytes[cursor++]) << shift;
        return value;
    };
    auto text = [&](std::size_t limit) {
        std::wstring value;
        auto length = get();
        if (failed || length > limit || cursor > bytes.size() - 4 || length > (bytes.size() - 4 - cursor) / 2) {
            failed = true; return value;
        }
        for (std::size_t index = 0; index < length; ++index) {
            value.push_back(wchar_t(bytes[cursor] | (unsigned(bytes[cursor + 1]) << 8))); cursor += 2;
        }
        if (!textValid(value, limit)) failed = true;
        return value;
    };
    auto expectedChecksum = std::uint32_t(bytes[bytes.size()-4]) | (std::uint32_t(bytes[bytes.size()-3]) << 8) |
                            (std::uint32_t(bytes[bytes.size()-2]) << 16) | (std::uint32_t(bytes.back()) << 24);
    if (checksum(bytes, bytes.size() - 4) != expectedChecksum) return {};
    Document result;
    auto selectors = get();
    if (!selectors || selectors > tiletree::Tree::capacity) return {};
    for (std::uint32_t index = 0; index < selectors && !failed; ++index) result.selectors.push_back({text(4096), text(256)});
    auto boards = get();
    if (!boards || boards > 32 || failed) return {};
    for (std::uint32_t index = 0; index < boards && !failed; ++index) {
        Board board{text(2048), {}};
        auto branches = get();
        if (!branches || branches > 2 * tiletree::Tree::capacity - 1 || failed) return {};
        for (std::uint32_t branch = 0; branch < branches && !failed; ++branch) {
            auto window = get(), axis = get(), ratio = get();
            if (axis > 1 || ratio > 9900) return {};
            board.branches.push_back({window, tiletree::Axis(axis), int(ratio)});
        }
        result.boards.push_back(std::move(board));
    }
    return !failed && cursor == bytes.size() - 4 && valid(result) ? std::optional<Document>{std::move(result)} : std::nullopt;
}
}
