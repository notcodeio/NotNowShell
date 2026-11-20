#pragma once
// Vector glyphs for NotNow Shell's own launcher actions (folder, speaker, wifi, power, gear), drawn with
// Direct2D strokes so they stay sharp at any DPI and take the theme colour.
#include "render.hpp"
#include <cmath>
namespace glyphs {
enum class Kind { Files, Sound, Network, Power, Settings, WinSettings, Plus, Terminal, Camera, Layout, Previous, Next, Stack, NewTab, Phone, None };
inline Kind kindOf(const std::wstring& target) {
    if (target == L"action:files") return Kind::Files;
    if (target == L"action:sound") return Kind::Sound;
    if (target == L"action:network") return Kind::Network;
    if (target == L"action:power") return Kind::Power;
    if (target == L"action:settings") return Kind::Settings;
    if (target == L"action:snip" || target == L"action:record") return Kind::Camera;
    if (target == L"action:phone") return Kind::Phone;
    if (target == L"action:save-layout" || target == L"action:restore-layout") return Kind::Layout;
    if (target == L"action:ribbon-previous") return Kind::Previous;
    if (target == L"action:ribbon-next") return Kind::Next;
    if (target == L"action:group-windows") return Kind::Stack;
    if (target.rfind(L"ms-settings:", 0) == 0) return Kind::WinSettings;
    return Kind::None;
}
inline D2D1_POINT_2F onCircle(D2D1_POINT_2F c, float radius, float degrees) {
    float a = degrees * 3.14159265f / 180.f;
    return D2D1::Point2F(c.x + radius * cosf(a), c.y + radius * sinf(a));
}
// Stroked arc from `from` degrees sweeping clockwise by `sweep` (0 = right, 90 = down).
inline void arc(ID2D1RenderTarget* rt, ID2D1Factory* factory, ID2D1Brush* brush, D2D1_POINT_2F c, float radius, float from,
                float sweep, float width) {
    ID2D1PathGeometry* path = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) {
        render::release(path);
        return;
    }
    sink->BeginFigure(onCircle(c, radius, from), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(onCircle(c, radius, from + sweep), D2D1::SizeF(radius, radius), 0.f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  sweep > 180.f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    ID2D1StrokeStyle* style = nullptr;
    factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
                               nullptr, 0, &style);
    rt->DrawGeometry(path, brush, width, style);
    render::release(style);
    render::release(sink);
    render::release(path);
}
inline void line(ID2D1RenderTarget* rt, ID2D1Factory* factory, ID2D1Brush* brush, D2D1_POINT_2F a, D2D1_POINT_2F b,
                 float width) {
    ID2D1StrokeStyle* style = nullptr;
    factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
                               nullptr, 0, &style);
    rt->DrawLine(a, b, brush, width, style);
    render::release(style);
}
// Draws `kind` centred in `box`; `s` is the DPI scale. Returns false for Kind::None.
inline bool draw(ID2D1RenderTarget* rt, ID2D1Factory* factory, Kind kind, const D2D1_RECT_F& box, float s, D2D1_COLOR_F color) {
    if (kind == Kind::None || !factory) return false;
    ID2D1SolidColorBrush* brush = nullptr;
    rt->CreateSolidColorBrush(color, &brush);
    if (!brush) return false;
    auto c = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    float w = 1.7f * s, u = s; // stroke width and one logical pixel
    switch (kind) {
        case Kind::Files: {
            // Folder: body with a tab on the upper left.
            auto body = D2D1::RectF(c.x - 9 * u, c.y - 5 * u, c.x + 9 * u, c.y + 8 * u);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 2.2f * u, 2.2f * u), brush, w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 9 * u, c.y - 5 * u), D2D1::Point2F(c.x - 9 * u, c.y - 8 * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 9 * u, c.y - 8 * u), D2D1::Point2F(c.x - 3.5f * u, c.y - 8 * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 3.5f * u, c.y - 8 * u), D2D1::Point2F(c.x - 1.5f * u, c.y - 5 * u), w);
            break;
        }
        case Kind::Sound: {
            // Speaker cone and two sound waves.
            ID2D1PathGeometry* path = nullptr;
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
                float x = c.x - 9 * u;
                sink->BeginFigure(D2D1::Point2F(x, c.y - 3 * u), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(x + 3.5f * u, c.y - 3 * u));
                sink->AddLine(D2D1::Point2F(x + 8 * u, c.y - 7 * u));
                sink->AddLine(D2D1::Point2F(x + 8 * u, c.y + 7 * u));
                sink->AddLine(D2D1::Point2F(x + 3.5f * u, c.y + 3 * u));
                sink->AddLine(D2D1::Point2F(x, c.y + 3 * u));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                ID2D1StrokeStyle* join = nullptr;
                factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &join);
                rt->DrawGeometry(path, brush, w, join);
                render::release(join);
            }
            render::release(sink);
            render::release(path);
            arc(rt, factory, brush, D2D1::Point2F(c.x - 1 * u, c.y), 5 * u, -48, 96, w);
            arc(rt, factory, brush, D2D1::Point2F(c.x - 1 * u, c.y), 9 * u, -48, 96, w);
            break;
        }
        case Kind::Network: {
            // Wifi: three arcs opening upwards over a dot.
            auto origin = D2D1::Point2F(c.x, c.y + 7 * u);
            for (int k = 1; k <= 3; ++k) arc(rt, factory, brush, origin, 4.4f * k * u, -135, 90, w);
            rt->FillEllipse(D2D1::Ellipse(origin, 1.5f * u, 1.5f * u), brush);
            break;
        }
        case Kind::Power: {
            // Power symbol: ring open at the top with a bar through the gap.
            arc(rt, factory, brush, c, 8 * u, -60, 300, w);
            line(rt, factory, brush, D2D1::Point2F(c.x, c.y - 10 * u), D2D1::Point2F(c.x, c.y - 1.5f * u), w);
            break;
        }
        case Kind::Settings: {
            // Gear: one closed outline with eight flat-topped teeth, and a round hole.
            ID2D1PathGeometry* path = nullptr;
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
                const float root = 6.4f * u, tip = 9.2f * u;
                bool first = true;
                for (int k = 0; k < 8; ++k) {
                    float mid = k * 45.f;
                    D2D1_POINT_2F points[4] = {onCircle(c, root, mid - 15.f), onCircle(c, tip, mid - 9.f), onCircle(c, tip, mid + 9.f),
                                               onCircle(c, root, mid + 15.f)};
                    for (auto& point : points) {
                        if (first) sink->BeginFigure(point, D2D1_FIGURE_BEGIN_HOLLOW);
                        else sink->AddLine(point);
                        first = false;
                    }
                }
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                ID2D1StrokeStyle* join = nullptr;
                factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &join);
                rt->DrawGeometry(path, brush, w, join);
                render::release(join);
            }
            render::release(sink);
            render::release(path);
            rt->DrawEllipse(D2D1::Ellipse(c, 2.8f * u, 2.8f * u), brush, w);
            break;
        }
        case Kind::Terminal: {
            // Console window: a rounded frame with a ">" prompt and a short cursor line.
            auto frame = D2D1::RectF(c.x - 9.5f * u, c.y - 7.5f * u, c.x + 9.5f * u, c.y + 7.5f * u);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(frame, 2.4f * u, 2.4f * u), brush, w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 5.5f * u, c.y - 3 * u), D2D1::Point2F(c.x - 2 * u, c.y + .5f * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 2 * u, c.y + .5f * u), D2D1::Point2F(c.x - 5.5f * u, c.y + 4 * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x + .5f * u, c.y + 4 * u), D2D1::Point2F(c.x + 5.5f * u, c.y + 4 * u), w);
            break;
        }
        case Kind::Camera: {
            // Screenshot tool: a camera body with the bump on top and a round lens.
            auto body = D2D1::RectF(c.x - 9.5f * u, c.y - 5 * u, c.x + 9.5f * u, c.y + 7.5f * u);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 2.4f * u, 2.4f * u), brush, w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 4.5f * u, c.y - 5 * u), D2D1::Point2F(c.x - 3 * u, c.y - 8 * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 3 * u, c.y - 8 * u), D2D1::Point2F(c.x + 3 * u, c.y - 8 * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x + 3 * u, c.y - 8 * u), D2D1::Point2F(c.x + 4.5f * u, c.y - 5 * u), w);
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.x, c.y + 1.2f * u), 3.6f * u, 3.6f * u), brush, w);
            break;
        }
        case Kind::Phone: {
            // Phone link: an upright phone with a speaker slot and a home dot.
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - 5.5f * u, c.y - 9.5f * u, c.x + 5.5f * u, c.y + 9.5f * u), 2.4f * u, 2.4f * u), brush, w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 1.6f * u, c.y - 6.5f * u), D2D1::Point2F(c.x + 1.6f * u, c.y - 6.5f * u), w);
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c.x, c.y + 6.4f * u), .9f * u, .9f * u), brush, w);
            break;
        }
        case Kind::Layout: {
            // Saved layout: a big tile on the left and two stacked on the right.
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - 9 * u, c.y - 8 * u, c.x - 1 * u, c.y + 8 * u), 2 * u, 2 * u), brush, w);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x + 2 * u, c.y - 8 * u, c.x + 9 * u, c.y - 1 * u), 2 * u, 2 * u), brush, w);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x + 2 * u, c.y + 1.5f * u, c.x + 9 * u, c.y + 8 * u), 2 * u, 2 * u), brush, w);
            break;
        }
        case Kind::Previous:
        case Kind::Next: {
            // Ribbon steps: a column and an arrow pointing the way the ribbon moves.
            float d = kind == Kind::Next ? 1.f : -1.f;
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - 3 * u, c.y - 8 * u, c.x + 3 * u, c.y + 8 * u), 1.8f * u, 1.8f * u), brush, w);
            float tip = c.x + d * 10 * u, back = c.x + d * 5.5f * u;
            line(rt, factory, brush, D2D1::Point2F(back, c.y - 4 * u), D2D1::Point2F(tip, c.y), w);
            line(rt, factory, brush, D2D1::Point2F(tip, c.y), D2D1::Point2F(back, c.y + 4 * u), w);
            break;
        }
        case Kind::Stack: {
            // Group windows: two windows, one in front of the other.
            rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - 9 * u, c.y - 8 * u, c.x + 4 * u, c.y + 3 * u), 2 * u, 2 * u), brush, w);
            auto front = D2D1::RectF(c.x - 4 * u, c.y - 3 * u, c.x + 9 * u, c.y + 8 * u);
            rt->FillRoundedRectangle(D2D1::RoundedRect(front, 2 * u, 2 * u), brush);
            break;
        }
        case Kind::Plus: {
            line(rt, factory, brush, D2D1::Point2F(c.x - 7 * u, c.y), D2D1::Point2F(c.x + 7 * u, c.y), 2.0f * s);
            line(rt, factory, brush, D2D1::Point2F(c.x, c.y - 7 * u), D2D1::Point2F(c.x, c.y + 7 * u), 2.0f * s);
            break;
        }
        case Kind::NewTab: {
            // New tab: a page with a raised tab on its upper left and a small plus inside (the launcher's "+" button).
            auto page = D2D1::RectF(c.x - 9.5f * u, c.y - 5 * u, c.x + 9.5f * u, c.y + 8 * u);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(page, 2.2f * u, 2.2f * u), brush, w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 9.5f * u, c.y - 5 * u), D2D1::Point2F(c.x - 9.5f * u, c.y - 8.5f * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 9.5f * u, c.y - 8.5f * u), D2D1::Point2F(c.x - 1 * u, c.y - 8.5f * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 1 * u, c.y - 8.5f * u), D2D1::Point2F(c.x - 1 * u, c.y - 5 * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x - 4 * u, c.y + 1.5f * u), D2D1::Point2F(c.x + 4 * u, c.y + 1.5f * u), w);
            line(rt, factory, brush, D2D1::Point2F(c.x, c.y - 2.5f * u), D2D1::Point2F(c.x, c.y + 5.5f * u), w);
            break;
        }
        case Kind::WinSettings: {
            // Windows settings: three sliders with knobs at different positions.
            const float rows[3] = {-6.f, 0.f, 6.f}, knobs[3] = {-3.f, 4.f, -1.f};
            for (int k = 0; k < 3; ++k) {
                float y = c.y + rows[k] * u;
                line(rt, factory, brush, D2D1::Point2F(c.x - 9 * u, y), D2D1::Point2F(c.x + 9 * u, y), w);
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c.x + knobs[k] * u, y), 2.6f * u, 2.6f * u), brush);
            }
            break;
        }
        default: break;
    }
    render::release(brush);
    return true;
}
} // namespace glyphs
