#include "../src/brand_autostart.hpp"
#include "../src/brand_environment.hpp"
#include "../src/brand_settings.hpp"
#include <cstdio>
#include <cstdlib>
namespace bm = brandmigration;
namespace fs = std::filesystem;
static unsigned checks = 0;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        fprintf(stderr, "FAIL: %s (Win32 %lu)\n", text, GetLastError());
        std::exit(1);
    }
}
static void put(const fs::path& path, const std::wstring& text) {
    check(bm::writeText(path, text), "fixture written durably");
}
static std::wstring get(const fs::path& path) {
    std::wstring text;
    check(bm::readText(path, text), "fixture read");
    return text;
}
static bm::RegistryValue regString(const std::wstring& value, DWORD type = REG_SZ) {
    bm::RegistryValue v;
    v.type = type;
    v.present = true;
    v.bytes.resize((value.size() + 1) * sizeof(wchar_t));
    std::copy_n(reinterpret_cast<const BYTE*>(value.c_str()), v.bytes.size(), v.bytes.data());
    return v;
}
int main() {
    wchar_t temp[32768];
    check(GetTempPathW(32768, temp) != 0, "temporary root available");
    fs::path root = fs::path(temp) / (L"shellarchy-migration-tests-" + std::to_wstring(GetCurrentProcessId()));
    check(!bm::present(root) && bm::directories(root), "private migration root created");
    for (int boundary = 0; boundary < 7; ++boundary) {
        auto folder = root / std::to_wstring(boundary), from = folder / L"aetherui.ini",
             to = folder / L"shellarchy.ini";
        put(from, L"[ui]\nlanguage=ru\n[пользователь]\nшрифт=Юникод\n");
        put(from.wstring() + L".history.ini", L"history");
        put(fs::path(from.wstring() + L".clipboard.d") / L"10.bmp", L"pixels");
        put(from.wstring() + L".clipboard", L"pinned image 10");
        put(from.wstring() + L".onboarding", L"finished");
        put(from.wstring() + L".layout-1.bin.bak", L"AUILAY01");
        auto cut = bm::config(from.wstring(), to.wstring(), boundary);
        check(!cut.ok, "interrupted migration fails closed");
        check(bm::present(from), "source survives an uncommitted migration");
        auto resumed = bm::config(from.wstring(), to.wstring());
        check(resumed.ok, "interrupted manifest resumes");
        check(get(to).find(L"Юникод") != std::wstring::npos, "Unicode settings survive");
        check(get(fs::path(to.wstring() + L".clipboard.d") / L"10.bmp") == L"pixels", "image blobs survive");
        check(get(to.wstring() + L".onboarding") == L"finished", "onboarding state survives missing old component");
        check(get(to.wstring() + L".layout-1.bin.bak") == L"AUILAY01", "layout backups survive");
        check(!bm::present(from) && bm::present(fs::path(resumed.backup) / L"aetherui.ini"),
              "original retires only after durable backup and commit");
        put(to, L"new user settings");
        check(bm::config(from.wstring(), to.wstring()).ok && get(to) == L"new user settings",
              "repeat cannot revert newer settings");
    }
    {
        auto folder = root / L"conflict", oldFile = folder / L"aetherui.ini", newFile = folder / L"shellarchy.ini";
        put(oldFile, L"old");
        put(newFile, L"new");
        auto r = bm::config(oldFile.wstring(), newFile.wstring());
        check(r.ok && r.conflicts == 1 && get(newFile) == L"new", "existing destination wins without silent overwrite");
        check(get(fs::path(r.backup) / L"aetherui.ini") == L"old", "conflicting legacy data is preserved in backup");
    }
    {
        auto folder = root / L"locked", oldFile = folder / L"aetherui.ini", newFile = folder / L"shellarchy.ini";
        put(oldFile, L"locked settings");
        auto file = CreateFileW(oldFile.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        check(file != INVALID_HANDLE_VALUE, "exclusive legacy file fixture");
        check(!bm::config(oldFile.wstring(), newFile.wstring()).ok && !bm::present(newFile),
              "locked file never creates empty replacement");
        CloseHandle(file);
        check(bm::config(oldFile.wstring(), newFile.wstring()).ok, "retry after unlock succeeds");
    }
    {
        auto folder = root / L"live", oldFile = folder / L"aetherui.ini", newFile = folder / L"shellarchy.ini";
        put(oldFile, L"live settings");
        journal::State s;
        s.pid = GetCurrentProcessId();
        s.started = journal::startTime(GetCurrentProcess());
        check(journal::write(oldFile.wstring() + L".recovery", s), "live owner journal written");
        check(!bm::config(oldFile.wstring(), newFile.wstring()).ok && !bm::present(newFile),
              "live owner prevents migration");
        journal::remove(oldFile.wstring() + L".recovery");
    }
    {
        auto folder = root / L"readonly-recovery", oldFile = folder / L"aetherui.ini",
             newFile = folder / L"shellarchy.ini";
        put(oldFile, L"legacy settings");
        journal::State s;
        s.pid = 0x7ffffffe;
        s.started = 1;
        s.taskbar = 2;
        s.taskbarChanged = true;
        auto oldJournal = oldFile.wstring() + L".recovery";
        check(journal::write(oldJournal, s) && SetFileAttributesW(oldJournal.c_str(), FILE_ATTRIBUTE_READONLY),
              "readonly legacy recovery fixture");
        auto result = bm::config(oldFile.wstring(), newFile.wstring());
        check(result.ok && !bm::present(oldJournal) && bm::present(newFile.wstring() + L".recovery"),
              "readonly journal retires after publication instead of being replayed forever");
        journal::State kept;
        check(journal::read((fs::path(result.backup) / L"aetherui.ini.recovery").wstring(), kept) ==
                      journal::Load::Ok &&
                  kept.taskbarChanged,
              "original readonly journal remains recoverable in backup");
    }
    {
        auto folder = root / L"local";
        put(folder / L"AetherUI" / L"wallpaper-seed.ini", L"seed");
        put(folder / L"AetherUI" / L"desktop-icons.ini", L"already nudged");
        put(folder / L"AetherUI" / L"runtime-old" / L"AetherUISession.exe", L"installed");
        put(folder / L"AetherUI" / L"shell-policy-backup.json", L"original policy");
        auto r = bm::localData(folder.wstring());
        check(r.ok && get(folder / L"Shellarchy" / L"desktop-icons.ini") == L"already nudged",
              "LOCALAPPDATA state migrates");
        check(bm::present(folder / L"AetherUI" / L"runtime-old" / L"AetherUISession.exe"),
              "installed logon runtime stays valid");
        check(bm::present(folder / L"AetherUI" / L"shell-policy-backup.json") &&
                  bm::present(folder / L"Shellarchy" / L"shell-policy-backup.json"),
              "old and new restore tools retain original policy backup");
    }
    {
        auto keyPath = L"Software\\Shellarchy.Tests\\Migration." + std::to_wstring(GetCurrentProcessId());
        HKEY key = nullptr;
        check(RegCreateKeyExW(HKEY_CURRENT_USER, keyPath.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                              nullptr) == ERROR_SUCCESS,
              "private Run key");
        auto exe = root / L"Shellarchy.exe";
        put(exe, L"fixture executable");
        auto oldConfig = (root / L"aetherui.ini").wstring(), newConfig = (root / L"shellarchy.ini").wstring();
        auto forwardSlashConfig = oldConfig;
        std::replace(forwardSlashConfig.begin(), forwardSlashConfig.end(), L'\\', L'/');
        check(SetEnvironmentVariableW(L"SHELLARCHY_TEST_CONFIG", forwardSlashConfig.c_str()),
              "expandable forward-slash legacy config fixture");
        auto old = regString(L"\"C:\\old install\\AetherUI.exe\" --user-config --config \"%SHELLARCHY_TEST_CONFIG%\"",
                             REG_EXPAND_SZ);
        check(bm::setValue(key, bm::LegacyName, old), "legacy autostart seeded");
        check(!bm::autostart(keyPath, exe.wstring() + L".missing", oldConfig, newConfig).ok,
              "missing new executable refuses autostart migration");
        bm::RegistryValue untouched, absent;
        check(bm::registryValue(key, bm::LegacyName, untouched) && untouched.bytes == old.bytes &&
                  bm::registryValue(key, L"Shellarchy", absent) && !absent.present,
              "failed autostart publication preserves the exact old entry");
        auto r = bm::autostart(keyPath, exe.wstring(), oldConfig, newConfig);
        bm::RegistryValue gone, current;
        check(r.ok && bm::registryValue(key, bm::LegacyName, gone) && !gone.present, "legacy Run value removed");
        check(bm::registryValue(key, L"Shellarchy", current) && current.present, "new Run value installed");
        auto value = std::wstring(reinterpret_cast<const wchar_t*>(current.bytes.data()));
        check(value.find(newConfig) != std::wstring::npos && value.find(L"--user-config") != std::wstring::npos,
              "autostart arguments and config mapping survive");
        HKEY backup = nullptr;
        check(RegOpenKeyExW(key, L"ShellarchyMigration", 0, KEY_READ, &backup) == ERROR_SUCCESS,
              "autostart backup exists");
        bm::RegistryValue saved;
        check(bm::registryValue(backup, L"Legacy", saved) && saved.type == REG_EXPAND_SZ && saved.bytes == old.bytes,
              "autostart backup preserves exact bytes and registry type");
        RegCloseKey(backup);
        check(bm::autostart(keyPath, exe.wstring(), oldConfig, newConfig).ok, "autostart repeat is harmless");
        check(bm::setValue(key, bm::LegacyName, old), "legacy duplicate seeded");
        auto newer = regString(L"new user command");
        check(bm::setValue(key, L"Shellarchy", newer), "new autostart conflict seeded");
        check(bm::autostart(keyPath, exe.wstring(), oldConfig, newConfig).ok, "existing new autostart keeps priority");
        check(bm::registryValue(key, L"Shellarchy", current) && current.bytes == newer.bytes,
              "new autostart is not overwritten");
        check(bm::setValue(key, bm::LegacyName, old), "disable legacy seeded");
        check(bm::autostart(keyPath, exe.wstring(), oldConfig, newConfig, true).ok &&
                  bm::registryValue(key, L"Shellarchy", current) && !current.present,
              "disabled autostart retires both names");
        RegCloseKey(key);
        check(RegDeleteTreeW(HKEY_CURRENT_USER, keyPath.c_str()) == ERROR_SUCCESS, "private registry fixture removed");
    }
    check(!bm::relative(L"..\\escape") && !bm::relative(L"C:\\escape") && !bm::relative(L"a\nb"),
          "manifest paths cannot escape roots");
    {
        auto folder = root / L"deferred", from = folder / bm::LegacyIni, to = folder / L"shellarchy.ini";
        put(from, L"original settings");
        put(from.wstring() + L".history.ini", L"original history");
        bm::deferRetirement = true;
        check(bm::config(from.wstring(), to.wstring()).ok && bm::present(from) && bm::present(to),
              "publishing can defer source retirement until registry commit");
        check(get(from) == L"original settings", "failed subsequent operation leaves old installation usable");
        bm::deferRetirement = false;
        check(bm::config(from.wstring(), to.wstring()).ok && !bm::present(from),
              "final retirement resumes after all participants commit");
    }
    {
        auto folder = root / L"shipped", from = folder / bm::LegacyIni, to = folder / L"shellarchy.ini";
        put(from, L"legacy user changes");
        put(to, L"shipped defaults");
        put(folder / L"shellarchy.example.ini", L"shipped defaults");
        check(bm::config(from.wstring(), to.wstring()).ok && get(to) == L"legacy user changes",
              "unpacked defaults cannot hide legacy user settings");
        check(get(to.wstring() + L".shipped-before-migration") == L"shipped defaults",
              "unpacked default config gets its own backup");
    }
    {
        auto folder = root / L"identical-defaults", from = folder / bm::LegacyIni, to = folder / L"shellarchy.ini";
        put(from, L"defaults");
        put(to, L"defaults");
        put(folder / L"shellarchy.example.ini", L"defaults");
        bm::deferRetirement = true;
        check(bm::config(from.wstring(), to.wstring()).ok, "identical defaults publish with deferred retirement");
        bm::deferRetirement = false;
        check(bm::config(from.wstring(), to.wstring()).ok && get(to) == L"defaults",
              "retirement never reimports identical committed defaults");
    }
    {
        auto folder = root / L"torn-marker", from = folder / bm::LegacyIni, to = folder / L"shellarchy.ini";
        put(from, L"uncommitted source");
        check(!bm::config(from.wstring(), to.wstring(), 0).ok, "publication interrupted before first file");
        auto marker =
            folder / (L".shellarchy-migration-" + bm::digest(folder.wstring() + L"|config:aetherui.ini")) / L"complete";
        put(marker, L"torn");
        check(!bm::config(from.wstring(), to.wstring()).ok && bm::present(from) && !bm::present(to),
              "torn commit marker cannot retire unpublished data");
        check(DeleteFileW(marker.c_str()), "private corrupt marker removed for retry");
        check(bm::config(from.wstring(), to.wstring()).ok && get(to) == L"uncommitted source",
              "valid retry resumes after rejecting a torn marker");
    }
    {
        auto folder = root / L"changed-source", from = folder / bm::LegacyIni, to = folder / L"shellarchy.ini";
        put(from, L"before");
        check(!bm::config(from.wstring(), to.wstring(), 0).ok, "source-change fixture interrupted");
        put(from, L"newer user edit");
        check(!bm::config(from.wstring(), to.wstring()).ok && get(from) == L"newer user edit" && !bm::present(to),
              "a newer source is preserved instead of publishing a stale snapshot");
    }
    {
        auto folder = root / L"journals", from = folder / bm::LegacyIni, to = folder / L"shellarchy.ini";
        put(from, L"old config");
        put(from.wstring() + L".recovery", L"legacy journal");
        put(to.wstring() + L".recovery", L"new journal");
        check(!bm::config(from.wstring(), to.wstring()).ok && get(from.wstring() + L".recovery") == L"legacy journal" &&
                  get(to.wstring() + L".recovery") == L"new journal",
              "different recovery journals are never silently merged or dropped");
    }
    {
        auto path = root / L"settings.ini";
        put(path,
            L"\ufeff[applications]\r\nFile Manager=AetherUIFiles.exe\r\nNotes=notepad.exe AetherUI-notes.txt\r\n"
            L"[scratchpad]\r\ncommand=AetherUIQuick.exe "
            L"--quick\r\n[rule:own]\r\nprocess=AetherUIFiles.exe\r\nclass=AetherUI.Files\r\ntitle=AetherUI notes\r\n");
        check(bm::settings(path.wstring(), root), "product executable references migrate transactionally");
        check(ini(path.c_str(), L"applications", L"File Manager") == L"ShellarchyFiles.exe",
              "selected own file manager stays selected");
        check(ini(path.c_str(), L"applications", L"Notes") == L"notepad.exe AetherUI-notes.txt",
              "arbitrary user commands are preserved");
        check(ini(path.c_str(), L"rule:own", L"process") == L"ShellarchyFiles.exe" &&
                  ini(path.c_str(), L"rule:own", L"class") == L"Shellarchy.Files",
              "own process and window-class rules migrate");
        check(ini(path.c_str(), L"rule:own", L"title") == L"AetherUI notes",
              "user-authored title matching is unchanged");
        check(bm::settings(path.wstring(), root) && bm::present(path.wstring() + L".before-shellarchy-settings.bak"),
              "settings migration is repeatable with original backup");
    }
    check(SetEnvironmentVariableW(L"AETHERUI_FAKE_SNAP", L"legacy-test-store") &&
              SetEnvironmentVariableW(L"SHELLARCHY_FAKE_SNAP", nullptr),
          "legacy environment fixture");
    brandenv::inheritLegacy();
    check(bm::environment(L"SHELLARCHY_FAKE_SNAP") == L"legacy-test-store",
          "legacy fake-system alias remains effective");
    check(SetEnvironmentVariableW(L"SHELLARCHY_FAKE_SNAP", L"canonical-test-store"), "canonical environment fixture");
    brandenv::inheritLegacy();
    check(bm::environment(L"SHELLARCHY_FAKE_SNAP") == L"canonical-test-store",
          "explicit new environment overrides old alias");
    const std::wstring prefix = L"shellarchy-migration-tests-";
    check(SetEnvironmentVariableW(L"AETHERUI_SAFE", L"1") && SetEnvironmentVariableW(L"SHELLARCHY_SAFE", L"1"),
          "legacy safe restart fixture");
    brandenv::clearSafe();
    check(bm::environment(L"AETHERUI_SAFE").empty() && bm::environment(L"SHELLARCHY_SAFE").empty(),
          "normal restart cannot resurrect safe mode through the legacy alias");
    check(fs::equivalent(root.parent_path(), fs::path(temp)) &&
              root.filename().wstring().compare(0, prefix.size(), prefix) == 0,
          "cleanup target is the named private temporary root");
    std::error_code ec;
    fs::remove_all(root, ec);
    check(!ec, "private fixtures removed");
    printf("%u brand migration checks passed\n", checks);
}
