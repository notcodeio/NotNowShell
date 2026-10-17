#pragma once
#include "ui_kit.hpp"

namespace ui {
struct SliderState {
    float hot = 0.f, pressed = 0.f, muted = 0.f;
    bool disabled = false;
    bool animate(float dt, bool hover, bool down) {
        bool moving = approach(hot, hover ? 1.f : 0.f, dt, time::Hover);
        return approach(pressed, down ? 1.f : 0.f, dt, time::Press) || moving;
    }
};
inline void slider(const Canvas& canvas, const D2D1_RECT_F& box, float value, const SliderState& state) {
    float scale = canvas.st.s;
    float muted = std::clamp(state.muted, 0.f, 1.f);
    float opacity = state.disabled ? alpha::TextDim : 1.f;
    float hot = ease(std::max(state.hot, state.pressed));
    float trackRadius = (box.bottom - box.top) / 2.f / scale;
    float position = box.left + std::clamp(value, 0.f, 1.f) * (box.right - box.left);
    canvas.fill(box, trackRadius, canvas.fg(alpha::Selection * opacity));
    auto accent = render::color(blend(canvas.st.accent, canvas.st.fg, (int)(muted * 100.f)),
                                 opacity * (1.f - muted * (1.f - alpha::CheckBorder)));
    if (position > box.left)
        canvas.fill(D2D1::RectF(box.left, box.top, position, box.bottom), trackRadius, accent);
    float thumb = radius::Field + (radius::Button - radius::Field) * hot;
    float center = (box.top + box.bottom) / 2.f;
    if (hot > 0.f && !state.disabled) {
        float halo = thumb + space::Tiny * hot;
        canvas.fill(D2D1::RectF(position - halo * scale, center - halo * scale,
                               position + halo * scale, center + halo * scale),
                    halo, canvas.accent(alpha::Hover * hot * (1.f - muted)));
    }
    canvas.fill(D2D1::RectF(position - thumb * scale, center - thumb * scale,
                           position + thumb * scale, center + thumb * scale),
                thumb, canvas.fg(opacity * (1.f - muted * (1.f - alpha::TextDim))));
}
}
