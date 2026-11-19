#pragma once
// Part of tray.cpp: system module data model, sound, network and layout status
// ---- Panel modules: keyboard layout, network, sound, battery, file manager ----
// Explorer's own system icons are not part of the notification protocol, so with the taskbar gone the panel
// shows them itself. They are slots before the drawer button; `[tray] indicators=` picks them and their order.
// Sound and battery are two cells wide (icon, then the percentage).
static bool vertical();
struct Indicator {
    enum Kind { Layout, Network, Battery, Sound, Quick, Media, System, Devices, Speed, Mic, Agents, Shelf, AgentPin, Drawer } kind;
    std::wstring text, tip;
    std::string agent;     // AgentPin: the pinned agent (its id)
    std::wstring text2;    // speed: the upload figure (text holds the download figure)
    int level = 0;         // battery or sound percent
    bool charging = false; // battery: on mains power
    bool muted = false;    // sound: muted, or no device (level then 0)
    bool known = true;     // sound: an output device was read
    int link = 0;          // network: 0 none, 1 Ethernet, 2 Wi-Fi
    bool playing = false;  // media: a track is playing (the glyph is "pause"), else "play"
    int cpu = 0, memory = 0, gpu = 0; // system: load in percent (three mini bars)
    bool gpuKnown = false;
    bool idle = false;     // a module that is on the bar as an island of its own while it has nothing to show (microphone on, nothing playing, no low device): drawn quiet
    // The speed readout is two lines: a column on a vertical panel (two cells high), but on a horizontal one it fits one cell (five characters at most), so the row keeps an even rhythm.
    int cells() const { return kind == Battery || kind == Sound || kind == Devices || (kind == Speed && vertical()) ? 2 : 1; }
    // "Looks the same": the system meters are three bars a few dozen pixels high, so a change of a percent or two is
    // invisible; the tooltip text with the exact figures does not count either (refreshIndicators copies it in quietly).
    // Without this the tray repainted about twice a second for nothing (7.11.2026).
    static int meterStep(int percent) { return sysmon::barHeight(percent, 16); }
    bool same(const Indicator& o) const {
        bool meters = kind == System ? meterStep(cpu) == meterStep(o.cpu) && meterStep(memory) == meterStep(o.memory) &&
                                           meterStep(gpu) == meterStep(o.gpu)
                                     : tip == o.tip && cpu == o.cpu && memory == o.memory && gpu == o.gpu;
        return kind == o.kind && agent == o.agent && text == o.text && text2 == o.text2 && meters && level == o.level && charging == o.charging && link == o.link &&
               muted == o.muted && known == o.known && playing == o.playing && gpuKnown == o.gpuKnown && idle == o.idle;
    }
};
static media::Service mediaService; // polls the system media sessions while the module is on (media.hpp)
static sysmon::Sampler systemSampler; // CPU / memory / GPU load while the `system` module is on (sysmon.hpp)
constexpr UINT MediaMsg = WM_APP + 32;
static std::vector<Indicator> indicators;
static std::vector<battery::Device> deviceList; // the charge of the wireless keyboard, mouse and controllers (UI thread; filled by deviceWorker's messages)
static std::vector<Indicator::Kind> wantedIndicators;
// Widgets the user pulled out of the tray onto the bar (`w-<name>` in `[appearance] panelOrder`, not hidden): read with the
// others, drawn in windows of their own (tray_satellite.hpp), not in the tray row.
static std::vector<Indicator::Kind> detachedKinds;
static std::vector<Indicator> satelliteData;
static void satellitesChanged();
static void agentSatellitesChanged();
// Text/glyph colour of each widget (`[tray] <name>Color=` 0 normal, 1 accent, 2 muted), set in the panel editor; index = Indicator::Kind.
static int indicatorColor[16]{};
static void loadIndicators() {
    wantedIndicators.clear();
    {
        struct Named { const wchar_t* key; Indicator::Kind kind; };
        static const Named names[] = {{L"layoutColor", Indicator::Layout}, {L"networkColor", Indicator::Network}, {L"speedColor", Indicator::Speed},
                                      {L"soundColor", Indicator::Sound},   {L"batteryColor", Indicator::Battery},
                                      {L"quickColor", Indicator::Quick},   {L"systemColor", Indicator::System}};
        for (auto& n : names) indicatorColor[n.kind] = (int)GetPrivateProfileIntW(L"tray", n.key, 0, host.config) % 3;
        // The agent icons follow the colour the other modules use (the keyboard layout's choice) until `[tray] agentsColor=` says otherwise, so they change with the theme like their neighbours.
        indicatorColor[Indicator::Agents] = indicatorColor[Indicator::AgentPin] = (int)GetPrivateProfileIntW(L"tray", L"agentsColor", indicatorColor[Indicator::Layout], host.config) % 3;
    }
    // One-time migration: a panel set up before the quick settings existed gets the new module once (the marker keeps it
    // from coming back when the user removes it).
    if (GetPrivateProfileIntW(L"tray", L"quickMigrated", 0, host.config) == 0) {
        auto text = ini(host.config, L"tray", L"indicators", L"");
        if (!text.empty()) {
            auto names = traylayout::parse(text);
            auto order = panel::parseOrder(ini(host.config, L"appearance", L"panelOrder", L""));
            bool onBar = std::find(order.begin(), order.end(), panel::Block::WQuick) != order.end(); // pulled out onto the bar: it is there
            if (std::find(names.begin(), names.end(), L"quick") == names.end() && !onBar && writeConfigValue(host.config, L"tray", L"indicators", (text + L",quick").c_str()))
                writeConfigValue(host.config, L"tray", L"quickMigrated", L"1");
        } else
            writeConfigValue(host.config, L"tray", L"quickMigrated", L"1");
    }
    for (auto& name : traylayout::parse(ini(host.config, L"tray", L"indicators", L"")))
        if (name == L"layout")
            wantedIndicators.push_back(Indicator::Layout);
        else if (name == L"network")
            wantedIndicators.push_back(Indicator::Network);
        else if (name == L"battery")
            wantedIndicators.push_back(Indicator::Battery);
        else if (name == L"sound")
            wantedIndicators.push_back(Indicator::Sound);
        else if (name == L"quick")
            wantedIndicators.push_back(Indicator::Quick);
        else if (name == L"system")
            wantedIndicators.push_back(Indicator::System);
        else if (name == L"speed")
            wantedIndicators.push_back(Indicator::Speed);
    detachedKinds.clear();
    static const std::pair<const wchar_t*, Indicator::Kind> kinds[] = {
        {L"layout", Indicator::Layout}, {L"network", Indicator::Network}, {L"speed", Indicator::Speed}, {L"sound", Indicator::Sound},
        {L"battery", Indicator::Battery}, {L"quick", Indicator::Quick}, {L"system", Indicator::System}, {L"agents", Indicator::Agents},
        {L"media", Indicator::Media}, {L"mic", Indicator::Mic}, {L"devices", Indicator::Devices}, {L"shelf", Indicator::Shelf}, {L"drawer", Indicator::Drawer}};
    {
        auto hidden = ini(host.config, L"appearance", L"panelHidden", L"");
        unsigned mask = panel::parseMask(hidden);
        // The modules that have a switch of their own: pulled out onto the bar they follow it (an island of a module that is off is not there).
        auto switchedOn = [&](Indicator::Kind kind) {
            switch (kind) {
                case Indicator::Agents: return GetPrivateProfileIntW(L"tray", L"agents", 0, host.config) != 0;
                case Indicator::Shelf: return GetPrivateProfileIntW(L"shelf", L"enabled", 0, host.config) != 0;
                case Indicator::Mic: return GetPrivateProfileIntW(L"tray", L"micIcon", 1, host.config) != 0;
                case Indicator::Devices: return GetPrivateProfileIntW(L"quick", L"devices", 1, host.config) != 0;
                case Indicator::Media: return media::placement(host.config) == media::Placement::Icon;
                case Indicator::Drawer: return GetPrivateProfileIntW(L"tray", L"collapse", 0, host.config) != 0;
                default: return true;
            }
        };
        if (panelEnabled)
            for (auto b : panel::parseOrder(ini(host.config, L"appearance", L"panelOrder", L"")))
                if (panel::isWidget(b) && !(mask & (1u << (int)b)))
                    for (auto& k : kinds)
                        if (std::wstring(k.first) == panel::widgetOf(b) && switchedOn(k.second)) {
                            detachedKinds.push_back(k.second);
                            if (std::find(wantedIndicators.begin(), wantedIndicators.end(), k.second) == wantedIndicators.end())
                                wantedIndicators.push_back(k.second);
                        }
    }
    chevronDetached = std::find(detachedKinds.begin(), detachedKinds.end(), Indicator::Drawer) != detachedKinds.end();
    auto wanted = [&](Indicator::Kind kind) { return std::find(wantedIndicators.begin(), wantedIndicators.end(), kind) != wantedIndicators.end(); }; // already there when the island stands on the bar
    if (GetPrivateProfileIntW(L"quick", L"devices", 1, host.config) != 0 && !wanted(Indicator::Devices)) wantedIndicators.push_back(Indicator::Devices); // shown only while a device is low
    // `[tray] micIcon=1` (the default): a crossed-out microphone while the microphone is muted (tray_mic.hpp), else nothing.
    if (GetPrivateProfileIntW(L"tray", L"micIcon", 1, host.config) != 0 && !wanted(Indicator::Mic)) wantedIndicators.push_back(Indicator::Mic);
    // `[media] mode=icon` (the default): the player is a module of its own, shown while some player exists; its flyout is NotNowQuick --media.
    if (media::placement(host.config) == media::Placement::Icon && !wanted(Indicator::Media)) wantedIndicators.push_back(Indicator::Media);
    // `[tray] agents=1` (panel editor, Widgets tab; off by default): the AI agent status (tray_agents.hpp).
    if (GetPrivateProfileIntW(L"tray", L"agents", 0, host.config) != 0) {
        if (std::find(wantedIndicators.begin(), wantedIndicators.end(), Indicator::Agents) == wantedIndicators.end()) wantedIndicators.push_back(Indicator::Agents); // already there when the island stands on the bar
        wantedIndicators.push_back(Indicator::AgentPin); // one icon per agent pinned in the card (`[agents] pinned=`); none while nothing is pinned
    } else
        agentstatus::stop();
    // `[shelf] enabled=1` (off by default, 17.11.2026; panel editor, Widgets tab): NotNowShelf.exe runs and its icon always stands on the panel.
    if (GetPrivateProfileIntW(L"shelf", L"enabled", 0, host.config) != 0 && !wanted(Indicator::Shelf)) wantedIndicators.push_back(Indicator::Shelf);
    // `[tray] widgetOrder=` (the panel editor writes it after the chips were dragged): the order of all the modules in the row, the ones with a
    // switch of their own among them. The ones it does not name keep their place after the named ones (the agent pins follow their module).
    auto chipOrder = traylayout::parse(ini(host.config, L"tray", L"widgetOrder", L""));
    if (!chipOrder.empty()) {
        auto rank = [&](Indicator::Kind kind) {
            if (kind == Indicator::AgentPin) kind = Indicator::Agents;
            for (auto& k : kinds)
                if (k.second == kind) {
                    auto at = std::find(chipOrder.begin(), chipOrder.end(), k.first);
                    return (size_t)(at - chipOrder.begin());
                }
            return chipOrder.size();
        };
        std::stable_sort(wantedIndicators.begin(), wantedIndicators.end(), [&](Indicator::Kind a, Indicator::Kind b) { return rank(a) < rank(b); });
    }
}
// The file shelf (NotNowShelf.exe, src/shelf.cpp): its window says how many files lie on it in a window property.
static HWND shelfWindow() { return FindWindowW(L"NotNow.Shelf", nullptr); }
static int shelfCount() {
    HWND w = shelfWindow();
    return w ? (int)(INT_PTR)GetPropW(w, L"NotNow.Shelf.Count") : 0;
}
// The default microphone as the mic worker last read it (tray_mic.hpp); never read on this thread.
static mic::State micShown;
static void toggleMic(bool fromHotkey); // tray_mic.hpp
// Master volume behind the sound module. COM is initialised lazily on the tray (UI) thread.
static audio::Endpoint endpoint;
static float volumeLevel = 0;
static BOOL volumeMuted = FALSE;
static bool volumeKnown = false, comReady = false;
static void readVolume() {
    if (!comReady) {
        auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        comReady = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
        if (comReady) endpoint.watcher = new audio::ChangeFlag;
    }
    // The audio service says when the volume, the mute state or the output device changes: nothing to ask in between.
    if (volumeKnown && endpoint.watcher && !endpoint.watcher->dirty.exchange(false)) return;
    if (endpoint.watcher) endpoint.watcher->dirty = false;
    float level = 0;
    BOOL muted = FALSE;
    volumeKnown = comReady && endpoint.read(level, muted);
    if (volumeKnown) {
        volumeLevel = level;
        volumeMuted = muted;
    }
}
static void nudgeVolume(int notches) {
    readVolume();
    if (!volumeKnown) return;
    float next = mixer::stepped(volumeLevel, notches);
    if (endpoint.setLevel(next)) {
        volumeLevel = next;
        if (next > 0.f && volumeMuted && endpoint.setMute(FALSE)) volumeMuted = FALSE;
    }
}
static void toggleVolumeMute() {
    readVolume();
    if (volumeKnown && endpoint.setMute(!volumeMuted)) volumeMuted = !volumeMuted;
}
static std::wstring layoutCode(std::wstring* name) {
    DWORD thread = 0;
    if (auto foreground = GetForegroundWindow()) thread = GetWindowThreadProcessId(foreground, nullptr);
    LANGID language = LOWORD((UINT_PTR)GetKeyboardLayout(thread));
    wchar_t code[16]{}, full[64]{};
    GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SISO639LANGNAME, code, 16);
    GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SLOCALIZEDLANGUAGENAME, full, 64);
    if (name) *name = full;
    std::wstring text = code;
    for (auto& c : text) c = (wchar_t)towupper(c);
    return text.empty() ? L"?" : text;
}
// 0 = no connection, 1 = Ethernet, 2 = Wi-Fi: the best adapter that is up and has a gateway.
// Network changes (an interface up or down, a route such as the default gateway) mark the link for a fresh read; the adapter
// table is read then, and once a minute for safety, instead of every 5 s (7.11.2026). The callbacks run on system threads and
// only set the flag; iphlpapi is loaded on demand like GetAdaptersAddresses below.
namespace netwatch {
static std::atomic<bool> dirty{true};
static HANDLE interfaces = nullptr, routes = nullptr;
// The row and notification type are not read: plain pointers keep this free of the netioapi types (not declared in this build).
using Callback = void(WINAPI*)(PVOID, PVOID, int);
static void WINAPI onChange(PVOID, PVOID, int) { dirty = true; }
static HMODULE library() {
    static HMODULE module = LoadLibraryW(L"iphlpapi.dll");
    return module;
}
static bool watching() { return interfaces && routes; }
static void stop() {
    using Cancel = DWORD(WINAPI*)(HANDLE);
    auto cancel = library() ? (Cancel)GetProcAddress(library(), "CancelMibChangeNotify2") : nullptr;
    for (auto handle : {&interfaces, &routes}) {
        if (*handle && cancel) cancel(*handle); // waits for a callback in flight
        *handle = nullptr;
    }
}
static void start() {
    if (watching()) return;
    stop();
    using Notify = DWORD(WINAPI*)(USHORT, Callback, PVOID, BOOLEAN, HANDLE*); // NotifyIpInterfaceChange, NotifyRouteChange2
    if (!library()) return;
    auto onInterfaces = (Notify)GetProcAddress(library(), "NotifyIpInterfaceChange");
    auto onRoutes = (Notify)GetProcAddress(library(), "NotifyRouteChange2");
    if (!onInterfaces || !onRoutes || onInterfaces(AF_UNSPEC, onChange, nullptr, FALSE, &interfaces) != NO_ERROR ||
        onRoutes(AF_UNSPEC, onChange, nullptr, FALSE, &routes) != NO_ERROR)
        stop(); // the 5 s poll stays
    dirty = true;
}
} // namespace netwatch
// Network speed: the byte counters of the adapters that carry the traffic (up, with a gateway, Ethernet or Wi-Fi: virtual
// switches and VPN taps would count the same bytes twice). One read of the interface table per second, no worker thread.
static std::vector<DWORD> trafficAdapters; // IfIndex of those adapters, refreshed by networkLink()
static int networkLink(); // fills trafficAdapters
static bool readTraffic(unsigned long& in, unsigned long& out) {
    using Table = DWORD(WINAPI*)(PMIB_IFTABLE, PULONG, BOOL);
    static Table table = []() -> Table {
        auto library = LoadLibraryW(L"iphlpapi.dll");
        return library ? (Table)GetProcAddress(library, "GetIfTable") : nullptr;
    }();
    if (!table) return false;
    ULONG size = 0;
    table(nullptr, &size, FALSE);
    if (!size) return false;
    std::vector<uint8_t> buffer(size);
    auto rows = (PMIB_IFTABLE)buffer.data();
    if (table(rows, &size, FALSE) != NO_ERROR) return false;
    in = out = 0;
    for (DWORD k = 0; k < rows->dwNumEntries; ++k)
        if (std::find(trafficAdapters.begin(), trafficAdapters.end(), rows->table[k].dwIndex) != trafficAdapters.end()) {
            in += rows->table[k].dwInOctets;
            out += rows->table[k].dwOutOctets;
        }
    return true;
}
static int networkLink() {
    using Fn = ULONG(WINAPI*)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
    static Fn adapters = []() -> Fn {
        auto library = LoadLibraryW(L"iphlpapi.dll");
        return library ? (Fn)GetProcAddress(library, "GetAdaptersAddresses") : nullptr;
    }();
    if (!adapters) return 0;
    ULONG size = 16384;
    std::vector<uint8_t> buffer(size);
    ULONG result = adapters(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS, nullptr,
                            (PIP_ADAPTER_ADDRESSES)buffer.data(), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = adapters(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS, nullptr,
                          (PIP_ADAPTER_ADDRESSES)buffer.data(), &size);
    }
    if (result != NO_ERROR) return 0;
    int best = 0;
    trafficAdapters.clear();
    for (auto a = (PIP_ADAPTER_ADDRESSES)buffer.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || !a->FirstGatewayAddress) continue;
        if (a->IfType == IF_TYPE_IEEE80211 || a->IfType == IF_TYPE_ETHERNET_CSMACD) trafficAdapters.push_back(a->IfIndex);
        if (a->IfType == IF_TYPE_IEEE80211) best = std::max(best, 2);
        if (a->IfType == IF_TYPE_ETHERNET_CSMACD) best = std::max(best, 1);
    }
    return best;
}
// Rebuilds the indicator list from the system; returns true when anything visible changed.
// What the panel editor paints (tray_preview.hpp): a copy of the figures of every module, row and bar widgets alike, taken on this
// thread after each refresh and read on the panel's thread.
static std::mutex previewLock;
static std::vector<Indicator> previewData;
static std::atomic<bool> previewChevron{false}; // the drawer button is in the tray (set by position())
static void publishPreview() {
    std::lock_guard<std::mutex> hold(previewLock);
    previewData = indicators;
    previewData.insert(previewData.end(), satelliteData.begin(), satelliteData.end());
}
static bool refreshIndicators() {
    std::vector<Indicator> now;
    auto detached = [&](Indicator::Kind kind) { return std::find(detachedKinds.begin(), detachedKinds.end(), kind) != detachedKinds.end(); };
    for (auto kind : wantedIndicators) {
        Indicator i{kind};
        if (kind == Indicator::AgentPin) {
            agentstatus::poll();
            agentstatus::readPins(host.config);
            auto stamp = agentfiles::fileTimeNow();
            for (auto& id : agentstatus::pins) {
                Indicator p{kind};
                p.agent = id;
                auto state = agents::summaryFor(agentstatus::records, id, stamp);
                p.link = (int)state; // agents::State: 0 ready, 1 working, 2 waiting, 3 done
                p.level = state == agents::State::Working || state == agents::State::Waiting ? agentstatus::phase : 0;
                p.text = agentfiles::agentDisplayName(id);
                p.tip = p.text + L" — " + agentstatus::stateText(state);
                now.push_back(p);
            }
            continue;
        }
        if (kind == Indicator::Layout) {
            std::wstring name;
            i.text = layoutCode(&name);
            i.tip = std::wstring(tr::pick(L"Keyboard layout: ", L"Раскладка: ")) + name;
        } else if (kind == Indicator::Network) {
            {
                // The adapter table is comparatively costly (about a millisecond): read when the network changed (netwatch), else
                // every 60 s; every 5 s when the change notifications are not available.
                static int cachedLink = 0;
                static ULONGLONG cachedAt = 0;
                auto tick = GetTickCount64();
                bool changed = netwatch::dirty.exchange(false);
                if (!cachedAt || changed || tick - cachedAt >= (netwatch::watching() ? 60000u : 5000u)) {
                    cachedLink = networkLink();
                    cachedAt = tick;
                }
                i.link = cachedLink;
            }
            i.tip = i.link == 2 ? tr::pick(L"Network: Wi-Fi", L"Сеть: Wi-Fi")
                    : i.link == 1 ? tr::pick(L"Network: Ethernet", L"Сеть: Ethernet")
                                  : tr::pick(L"No network connection", L"Нет подключения к сети");
        } else if (kind == Indicator::Quick) {
            i.tip = tr::pick(L"Quick settings", L"Быстрые настройки");
        } else if (kind == Indicator::System) {
            auto load = systemSampler.snapshot();
            i.cpu = load.cpu;
            i.memory = load.memory;
            i.gpu = load.gpu;
            i.gpuKnown = load.gpuKnown;
            i.tip = sysmon::tipText(load, tr::russian());
        } else if (kind == Indicator::Speed) {
            static unsigned long lastIn = 0, lastOut = 0;
            static ULONGLONG lastAt = 0, adaptersAt = 0;
            auto tick = GetTickCount64();
            if (!adaptersAt || tick - adaptersAt >= 30000) { // which adapters carry the traffic: not every second
                networkLink();
                adaptersAt = tick;
            }
            static unsigned long long down = 0, up = 0; // the last full-second figures: refreshes in between (other events) reuse them
            unsigned long in = 0, out = 0;
            if (tick - lastAt >= 700 && readTraffic(in, out)) {
                bool first = !lastAt;
                down = first ? 0 : sysmon::rateFrom(lastIn, in, tick - lastAt);
                up = first ? 0 : sysmon::rateFrom(lastOut, out, tick - lastAt);
                lastIn = in;
                lastOut = out;
                lastAt = tick;
            }
            bool ru = tr::russian();
            i.text = L"↓" + sysmon::rateShort(down, ru);
            i.text2 = L"↑" + sysmon::rateShort(up, ru);
            i.tip = std::wstring(tr::pick(L"Network speed: ", L"Скорость сети: ")) + L"↓ " + sysmon::rateText(down, ru) + L", ↑ " + sysmon::rateText(up, ru);
        } else if (kind == Indicator::Devices) {
            const battery::Device* lowest = nullptr; // the emptiest device that is not on a charger
            for (auto& d : deviceList)
                if (battery::isLow(d) && (!lowest || d.percent < lowest->percent)) lowest = &d;
            if (!lowest && detached(kind)) { // an island on the bar stays in its place: the device that is emptiest, quietly, or just the keyboard
                const battery::Device* emptiest = nullptr;
                for (auto& d : deviceList)
                    if (!emptiest || d.percent < emptiest->percent) emptiest = &d;
                i.idle = true;
                i.level = emptiest ? emptiest->percent : -1;
                i.text = emptiest ? emptiest->name : L"";
                i.tip = emptiest ? emptiest->name + L" " + std::to_wstring(emptiest->percent) + L"%"
                                 : std::wstring(tr::pick(L"Wireless devices: nothing to charge", L"Беспроводные устройства: заряжать нечего"));
                now.push_back(i);
                continue;
            }
            if (!lowest) continue;
            i.level = lowest->percent;
            i.text = lowest->name;
            i.tip = lowest->name + L" " + std::to_wstring(lowest->percent) + L"%" + tr::pick(L", charge it", L", пора зарядить");
        } else if (kind == Indicator::Mic) {
            if (!mic::trayIconShown(true, micShown.known, micShown.muted)) {
                if (!detached(kind)) continue;
                i.idle = true; // an island on the bar: the microphone is on (or there is none), shown quietly
                i.text = micShown.name;
                i.tip = tr::pick(L"Microphone: ", L"Микрофон: ") + micShown.name + tr::pick(L". Middle click turns it off", L". Средняя кнопка мыши выключает");
                now.push_back(i);
                continue;
            }
            i.muted = true;
            i.text = micShown.name;
            i.tip = tr::pick(L"Microphone off: ", L"Микрофон выключен: ") + micShown.name +
                    tr::pick(L". Middle click turns it on", L". Средняя кнопка мыши включает");
        } else if (kind == Indicator::Agents) {
            agentstatus::poll();
            auto state = agents::summary(agentstatus::records);
            i.known = agentstatus::connected || !agentstatus::records.empty();
            i.link = (int)state; // agents::State: 0 ready, 1 working, 2 waiting, 3 done
            i.level = state == agents::State::Working || state == agents::State::Waiting ? agentstatus::phase : 0; // a new step of the animation repaints
            int waiting = agents::waitingCount(agentstatus::records);
            i.text = waiting > 0 ? std::to_wstring(waiting) : L"";
            i.tip = agentstatus::tip();
        } else if (kind == Indicator::Drawer) { // the drawer button on the bar: closed, or open while the drawer is
            i.level = drawerOpen ? 1 : 0;
            i.tip = std::wstring(tr::get(tr::TipHiddenIcons)) + tr::pick(L" · right click: arrange", L" · правая кнопка: настроить");
        } else if (kind == Indicator::Shelf) {
            int count = shelfCount();
            // An ordinary panel icon, always shown while the shelf is on; the count badge only when something lies on it.
            i.level = count;
            i.text = count > 0 ? std::to_wstring(count) : L"";
            i.tip = std::wstring(tr::pick(L"File shelf", L"Полка для файлов")) + (count > 0 ? L": " + shelf::countText((size_t)count, tr::russian()) : L"");
        } else if (kind == Indicator::Media) {
            auto session = mediaService.snapshot();

            if (!session.present()) { // nothing is playing anywhere: the module is not shown, an island on the bar stays in its place
                if (!detached(kind)) continue;
                i.idle = true;
                i.tip = tr::pick(L"Player: nothing is playing", L"Плеер: ничего не играет");
                now.push_back(i);
                continue;
            }
            i.playing = session.playing();
            i.tip = media::headline(session) + (session.app.empty() || session.title.empty() ? L"" : L"  ·  " + session.app);
        } else if (kind == Indicator::Sound) {
            readVolume();
            i.known = volumeKnown;
            i.muted = !volumeKnown || volumeMuted;
            i.level = volumeKnown ? mixer::percent(volumeLevel) : 0;
            auto percent = std::to_wstring(i.level) + L"%";
            i.tip = !volumeKnown ? tr::get(tr::TipSoundOff)
                    : volumeMuted ? tr::get(tr::TipSoundMuted)
                                  : tr::format(tr::get(tr::TipSound), percent);
        } else {
            SYSTEM_POWER_STATUS power{};
            if (!GetSystemPowerStatus(&power) || (power.BatteryFlag & 128) || power.BatteryLifePercent > 100) continue; // no battery
            i.level = power.BatteryLifePercent;
            i.charging = power.ACLineStatus == 1;
            i.tip = tr::pick(L"Battery ", L"Батарея ") + std::to_wstring(i.level) + L"%" +
                    (i.charging ? tr::pick(L", on mains power", L", питание от сети") : L"");
        }
        now.push_back(i);
    }
    { // the widgets on the bar leave the row: their figures go to their own windows
        std::vector<Indicator> row, out;
        bool agentsOut = std::find(detachedKinds.begin(), detachedKinds.end(), Indicator::Agents) != detachedKinds.end();
        for (auto& i : now) // the pinned agents travel with the general agents icon
            ((std::find(detachedKinds.begin(), detachedKinds.end(), i.kind) != detachedKinds.end() || (i.kind == Indicator::AgentPin && agentsOut)) ? out : row).push_back(i);
        bool moved = out.size() != satelliteData.size();
        for (size_t k = 0; !moved && k < out.size(); ++k) moved = !out[k].same(satelliteData[k]);
        satelliteData = out;
        if (moved) satellitesChanged();
        now = row;
    }
    bool changed = now.size() != indicators.size();
    for (size_t k = 0; !changed && k < now.size(); ++k) changed = !now[k].same(indicators[k]);
    if (changed)
        indicators = now;
    else
        for (size_t k = 0; k < now.size(); ++k)
            if (now[k].kind == Indicator::System) indicators[k] = now[k]; // exact figures for the tooltip, no repaint
    publishPreview();
    return changed;
}
