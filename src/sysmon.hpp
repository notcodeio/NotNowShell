#pragma once
// Reads the system load once a second (the GPU every fourth second: reading its counters costs far more than the rest) on a worker thread of its own (processor times, memory, GPU engines through the
// performance counters, loaded at run time so a PC without them just shows no GPU). Used by the tray module and the
// Task Manager click. A paused sampler sleeps until it is resumed (a fullscreen game is in front).
#include "sysmon_model.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#ifndef PDH_MORE_DATA
#define PDH_MORE_DATA ((PDH_STATUS)0x800007D2L)
#endif
#ifndef PDH_CSTATUS_NEW_DATA
#define PDH_CSTATUS_NEW_DATA ((DWORD)0x00000001L)
#endif
#include <condition_variable>
#include <mutex>
#include <thread>

namespace sysmon {
class Sampler {
  public:
    Sampler() = default;
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;
    ~Sampler() { stop(); }
    void start() {
        std::lock_guard<std::mutex> lock(control_);
        if (thread_.joinable()) return;
        quit_ = false;
        thread_ = std::thread([this] { run(); });
    }
    void stop() {
        std::lock_guard<std::mutex> lock(control_);
        if (!thread_.joinable()) return;
        {
            std::lock_guard<std::mutex> guard(wait_);
            quit_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    void pause(bool value) {
        {
            std::lock_guard<std::mutex> guard(wait_);
            paused_ = value;
        }
        wake_.notify_all();
    }
    Snapshot snapshot() const {
        std::lock_guard<std::mutex> guard(data_);
        return snapshot_;
    }

  private:
    using OpenQuery = decltype(&PdhOpenQueryW);
    using AddCounter = decltype(&PdhAddEnglishCounterW);
    using Collect = decltype(&PdhCollectQueryData);
    using GetArray = decltype(&PdhGetFormattedCounterArrayW);
    using CloseQuery = decltype(&PdhCloseQuery);
    static unsigned long long fileTime(const FILETIME& t) { return ((unsigned long long)t.dwHighDateTime << 32) | t.dwLowDateTime; }
    void run() {
        HMODULE pdh = LoadLibraryW(L"pdh.dll");
        OpenQuery open = pdh ? (OpenQuery)GetProcAddress(pdh, "PdhOpenQueryW") : nullptr;
        AddCounter add = pdh ? (AddCounter)GetProcAddress(pdh, "PdhAddEnglishCounterW") : nullptr;
        Collect collect = pdh ? (Collect)GetProcAddress(pdh, "PdhCollectQueryData") : nullptr;
        GetArray array = pdh ? (GetArray)GetProcAddress(pdh, "PdhGetFormattedCounterArrayW") : nullptr;
        CloseQuery close = pdh ? (CloseQuery)GetProcAddress(pdh, "PdhCloseQuery") : nullptr;
        PDH_HQUERY query = nullptr;
        PDH_HCOUNTER counter = nullptr;
        bool gpu = open && add && collect && array && close && open(nullptr, 0, &query) == ERROR_SUCCESS &&
                   add(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) == ERROR_SUCCESS && collect(query) == ERROR_SUCCESS;
        FILETIME idle0{}, kernel0{}, user0{};
        GetSystemTimes(&idle0, &kernel0, &user0);
        unsigned long long idle = fileTime(idle0), kernel = fileTime(kernel0), user = fileTime(user0);
        int lastGpu = 0, tick = 0;
        bool first = true; // a first reading soon after the start, so a meter does not open at zero
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(wait_);
                wake_.wait_for(lock, std::chrono::milliseconds(first ? 250 : 1000), [this] { return quit_ || paused_; });
                if (quit_) break;
                wake_.wait(lock, [this] { return quit_ || !paused_; });
                if (quit_) break;
            }
            first = false;
            Snapshot now;
            FILETIME i, k, u;
            if (GetSystemTimes(&i, &k, &u)) {
                unsigned long long ni = fileTime(i), nk = fileTime(k), nu = fileTime(u);
                now.cpu = cpuPercent(ni - idle, nk - kernel, nu - user);
                idle = ni;
                kernel = nk;
                user = nu;
            }
            MEMORYSTATUSEX memory{sizeof(memory)};
            if (GlobalMemoryStatusEx(&memory)) {
                now.memory = (int)memory.dwMemoryLoad;
                now.memoryTotal = memory.ullTotalPhys;
                now.memoryUsed = memory.ullTotalPhys - memory.ullAvailPhys;
            }
            if (gpu && (tick++ % 4) == 0 && collect(query) == ERROR_SUCCESS) { // the engine list is long (every process has several engines): every fourth second
                DWORD bytes = 0, count = 0;
                if (array(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) == (PDH_STATUS)PDH_MORE_DATA && bytes) {
                    std::vector<char> buffer(bytes);
                    auto items = (PDH_FMT_COUNTERVALUE_ITEM_W*)buffer.data();
                    if (array(counter, PDH_FMT_DOUBLE, &bytes, &count, items) == ERROR_SUCCESS) {
                        std::vector<std::pair<std::wstring, double>> instances;
                        for (DWORD n = 0; n < count; ++n)
                            if (items[n].FmtValue.CStatus == ERROR_SUCCESS || items[n].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
                                instances.push_back({items[n].szName, items[n].FmtValue.doubleValue});
                        lastGpu = gpuPercent(instances);
                    }
                }
            }
            now.gpu = lastGpu;
            now.gpuKnown = gpu;
            {
                std::lock_guard<std::mutex> guard(data_);
                snapshot_ = now;
            }
        }
        if (query && close) close(query);
        if (pdh) FreeLibrary(pdh);
    }
    std::thread thread_;
    std::mutex control_, wait_;
    mutable std::mutex data_;
    std::condition_variable wake_;
    bool quit_ = false, paused_ = false;
    Snapshot snapshot_;
};
} // namespace sysmon
