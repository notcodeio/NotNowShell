#pragma once
// Unit checks for sysmon_model.hpp (the system load module).
#include "../src/sysmon_model.hpp"

template <class Check> void runSysmonTests(Check check) {
    using namespace sysmon;
    check(cpuPercent(900, 1000, 0) == 10 && cpuPercent(0, 500, 500) == 100 && cpuPercent(1000, 1000, 0) == 0, "sysmon: cpu is the busy part of kernel+user time (kernel holds idle)");
    check(cpuPercent(5, 0, 0) == 0 && cpuPercent(2000, 1000, 0) == 0, "sysmon: no time passed or inconsistent counters read as idle");
    check(cpuPercent(750, 600, 400) == 25, "sysmon: cpu rounds to a whole percent");
    std::vector<std::pair<std::wstring, double>> engines = {
        {L"pid_100_luid_0x00000000_0x0000A1_phys_0_eng_0_engtype_3D", 10.0},
        {L"pid_200_luid_0x00000000_0x0000A1_phys_0_eng_0_engtype_3D", 20.5},
        {L"pid_100_luid_0x00000000_0x0000A1_phys_0_eng_3_engtype_VideoDecode", 12.0},
        {L"pid_300_luid_0x00000000_0x0000B2_phys_0_eng_0_engtype_3D", 5.0}};
    check(gpuPercent(engines) == 31, "sysmon: gpu is the busiest engine, processes added up per engine");
    check(gpuPercent({}) == 0 && gpuPercent({{L"pid_1_luid_x_eng_0", 250.0}}) == 100 && gpuPercent({{L"pid_1_luid_x_eng_0", -3.0}}) == 0, "sysmon: gpu is clamped to 0..100");
    History h;
    h.capacity = 3;
    for (int v : {10, 20, 30, 40, 150}) h.push(v);
    check(h.values.size() == 3 && h.values[0] == 30 && h.values[1] == 40 && h.values[2] == 100, "sysmon: history keeps the newest values, clamped");
    check(barHeight(0, 20) == 0 && barHeight(1, 20) == 2 && barHeight(50, 20) == 10 && barHeight(100, 20) == 20 && barHeight(300, 20) == 20,
          "sysmon: a mini bar is visible when not zero and never taller than its cell");
    check(sizeText(32ull << 30, false) == L"32 GB" && sizeText((unsigned long long)(13.1 * 1073741824.0), false) == L"13 GB" && sizeText(5ull << 30, true) == L"5,0 ГБ",
          "sysmon: sizes in gigabytes, decimal comma in Russian");
    check(memoryText((unsigned long long)(6.5 * 1073741824.0), 16ull << 30, false) == L"6.5 GB of 16 GB" && memoryText(2ull << 30, 8ull << 30, true) == L"2,0 ГБ из 8,0 ГБ",
          "sysmon: memory text");
    Snapshot s;
    s.cpu = 12;
    s.memory = 41;
    s.gpu = 8;
    check(tipText(s, false) == L"CPU 12%, memory 41%" && (s.gpuKnown = true, tipText(s, true) == L"Процессор 12%, память 41%, видеокарта 8%"), "sysmon: tooltip lists what is known");
}
