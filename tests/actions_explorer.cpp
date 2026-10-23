// Actions in Explorer: the classic-menu registry item installs under HKCU only, points at our exe, and one call removes every key.
// A private key stands in for SystemFileAssociations\image\shell, so the machine's real menu is never touched.
#include "../src/actions_verb.hpp"
#include <iostream>
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) std::cout << "FAIL: " << what << std::endl, ++failures;
}
static std::wstring read(const std::wstring& subkey, const wchar_t* name) {
    wchar_t value[1024]{};
    DWORD size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, subkey.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &size);
    return value;
}
int wmain() {
    const wchar_t* root = L"Software\\ShellarchyTest\\ActionsExplorer\\shell";
    auto base = actionsverb::keyOf(root);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\ShellarchyTest\\ActionsExplorer");
    check(!actionsverb::installed(root), "nothing before install");
    actionsverb::sync(root, false, L"", L"", L"");
    check(!actionsverb::installed(root), "off stays off");
    actionsverb::sync(root, true, L"C:\\x y\\ShellarchyActions.exe", L"C:\\x y\\a.ini", L"Actions");
    check(actionsverb::installed(root), "installed when wanted");
    check(read(base, nullptr) == L"Actions" && read(base, L"MultiSelectModel") == L"Player", "label and multi-select model");
    check(read(base + L"\\command", nullptr) == L"\"C:\\x y\\ShellarchyActions.exe\" --config \"C:\\x y\\a.ini\" \"%1\" %*", "command runs our exe with the whole selection");
    actionsverb::sync(root, true, L"C:\\z\\ShellarchyActions.exe", L"C:\\z\\a.ini", L"Actions");
    check(read(base + L"\\command", nullptr).find(L"C:\\z\\") == 1, "a moved exe is rewritten");
    actionsverb::sync(root, false, L"", L"", L"");
    check(!actionsverb::installed(root), "removed with the setting");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\ShellarchyTest\\ActionsExplorer");
    if (!failures) std::cout << "6 actions explorer checks passed" << std::endl;
    return failures ? 1 : 0;
}
