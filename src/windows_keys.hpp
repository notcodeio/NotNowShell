#pragma once
// Part of windows.cpp: the tiling hotkeys. Moved here so the window module can grow the IPC binds
// without pushing windows.cpp over the file-size line.
static std::vector<std::pair<UINT, UINT>> reservedTilingChords() {
    std::vector<std::pair<UINT, UINT>> result;
    auto reserve = [&](const wchar_t* key, const wchar_t* fallback) {
        UINT modifiers = 0, virtualKey = 0;
        if (parseHotkey(ini(host.config, L"keys", key, fallback), modifiers, virtualKey, modifierFor(host.config, host.shell)))
            result.push_back({modifiers & ~(UINT)MOD_NOREPEAT, virtualKey});
    };
    const std::pair<const wchar_t*, const wchar_t*> defaults[] = {
        {L"tile", L"Mod+T"}, {L"float", L"Mod+F"}, {L"next", L"Mod+J"}, {L"previous", L"Mod+K"},
        {L"layout", L"Mod+L"}, {L"growMaster", L"Mod+O"}, {L"shrinkMaster", L"Mod+I"},
        {L"launcher", L"Mod+Space"}, {L"settings", L"Mod+S"}, {L"emergency", L"Ctrl+Alt+Shift+Escape"},
        {L"pin", L"Mod+P"}, {L"scratchpad", L"Mod+Grave"}, {L"scratchpad2", L""}, {L"scratchpad3", L""}};
    for (const auto& entry : defaults) reserve(entry.first, entry.second);
    for (int index = 1; index <= spaces; ++index) {
        auto suffix = std::to_wstring(index);
        reserve((L"workspace" + suffix).c_str(), (L"Mod+" + suffix).c_str());
        reserve((L"move" + suffix).c_str(), (L"Mod+Shift+" + suffix).c_str());
    }
    return result;
}
static bool optionalChord(const std::wstring& value, const std::vector<std::pair<UINT, UINT>>& reserved,
                          std::pair<UINT, UINT>& chord) {
    UINT modifiers = 0, virtualKey = 0;
    if (!parseHotkey(value, modifiers, virtualKey, modifierFor(host.config, host.shell)) ||
        !safeOptionalHotkey(modifiers, virtualKey)) return false;
    chord = {modifiers & ~(UINT)MOD_NOREPEAT, virtualKey};
    return std::find(reserved.begin(), reserved.end(), chord) == reserved.end();
}
static void bindKeys() {
    auto h = &host;
    // Every shortcut is registered even when an earlier one fails.
    bool ok = bind(sink, ToggleTile, h->config, L"tile", L"Mod+T", host.shell);
    ok = bind(sink, ToggleFloat, h->config, L"float", L"Mod+F", host.shell) && ok;
    ok = bind(sink, FocusNext, h->config, L"next", L"Mod+J", host.shell) && ok;
    ok = bind(sink, FocusPrevious, h->config, L"previous", L"Mod+K", host.shell) && ok;
    ok = bind(sink, NextLayout, h->config, L"layout", L"Mod+L", host.shell) && ok;
    ok = bind(sink, GrowMaster, h->config, L"growMaster", L"Mod+O", host.shell) && ok;
    ok = bind(sink, ShrinkMaster, h->config, L"shrinkMaster", L"Mod+I", host.shell) && ok;
    // Pin and the scratchpads can be switched off by emptying their key; scratchpads 2 and 3 are off until a key is set.
    auto optionalKey = [&](int id, const wchar_t* key, const wchar_t* fallback) {
        if (ini(h->config, L"keys", key, fallback).empty()) return true;
        return bind(sink, id, h->config, key, fallback, host.shell);
    };
    ok = optionalKey(TogglePin, L"pin", L"Mod+P") && ok;
    ok = optionalKey(Scratchpad, L"scratchpad", L"Mod+Grave") && ok;
    ok = optionalKey(Scratchpad2, L"scratchpad2", L"") && ok;
    ok = optionalKey(Scratchpad3, L"scratchpad3", L"") && ok;
    bool optionalOk = true;
    auto reserved = reservedTilingChords();
    const wchar_t* optionalKeys[] = {L"focusLeft", L"focusRight", L"focusUp", L"focusDown",
                                    L"swapLeft", L"swapRight", L"swapUp", L"swapDown", L"undoTiling"};
    for (int index = 0; index < 9; ++index) {
        if (!tiling) break;
        if (index == 8 && !smartTiling && !ribbonTiling && !groupTiling) continue;
        auto value = ini(h->config, L"keys", optionalKeys[index]);
        if (value.empty()) continue;
        std::pair<UINT, UINT> chord;
        bool safe = optionalChord(value, reserved, chord);
        if (safe) reserved.push_back(chord);
        optionalOk = (safe && bind(sink, FocusLeft + index, h->config, optionalKeys[index], L"", host.shell)) && optionalOk;
    }
    if (!optionalOk) {
        startupLog(host, L"Some optional tiling shortcuts are unsafe or unavailable.");
        PostMessageW(host.window, EV_TILING_NOTICE, 4, 0);
    }
    for (int i = 0; i < spaces; ++i) {
        auto n = std::to_wstring(i + 1);
        ok = bind(sink, Workspace + i, h->config, (L"workspace" + n).c_str(), (L"Mod+" + n).c_str(), host.shell) && ok;
        ok = bind(sink, MoveWorkspace + i, h->config, (L"move" + n).c_str(), (L"Mod+Shift+" + n).c_str(), host.shell) &&
             ok;
    }
    if (!ok) OutputDebugStringW(L"NotNow Shell: some window shortcuts are unavailable; edit [keys] in notnow.ini.\n");
    ipcBindScripts(reserved);
}
