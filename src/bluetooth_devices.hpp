#pragma once
// The Windows side of the Bluetooth page of the quick settings: the paired devices, their sound outputs, their charge, and
// connecting or disconnecting sound devices. Everything here can block (the Bluetooth stack, the audio service, a device that
// does not answer for many seconds), so it all runs on one worker thread that the page starts; the window only takes snapshots
// and posts requests. The pure decisions are in bluetooth_model.hpp.
//
// How a sound device is connected: Windows documents a one-shot property set for its Bluetooth audio driver
// (KSPROPSETID_BtAudio: KSPROPERTY_ONESHOT_RECONNECT / KSPROPERTY_ONESHOT_DISCONNECT, ksmedia.h) that the Settings app uses.
// It is sent to the kernel streaming filter behind each sound endpoint of the device (stereo and hands-free). Mice, keyboards
// and devices with low energy have no documented way to be connected by a program: they are listed with their state only.
//
// Changes come as events, no polling: the audio service tells when an endpoint of a device comes or goes
// (IMMNotificationClient), the Plug and Play manager when the adapter or a device with low energy comes or goes, and the
// radio sends its HCI events (a device connected or disconnected) through CM_Register_Notification on its handle.
#include "bluetooth_model.hpp"
#include "radios.hpp"
#include "device_battery.hpp"
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <bluetoothapis.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
namespace bt {
namespace win {
struct Api {
    HMODULE bluetooth = nullptr, cfgmgr = nullptr;
    HBLUETOOTH_DEVICE_FIND(WINAPI* findFirstDevice)(const BLUETOOTH_DEVICE_SEARCH_PARAMS*, BLUETOOTH_DEVICE_INFO*) = nullptr;
    BOOL(WINAPI* findNextDevice)(HBLUETOOTH_DEVICE_FIND, BLUETOOTH_DEVICE_INFO*) = nullptr;
    BOOL(WINAPI* findDeviceClose)(HBLUETOOTH_DEVICE_FIND) = nullptr;
    HBLUETOOTH_RADIO_FIND(WINAPI* findFirstRadio)(const BLUETOOTH_FIND_RADIO_PARAMS*, HANDLE*) = nullptr;
    BOOL(WINAPI* findRadioClose)(HBLUETOOTH_RADIO_FIND) = nullptr;
    CONFIGRET(WINAPI* registerNotification)(PCM_NOTIFY_FILTER, PVOID, PCM_NOTIFY_CALLBACK, PHCMNOTIFICATION) = nullptr;
    CONFIGRET(WINAPI* unregisterNotification)(HCMNOTIFICATION) = nullptr;
};
inline Api& api() {
    static Api value = [] {
        Api a;
        a.bluetooth = LoadLibraryExW(L"BluetoothApis.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        a.cfgmgr = LoadLibraryExW(L"cfgmgr32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto get = [](HMODULE from, auto& slot, const char* name) {
            if (from) slot = (std::remove_reference_t<decltype(slot)>)GetProcAddress(from, name);
        };
        get(a.bluetooth, a.findFirstDevice, "BluetoothFindFirstDevice");
        get(a.bluetooth, a.findNextDevice, "BluetoothFindNextDevice");
        get(a.bluetooth, a.findDeviceClose, "BluetoothFindDeviceClose");
        get(a.bluetooth, a.findFirstRadio, "BluetoothFindFirstRadio");
        get(a.bluetooth, a.findRadioClose, "BluetoothFindRadioClose");
        get(a.cfgmgr, a.registerNotification, "CM_Register_Notification");
        get(a.cfgmgr, a.unregisterNotification, "CM_Unregister_Notification");
        return a;
    }();
    return value;
}
// The ids are given by hand: Clang here ignores __declspec(uuid), and bthdef.h only declares its GUIDs.
inline const GUID BtAudioSet = {0x7FA06C40, 0xB8F6, 0x4C7E, {0x85, 0x56, 0xE8, 0xC3, 0x3A, 0x12, 0xE5, 0x4D}}; // KSPROPSETID_BtAudio
enum : ULONG { OneshotReconnect = 0, OneshotDisconnect = 1, PropertyGet = 1 /* KSPROPERTY_TYPE_GET */ };
inline const GUID AdapterInterface = {0x0850302A, 0xB344, 0x4FDA, {0x9B, 0xE9, 0x90, 0x57, 0x6B, 0x8D, 0x46, 0xF0}};  // GUID_BTHPORT_DEVICE_INTERFACE
inline const GUID LowEnergyInterface = {0x781AEE18, 0x7733, 0x4CE4, {0xAD, 0xD0, 0x91, 0xF4, 0x1C, 0x67, 0xB5, 0x92}}; // GUID_BLUETOOTHLE_DEVICE_INTERFACE
inline const IID DeviceEnumeratorClass = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
inline const IID DeviceEnumeratorId = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
inline const IID NotificationClientId = {0x7991EEC9, 0x7E89, 0x4D85, {0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0}};
inline const IID DeviceTopologyId = {0x2A07407E, 0x6497, 0x4A18, {0x97, 0x87, 0x32, 0xF7, 0x9B, 0xD0, 0xD9, 0x8F}};
inline const IID PartId = {0xAE2DE0E4, 0x5BCA, 0x4F2D, {0xAA, 0x46, 0x5D, 0x13, 0xF8, 0xFD, 0xB3, 0xA9}};
inline const IID KsControlId = {0x28F54685, 0x06FD, 0x11D2, {0xB2, 0x7A, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
template<class T> struct Ref {
    T* p = nullptr;
    Ref() = default;
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};
// One sound endpoint of a Bluetooth device: the kernel streaming filter behind it (the one that takes the one-shot property).
struct Link {
    unsigned long long address = 0;
    std::wstring filter; // the filter's device id, as the audio service names it
    bool active = false;
};
// Every render and capture endpoint, connected or not, whose filter belongs to one of `addresses`.
inline std::vector<Link> links(IMMDeviceEnumerator* enumerator, const std::vector<unsigned long long>& addresses) {
    std::vector<Link> out;
    Ref<IMMDeviceCollection> all;
    if (!enumerator || FAILED(enumerator->EnumAudioEndpoints(eAll, DEVICE_STATEMASK_ALL, all.put())) || !all) return out;
    UINT count = 0;
    all->GetCount(&count);
    for (UINT i = 0; i < count && i < 256; ++i) {
        Ref<IMMDevice> endpoint;
        if (FAILED(all->Item(i, endpoint.put())) || !endpoint) continue;
        DWORD state = 0;
        endpoint->GetState(&state);
        if (state & DEVICE_STATE_NOTPRESENT) continue;
        Ref<IDeviceTopology> topology;
        if (FAILED(endpoint->Activate(DeviceTopologyId, CLSCTX_ALL, nullptr, (void**)topology.put())) || !topology) continue;
        Ref<IConnector> connector, other;
        if (FAILED(topology->GetConnector(0, connector.put())) || !connector) continue;
        if (FAILED(connector->GetConnectedTo(other.put())) || !other) continue;
        Ref<IPart> part;
        if (FAILED(other->QueryInterface(PartId, (void**)part.put())) || !part) continue;
        Ref<IDeviceTopology> filterTopology;
        if (FAILED(part->GetTopologyObjects(filterTopology.put())) || !filterTopology) continue; // the SDK's GetTopologyObject, misspelt by MinGW
        LPWSTR id = nullptr;
        if (FAILED(filterTopology->GetDeviceId(&id)) || !id) continue;
        std::wstring filter = id;
        CoTaskMemFree(id);
        for (auto address : addresses)
            if (idHasAddress(filter, address)) {
                out.push_back({address, filter, state == DEVICE_STATE_ACTIVE});
                break;
            }
    }
    return out;
}
// Sends the one-shot property to every filter of the device; true when at least one filter took it.
inline bool oneShot(IMMDeviceEnumerator* enumerator, const std::vector<Link>& all, unsigned long long address, bool connect) {
    std::vector<std::wstring> done;
    bool any = false;
    for (const auto& link : all) {
        if (link.address != address || std::find(done.begin(), done.end(), link.filter) != done.end()) continue;
        done.push_back(link.filter);
        Ref<IMMDevice> filter;
        if (FAILED(enumerator->GetDevice(link.filter.c_str(), filter.put())) || !filter) continue;
        Ref<IKsControl> control;
        if (FAILED(filter->Activate(KsControlId, CLSCTX_ALL, nullptr, (void**)control.put())) || !control) continue;
        KSPROPERTY property{};
        property.Set = BtAudioSet;
        property.Id = connect ? OneshotReconnect : OneshotDisconnect;
        property.Flags = PropertyGet;
        ULONG returned = 0;
        HRESULT hr = control->KsProperty(&property, sizeof(property), nullptr, 0, &returned);
        any = any || SUCCEEDED(hr);
    }
    return any;
}
// Paired devices of classic Bluetooth. `adapter` tells whether a radio is there at all.
inline std::vector<Device> paired(bool& adapter) {
    std::vector<Device> out;
    auto& a = api();
    adapter = false;
    if (!a.findFirstDevice || !a.findFirstRadio) return out;
    BLUETOOTH_FIND_RADIO_PARAMS radioParams{sizeof(radioParams)};
    HANDLE radio = nullptr;
    if (HBLUETOOTH_RADIO_FIND find = a.findFirstRadio(&radioParams, &radio)) {
        adapter = true;
        CloseHandle(radio);
        a.findRadioClose(find);
    }
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
    search.dwSize = sizeof(search);
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    search.fReturnConnected = TRUE;
    search.fIssueInquiry = FALSE; // no search for new devices: only what Windows knows
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    HBLUETOOTH_DEVICE_FIND find = a.findFirstDevice(&search, &info);
    if (!find) return out;
    do {
        if (info.fRemembered || info.fAuthenticated) {
            Device d;
            d.address = info.Address.ullLong;
            d.name = info.szName;
            d.kind = kindOfClass(info.ulClassofDevice);
            if (d.kind == Kind::Other) d.kind = kindOfName(d.name);
            d.connected = info.fConnected != FALSE;
            if (!d.name.empty() && std::none_of(out.begin(), out.end(), [&](const Device& o) { return o.address == d.address; })) out.push_back(d);
        }
        info = BLUETOOTH_DEVICE_INFO{};
        info.dwSize = sizeof(info);
    } while (out.size() < 64 && a.findNextDevice(find, &info));
    a.findDeviceClose(find);
    return out;
}
// Paired devices with low energy (Plug and Play keeps one "BTHLE\DEV_<address>" node per device); one that is also a classic
// device of the list (a dual-mode headset) is not listed twice.
inline void lowEnergy(std::vector<Device>& out) {
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"BTHLE", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return;
    SP_DEVINFO_DATA info{sizeof(info)};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info) && i < 256; ++i) {
        wchar_t instance[512]{};
        if (!SetupDiGetDeviceInstanceIdW(set, &info, instance, 512, nullptr)) continue;
        std::wstring id = instance;
        if (_wcsnicmp(id.c_str(), L"BTHLE\\DEV_", 10) || id.size() < 22) continue;
        unsigned long long address = wcstoull(id.substr(10, 12).c_str(), nullptr, 16);
        wchar_t name[256]{};
        DWORD type = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_FRIENDLYNAME, &type, (PBYTE)name, sizeof(name) - 2, nullptr)) {
            const DEVPROPKEY friendly{{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14}; // DEVPKEY_NAME
            DEVPROPTYPE propertyType = 0;
            SetupDiGetDevicePropertyW(set, &info, &friendly, &propertyType, (PBYTE)name, sizeof(name) - 2, nullptr, 0);
        }
        Device d;
        d.address = address;
        d.name = name;
        d.kind = kindOfName(d.name);
        d.lowEnergy = true;
        if (!address || d.name.empty()) continue;
        if (std::any_of(out.begin(), out.end(), [&](const Device& o) { return o.address == address || !_wcsicmp(o.name.c_str(), d.name.c_str()); })) continue;
        out.push_back(d);
    }
    SetupDiDestroyDeviceInfoList(set);
}
// The radio itself through Windows.Devices.Radios (radios.hpp): is there one, and is it on.
inline void radioState(bool& present, bool& on, bool& known) {
    std::vector<radios::Radio> list;
    known = radios::list(list);
    present = on = false;
    for (auto& r : list)
        if (r.kind == radios::Bluetooth) {
            present = true;
            on |= r.state == radios::On;
        }
    radios::release(list);
}
// Wakes the worker on every change the audio service reports (it calls from its own threads).
class Watcher final : public IMMNotificationClient {
  public:
    explicit Watcher(HANDLE signal) : signal_(signal) {}
    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (iid == IID_IUnknown || iid == NotificationClientId) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        auto left = --refs_;
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return wake(); }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return wake(); }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return wake(); }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

  private:
    HRESULT wake() {
        SetEvent(signal_);
        return S_OK;
    }
    HANDLE signal_;
    std::atomic<ULONG> refs_{1};
};
// ---- A fake radio for tests and screenshots (NOTNOW_FAKE_BLUETOOTH=1, =off: radio off, =none: no adapter) -----------------
// Never touches the real stack. The "driver" takes 3 s for every request, like a slow one; the first headset connects and
// disconnects, the second never answers (the attempt runs into its limit), the rest only show their state.
struct Fake {
    std::wstring mode; // empty: the real radio
    std::vector<unsigned long long> on{0xAC3EB1A17A3Dull, 0x0000AABB0002ull};
    static Fake& get() {
        static Fake value = [] {
            Fake f;
            wchar_t text[16]{};
            if (GetEnvironmentVariableW(L"NOTNOW_FAKE_BLUETOOTH", text, 16)) f.mode = text;
            return f;
        }();
        return value;
    }
    bool active() const { return !mode.empty(); }
    bool connected(unsigned long long address) const { return std::find(on.begin(), on.end(), address) != on.end(); }
    void read(bool& adapter, bool& radioOn, std::vector<Device>& out) const {
        adapter = mode != L"none";
        radioOn = adapter && mode != L"off";
        if (!adapter) return;
        auto add = [&](unsigned long long address, const wchar_t* name, Kind kind, int endpoints, bool lowEnergy, int percent) {
            Device d;
            d.address = address;
            d.name = name;
            d.kind = kind;
            d.endpoints = endpoints;
            d.lowEnergy = lowEnergy;
            d.percent = percent;
            d.connected = radioOn && connected(address);
            out.push_back(d);
        };
        add(0xAC3EB1A17A3Dull, L"Pixel Buds Pro", Kind::Headphones, 2, false, 80);
        add(0x407218CC7D1Cull, L"OnePlus Buds Pro 3", Kind::Headphones, 2, false, -1);
        add(0x0000AABB0002ull, L"MX Master 3S", Kind::Mouse, 0, false, 45);
        add(0x0000AABB0003ull, L"Keychron K3", Kind::Keyboard, 0, true, -1);
    }
    bool oneShot(unsigned long long address, bool connect) {
        Sleep(3000);
        if (address != 0xAC3EB1A17A3Dull) return true; // taken, but the device never comes
        if (connect && !connected(address)) on.push_back(address);
        if (!connect) on.erase(std::remove(on.begin(), on.end(), address), on.end());
        return true;
    }
};
} // namespace win
// ---- The service the page talks to ------------------------------------------------------------------------------------------
// start() runs the worker; snapshot() copies what it read last; request() asks to connect or disconnect one device (the row says
// "Connecting…" at once); stop() lets the worker go when the window closes (it never waits for it: an attempt in the driver may
// still run for seconds, and the process ends with the window anyway).
class Service {
  public:
    struct Snapshot {
        bool loaded = false, adapter = false, radioOn = false;
        std::vector<Device> devices;
    };
    void start(HWND notify, UINT message) {
        if (state_) return;
        state_ = std::make_shared<State>();
        state_->signal = CreateEventW(nullptr, FALSE, TRUE, nullptr); // set: the first reading starts at once
        if (!state_->signal) return;
        std::thread(worker, state_, notify, message).detach();
    }
    bool started() const { return state_ != nullptr; }
    void stop() {
        if (!state_) return;
        state_->stop = true;
        SetEvent(state_->signal);
    }
    void refresh() {
        if (state_) SetEvent(state_->signal);
    }
    Snapshot snapshot() const {
        Snapshot out;
        if (!state_) return out;
        std::lock_guard<std::mutex> lock(state_->mutex);
        return state_->now;
    }
    // Marks the row at once and hands the work to the worker. False when the device cannot be connected from here.
    bool request(unsigned long long address, bool connect) {
        if (!state_) return false;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            auto it = std::find_if(state_->now.devices.begin(), state_->now.devices.end(), [&](const Device& d) { return d.address == address; });
            if (it == state_->now.devices.end() || !canToggle(*it)) return false;
            it->attempt = connect ? Attempt::Connecting : Attempt::Disconnecting;
            it->failure = Failure::None;
            it->wanted = connect;
            state_->queue.push_back({address, connect});
        }
        SetEvent(state_->signal);
        return true;
    }

  private:
    struct Ask {
        unsigned long long address;
        bool connect;
    };
    struct State {
        std::mutex mutex;
        Snapshot now;
        std::vector<Ask> queue;
        HANDLE signal = nullptr; // never closed: the window may still set it after the worker has gone
        std::atomic<bool> stop{false};
        std::atomic<HANDLE> radio{nullptr}; // the radio handle the HCI events come on
    };
    // Plug and Play calls from its own thread: only wake the worker. A radio that is about to be removed must let go of its
    // handle right here (Windows waits for that before it removes the adapter); the worker unregisters on its next round.
    static DWORD CALLBACK onPnp(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD) {
        auto state = (State*)context;
        if (action == CM_NOTIFY_ACTION_DEVICEQUERYREMOVE || action == CM_NOTIFY_ACTION_DEVICEREMOVECOMPLETE)
            if (HANDLE radio = state->radio.exchange(nullptr)) CloseHandle(radio);
        SetEvent(state->signal);
        return ERROR_SUCCESS;
    }
    static void worker(std::shared_ptr<State> state, HWND notify, UINT message) {
        HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto& a = win::api();
        auto& fake = win::Fake::get();
        win::Ref<IMMDeviceEnumerator> enumerator;
        CoCreateInstance(win::DeviceEnumeratorClass, nullptr, CLSCTX_ALL, win::DeviceEnumeratorId, (void**)enumerator.put());
        auto watcher = new win::Watcher(state->signal);
        if (enumerator) enumerator->RegisterEndpointNotificationCallback(watcher);
        std::vector<HCMNOTIFICATION> registered;
        auto watchInterface = [&](const GUID& guid) {
            if (!a.registerNotification) return;
            CM_NOTIFY_FILTER filter{};
            filter.cbSize = sizeof(filter);
            filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
            filter.u.DeviceInterface.ClassGuid = guid;
            HCMNOTIFICATION handle = nullptr;
            if (a.registerNotification(&filter, state.get(), onPnp, &handle) == CR_SUCCESS) registered.push_back(handle);
        };
        watchInterface(win::AdapterInterface);    // the adapter came or went (a USB dongle, the radio driver restarted)
        watchInterface(win::LowEnergyInterface);  // a device with low energy came or went
        // The radio's own events (HCI: a device connected or disconnected) arrive on its handle.
        HCMNOTIFICATION radioWatch = nullptr;
        auto dropRadio = [&] {
            if (radioWatch && a.unregisterNotification) a.unregisterNotification(radioWatch);
            radioWatch = nullptr;
            if (HANDLE radio = state->radio.exchange(nullptr)) CloseHandle(radio);
        };
        auto watchRadio = [&] {
            if (radioWatch && !state->radio) dropRadio(); // the callback let the handle go: register anew
            if (radioWatch || !a.findFirstRadio || !a.registerNotification) return;
            BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
            HANDLE radio = nullptr;
            HBLUETOOTH_RADIO_FIND find = a.findFirstRadio(&params, &radio);
            if (!find) return;
            a.findRadioClose(find);
            state->radio = radio;
            CM_NOTIFY_FILTER filter{};
            filter.cbSize = sizeof(filter);
            filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEHANDLE;
            filter.u.DeviceHandle.hTarget = radio;
            if (a.registerNotification(&filter, state.get(), onPnp, &radioWatch) != CR_SUCCESS) {
                radioWatch = nullptr;
                dropRadio();
            }
        };
        struct Running {
            bool active = false, accepted = false, connect = false;
            unsigned long long address = 0;
            ULONGLONG startedAt = 0;
        } running;
        while (!state->stop) {
            // A new request when none is running: send the one-shot property (the driver may take a few seconds itself).
            if (!running.active) {
                Ask ask{};
                bool have = false;
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    if (!state->queue.empty()) {
                        ask = state->queue.front();
                        state->queue.erase(state->queue.begin());
                        have = true;
                    }
                }
                if (have && fake.active()) running = {true, fake.oneShot(ask.address, ask.connect), ask.connect, ask.address, GetTickCount64()};
                else if (have && enumerator) {
                    std::vector<unsigned long long> one{ask.address};
                    auto mine = win::links(enumerator.p, one);
                    running = {true, win::oneShot(enumerator.p, mine, ask.address, ask.connect), ask.connect, ask.address, GetTickCount64()};
                }
            }
            if (state->stop) break;
            // Read everything again.
            Snapshot next;
            if (fake.active()) {
                fake.read(next.adapter, next.radioOn, next.devices);
            } else {
                bool radioKnown = false, radioPresent = false;
                win::radioState(radioPresent, next.radioOn, radioKnown);
                next.devices = win::paired(next.adapter);
                if (radioKnown) next.adapter = next.adapter || radioPresent;
                else next.radioOn = next.adapter; // no answer from Windows.Devices.Radios: a radio that is there counts as on
                if (next.adapter) watchRadio();
                else dropRadio();
                std::vector<unsigned long long> addresses;
                for (auto& d : next.devices) addresses.push_back(d.address);
                auto all = enumerator ? win::links(enumerator.p, addresses) : std::vector<win::Link>{};
                for (auto& d : next.devices) {
                    int count = 0, active = 0;
                    for (auto& link : all)
                        if (link.address == d.address) {
                            ++count;
                            active += link.active ? 1 : 0;
                        }
                    d.endpoints = count;
                    d.connected = connectedOf(d.connected, count, active);
                }
                win::lowEnergy(next.devices);
                std::vector<battery::Device> found;
                battery::detail::readBluetooth(found);
                std::vector<Charge> charges;
                for (auto& f : found) charges.push_back({f.name, f.percent});
                for (auto& d : next.devices) d.percent = chargeOf(d.name, charges);
            }
            next.loaded = true;
            sortDevices(next.devices);
            // The attempt that runs: done, failed, or still waiting for the device.
            DWORD wait = INFINITE;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                keepAttempts(next.devices, state->now.devices);
                if (running.active) {
                    auto it = std::find_if(next.devices.begin(), next.devices.end(), [&](const Device& d) { return d.address == running.address; });
                    double elapsed = (double)(GetTickCount64() - running.startedAt);
                    Progress progress = it == next.devices.end() ? Progress::Failed
                                        : !running.accepted || !next.radioOn ? Progress::Failed
                                                                             : progressOf(running.connect, it->connected, elapsed);
                    if (progress != Progress::Waiting) {
                        running.active = false;
                        if (it != next.devices.end()) {
                            it->attempt = progress == Progress::Done ? Attempt::None : Attempt::Failed;
                            it->failure = progress == Progress::Done ? Failure::None : failureOf(running.connect, next.radioOn, running.accepted);
                        }
                    } else
                        wait = (DWORD)std::max(50.0, AttemptLimitMs - elapsed);
                }
                if (!running.active && !state->queue.empty()) wait = 0; // the next request at once
                state->now = std::move(next);
            }
            if (IsWindow(notify)) PostMessageW(notify, message, 0, 0);
            if (state->stop) break;
            WaitForSingleObject(state->signal, wait);
            if (!state->stop && wait != 0) Sleep(120); // a burst of events (both profiles of a headset, the adapter) is read once
        }
        dropRadio();
        if (a.unregisterNotification)
            for (auto handle : registered) a.unregisterNotification(handle);
        if (enumerator) enumerator->UnregisterEndpointNotificationCallback(watcher);
        watcher->Release();
        if (SUCCEEDED(com)) CoUninitialize();
    }
    std::shared_ptr<State> state_;
};
} // namespace bt
