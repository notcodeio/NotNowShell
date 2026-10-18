#pragma once
#include "common.hpp"

namespace monitorid {
struct Path {
    std::wstring source, target;
};
struct Entry {
    HMONITOR handle;
    std::wstring source, key;
    bool devicePath = false;
};
inline std::wstring normalized(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t character) { return (wchar_t)towlower(character); });
    return text;
}
inline std::wstring keyFor(const std::wstring& source, const std::vector<Path>& paths) {
    std::wstring chosen;
    for (const auto& path : paths)
        if (normalized(path.source) == normalized(source) && !path.target.empty()) {
            auto candidate = normalized(path.target);
            if (chosen.empty() || candidate < chosen) chosen = std::move(candidate);
        }
    return chosen.empty() ? L"gdi:" + normalized(source) : L"device:" + chosen;
}

class Registry {
    std::vector<Entry> entries_;
    bool dirty_ = true;
    ULONGLONG attemptedAt_ = 0;
    std::uint64_t queries_ = 0;

    static bool query(std::vector<Path>& result) {
        for (int attempt = 0; attempt < 3; ++attempt) {
            UINT32 pathCount = 0, modeCount = 0;
            if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS ||
                pathCount > 64 || modeCount > 1024) return false;
            std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
            std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
            auto status = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
            if (status == ERROR_INSUFFICIENT_BUFFER) continue;
            if (status != ERROR_SUCCESS) return false;
            paths.resize(pathCount);
            for (const auto& path : paths) {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
                source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path.sourceInfo.adapterId, path.sourceInfo.id};
                DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
                target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id};
                if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS &&
                    DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorDevicePath[0])
                    result.push_back({source.viewGdiDeviceName, target.monitorDevicePath});
            }
            return true;
        }
        return false;
    }

public:
    void invalidate() { dirty_ = true; attemptedAt_ = 0; }
    void clear() { entries_.clear(); invalidate(); }
    void refresh(const std::vector<HMONITOR>& monitors) {
        bool same = monitors.size() == entries_.size();
        if (same)
            for (auto monitor : monitors)
                if (std::none_of(entries_.begin(), entries_.end(), [monitor](const auto& entry) { return entry.handle == monitor; })) same = false;
        auto now = GetTickCount64();
        if (same && (!dirty_ || (attemptedAt_ && now - attemptedAt_ < 1000))) return;
        attemptedAt_ = now;
        std::vector<Path> paths;
        ++queries_;
        bool queried = query(paths);
        bool retained = false;
        std::vector<Entry> next;
        for (auto monitor : monitors) {
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (!GetMonitorInfoW(monitor, &info)) continue;
            auto key = keyFor(info.szDevice, paths);
            bool strong = key.rfind(L"device:", 0) == 0;
            if (!queried || !strong)
                for (const auto& previous : entries_)
                    if (previous.handle == monitor && previous.source == info.szDevice && previous.key.rfind(L"device:", 0) == 0) {
                        key = previous.key;
                        retained = true;
                    }
            next.push_back({monitor, info.szDevice, key, strong});
        }
        entries_ = std::move(next);
        dirty_ = !queried || retained;
    }
    std::wstring key(HMONITOR monitor) const {
        for (const auto& entry : entries_) if (entry.handle == monitor) return entry.key;
        return {};
    }
    HMONITOR resolve(const std::wstring& key) const {
        for (const auto& entry : entries_) if (entry.key == key) return entry.handle;
        return nullptr;
    }
    const std::vector<Entry>& entries() const { return entries_; }
    std::uint64_t queries() const { return queries_; }
};
}
