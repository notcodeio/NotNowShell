#pragma once
// Part of tray.cpp: the AI agent status (`[tray] agents=1`, switched in the panel editor, Widgets tab). Data side only: the
// session records that NotNowAgent.exe writes and whether any agent is connected (agents_install.hpp). The icon is drawn in
// tray_indicator_ui.hpp; a click opens the card NotNowAgents.exe (agents_card.cpp) under it.
// The records folder is watched with a change notification that the indicator poll only peeks at (no thread, no file reads
// while nothing changes); while a session works a fast timer turns the icon's ring.
#include "agents_install.hpp"
#include "agents_show.hpp"
namespace agentstatus {
static std::vector<agents::Record> records; // the live sessions, in card order
static bool connected = false;             // at least one agent has our hooks
static int phase = 0;                      // animation step of the icon (ring, blink)
static HANDLE change = INVALID_HANDLE_VALUE;
static std::vector<std::string> pins; // the agents pinned to the panel (`[agents] pinned=`)
static bool loaded = false;
static ULONGLONG connectedAt = 0;
static void stop() {
    if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
    change = INVALID_HANDLE_VALUE;
    records.clear();
    loaded = false;
}
static void readConnected() {
    connected = false;
    for (auto& s : agents::agentSpecs())
        if (agentfiles::present(s.agent) && agentfiles::connected(s.agent)) connected = true; // built-in agents only: an agent of your own has no hooks
    connectedAt = GetTickCount64();
}
// Called by every indicator refresh while the icon is on: true when the records were read again.
static bool poll() {
    if (change == INVALID_HANDLE_VALUE) {
        auto dir = agentfiles::recordsFolder();
        if (!dir.empty())
            change = FindFirstChangeNotificationW(dir.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    }
    bool changed = !loaded || (change != INVALID_HANDLE_VALUE && WaitForSingleObject(change, 0) == WAIT_OBJECT_0);
    static ULONGLONG checkedAt = 0;
    auto tick = GetTickCount64();
    if (!loaded || tick - connectedAt > 30000) readConnected(); // the card may connect or disconnect an agent
    if (!changed && tick - checkedAt < 15000) return false;     // closed windows are noticed within 15 s
    if (changed && change != INVALID_HANDLE_VALUE) FindNextChangeNotification(change);
    checkedAt = tick;
    loaded = true;
    records = agentfiles::readRecords();
    return true;
}
static void readPins(const wchar_t* config) {
    wchar_t value[1024]{};
    GetPrivateProfileStringW(L"agents", L"pinned", L"", value, 1024, config);
    auto next = agents::parsePins(agentfiles::utf8(value));
    bool changed = next != pins;
    pins = next;
    if (changed && loaded) PostMessageW(host.window, EV_REFRESH, 0, 0); // the agents island on the bar changes its length: the panel lays out again
}
static std::wstring stateText(agents::State s) {
    switch (s) {
        case agents::State::Working: return tr::pick(L"working", L"работает");
        case agents::State::Waiting: return tr::pick(L"waiting for you", L"ждёт ответа");
        case agents::State::Done: return tr::pick(L"done", L"готово");
        default: return tr::pick(L"waiting for a task", L"ждёт задачу");
    }
}
// The tooltip: one line per session, or how to connect.
static std::wstring tip() {
    if (!connected && records.empty()) return tr::pick(L"AI agents: click to connect", L"ИИ-агенты: щёлкните, чтобы подключить");
    if (records.empty()) return tr::pick(L"AI agents: no sessions", L"ИИ-агенты: сессий нет");
    std::wstring text;
    for (auto& r : records) text += (text.empty() ? L"" : L"\n") + agentfiles::nameOf(r) + L" — " + stateText(r.state);
    return text;
}
} // namespace agentstatus
