#pragma once
// Donation / support URL from [general] buyUrl in the settings ini (Settings > About > Support).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>

inline std::wstring supportUrl(const std::wstring& configPath = L"") {
    if (!configPath.empty()) {
        wchar_t buf[1024]{};
        GetPrivateProfileStringW(L"general", L"buyUrl", L"", buf, 1024, configPath.c_str());
        if (buf[0]) return buf;
    }
    return L"https://github.com/notcodeio/NotNowShell/blob/main/docs/DONATIONS.md";
}