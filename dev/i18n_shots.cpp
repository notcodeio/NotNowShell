#include "../src/common.hpp"
#include "../src/ui_kit.hpp"
#include "../src/strings.hpp"
#include "../src/onboarding_media.hpp"
#include <cstdio>
#include <string>
#include <vector>

struct ShotContext {
    IWICImagingFactory* wic = nullptr;
    ID2D1Factory1* d2d = nullptr;
    IDWriteFactory* write = nullptr;
    ui::Style style;

    bool init() {
        if (FAILED(CoInitialize(nullptr))) return false;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&wic))) return false;
        D2D1_FACTORY_OPTIONS opt{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &opt, (void**)&d2d))) return false;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&write))) return false;

        style.bg = RGB(24, 27, 36);
        style.fg = RGB(198, 208, 245);
        style.accent = RGB(140, 170, 238);
        style.muted = RGB(131, 139, 167);
        style.chrome = RGB(18, 20, 28);
        style.field = RGB(33, 37, 50);
        style.onAccent = RGB(24, 27, 36);
        style.danger = RGB(235, 92, 92);
        style.warning = RGB(250, 194, 77);
        style.face = L"Segoe UI";
        style.s = 1.0f;
        style.contrast = false;
        style.glass = false;
        style.clarity = false;

        ui::radius::use(false, 8.0f);
        ui::font::use(100);
        return true;
    }

    void shutdown() {
        render::release(write);
        render::release(d2d);
        render::release(wic);
        CoUninitialize();
    }

    bool save(int width, int height, const std::wstring& filename, const std::function<void(const ui::Canvas&)>& draw) {
        IWICBitmap* bmp = nullptr;
        if (FAILED(wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &bmp))) return false;

        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f
        );

        ID2D1RenderTarget* rt = nullptr;
        if (FAILED(d2d->CreateWicBitmapRenderTarget(bmp, &props, &rt))) {
            render::release(bmp);
            return false;
        }

        rt->BeginDraw();
        rt->Clear(render::color(style.chrome));

        ui::Canvas canvas{rt, write, style};
        draw(canvas);

        HRESULT hr = rt->EndDraw();
        render::release(rt);

        if (SUCCEEDED(hr)) {
            onboarding::png(wic, bmp, filename);
        }
        render::release(bmp);
        return SUCCEEDED(hr);
    }
};

void drawHeader(const ui::Canvas& c, float x, float y, float w, const std::wstring& title, const std::wstring& badge) {
    RECT rTitle{(LONG)x, (LONG)y, (LONG)(x + w - 120), (LONG)(y + 26)};
    c.text(title, rTitle, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(0.95f));

    if (!badge.empty()) {
        RECT rBadge{(LONG)(x + w - 110), (LONG)(y + 2), (LONG)(x + w), (LONG)(y + 24)};
        c.fill(D2D1::RectF(rBadge.left, rBadge.top, rBadge.right, rBadge.bottom), 4.0f, c.accent(0.18f));
        c.stroke(D2D1::RectF(rBadge.left, rBadge.top, rBadge.right, rBadge.bottom), 4.0f, c.accent(0.5f));
        c.text(badge, rBadge, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}

int wmain() {
    ShotContext ctx;
    if (!ctx.init()) {
        wprintf(L"Failed to init Direct2D / WIC\n");
        return 1;
    }

    CreateDirectoryW(L"docs\\shots", nullptr);

    // 1. GERMAN (de) Settings & Layout card (Long compound words test)
    {
        tr::setLanguage(L"de");
        ctx.save(680, 560, L"docs\\shots\\i18n-de-settings.png", [&](const ui::Canvas& c) {
            float pad = 24.0f;
            float w = 680.0f - pad * 2;
            float y = pad;

            drawHeader(c, pad, y, w, tr::get(tr::ActSettings), L"de-DE · Deutsch");
            y += 38.0f;

            D2D1_RECT_F cardBox = D2D1::RectF(pad, y, pad + w, 560.0f - pad);
            ui::card(c, cardBox, tr::get(tr::PrefLanguage));
            y += 36.0f;

            struct Item { std::wstring label; std::wstring detail; bool toggleOn = false; bool hasToggle = false; bool danger = false; };
            std::vector<Item> items = {
                { tr::get(tr::PrefLanguage), std::wstring(tr::nativeName(L"de")) + L" (de)", false, false },
                { tr::pick(L"Desktops", L"Рабочих столов"), L"5", false, false },
                { tr::pick(L"Frame thickness", L"Толщина рамки"), L"1 px", false, false },
                { tr::pick(L"Background", L"Фон"), L"#181B24", false, false },
                { tr::pick(L"Animation speed", L"Скорость анимаций"), tr::get(tr::SmartComfortable), false, false },
                { tr::pick(L"Second screenshot key (works in games too)", L"Вторая клавиша снимка (работает и в играх)"), L"Win+PrtScn", false, false },
                { tr::pick(L"Show Windows notifications in NotNow Shell's card", L"Показывать уведомления Windows в нашей карточке"), L"", true, true },
                { tr::pick(L"Give everything back and exit (taskbar, Snap, Explorer)", L"Вернуть всё и выйти (панель задач, Snap, Проводник)"), tr::get(tr::MenuQuit), false, false, true }
            };

            float rowH = 40.0f;
            ui::State stNormal;
            for (size_t i = 0; i < items.size(); ++i) {
                D2D1_RECT_F r = D2D1::RectF(pad + 12.0f, y, pad + w - 12.0f, y + rowH);
                if (items[i].hasToggle) {
                    RECT lblBox{(LONG)(r.left + 12.0f), (LONG)r.top, (LONG)(r.right - 60.0f), (LONG)r.bottom};
                    c.text(items[i].label, lblBox, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(0.95f));
                    D2D1_RECT_F togBox = D2D1::RectF(r.right - 44.0f, r.top + 10.0f, r.right - 8.0f, r.bottom - 10.0f);
                    ui::toggle(c, togBox, items[i].toggleOn, stNormal);
                } else {
                    ui::row(c, r, items[i].label, items[i].detail, nullptr, i == 0, stNormal, items[i].danger);
                }
                y += rowH + 4.0f;
            }

            // Bottom action button
            float btnY = cardBox.bottom - 46.0f;
            ui::button(c, D2D1::RectF(cardBox.right - 180.0f, btnY, cardBox.right - 12.0f, btnY + 34.0f),
                       tr::pick(L"Show the guide", L"Показать обучение"), ui::Kind::Normal, stNormal);
        });
        wprintf(L"Rendered docs\\shots\\i18n-de-settings.png\n");
    }

    // 2. SIMPLIFIED CHINESE (zh-CN) Main Menu Card
    {
        tr::setLanguage(L"zh-CN");
        ctx.save(520, 560, L"docs\\shots\\i18n-zh-menu.png", [&](const ui::Canvas& c) {
            float pad = 20.0f;
            float w = 520.0f - pad * 2;
            float y = pad;

            drawHeader(c, pad, y, w, L"NotNow Shell", L"zh-CN · 简体中文");
            y += 38.0f;

            D2D1_RECT_F cardBox = D2D1::RectF(pad, y, pad + w, 560.0f - pad);
            ui::card(c, cardBox, tr::get(tr::MenuLayout));
            y += 34.0f;

            struct Item { std::wstring label; std::wstring detail; bool danger = false; bool active = false; };
            std::vector<Item> items = {
                { tr::get(tr::MenuLaunch), L"Alt+Space", false, true },
                { tr::get(tr::MenuTilingPause), L"Win+F11", false, false },
                { tr::get(tr::MenuLayout), std::wstring(tr::get(tr::MenuLayoutSmart)) + L" ›", false, false },
                { tr::get(tr::MenuSound), L"85%", false, false },
                { tr::get(tr::MenuNetwork), L"Wi-Fi", false, false },
                { tr::get(tr::MenuPower), L"98%", false, false },
                { tr::pick(L"Screenshot", L"Снимок экрана"), L"Win+Shift+S", false, false },
                { tr::get(tr::MenuSettings), L"Win+I", false, false },
                { tr::get(tr::MenuRestoreExplorer), L"", false, false },
                { tr::get(tr::MenuQuit), L"", true, false }
            };

            float rowH = 38.0f;
            ui::State stNormal;
            for (size_t i = 0; i < items.size(); ++i) {
                if (i == 8) {
                    ui::divider(c, pad + 12.0f, pad + w - 12.0f, y + 2.0f);
                    y += 6.0f;
                }
                D2D1_RECT_F r = D2D1::RectF(pad + 10.0f, y, pad + w - 10.0f, y + rowH);
                ui::row(c, r, items[i].label, items[i].detail, nullptr, items[i].active, stNormal, items[i].danger);
                y += rowH + 2.0f;
            }
        });
        wprintf(L"Rendered docs\\shots\\i18n-zh-menu.png\n");
    }

    // 3. JAPANESE (ja) Quick Settings Card
    {
        tr::setLanguage(L"ja");
        ctx.save(540, 560, L"docs\\shots\\i18n-ja-quick.png", [&](const ui::Canvas& c) {
            float pad = 20.0f;
            float w = 540.0f - pad * 2;
            float y = pad;

            drawHeader(c, pad, y, w, tr::pick(L"Quick settings", L"Быстрые настройки"), L"ja-JP · 日本語");
            y += 38.0f;

            D2D1_RECT_F cardBox = D2D1::RectF(pad, y, pad + w, 560.0f - pad);
            ui::card(c, cardBox, tr::get(tr::PrefQuickSettings));
            y += 34.0f;

            struct Item { std::wstring label; std::wstring detail; bool active = false; };
            std::vector<Item> items = {
                { tr::get(tr::MenuLaunch), L"Win+Space", true },
                { tr::get(tr::MixerTitle), L"72%", false },
                { tr::get(tr::QuickDevices), tr::pick(L"Connected", L"Подключено"), false },
                { tr::get(tr::MenuNetwork), L"Ethernet", false },
                { tr::pick(L"Screenshot", L"Снимок экрана"), L"Win+Shift+S", false },
                { tr::pick(L"Clipboard history (turn it on in Privacy)", L"История буфера обмена (включается в «Приватности»)"), L"Win+V", false },
                { tr::pick(L"Desktops", L"Рабочих столов"), L"4", false },
                { tr::get(tr::MenuSettings), L"Win+I", false },
                { tr::pick(L"Restart in safe mode", L"Перезапустить в безопасном режиме"), tr::pick(L"Safe mode", L"Безопасный режим"), false }
            };

            float rowH = 40.0f;
            ui::State stNormal;
            for (size_t i = 0; i < items.size(); ++i) {
                D2D1_RECT_F r = D2D1::RectF(pad + 10.0f, y, pad + w - 10.0f, y + rowH);
                ui::row(c, r, items[i].label, items[i].detail, nullptr, items[i].active, stNormal);
                y += rowH + 3.0f;
            }
        });
        wprintf(L"Rendered docs\\shots\\i18n-ja-quick.png\n");
    }

    // 4. KOREAN (ko) AI Agents & Controls Card
    {
        tr::setLanguage(L"ko");
        ctx.save(540, 560, L"docs\\shots\\i18n-ko-agents.png", [&](const ui::Canvas& c) {
            float pad = 20.0f;
            float w = 540.0f - pad * 2;
            float y = pad;

            drawHeader(c, pad, y, w, tr::pick(L"AI Agents", L"ИИ-агенты"), L"ko-KR · 한국어");
            y += 38.0f;

            D2D1_RECT_F cardBox = D2D1::RectF(pad, y, pad + w, 560.0f - pad);
            ui::card(c, cardBox, tr::get(tr::PrefAi));
            y += 34.0f;

            struct Item { std::wstring label; std::wstring detail; bool active = false; };
            std::vector<Item> items = {
                { tr::pick(L"AI Agents", L"ИИ-агенты"), tr::pick(L"Active", L"Активно"), true },
                { tr::get(tr::MenuFiles), tr::pick(L"Shelf", L"Полка"), false },
                { tr::pick(L"Clipboard history (turn it on in Privacy)", L"История буфера обмена (включается в «Приватности»)"), L"Win+V", false },
                { tr::pick(L"Screenshot", L"Снимок экрана"), L"Win+Shift+S", false },
                { tr::get(tr::PrefQuickSettings), L"Win+A", false },
                { tr::pick(L"Window management (tiling)", L"Управление окнами (авто-раскладка)"), tr::get(tr::MenuLayoutSmart), false },
                { tr::get(tr::MenuPower), L"95%", false },
                { tr::get(tr::PrefLanguage), tr::nativeName(L"ko"), false },
                { tr::pick(L"About", L"О программе"), L"v1.0", false }
            };

            float rowH = 40.0f;
            ui::State stNormal;
            for (size_t i = 0; i < items.size(); ++i) {
                D2D1_RECT_F r = D2D1::RectF(pad + 10.0f, y, pad + w - 10.0f, y + rowH);
                ui::row(c, r, items[i].label, items[i].detail, nullptr, items[i].active, stNormal);
                y += rowH + 3.0f;
            }
        });
        wprintf(L"Rendered docs\\shots\\i18n-ko-agents.png\n");
    }

    // 5. COMPREHENSIVE MULTILINGUAL OVERVIEW (1280 x 780)
    // 6 languages in a 3x2 grid: English, German, Russian, Simplified Chinese, Japanese, Korean
    {
        ctx.save(1280, 800, L"docs\\shots\\i18n-overview.png", [&](const ui::Canvas& c) {
            float padX = 28.0f, padY = 24.0f;
            RECT rHead{(LONG)padX, (LONG)padY, 1280 - (LONG)padX, (LONG)(padY + 30)};
            c.text(L"NotNow Shell · Multilingual Support Showcase (21 Languages)", rHead, ui::font::Display, DWRITE_FONT_WEIGHT_BOLD, c.accent());

            RECT rSub{(LONG)padX, (LONG)(padY + 32), 1280 - (LONG)padX, (LONG)(padY + 54)};
            c.text(L"Native typography across Latin, Cyrillic, Hanzi, Kana and Hangul with DirectWrite font fallback",
                   rSub, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(0.7f));

            float topY = padY + 68.0f;
            float colW = (1280.0f - padX * 2.0f - 24.0f * 2.0f) / 3.0f;
            float colH = (800.0f - topY - padY - 20.0f) / 2.0f;

            struct LocaleSpec {
                std::wstring code;
                std::wstring name;
                std::wstring scriptTag;
            };

            std::vector<LocaleSpec> locales = {
                { L"en", L"English", L"Latin (Baseline)" },
                { L"de", L"Deutsch", L"Latin (Compound nouns)" },
                { L"ru", L"Русский", L"Cyrillic" },
                { L"zh-CN", L"简体中文", L"Hanzi (CJK)" },
                { L"ja", L"日本語", L"Kanji / Kana (CJK)" },
                { L"ko", L"한국어", L"Hangul (CJK)" }
            };

            ui::State stNormal;
            for (size_t idx = 0; idx < locales.size(); ++idx) {
                int col = (int)(idx % 3);
                int row = (int)(idx / 3);
                float x0 = padX + col * (colW + 24.0f);
                float y0 = topY + row * (colH + 20.0f);

                tr::setLanguage(locales[idx].code);

                D2D1_RECT_F cardBox = D2D1::RectF(x0, y0, x0 + colW, y0 + colH);
                c.fill(cardBox, ui::radius::Card, render::color(c.st.bg));
                c.stroke(cardBox, ui::radius::Card, c.fg(ui::alpha::Border));

                // Card header with native language name and tag
                RECT rCardTitle{(LONG)(x0 + 16), (LONG)(y0 + 12), (LONG)(x0 + colW - 90), (LONG)(y0 + 34)};
                c.text(locales[idx].name, rCardTitle, ui::font::Heading, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent());

                RECT rTag{(LONG)(x0 + colW - 85), (LONG)(y0 + 12), (LONG)(x0 + colW - 14), (LONG)(y0 + 32)};
                c.fill(D2D1::RectF(rTag.left, rTag.top, rTag.right, rTag.bottom), 4.0f, c.fg(0.08f));
                c.text(locales[idx].code, rTag, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(0.8f), DWRITE_TEXT_ALIGNMENT_CENTER);

                ui::divider(c, x0 + 14, x0 + colW - 14, y0 + 40);

                // Sample rows from the translated catalog
                struct RowSample { std::wstring label; std::wstring detail; };
                std::vector<RowSample> rows = {
                    { tr::get(tr::MenuLaunch), L"Alt+Space" },
                    { tr::get(tr::MenuTilingPause), L"Win+F11" },
                    { tr::get(tr::MenuSound), L"80%" },
                    { tr::get(tr::MenuSettings), L"Win+I" },
                    { tr::get(tr::MenuRestoreExplorer), L"" },
                    { tr::get(tr::PrefLanguage), tr::nativeName(locales[idx].code) }
                };

                float itemY = y0 + 48.0f;
                float itemH = 38.0f;
                for (size_t r = 0; r < rows.size(); ++r) {
                    D2D1_RECT_F rf = D2D1::RectF(x0 + 8, itemY, x0 + colW - 8, itemY + itemH);
                    ui::row(c, rf, rows[r].label, rows[r].detail, nullptr, r == 0, stNormal);
                    itemY += itemH + 2.0f;
                }
            }
        });
        wprintf(L"Rendered docs\\shots\\i18n-overview.png\n");
    }

    ctx.shutdown();
    wprintf(L"All screenshots rendered successfully.\n");
    return 0;
}
