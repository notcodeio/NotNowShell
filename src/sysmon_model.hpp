#pragma once
// Pure part of the system load module (CPU / memory / GPU in the panel and the ShellarchySystem.exe flyout): percentages from
// raw counters, the GPU figure from the per-process engine counters, the short history for the graphs, text. No Windows
// calls here (unit-tested in tests/unit.cpp).
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sysmon {
struct Snapshot {
    int cpu = 0, memory = 0, gpu = 0;
    bool gpuKnown = false;
    unsigned long long memoryUsed = 0, memoryTotal = 0; // bytes
};
// GetSystemTimes: `kernel` includes the idle time, so the busy part is (kernel + user - idle) of the whole (kernel + user).
inline int cpuPercent(unsigned long long idle, unsigned long long kernel, unsigned long long user) {
    unsigned long long total = kernel + user;
    if (total == 0 || idle > total) return 0;
    return (int)std::lround(100.0 * (double)(total - idle) / (double)total);
}
// Performance counter "GPU Engine(*)\Utilization Percentage": one instance per process and engine, named like
// "pid_1234_luid_0x00000000_0x0000A1B2_phys_0_eng_3_engtype_3D". The busiest engine of the machine is what Task Manager
// calls the GPU load: add the processes up per engine, then take the maximum over the engines.
inline int gpuPercent(const std::vector<std::pair<std::wstring, double>>& instances) {
    std::map<std::wstring, double> engines;
    for (auto& i : instances) {
        auto at = i.first.find(L"_luid_");
        engines[at == std::wstring::npos ? i.first : i.first.substr(at)] += std::max(0.0, i.second);
    }
    double best = 0;
    for (auto& e : engines) best = std::max(best, e.second);
    return (int)std::lround(std::clamp(best, 0.0, 100.0));
}
// The last values of one series, oldest first (the graph in the flyout).
struct History {
    std::vector<int> values;
    size_t capacity = 60;
    void push(int value) {
        values.push_back(std::clamp(value, 0, 100));
        if (values.size() > capacity) values.erase(values.begin(), values.begin() + (values.size() - capacity));
    }
};
// Height of a bar of a mini meter inside `height` pixels: a series that is not zero is always visible.
inline int barHeight(int percent, int height, int minimum = 2) {
    if (percent <= 0) return 0;
    return std::clamp((int)std::lround(height * std::clamp(percent, 0, 100) / 100.0), std::min(minimum, height), height);
}
inline std::wstring sizeText(unsigned long long bytes, bool russian) {
    double gb = (double)bytes / (1024.0 * 1024.0 * 1024.0);
    wchar_t text[32];
    swprintf(text, 32, gb >= 10 ? L"%.0f" : L"%.1f", gb);
    std::wstring out = text;
    if (russian) std::replace(out.begin(), out.end(), L'.', L',');
    return out + (russian ? L" ГБ" : L" GB");
}
inline std::wstring memoryText(unsigned long long used, unsigned long long total, bool russian) {
    return sizeText(used, russian) + (russian ? L" из " : L" of ") + sizeText(total, russian);
}
// "CPU 12%, memory 41%, GPU 8%" for the tooltip of the module.
inline std::wstring tipText(const Snapshot& s, bool russian) {
    auto part = [](const wchar_t* name, int value) { return std::wstring(name) + L" " + std::to_wstring(value) + L"%"; };
    std::wstring out = part(russian ? L"Процессор" : L"CPU", s.cpu) + L", " + part(russian ? L"память" : L"memory", s.memory);
    if (s.gpuKnown) out += L", " + part(russian ? L"видеокарта" : L"GPU", s.gpu);
    return out;
}
} // namespace sysmon
