#pragma once
#include "../src/config_transaction.hpp"
#include <cstring>

template <class Check> void runCodexConfigRegressions(Check check) {
    wchar_t folder[MAX_PATH]{}, reserved[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH, folder) && GetTempFileNameW(folder, L"SCR", 0, reserved), "config: reserve private fixture");
    std::wstring path = reserved;
    auto hasBom = [&] {
        auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        uint16_t bom = 0;
        DWORD got = 0;
        bool ok = file != INVALID_HANDLE_VALUE && ReadFile(file, &bom, sizeof(bom), &got, nullptr) && got == sizeof(bom) && bom == 0xfeff;
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        return ok;
    };
    const wchar_t* value = L"\x041F\x0440\x0438\x043C\x0435\x0440 \x4E2D";
    for (bool missing : {false, true}) for (bool single : {false, true}) {
        DeleteFileW(path.c_str());
        if (!missing) {
            auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
            check(file != INVALID_HANDLE_VALUE, "config: empty input created");
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        }
        bool ok = false;
        if (single) ok = writeConfigValue(path.c_str(), L"custom", L"name", value);
        else {
            ConfigTransaction transaction(path.c_str());
            bool begun = transaction.begin();
            check(ini(path.c_str(), L"custom", L"name").empty(), "config: staging leaves live values unchanged");
            ok = begun && transaction.write(L"custom", L"name", value) && transaction.commit();
        }
        check(ok && hasBom() && ini(path.c_str(), L"custom", L"name") == value,
              "config: empty and missing INI keep Unicode on the first write");
    }
    DeleteFileW(path.c_str());
    {
        ConfigTransaction transaction(path.c_str());
        check(transaction.begin() && transaction.write(L"custom", L"name", value), "config: new Unicode transaction can be staged");
    }
    check(GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES, "config: abandoning a new transaction creates no live INI");

    // Deliberately block the conversion sibling using a directory owned by this fixture.
    auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    const char original[] = "[custom]\r\nname=original\r\n";
    DWORD wrote = 0;
    check(file != INVALID_HANDLE_VALUE && WriteFile(file, original, sizeof(original) - 1, &wrote, nullptr), "config: ANSI input created");
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    auto blocked = path + L".unicode.tmp";
    check(CreateDirectoryW(blocked.c_str(), nullptr) != FALSE, "config: conversion failure fixture created");
    {
        ConfigTransaction transaction(path.c_str());
        check(!transaction.begin(), "config: failed Unicode preparation refuses a transaction");
    }
    check(!writeConfigValue(path.c_str(), L"custom", L"name", value), "config: failed Unicode preparation forbids a lossy direct fallback");
    file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    char bytes[sizeof(original)]{};
    DWORD got = 0;
    bool unchanged = file != INVALID_HANDLE_VALUE && ReadFile(file, bytes, sizeof(bytes), &got, nullptr) &&
                     got == sizeof(original) - 1 && memcmp(bytes, original, got) == 0;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    check(unchanged, "config: conversion failure leaves original bytes intact");
    RemoveDirectoryW(blocked.c_str());
    DeleteFileW(path.c_str());
}
