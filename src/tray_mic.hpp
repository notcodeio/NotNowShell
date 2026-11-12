#pragma once
// Part of tray.cpp: the microphone mute hotkey (`[keys] micMute=`, Mod+Alt+K by default), its on-screen hint and the panel
// icon shown while the microphone is muted. The microphone is read and switched by a worker (mic_worker.hpp) that sleeps
// until Windows reports a change: the panel never asks the audio service on its own thread and never polls.
// The mute is Windows' own endpoint mute (also shown in Windows' sound settings); NotNow keeps no state of its own, so a
// crash or a forced quit leaves the microphone exactly as Windows has it, and Windows can switch it back as usual.
constexpr UINT MicMsg = WM_APP + 34;
constexpr int MicHotkeyId = 200; // the tray window's only hotkey
static mic::Worker micWorker;
static ui::Osd micHint;
static bool micHintWanted = false; // the next Toggled answer shows the hint (the hotkey, not a click on the panel icon)
static void toggleMic(bool fromHotkey) {
    if (!micWorker.running()) return;
    micHintWanted = micHintWanted || fromHotkey;
    micWorker.toggle();
}
static void bindMic() {
    unbind(tray, MicHotkeyId);
    if (ini(host.config, L"keys", L"micMute", mic::DefaultHotkey).empty()) return; // switched off on the Keys page
    bind(tray, MicHotkeyId, host.config, L"micMute", mic::DefaultHotkey, host.shell);
}
static void startMic() {
    if (!micWorker.start(tray, MicMsg, false, false)) startupLog(host, L"Tray: the microphone worker did not start");
    bindMic();
}
static void stopMic() {
    if (tray) unbind(tray, MicHotkeyId);
    micWorker.stop();
    micHint.destroy();
    micShown = {};
    micHintWanted = false;
}
// MicMsg: a new reading (the state changed in Windows, or our toggle was applied).
static void receiveMic(LPARAM event) {
    micShown = micWorker.read();
    if (event == mic::Toggled && micHintWanted) {
        micHintWanted = false;
        if (!gameFront) { // nothing is drawn over a fullscreen game; the mute itself still happened
            auto hint = mic::hintFor(micShown.known, micShown.muted);
            const wchar_t* text = hint == mic::Hint::Muted     ? tr::pick(L"Microphone off", L"Микрофон выключен")
                                  : hint == mic::Hint::Unmuted ? tr::pick(L"Microphone on", L"Микрофон включён")
                                                               : tr::pick(L"No microphone found", L"Микрофон не найден");
            micHint.show(device, host.config, ui::icons::Microphone, text, hint != mic::Hint::Unmuted);
        }
    }
    if (refreshIndicators()) {
        position();
        kick();
    }
}
