#pragma once
// Pure helpers of the microphone controls (no COM, no windows): the mixer's "Input" section, the mute hotkey of the panel
// and its on-screen hint. Tested in tests/audio.cpp.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
namespace mic {
// ---- Requests to an audio worker ------------------------------------------------------------------------------------------
// The window moves its slider at once and sends the wanted value to a worker; each request bumps a counter. A reading the
// worker took after request `applied` is shown only when no newer request was made meanwhile and the slider is not held:
// otherwise a reading in flight would pull the slider back.
inline bool takeReading(unsigned applied, unsigned latest, bool dragging) { return !dragging && applied == latest; }

// ---- Mute -----------------------------------------------------------------------------------------------------------------
// The hotkey's answer: 1 mute, 0 unmute, -1 nothing to do (no microphone, or its state is not known yet).
inline int toggled(bool known, bool muted) { return known ? (muted ? 0 : 1) : -1; }
// What the on-screen hint says after the hotkey. `known` false: there is no microphone to switch.
enum class Hint { Muted, Unmuted, NoDevice };
inline Hint hintFor(bool known, bool muted) { return !known ? Hint::NoDevice : muted ? Hint::Muted : Hint::Unmuted; }
// The panel shows its icon only while a microphone exists and is muted (the mute is Windows' own: it is also seen there).
inline bool trayIconShown(bool enabled, bool known, bool muted) { return enabled && known && muted; }

// ---- Level meter ----------------------------------------------------------------------------------------------------------
// Peak meter under the slider: rises fast, falls slowly, so a short word stays readable. `dt` in seconds.
inline float meterStep(float shown, float peak, float dt) {
    peak = std::clamp(peak, 0.f, 1.f);
    float rate = peak > shown ? 45.f : 7.f;
    float next = shown + (peak - shown) * (1.f - std::exp(-rate * std::max(dt, 0.f)));
    return std::fabs(next - peak) < .003f ? peak : next;
}

// ---- Devices --------------------------------------------------------------------------------------------------------------
struct Entry {
    std::wstring id, name;
    bool current = false;
};
// Index of the default device in the list, -1 when none is marked.
inline int currentIndex(const std::vector<Entry>& list) {
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].current) return (int)i;
    return -1;
}
// The device name opens a list only when there is something to choose.
inline bool menuWanted(const std::vector<Entry>& list) { return list.size() > 1; }
// The id to switch to after the user picked menu item `picked` (0-based), "" when nothing has to change.
inline std::wstring switchTarget(const std::vector<Entry>& list, int picked) {
    if (picked < 0 || picked >= (int)list.size() || list[picked].current) return L"";
    return list[picked].id;
}
// Outcome of a switch as the "Input" section shows it: a failure stays until the next successful switch or the window closes.
enum class Switch { Idle, Pending, Failed };
inline Switch afterSwitch(bool ok) { return ok ? Switch::Idle : Switch::Failed; }

// ---- Layout of the "Input" section (logical pixels) -----------------------------------------------------------------------
constexpr int SectionCaption = 28, Row = 56, SectionEnd = 4, Notice = 44;
inline int sectionHeight(bool notice) { return SectionCaption + Row + SectionEnd + (notice ? Notice : 0); }

// ---- Hotkey ---------------------------------------------------------------------------------------------------------------
// `[keys] micMute=`: Mod+Alt+K is Win+Alt+K with the recommended Win modifier, the chord Windows 11 itself uses for the
// microphone in calls; an empty value switches the hotkey off.
inline const wchar_t* DefaultHotkey = L"Win+Alt+K";

// ---- Test devices -----------------------------------------------------------------------------------------------------------
// NOTNOW_FAKE_MIC=<n> (n = 0..4) replaces the real microphones with n test devices kept in memory, so the section can be
// tried and photographed on a PC without one; NOTNOW_FAKE_MIC_FAIL=1 makes every device switch fail. Windows' sound is
// never touched in this mode.
struct Fake {
    std::vector<Entry> list;
    float level = .6f;
    bool muted = false, failSwitch = false;
    static Fake make(int count, bool fail) {
        Fake f;
        f.failSwitch = fail;
        static const wchar_t* names[] = {L"Microphone (USB Audio)", L"Headset Microphone (Bluetooth)", L"Line In (Audio Interface)",
                                         L"Webcam Microphone"};
        for (int i = 0; i < std::clamp(count, 0, 4); ++i) f.list.push_back({L"fake-mic-" + std::to_wstring(i), names[i], i == 0});
        return f;
    }
    bool present() const { return currentIndex(list) >= 0; }
    std::wstring name() const {
        int at = currentIndex(list);
        return at < 0 ? L"" : list[at].name;
    }
    bool select(const std::wstring& id) {
        if (failSwitch) return false;
        bool found = false;
        for (auto& e : list) found |= e.id == id;
        if (!found) return false;
        for (auto& e : list) e.current = e.id == id;
        return true;
    }
    // A slow wave while not muted, so the meter can be seen moving in a screenshot.
    float peak(double seconds) const { return muted || !present() ? 0.f : (float)(.35 + .25 * std::sin(seconds * 5.0)); }
};
} // namespace mic
