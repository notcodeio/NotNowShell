#pragma once
// Part of quick.cpp: the Phone page of the quick settings (the Phone tile opens it). The QR share (files to a phone, files from a phone, without
// any app), paired phones, the pairing number, what is shared, the received files and the Android app. The state comes from
// NotNowPhone.exe --serve through a shared block of memory (`Local\NotNow.Phone.State`, written by phone.cpp); the buttons go back to it as
// WM_COPYDATA commands (phone_client.hpp).
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include "phone_client.hpp"
#include "phone_programs.hpp"
#include "qr_code.hpp"
static void writeSetting(const wchar_t* section, const wchar_t* key, const wchar_t* value); // quick_actions.hpp
static void openPage(int next);                                                              // quick_actions.hpp
namespace quickphone {
using namespace phoneclient;
struct Phone {
    std::wstring id, name;
    bool online = false, charging = false;
    int battery = -1;
};
struct State {
    bool serving = false, pairing = false, sharing = false, shareUpload = false;
    std::wstring raw, pairName, pairNumber, shareUrl;
    int shareSeconds = 0, shareFiles = 0;
    std::vector<Phone> phones;
};
static State now;
static qr::Code qrCode;
static std::wstring qrFor;
static bool answered = false; // "same" was pressed here: the phone's answer is awaited
static bool enabledInIni() { return GetPrivateProfileIntW(L"phone", L"enabled", 0, configPath.c_str()) != 0; }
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
    now.shareUrl.clear();
    now.pairing = now.sharing = now.shareUpload = false;
    now.shareSeconds = now.shareFiles = 0;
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
        else if (parts[0] == L"share" && parts.size() >= 5) {
            now.sharing = true;
            now.shareUpload = parts[1] == L"upload";
            now.shareUrl = parts[2];
            now.shareSeconds = _wtoi(parts[3].c_str());
            now.shareFiles = _wtoi(parts[4].c_str());
        } else if (parts[0] == L"phone" && parts.size() >= 6) {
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
    if (now.sharing && qrFor != now.shareUrl) { // the code is made again only when the address changes
        qrFor = now.shareUrl;
        qr::encode(utf8(now.shareUrl), qrCode);
    }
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
// The system's file chooser, several files at once (the flyout stays: it would close when the chooser takes the focus).
static std::vector<std::wstring> pickFiles() {
    std::vector<std::wstring> out;
    bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) && dialog) {
        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        menuOpen = true;
        if (SUCCEEDED(dialog->Show(window))) {
            IShellItemArray* results = nullptr;
            if (SUCCEEDED(dialog->GetResults(&results)) && results) {
                DWORD count = 0;
                results->GetCount(&count);
                for (DWORD i = 0; i < count && i < 200; ++i) {
                    IShellItem* item = nullptr;
                    PWSTR path = nullptr;
                    if (SUCCEEDED(results->GetItemAt(i, &item)) && item) {
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) out.push_back(path);
                        CoTaskMemFree(path);
                        item->Release();
                    }
                }
                results->Release();
            }
        }
        menuOpen = false;
        dialog->Release();
    }
    if (initialized) CoUninitialize();
    return out;
}
// The programs page: every program that can be offered, the chosen ones first, each with a switch.
static std::vector<std::wstring> appNames;
static std::vector<char> appTicked;
static std::wstring appFilter; // what is typed on the programs page: only the programs with it in the name are listed
static bool appMatches(size_t i) {
    if (appFilter.empty()) return true;
    std::wstring name = appNames[i], want = appFilter;
    CharLowerBuffW(name.data(), (DWORD)name.size());
    CharLowerBuffW(want.data(), (DWORD)want.size());
    return name.find(want) != std::wstring::npos;
}
static void loadApps() {
    appFilter.clear();
    appNames.clear();
    appTicked.clear();
    auto all = phoneprograms::candidates(configPath);
    for (auto& name : phoneprograms::chosenNames(configPath))
        for (auto& p : all)
            if (!_wcsicmp(p.first.c_str(), name.c_str())) {
                appNames.push_back(p.first);
                appTicked.push_back(1);
                break;
            }
    size_t chosen = appNames.size();
    for (auto& p : all) {
        bool have = false;
        for (size_t i = 0; i < chosen; ++i)
            if (!_wcsicmp(appNames[i].c_str(), p.first.c_str())) { have = true; break; }
        if (!have && appNames.size() < phoneprograms::MaxCandidates) {
            appNames.push_back(p.first);
            appTicked.push_back(0);
        }
    }
}
static void saveApps() {
    std::vector<std::wstring> chosen;
    for (size_t i = 0; i < appNames.size(); ++i)
        if (appTicked[i]) chosen.push_back(appNames[i]);
    phoneprograms::saveChosen(configPath, chosen);
}
} // namespace quickphone

constexpr int PhoneCellHeight = 48, PhoneQrCardHeight = 352;
// Lays the page out: the header arrow, the QR card when a share is up, then (link off) the intro and the button, or (link on) the pairing card,
// the phones, "Connect", what is shared; then the two QR buttons and the two buttons at the bottom.
// The programs page: the arrow, a line of explanation, one row with a switch per program (the page scrolls).
static void layoutPhoneApps() {
    using namespace quickphone;
    items.clear();
    int w = panelWidth, y = px(52) + px(8), left = px(8), right = w - px(8);
    items.push_back({RECT{px(8), px(8), px(8) + px(36), px(44)}, PageBack});
    items.push_back({RECT{left, y, right, y + px(40)}, PhoneAppsSearch});
    y += px(46);
    if (appFilter.empty()) { // the explanation goes away once a search is typed
        items.push_back({RECT{left, y, right, y + px(48)}, PhoneAppsIntro});
        y += px(52);
    }
    bool any = false;
    for (size_t i = 0; i < appNames.size(); ++i) {
        if (!appMatches(i)) continue;
        any = true;
        items.push_back({RECT{left, y, right, y + px(40)}, PhoneAppRow + (int)i});
        y += px(40);
    }
    if (!any) {
        items.push_back({RECT{left, y, right, y + px(40)}, PhoneAppsEmpty});
        y += px(40);
    }
    y += px(10);
    finishPage(y);
    hot.resize(items.size(), 0.f);
    SetPropW(window, L"NotNow.Quick.Items", (HANDLE)(INT_PTR)items.size());
}
static void layoutPhone() {
    using namespace quickphone;
    items.clear();
    int w = panelWidth, y = px(52) + px(8), left = px(8), right = w - px(8);
    items.push_back({RECT{px(8), px(8), px(8) + px(36), px(44)}, PageBack});
    if (now.sharing) {
        items.push_back({RECT{left, y, right, y + px(PhoneQrCardHeight)}, PhoneQr});
        items.push_back({RECT{left + px(16), y + px(PhoneQrCardHeight) - px(52), right - px(16), y + px(PhoneQrCardHeight) - px(14)}, PhoneShareClose});
        y += px(PhoneQrCardHeight + 12);
    }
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
        items.push_back({RECT{left, y, right, y + px(PhoneCellHeight)}, PhonePrograms}); // which programs the phone may start
        y += px(PhoneCellHeight) + px(10);
    }
    // without any app on the phone: a QR code, the camera does the rest
    items.push_back({RECT{left + px(4), y, right, y + px(20)}, PhoneWebHeading});
    y += px(24);
    int half = (right - left - px(8)) / 2;
    items.push_back({RECT{left, y, left + half, y + px(60)}, PhoneSendFile});
    items.push_back({RECT{right - half, y, right, y + px(60)}, PhoneReceive});
    y += px(70);
    if (enabled) {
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
    // a button with an icon at its left and the words after it
    auto iconButton = [&](wchar_t code, const std::wstring& caption, float size, bool wrap = false) {
        ui::State st;
        st.hot = amount;
        st.down = held > .01f;
        ui::button(c, box, L"", ui::Kind::Normal, st);
        ui::icons::draw(c, code, D2D1::RectF(box.left + px(6), box.top, box.left + px(36), box.bottom), c.fg(.75f), L"•");
        RECT label{(LONG)box.left + px(38), (LONG)box.top, (LONG)box.right - px(6), (LONG)box.bottom};
        if (wrap) { // a longer caption takes two lines
            label.top += px(9);
            c.paragraph(caption, label, size, c.fg(.95f));
        } else
            c.text(caption, label, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.95f));
    };
    int id = item.id;
    if (id == PhoneQr) {
        c.fill(box, ui::radius::Card, c.fg(.05f));
        RECT head{(LONG)box.left + px(16), (LONG)box.top + px(10), (LONG)box.right - px(16), (LONG)box.top + px(32)};
        c.text(now.shareUpload ? tr::pick(L"Receive files from a phone", L"Принять файлы с телефона") : tr::pick(L"Send files to a phone", L"Отправить файлы на телефон"), head, ui::font::Text,
               DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
        // a QR code is dark modules on a light plate with a quiet border: scanners read nothing else reliably, so these two colours are not the theme's
        if (qrCode.size) {
            int modules = qrCode.size + 8, cell = std::max(2, px(208) / modules), side = cell * modules;
            int x = ((int)box.left + (int)box.right - side) / 2, top = (int)box.top + px(40);
            c.fill(D2D1::RectF((float)x, (float)top, (float)(x + side), (float)(top + side)), 10, render::color(RGB(255, 255, 255)));
            ID2D1SolidColorBrush* ink = nullptr;
            c.rt->CreateSolidColorBrush(render::color(RGB(0, 0, 0)), &ink);
            if (ink)
                for (int my = 0; my < qrCode.size; ++my)
                    for (int mx = 0; mx < qrCode.size; ++mx)
                        if (qrCode.at(mx, my)) c.rt->FillRectangle(D2D1::RectF((float)(x + (mx + 4) * cell), (float)(top + (my + 4) * cell), (float)(x + (mx + 5) * cell), (float)(top + (my + 5) * cell)), ink);
            render::release(ink);
            RECT hint{(LONG)box.left + px(16), (LONG)(top + side) + px(6), (LONG)box.right - px(16), (LONG)(top + side) + px(26)};
            c.text(tr::pick(L"Scan with the phone's camera", L"Наведите камеру телефона"), hint, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.8f), DWRITE_TEXT_ALIGNMENT_CENTER);
            RECT line{(LONG)box.left + px(16), (LONG)(top + side) + px(26), (LONG)box.right - px(16), (LONG)(top + side) + px(46)};
            std::wstring minutes = std::to_wstring(std::max(1, (now.shareSeconds + 59) / 60)) + tr::pick(L" min left", L" мин осталось");
            c.text(minutes, line, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    } else if (id == PhoneShareClose) {
        button(tr::pick(L"Stop sharing", L"Закрыть доступ"), ui::Kind::Normal);
    } else if (id == PhoneIntro) {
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
    } else if (id == PhoneHeading || id == PhoneWebHeading) {
        std::wstring heading = id == PhoneHeading ? tr::pick(L"Sharing", L"Общий доступ") : tr::pick(L"Without the app", L"Без приложения");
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
    } else if (id == PhoneAppsSearch) {
        c.fill(box, ui::radius::Card, c.fg(.08f + .06f * amount)); // the field answers the pointer, and an accent line says that typing goes here
        ui::pressShade(c, box, ui::radius::Card, held);
        c.stroke(box, ui::radius::Card, c.accent(appFilter.empty() ? .45f : .9f));
        ui::icons::draw(c, 0xE721, D2D1::RectF(box.left + px(8), box.top, box.left + px(38), box.bottom), c.fg(.6f), L"?");
        RECT field{(LONG)box.left + px(42), (LONG)box.top, (LONG)box.right - px(12), (LONG)box.bottom};
        c.text(appFilter.empty() ? std::wstring(L"|") + tr::pick(L"Search apps", L"Найти программу") : appFilter + L"|", field, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(appFilter.empty() ? .5f : .95f));
    } else if (id == PhoneAppsEmpty) {
        RECT r{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right, (LONG)box.bottom};
        c.text(tr::pick(L"Nothing found", L"Ничего не найдено"), r, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
    } else if (id == PhoneAppsIntro) {
        paragraph(tr::pick(L"Tick the programs the phone can start. The phone shows only these.", L"Отметьте программы, которые телефон может запускать. На телефоне будут только они."),
                  D2D1::RectF(box.left + px(8), box.top + px(4), box.right - px(8), box.bottom), .75f);
    } else if (id >= PhoneAppRow && id < PhoneAppRow + 800) {
        size_t index = (size_t)(id - PhoneAppRow);
        if (index >= appNames.size()) return;
        if (amount > .01f) c.fill(box, ui::radius::Card, c.fg(ui::alpha::Hover * amount));
        ui::pressShade(c, box, ui::radius::Card, held);
        RECT label{(LONG)box.left + px(12), (LONG)box.top, (LONG)box.right - px(64), (LONG)box.bottom};
        c.text(appNames[index], label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(appTicked[index] ? .95f : .75f));
        ui::State st;
        st.hot = amount;
        ui::toggle(c, D2D1::RectF(box.right - px(54), box.top + px(8), box.right - px(14), box.top + px(32)), appTicked[index] != 0, st);
    } else if (id == PhonePrograms) {
        if (amount > .01f) c.fill(box, ui::radius::Card, c.fg(ui::alpha::Hover * amount));
        ui::pressShade(c, box, ui::radius::Card, held);
        phoneTile(c, D2D1::RectF(box.left + px(10), box.top + px(9), box.left + px(40), box.top + px(39)), 0xE71D, true);
        RECT label{(LONG)box.left + px(52), (LONG)box.top, (LONG)box.right - px(100), (LONG)box.bottom};
        c.text(tr::pick(L"Programs on the phone", L"Программы на телефоне"), label, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        RECT choose{(LONG)box.right - px(96), (LONG)box.top, (LONG)box.right - px(14), (LONG)box.bottom};
        c.text(tr::pick(L"Choose", L"Выбрать"), choose, ui::font::Caption, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent(), DWRITE_TEXT_ALIGNMENT_TRAILING);
    } else if (id == PhoneSendFile) {
        iconButton(0xE898, tr::pick(L"Send files to a phone", L"Отправить файлы на телефон"), ui::font::Caption, true);
    } else if (id == PhoneReceive) {
        iconButton(0xE896, tr::pick(L"Receive files from a phone", L"Принять файлы с телефона"), ui::font::Caption, true);
    } else if (id == PhoneFolder) {
        iconButton(0xE8B7, tr::pick(L"Received files", L"Принятые файлы"), ui::font::Caption);
    } else if (id == PhoneApk) {
        iconButton(0xE8EA, tr::pick(L"Phone app (APK)", L"Приложение (APK)"), ui::font::Caption);
    }
}
// What a press does. The page is re-laid out by the caller.
static void activatePhone(int id) {
    using namespace quickphone;
    if (id == PhoneEnable) {
        writeSetting(L"phone", L"enabled", L"1");
        if (!ensureServing(configPath)) return;
        command(window, CmdLinkOn); // a process that only served QR shares starts listening for the phone now
        refresh();
    } else if (id == PhonePair) {
        if (!ensureServing(configPath)) return;
        command(window, CmdLinkOn);
        command(window, CmdPairOpen);
        refresh();
    } else if (id == PhoneStop) {
        command(window, CmdPairClose);
        refresh();
    } else if (id == PhoneSame) {
        command(window, CmdPairAnswer, "1");
        answered = true;
    } else if (id == PhoneNotSame) {
        command(window, CmdPairAnswer, "0");
        answered = false;
        refresh();
    } else if (id >= PhoneForget && id < PhoneForget + 6) {
        size_t index = (size_t)(id - PhoneForget);
        if (index < now.phones.size()) command(window, CmdForget, utf8(now.phones[index].id));
        refresh();
    } else if (id >= PhoneToggle && id < PhoneToggle + 3) {
        const wchar_t* key = toggleKeys[id - PhoneToggle];
        writeSetting(L"phone", key, settingOn(key) ? L"0" : L"1");
    } else if (id == PhoneSendFile) {
        auto files = pickFiles();
        if (!files.empty()) shareFiles(configPath, window, files);
        refresh();
    } else if (id == PhoneReceive) {
        shareUpload(configPath, window);
        refresh();
    } else if (id == PhoneShareClose) {
        command(window, CmdShareClose);
        refresh();
    } else if (id == PhonePrograms) {
        loadApps();
        openPage(PagePhoneApps); // the list of programs with a switch for each one the phone shows
    } else if (id >= PhoneAppRow && id < PhoneAppRow + 800) {
        size_t index = (size_t)(id - PhoneAppRow);
        if (index < appNames.size()) {
            appTicked[index] = !appTicked[index];
            saveApps();
            if (!appFilter.empty()) { // the search is done with: the whole list is back, nothing to erase by hand
                appFilter.clear();
                pageScroll = 0;
            }
        }
    } else if (id == PhoneAppsSearch) {
        // a click on the field only answers (the shade); typing needs no focus
    } else if (id == PhoneFolder) {
        auto folder = filesFolder();
        if (!folder.empty()) launchNow(window, folder);
    } else if (id == PhoneApk) {
        auto folder = folderOfSelf();
        auto apk = folder + L"NotNowPhone.apk";
        // Explorer with the file chosen: the user takes it from there to the phone (cable, cloud, messenger).
        launchNow(window, L"explorer.exe", (GetFileAttributesW(apk.c_str()) != INVALID_FILE_ATTRIBUTES ? L"/select,\"" + apk + L"\"" : L"\"" + folder + L"\"").c_str());
    }
}
