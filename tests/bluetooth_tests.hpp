#pragma once
#include "../src/bluetooth_model.hpp"
template<class Check> void runBluetoothTests(Check check) {
    using namespace bt;
    // Class of Device
    check(kindOfClass(0x240404) == Kind::Headphones && kindOfClass(0x240418) == Kind::Headphones && kindOfClass(0x200408) == Kind::Headphones,
          "bluetooth: a wearable headset, headphones and hands-free are headphones");
    check(kindOfClass(0x240414) == Kind::Speaker, "bluetooth: a loudspeaker is a speaker");
    check(kindOfClass(0x002540) == Kind::Keyboard && kindOfClass(0x002580) == Kind::Mouse && kindOfClass(0x002508) == Kind::Gamepad && kindOfClass(0x0025C0) == Kind::Keyboard,
          "bluetooth: peripherals: keyboard, mouse, gamepad, combo");
    check(kindOfClass(0x5A020C) == Kind::Phone && kindOfClass(0x10010C) == Kind::Computer && kindOfClass(0) == Kind::Other, "bluetooth: phone, computer, unknown");
    check(kindOfName(L"MX Master 3S Mouse") == Kind::Mouse && kindOfName(L"Keychron K3 Keyboard") == Kind::Keyboard && kindOfName(L"Xbox Wireless Controller") == Kind::Gamepad &&
              kindOfName(L"OnePlus Buds Pro 3") == Kind::Headphones && kindOfName(L"Наушники") == Kind::Headphones && kindOfName(L"Thing") == Kind::Other,
          "bluetooth: a name tells the kind when the class does not");
    // Addresses inside ids
    unsigned long long buds = 0x407218CC7D1Cull;
    check(addressText(buds) == L"407218cc7d1c" && addressText(0x1) == L"000000000001", "bluetooth: an address is twelve lower-case hex digits");
    check(idHasAddress(L"{2}.\\\\?\\bthenum#{0000110b-0000-1000-8000-00805f9b34fb}_vid&000102b0_pid&0000#7&15e9b218&0&407218CC7D1C_c00000000#{6994ad04-93ef-11d0-a3cc-00a0c9223196}", buds),
          "bluetooth: the address of an A2DP filter id is found, whatever the case");
    check(!idHasAddress(L"#7&15e9b218&0&AC3EB1A17A3D_c00000000#", buds), "bluetooth: another device's address does not match");
    check(!idHasAddress(L"&1407218cc7d1c_", buds) && !idHasAddress(L"&407218cc7d1c0_", buds), "bluetooth: twelve digits inside a longer number are no address");
    check(!idHasAddress(L"407218cc7d1c", 0) && idHasAddress(L"407218cc7d1c", buds), "bluetooth: address zero never matches, a bare address does");
    // Connected and pressable
    check(connectedOf(true, 2, 0) == false && connectedOf(false, 2, 1) == true && connectedOf(true, 0, 0) == true && connectedOf(false, 0, 0) == false,
          "bluetooth: a sound device is connected when its sound goes there, other devices by their link");
    Device headphones;
    headphones.address = buds;
    headphones.name = L"OnePlus Buds Pro 3";
    headphones.endpoints = 2;
    Device mouse;
    mouse.name = L"MX Master";
    mouse.connected = true;
    mouse.percent = 45;
    Device le = mouse;
    le.lowEnergy = true;
    le.endpoints = 1;
    le.connected = false;
    check(canToggle(headphones) && !canToggle(mouse) && !canToggle(le), "bluetooth: only sound devices of classic Bluetooth have a button");
    check(actionText(headphones, true) == L"Подключить" && actionText(mouse, true).empty() && actionText(le, false).empty(), "bluetooth: the word at the right");
    check(stateText(headphones, true) == L"Не подключено" && stateText(mouse, true) == L"Подключено · 45 %" && stateText(le, false) == L"Paired · 45 %",
          "bluetooth: the state line has the charge when it is known");
    headphones.connected = true;
    check(actionText(headphones, false) == L"Disconnect" && pressWants(headphones) == false, "bluetooth: a press on a connected device disconnects it");
    headphones.attempt = Attempt::Connecting;
    check(!canToggle(headphones) && stateText(headphones, true) == L"Подключение…" && actionText(headphones, true).empty(), "bluetooth: while it connects the row waits");
    headphones.attempt = Attempt::Failed;
    headphones.failure = Failure::NoAnswer;
    headphones.wanted = true;
    headphones.connected = false;
    check(canToggle(headphones) && actionText(headphones, true) == L"Повторить" && stateText(headphones, true) == L"Не отвечает — включите его" && pressWants(headphones) == true,
          "bluetooth: a failed connection says why and a press repeats it");
    check(failureOf(true, false, true) == Failure::RadioOff && failureOf(true, true, false) == Failure::Refused && failureOf(true, true, true) == Failure::NoAnswer &&
              failureOf(false, true, true) == Failure::StillConnected,
          "bluetooth: why an attempt failed");
    // Order
    std::vector<Device> list(3);
    list[0].name = L"Zeta";
    list[1].name = L"alpha";
    list[1].endpoints = 1;
    list[2].name = L"Beta";
    list[2].connected = true;
    sortDevices(list);
    check(list[0].name == L"Beta" && list[1].name == L"alpha" && list[2].name == L"Zeta", "bluetooth: connected first, then sound devices, then by name");
    // Charge and attempts across readings
    check(chargeOf(L"pixel buds pro", {{L"Other", 10}, {L"Pixel Buds Pro", 80}}) == 80 && chargeOf(L"X", {{L"Y", 5}}) == -1 && chargeOf(L"", {{L"", 5}}) == -1,
          "bluetooth: the charge is found by name");
    std::vector<Device> fresh(1), old(1);
    fresh[0].address = old[0].address = buds;
    old[0].attempt = Attempt::Connecting;
    old[0].wanted = true;
    keepAttempts(fresh, old);
    check(fresh[0].attempt == Attempt::Connecting && fresh[0].wanted, "bluetooth: a new reading keeps the running attempt");
    // Empty states
    check(emptyOf(false, false, false, 0) == Empty::Loading && emptyOf(true, false, true, 3) == Empty::NoAdapter && emptyOf(true, true, false, 3) == Empty::RadioOff &&
              emptyOf(true, true, true, 0) == Empty::NoDevices && emptyOf(true, true, true, 2) == Empty::None,
          "bluetooth: empty states: reading, no adapter, radio off, nothing paired");
    check(emptyText(Empty::RadioOff, true) == L"Bluetooth выключен" && emptyText(Empty::None, true).empty(), "bluetooth: one line for an empty state");
    // Attempts end
    check(progressOf(true, true, 100) == Progress::Done && progressOf(true, false, 100) == Progress::Waiting && progressOf(true, false, AttemptLimitMs) == Progress::Failed &&
              progressOf(false, false, 1) == Progress::Done,
          "bluetooth: an attempt ends when the state is reached or after the limit");
}
