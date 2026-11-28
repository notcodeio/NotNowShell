#pragma once
// Pure unit checks for src/elevated_autostart.hpp (no UAC prompts, no system task modifications).

#include "../src/elevated_autostart.hpp"

template <class Check> void runElevatedAutostartTests(Check check) {
    using namespace elevated_autostart;

    check(escapeXml(L"A&B<C>\"D\"'E'") == L"A&amp;B&lt;C&gt;&quot;D&quot;&apos;E&apos;",
          "elevated autostart: XML escaping covers all reserved characters");

    auto xml = buildTaskXml(L"C:\\Program Files\\NotNow\\NotNow.exe", L"--user-config --config \"a&b.ini\"", L"S-1-5-21-100");
    check(xml.find(L"<RunLevel>HighestAvailable</RunLevel>") != std::wstring::npos &&
              xml.find(L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>") != std::wstring::npos &&
              xml.find(L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>") != std::wstring::npos &&
              xml.find(L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>") != std::wstring::npos &&
              xml.find(L"<UserId>S-1-5-21-100</UserId>") != std::wstring::npos &&
              xml.find(L"<Command>C:\\Program Files\\NotNow\\NotNow.exe</Command>") != std::wstring::npos &&
              xml.find(L"<Arguments>--user-config --config &quot;a&amp;b.ini&quot;</Arguments>") != std::wstring::npos,
          "elevated autostart: generated Task Scheduler XML sets highest run level and battery safety");

    check(!enabled(TaskName, true), "elevated autostart: packaged Store build never reports scheduled task active");
    check(!applyDirect(true, L"NotNow.exe", L"--user-config", TaskName, true),
          "elevated autostart: packaged Store build rejects direct task creation");
    check(!apply(true, L"NotNow.exe", L"--user-config", true, TaskName, true),
          "elevated autostart: packaged Store build never attempts UAC prompt");
}
