#pragma once
#include "tiling_memory_file.hpp"
#include "tiling_memory_options.hpp"

namespace smart {
inline std::optional<tilememory::Selector> selector(const Client& client) {
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, client.pid);
    if (!process) return {};
    wchar_t image[4097]{}, windowClass[257]{};
    DWORD length = 4096;
    bool queried = QueryFullProcessImageNameW(process, 0, image, &length) != FALSE;
    CloseHandle(process);
    auto classLength = GetClassNameW(client.w, windowClass, 257);
    if (!queried || !length || !classLength || classLength >= 256) return {};
    tilememory::Selector result{image, windowClass};
    for (auto& unit : result.image) unit = wchar_t(towlower(unit));
    for (auto& unit : result.windowClass) unit = wchar_t(towlower(unit));
    return result;
}
inline std::vector<tilememory::Binding> memoryBindings() {
    std::vector<tilememory::Binding> result;
    for (const auto& client : clients) if (client.space == current && valid(client)) {
        auto identity = selector(client);
        if (identity) result.push_back({client.generation, std::move(*identity)});
    }
    return result;
}
inline std::wstring memoryPath() { return std::wstring(host.config) + L".layout-" + std::to_wstring(current + 1) + L".bin"; }
inline void memoryNotice(int reason) {
    startupLog(host, reason == 6 ? L"Layout template saved." : reason == 7 ? L"Layout template restored." :
                                  L"Layout memory operation rejected; live layout unchanged.");
    PostMessageW(host.window, EV_TILING_NOTICE, reason, 0);
}
inline void memoryCommand(int command) {
    if (!smartTiling || !tiling || dragging || !tilememory::enabled(host.config)) return;
    auto live = scene();
    for (auto& board : live.boards) {
        auto monitor = monitorRegistry.resolve(board.monitor);
        if (!monitor) { memoryNotice(10); return; }
        for (auto window : board.tree.windows()) {
            auto client = clientFor(window);
            if (!client) { memoryNotice(9); return; }
            board.tree.setMinimum(window, cachedMinimum(*client, monitorDpi(monitor)));
        }
    }
    auto bindings = memoryBindings();
    if (command == SaveTilingLayout) {
        auto document = tilememory::capture(live, bindings);
        if (!document) { memoryNotice(9); return; }
        memoryNotice(tilememory::write(memoryPath(), *document) ? 6 : 8);
        return;
    }
    auto document = tilememory::read(memoryPath());
    if (!document) { memoryNotice(11); return; }
    tilememory::RestoreError error{};
    auto proposal = tilememory::restore(*document, live, bindings, &error);
    if (!proposal) { memoryNotice(error == tilememory::RestoreError::Match ? 9 : 10); return; }
    for (auto& board : proposal->boards) {
        auto monitor = monitorRegistry.resolve(board.monitor);
        for (auto window : board.tree.windows())
            if (auto client = clientFor(window)) board.tree.setMinimum(window, cachedMinimum(*client, monitorDpi(monitor)));
    }
    if (!canCommit(*proposal)) { memoryNotice(10); return; }
    pushSnapshot(current, live);
    applyScene(*proposal, current);
    memoryNotice(7);
    refresh();
}
}
