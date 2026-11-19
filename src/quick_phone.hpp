#pragma once
// Part of quick.cpp: the Phone page of the quick settings (the Phone tile opens it). Paired phones, the pairing number, what is shared,
// the received files and the Android app. The state comes from NotNowPhone.exe --serve through a shared block of memory
// (`Local\NotNow.Phone.State`, written by phone.cpp); the buttons go back to it as WM_COPYDATA commands (phone_actions.hpp).
#include <shellapi.h>
#include <shlobj.h>
static void writeSetting(const wchar_t* section, const wchar_t* key, const wchar_t* value); // quick_actions.hpp
namespace quickphone {
constexpr ULONG_PTR CmdState = 1, CmdPairOpen = 2, CmdPairAnswer = 3, CmdForget = 4, CmdPairClose = 5; // the same numbers as phone_actions.hpp
struct Phone {
    std::wstring id, name;
    bool online = false, charging = false;
    int battery = -1;
};
struct State {
    bool serving = false, pairing = false;
    std::wstring raw, pairName, pairNumber;
    std::vector<Phone> phones;
};
static State now;
static bool answered = false; // "same" was pressed here: the phone's answer is awaited
static bool enabledInIni() { return GetPrivateProfileIntW(L"phone", L"enabled", 0, configPath.c_str()) != 0; }
static HWND serveWindow() { return FindWindowExW(HWND_MESSAGE, nullptr, L"NotNow.PhoneServe", nullptr); }
static void command(ULONG_PTR what, const std::string& body = "") {
    HWND s = serveWindow();
    if (!s) return;
    COPYDATASTRUCT data{what, (DWORD)body.size(), (PVOID)body.data()};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(s, WM_COPYDATA, (WPARAM)window, (LPARAM)&data, SMTO_ABORTIFHUNG, 500, &result);
}
static std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)std::max(n, 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}
// Reads the block the serving process keeps: u32 sequence (odd while it writes), u32 length in characters, the text.
static std::wstring readBlock() {
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\NotNow.Phone.State");
    if (!map) return {};
    std::wstring text;
    if (auto* view = (const volatile uint32_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 16384)) {
        for (int tries = 0; tries < 5; ++tries) {
            uint32_t first = view[0];
            if (first & 1) continue;
            uint32_t length = view[1], most = (16384 - 8) / 2 - 1;
            if (length > most) length = most;
            text.assign((const wchar_t*)(view + 2), length);
            if (view[0] == first) break;
            text.clear();
        }
        UnmapViewOfFile((const void*)view);
    }
    CloseHandle(map);
    return text;
}
static void parse(const std::wstring& text) {
    now.phones.clear();
    now.pairName.clear();
    now.pairNumber.clear();
    now.pairing = false;
    for (size_t at = 0; at < text.size();) {
        size_t eol = text.find(L'\n', at);
        if (eol == std::wstring::npos) eol = text.size();
        std::vector<std::wstring> parts;
        for (size_t p = at; p <= eol;) {
            size_t bar = text.find(L'|', p);
            if (bar == std::wstring::npos || bar > eol) bar = eol;
            parts.push_back(text.substr(p, bar - p));
            p = bar + 1;
        }
        at = eol + 1;
        if (parts.empty()) continue;
        if (parts[0] == L"pairing" && parts.size() >= 2) now.pairing = parts[1] == L"1";
        else if (parts[0] == L"pair" && parts.size() >= 3) now.pairName = parts[1], now.pairNumber = parts[2];
        else if (parts[0] == L"phone" && parts.size() >= 6) {
            Phone ph;
            ph.id = parts[1];
            ph.name = parts[2];
            ph.online = parts[3] == L"1";
            ph.battery = _wtoi(parts[4].c_str());
            ph.charging = parts[5] == L"1";
            now.phones.push_back(ph);
        }
    }
    if (now.pairNumber.empty()) answered = false;
}
// Reads the state again; true when something the page shows changed.
static bool refresh() {
    bool serving = serveWindow() != nullptr;
    auto raw = serving ? readBlock() : std::wstring();
    bool changed = serving != now.serving || raw != now.raw;
    now.serving = serving;
    now.raw = raw;
    parse(raw);
    return changed;
}
static void startServing() {
    wchar_t self[MAX_PATH * 2]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring folder = self;
    folder.resize(folder.find_last_of(L"\\/") + 1);
    auto arguments = L"--serve --config \"" + configPath + L"\"";
    launchNow(window, folder + L"NotNowPhone.exe", arguments.c_str());
}
static std::wstring statusLine(const Phone& p) {
    if (!p.online) return tr::pick(L"Not connected", L"Не подключён");
    std::wstring text = tr::pick(L"Connected", L"Подключён");
    if (p.battery >= 0) text += std::wstring(L" · ") + tr::pick(L"battery ", L"заряд ") + std::to_wstring(p.battery) + L"%" + (p.charging ? tr::pick(L", charging", L", заряжается") : L"");
    return text;
}
static bool settingOn(const wchar_t* key) { return GetPrivateProfileIntW(L"phone", key, 1, configPath.c_str()) != 0; }
static const wchar_t* const toggleKeys[3] = {L"clipboard", L"notifications", L"files"};
static std::wstring filesFolder() {
    PWSTR downloads = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) && downloads) folder = downloads;
    CoTaskMemFree(downloads);
    return folder;
}
} // namespace quickphone

constexpr int PhoneCellHeight = 48;
// Lays the page out: the header arrow, then (link off) the intro and the button, or (link on) the pairing card, the phones, "Connect", what
// is shared and the two buttons at the bottom.
static void layoutPhone() {
    using namespace quickphone;
    items.clear();
    int w = panelWidth, y = px(52) + px(8), left = px(8), right = w - px(8);
    items.push_back({RECT{px(8), px(8), px(8) + px(36), px(44)}, PageBack});
    bool enabled = enabledInIni();
    if (!enabled) {
        items.push_back({RECT{left, y, right, y + px(112)}, PhoneIntro});
        y += px(122);
        items.push_back({RECT{left, y, right, y + px(44)}, PhoneEnable});
        y += px(56);
    } else {
        if (!now.pairNumber.empty()) {
            items.push_back({RECT{left, y, right, y + px(176)}, PhonePairCard});
            if (!answered) {
                int half = (right - left - px(42)) / 2;
                items.push_back({RECT{left + px(16), y + px(122), left + px(16) + half, y + px(160)}, PhoneSame});
                items.push_back({RECT{right - px(16) - half, y + px(122), right - px(16), y + px(160)}, PhoneNotSame});
            }
            y += px(188);
        } else if (now.pairing) {
            items.push_back({RECT{left, y, right, y + px(130)}, PhoneHint});
            items.push_back({RECT{left + px(16), y + px(82), right - px(16), y + px(118)}, PhoneStop});
            y += px(142);
        }
        for (size_t i = 0; i < now.phones.size() && i < 6; ++i) {
            items.push_back({RECT{left, y, right, y + px(64)}, PhoneRow + (int)i});
            items.push_back({RECT{right - px(96), y + px(16), right - px(12), y + px(48)}, PhoneForget + (int)i});
            y += px(72);
        }
        if (!now.pairing && now.pairNumber.empty()) {
            items.push_back({RECT{left, y, right, y + px(44)}, PhonePair});
            y += px(54);
        }
        y += px(4);
        items.push_back({RECT{left + px(4), y, right, y + px(20)}, PhoneHeading});
        y += px(24);
        for (int k = 0; k < 3; ++k) {
            items.push_back({RECT{left, y, right, y + px(PhoneCellHeight)}, PhoneToggle + k});
            y += px(PhoneCellHeight);
        }
        y += px(10);
        int half = (right - left - px(8)) / 2;
        items.push_back({RECT{left, y, left + half, y + px(40)}, PhoneFolder});
        items.push_back({RECT{right - half, y, right, y + px(40)}, PhoneApk});
        y += px(52);
    }
    finishPage(y);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
}
// A tinted square with an icon in it: the language of every row of this page.
static void phoneTile(const ui::Canvas& c, const D2D1_RECT_F& box, wchar_t code, bool on) {
    c.fill(box, 10, on ? c.accent(.16f) : c.fg(.08f));
    ui::icons::draw(c, code, box, on ? c.accent() : c.fg(.6f), L"•");
}
static void drawPhoneItem(const ui::Canvas& c, const Item& item, const D2D1_RECT_F& box, float held, float amount) {
    using namespace quickphone;
    float s = style.s;
    auto paragraph = [&](const std::wstring& t, const D2D1_RECT_F& r, float alpha) {
        RECT rect{(LONG)r.left, (LONG)r.top, (LONG)r.right, (LONG)r.bottom};
        c.paragraph(t, rect, ui::font::Paragraph, c.fg(alpha));
    };
    auto button = [&](const std::wstring& caption, ui::Kind kind) {
        ui::State st;
        st.hot = amount;
        st.down = held > .01f;
        ui::button(c, box, caption, kind, st);
    };
    int id = item.id;
    if (id == PhoneIntro) {
        c.fill(box, ui::radius::Card, c.fg(.05f));
        paragraph(tr::pick(L"Share the clipboard, send files and links, see phone notifications and use the PC from your Android phone. "
                           L"Windows may ask to allow NotNow on the network: allow it on private networks.",
                           L"Общий буфер обмена, файлы и ссылки, уведомления телефона и управление компьютером с Android-телефона. "
                           L"Windows может спросить разрешение для NotNow в сети: разрешите для частных сетей."),
                  D2D1::RectF(box.left + px(16), box.top + px(10), box.right - px(16), box.bottom - px(8)), .85f);
    } else if (id == PhoneEnable) {
        button(tr::pick(L"Turn on phone link", L"Включить связь с телефоном"), ui::Kind::Primary);
    } else if (id == PhonePairCard) {
        c.fill(box, ui::radius::Card, c.accent(.12f));
        RECT head{(LONG)box.left + px(16), (LONG)box.top + px(12), (LONG)box.right - px(16), (LONG)box.top + px(34)};
        c.text(now.pairName + tr::pick(L" wants to connect", L" хочет подключиться"), head, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        RECT sub{(LONG)box.left + px(16), (LONG)box.top + px(34), (LONG)box.right - px(16), (LONG)box.top + px(54)};
        c.text(tr::pick(L"Is this the same number as on the phone?", L"Это то же число, что на телефоне?"), sub, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.75f));
        int cell = px(36), gap = px(5), group = px(14), total = 6 * cell + 4 * gap + group;
        int x = ((int)box.left + (int)box.right - total) / 2, top = (int)box.top + px(62);
        for (int i = 0; i < 6 && i < (int)now.pairNumber.size(); ++i) {
            RECT cellBox{x, top, x + cell, top + px(48)};
            c.fill(render::rect(cellBox), 10, c.fg(.10f));
            c.text(std::wstring(1, now.pairNumber[i]), cellBox, 24.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
            x += cell + (i == 2 ? group : gap);
        }
        if (answered) {
            RECT wait{(LONG)box.left + px(16), (LONG)box.top + px(122), (LONG)box.right - px(16), (LONG)box.top + px(160)};
            c.text(tr::pick(L"Now confirm on the phone…", L"Теперь подтвердите на телефоне…"), wait, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    } else if (id == PhoneSame) {
        button(tr::pick(L"Same", L"Совпадает"), ui::Kind::Primary);
    } else if (id == PhoneNotSame) {
        button(tr::pick(L"Different", L"Не совпадает"), ui::Kind::Normal);
    } else if (id == PhoneHint) {
        c.fill(box, ui::radius::Card, c.fg(.06f));
        paragraph(tr::pick(L"On the phone: open NotNow, tap “Find computer” and choose this PC. Both screens will show a number.",
                           L"На телефоне: откройте NotNow, нажмите «Найти компьютер» и выберите этот ПК. На обоих экранах появится число."),
                  D2D1::RectF(box.left + px(16), box.top + px(10), box.right - px(16), box.top + px(78)), .9f);
    } else if (id == PhoneStop) {
        button(tr::pick(L"Cancel", L"Отмена"), ui::Kind::Normal);
    } else if (id >= PhoneRow && id < PhoneRow + 6) {
        size_t index = (size_t)(id - PhoneRow);
        if (index >= now.phones.size()) return;
        const auto& p = now.phones[index];
        c.fill(box, ui::radius::Card, c.fg(.05f));
        phoneTile(c, D2D1::RectF(box.left + px(12), box.top + px(12), box.left + px(52), box.top + px(52)), 0xE8EA, p.online);
        if (p.online) c.fill(D2D1::RectF(box.left + px(43), box.top + px(43), box.left + px(53), box.top + px(53)), 5, c.accent());
        RECT name{(LONG)box.left + px(66), (LONG)box.top + px(10), (LONG)box.right - px(108), (LONG)box.top + px(32)};
        RECT line{(LONG)box.left + px(66), (LONG)box.top + px(32), (LONG)box.right - px(108), (LONG)box.bottom - px(8)};
        c.text(p.name, name, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        c.text(statusLine(p), line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.65f));
    } else if (id >= PhoneForget && id < PhoneForget + 6) {
        button(tr::pick(L"Forget", L"Забыть"), ui::Kind::Normal);
    } else if (id == PhonePair) {
        button(now.phones.empty() ? tr::pick(L"Connect a phone", L"Подключить телефон") : tr::pick(L"Connect another phone", L"Подключить ещё телефон"),
               now.phones.empty() ? ui::Kind::Primary : ui::Kind::Normal);
    } else if (id == PhoneHeading) {
        std::wstring heading = tr::pick(L"Sharing", L"Общий доступ");
        CharUpperBuffW(heading.data(), (DWORD)heading.size());
        RECT r{(LONG)box.left, (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
        c.text(heading, r, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.55f));
    } else if (id >= PhoneToggle && id < PhoneToggle + 3) {
        int k = id - PhoneToggle;
        static const wchar_t codes[3] = {0xE77F, 0xE8BD, 0xE896};
        std::wstring labels[3] = {tr::pick(L"Shared clipboard", L"Общий буфер обмена"), tr::pick(L"Phone notifications", L"Уведомления с телефона"),
                                  tr::pick(L"Receive files from the phone", L"Принимать файлы с телефона")};
        if (amount > .01f) c.fill(box, ui::radius::Card, c.fg(ui::alpha::Hover * amount));
        ui::pressShade(c, box, ui::radius::Card, held);
        phoneTile(c, D2D1::RectF(box.left + px(10), box.top + px(9), box.left + px(40), box.top + px(39)), codes[k], true);
        RECT label{(LONG)box.left + px(52), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
        c.text(labels[k], label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        ui::State st;
        st.hot = amount;
        ui::toggle(c, D2D1::RectF(box.right - px(54), box.top + px(12), box.right - px(14), box.top + px(36)), settingOn(toggleKeys[k]), st);
    } else if (id == PhoneFolder || id == PhoneApk) { // a button with an icon at its left and the words after it
        bool folder = id == PhoneFolder;
        ui::State st;
        st.hot = amount;
        st.down = held > .01f;
        ui::button(c, box, L"", ui::Kind::Normal, st);
        ui::icons::draw(c, folder ? 0xE8B7 : 0xE8EA, D2D1::RectF(box.left + px(6), box.top, box.left + px(36), box.bottom), c.fg(.75f), L"•");
        RECT label{(LONG)box.left + px(38), (LONG)box.top, (LONG)box.right - px(6), (LONG)box.bottom};
        c.text(folder ? tr::pick(L"Received files", L"Принятые файлы") : tr::pick(L"Phone app (APK)", L"Приложение (APK)"), label, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.95f));
    }
    (void)s;
}
// What a press does. The page is re-laid out by the caller.
static void activatePhone(int id) {
    using namespace quickphone;
    if (id == PhoneEnable) {
        writeSetting(L"phone", L"enabled", L"1");
        if (!serveWindow()) startServing();
        for (int i = 0; i < 30 && !serveWindow(); ++i) Sleep(100);
        refresh();
    } else if (id == PhonePair) {
        if (!serveWindow()) startServing();
        for (int i = 0; i < 30 && !serveWindow(); ++i) Sleep(100);
        command(CmdPairOpen);
        refresh();
    } else if (id == PhoneStop) {
        command(CmdPairClose);
        refresh();
    } else if (id == PhoneSame) {
        command(CmdPairAnswer, "1");
        answered = true;
    } else if (id == PhoneNotSame) {
        command(CmdPairAnswer, "0");
        answered = false;
        refresh();
    } else if (id >= PhoneForget && id < PhoneForget + 6) {
        size_t index = (size_t)(id - PhoneForget);
        if (index < now.phones.size()) command(CmdForget, utf8(now.phones[index].id));
        refresh();
    } else if (id >= PhoneToggle && id < PhoneToggle + 3) {
        const wchar_t* key = toggleKeys[id - PhoneToggle];
        writeSetting(L"phone", key, settingOn(key) ? L"0" : L"1");
    } else if (id == PhoneFolder) {
        auto folder = filesFolder();
        if (!folder.empty()) launchNow(window, folder);
    } else if (id == PhoneApk) {
        wchar_t self[MAX_PATH * 2]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
        std::wstring folder = self;
        folder.resize(folder.find_last_of(L"\\/") + 1);
        auto apk = folder + L"NotNowPhone.apk";
        // Explorer with the file chosen: the user takes it from there to the phone (cable, cloud, messenger).
        launchNow(window, L"explorer.exe", (GetFileAttributesW(apk.c_str()) != INVALID_FILE_ATTRIBUTES ? L"/select,\"" + apk + L"\"" : L"\"" + folder + L"\"").c_str());
    }
}
