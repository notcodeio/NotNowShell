#pragma once
#include "../src/device_battery.hpp"
template<class Check> void runDeviceBatteryTests(Check check) {
    using namespace battery;
    // HID++ question and answer (frames of a real keyboard behind a Bolt receiver)
    unsigned char arg[2] = {0x10, 0x04};
    auto ask = hidppRequest(2, 0, 0, 0x0A, arg, 2);
    check(ask.size() == 20 && ask[0] == 0x11 && ask[1] == 2 && ask[2] == 0 && ask[3] == 0x0A && ask[4] == 0x10 && ask[5] == 0x04 && ask[6] == 0, "battery: a HID++ long question has the device, feature, function and software id in place");
    unsigned char reply[20]{0x11, 2, 0, 0x0A, 9, 0, 0};
    unsigned char payload[16]{};
    check(hidppAnswer(reply, 2, 0, 0, 0x0A, payload) && payload[0] == 9, "battery: the answer to this very question is taken");
    check(!hidppAnswer(reply, 3, 0, 0, 0x0A, payload) && !hidppAnswer(reply, 2, 1, 0, 0x0A, payload) && !hidppAnswer(reply, 2, 0, 1, 0x0A, payload) && !hidppAnswer(reply, 2, 0, 0, 0x0B, payload),
          "battery: another device, feature, function or an old answer with another software id is not taken");
    unsigned char shortReport[20]{0x10, 2, 0, 0x0A};
    check(!hidppAnswer(shortReport, 2, 0, 0, 0x0A, payload), "battery: a short report is not an answer");
    check(chargingFromStatus(1) && chargingFromStatus(4) && !chargingFromStatus(0) && !chargingFromStatus(5), "battery: charging states of HID++");
    check(kindFromHidppType(0) == Kind::Keyboard && kindFromHidppType(3) == Kind::Mouse && kindFromHidppType(4) == Kind::Mouse && kindFromHidppType(8) == Kind::Headset && kindFromHidppType(7) == Kind::Other, "battery: HID++ device types map to what the card shows");
    // Compx (LAMZU): the real answer of a Maya at 70 % on a cable-free receiver
    auto compx = compxRequest();
    check(compx.size() == 17 && compx[0] == 8 && compx[1] == 4 && compx[16] == 0x49, "battery: the Compx question is report 8, command 4 with the checksum 0x49");
    unsigned char answer[17]{0x08, 0x04, 0, 0, 0, 0x02, 0x46, 0x00, 0x0F, 0x9C, 0, 0, 0, 0, 0, 0, 0x56};
    int percent = 0, charging = -1, millivolts = 0;
    check(compxAnswer(answer, percent, charging, millivolts) && percent == 70 && charging == 0 && millivolts == 3996, "battery: Compx answer: 70 percent, not charging, 3996 mV");
    answer[16] = 0x57;
    check(!compxAnswer(answer, percent, charging, millivolts), "battery: a Compx report with a wrong checksum is refused");
    answer[16] = 0x56;
    answer[1] = 5;
    check(!compxAnswer(answer, percent, charging, millivolts), "battery: another command's report is refused");
    unsigned char charger[17]{0x08, 0x04, 0, 0, 0, 0x02, 100, 0x02, 0x10, 0x68};
    unsigned sum = 0;
    for (int i = 0; i < 16; ++i) sum += charger[i];
    charger[16] = (unsigned char)((0x55 - sum) & 0xFF);
    check(compxAnswer(charger, percent, charging, millivolts) && percent == 100 && charging == 1, "battery: Compx 'full on the charger' counts as charging");
    // Razer: the question is the power class with the xor checksum; an answer needs status 2, the same command and a good checksum
    auto razer = razerRequest(0x1F, 0x80);
    check(razer.size() == 90 && razer[1] == 0x1F && razer[5] == 2 && razer[6] == 7 && razer[7] == 0x80 && razer[88] == (0x02 ^ 0x07 ^ 0x80), "battery: the Razer question is class 7 command 0x80 with the xor of bytes 2..87");
    unsigned char razerReply[90]{2, 0x1F, 0, 0, 0, 2, 7, 0x80, 0, 128};
    unsigned char xorSum = 0;
    for (int i = 2; i < 88; ++i) xorSum ^= razerReply[i];
    razerReply[88] = xorSum;
    int razerValue = -1;
    check(razerAnswer(razerReply, 0x80, razerValue) && razerValue == 128 && percentFromRazer(128) == 50 && percentFromRazer(255) == 100 && percentFromRazer(0) == 0, "battery: a Razer answer of 128 is half full");
    razerReply[0] = 3;
    check(!razerAnswer(razerReply, 0x80, razerValue), "battery: a Razer answer that is not 'success' is refused");
    razerReply[0] = 2;
    razerReply[88] ^= 1;
    check(!razerAnswer(razerReply, 0x80, razerValue), "battery: a Razer answer with a wrong checksum is refused");
    razerReply[88] ^= 1;
    check(!razerAnswer(razerReply, 0x84, razerValue), "battery: the answer to another Razer command is refused");
    // DualSense: the battery byte of the cable report (53) and of the Bluetooth report (54)
    {
        unsigned char usb[64]{0x01};
        usb[53] = 0x07;
        int dsPercent = -1, dsCharging = -1;
        check(dualsenseBattery(usb, 64, dsPercent, dsCharging) && dsPercent == 75 && dsCharging == 0, "battery: DualSense by cable, level 7 is 75 percent, discharging");
        usb[53] = 0x17;
        check(dualsenseBattery(usb, 64, dsPercent, dsCharging) && dsPercent == 75 && dsCharging == 1, "battery: DualSense state 1 is charging");
        usb[53] = 0x2A;
        check(dualsenseBattery(usb, 64, dsPercent, dsCharging) && dsPercent == 100 && dsCharging == 1, "battery: DualSense state 2 is full, on the charger");
        usb[53] = 0x3A;
        check(!dualsenseBattery(usb, 64, dsPercent, dsCharging), "battery: a DualSense gauge in an error state gives no value");
        unsigned char bt[78]{0x31};
        bt[54] = 0x09;
        check(dualsenseBattery(bt, 78, dsPercent, dsCharging) && dsPercent == 95 && dsCharging == 0, "battery: DualSense by Bluetooth, byte 54, level 9 is 95 percent");
        unsigned char shortBt[78]{0x01, 0x7F};
        check(!dualsenseBattery(shortBt, 10, dsPercent, dsCharging), "battery: the short Bluetooth report has no battery");
    }
    check(percentFromXInputLevel(0) < percentFromXInputLevel(1) && percentFromXInputLevel(1) < percentFromXInputLevel(2) && percentFromXInputLevel(3) == 100, "battery: controller levels grow from empty to full");
    {   // memory of devices that sleep
        Device mouse; mouse.name = L"Maya"; mouse.kind = Kind::Mouse; mouse.percent = 70; mouse.charging = 0;
        Device board; board.name = L"Клавиатура MX"; board.kind = Kind::Keyboard; board.percent = 15; board.charging = 0;
        long long now = 1000000000LL;
        auto remembered = parseRemembered(formatRemembered({{board, now - 7200}, {mouse, now - 100}}));
        check(remembered.size() == 2 && remembered[0].device.name == board.name && remembered[0].device.percent == 15 && remembered[0].seen == now - 7200, "battery: the memory file keeps names (also Cyrillic), values and times");
        check(parseRemembered("\n\tbad\n\t\t\t\t\nname\t1\t50\t0\t5\n").size() == 1, "battery: damaged lines of the memory file are skipped");
        std::string updated;
        auto shown = merge({mouse}, formatRemembered({{board, now - 7200}}), now, updated);
        check(shown.size() == 2 && shown[0].kind == Kind::Keyboard && shown[0].ageSeconds == 7200 && shown[0].percent == 15 && shown[1].ageSeconds == 0, "battery: a sleeping keyboard is listed with its last value and its age, an answering mouse is current");
        check(parseRemembered(updated).size() == 2, "battery: the memory keeps both after a run");
        shown = merge({mouse}, formatRemembered({{board, now - ForgetAfterSeconds - 5}}), now, updated);
        check(shown.size() == 1 && parseRemembered(updated).size() == 1, "battery: a device not seen for three days is forgotten");
        Device again = board; again.percent = 90;
        shown = merge({again}, formatRemembered({{board, now - 50}}), now, updated);
        check(shown.size() == 1 && shown[0].percent == 90 && shown[0].ageSeconds == 0, "battery: a device that answers again replaces its old value");
        shown = merge({}, formatRemembered({{board, now + 500}}), now, updated);
        check(shown.empty(), "battery: a value from the future (a clock that was set back) is not trusted");
        check(isLow(board) && !isLow(mouse), "battery: 15 % without a charger is low, 70 % is not");
        Device charging = board; charging.charging = 1;
        Device unknown = board; unknown.percent = -1;
        Device edge = board; edge.percent = 16;
        check(!isLow(charging) && !isLow(unknown) && !isLow(edge), "battery: a charging device, an unknown value and 16 % are not low");
    }
    {   // one keyboard read under several names (seen on a K270: "Wireless Keyboar", "Logitech", the full name) is one entry
        long long now = 1000000000LL;
        auto board = [](const wchar_t* name, Kind kind, int percent) { Device d; d.name = name; d.kind = kind; d.percent = percent; d.charging = 0; return d; };
        std::vector<Remembered> old = {{board(L"Logitech", Kind::Other, 20), now - 3 * 3600}, {board(L"Wireless Keyboar", Kind::Keyboard, 20), now - 6 * 3600},
                                       {board(L"Wireless Keyboard K270", Kind::Keyboard, 20), now - 8 * 3600}, {board(L"Logitech", Kind::Other, 20), now - 4 * 3600}};
        std::string updated;
        auto shown = merge({}, formatRemembered(old), now, updated);
        check(shown.size() == 1 && shown[0].name == L"Wireless Keyboard K270" && shown[0].kind == Kind::Keyboard && shown[0].ageSeconds == 3 * 3600,
              "battery: name variants of one sleeping keyboard collapse into one entry with the full name and the newest age");
        check(parseRemembered(updated).size() == 1, "battery: the memory file is cleaned of the variants");
        Device mouse = board(L"Logitech MX Master", Kind::Mouse, 55);
        shown = merge({}, formatRemembered({{board(L"Wireless Keyboard K270", Kind::Keyboard, 20), now - 100}, {mouse, now - 200}}), now, updated);
        check(shown.size() == 2, "battery: a keyboard and a mouse stay two devices");
        Device live = board(L"Logitech", Kind::Other, 20);
        shown = merge({live}, formatRemembered({{board(L"Wireless Keyboard K270", Kind::Keyboard, 20), now - 100}}), now, updated);
        check(shown.size() == 1 && shown[0].name == L"Wireless Keyboard K270" && shown[0].kind == Kind::Keyboard && shown[0].ageSeconds == 0,
              "battery: a live reading that could not get the name takes the remembered one");
        Device first = board(L"Logitech", Kind::Keyboard, 20), second = board(L"Logitech", Kind::Keyboard, 20);
        first.key = L"hidpp:a#1"; second.key = L"hidpp:a#2";
        shown = merge({first, second}, "", now, updated);
        check(shown.size() == 2, "battery: two devices with different keys are never merged, even with the same name and value");
        Remembered keyed{first, now - 500};
        Device renamed = first; renamed.name = L"MX Keys"; renamed.key = first.key;
        shown = merge({}, formatRemembered({keyed, {renamed, now - 900}}), now, updated);
        check(shown.size() == 1 && parseRemembered(updated)[0].device.key == first.key, "battery: the key survives the memory file and joins variants");
    }
    check(rank(Kind::Keyboard) < rank(Kind::Mouse) && rank(Kind::Mouse) < rank(Kind::Gamepad) && rank(Kind::Gamepad) < rank(Kind::Headset) && rank(Kind::Headset) < rank(Kind::Other), "battery: keyboards, then mice, controllers, headsets");
}
