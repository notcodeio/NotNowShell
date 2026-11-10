#pragma once
// A message or a question in the card of the app (confirm_dialog.hpp) instead of a system MessageBox. Falls back to
// MessageBox when Direct2D is not available, so the text is never lost. Returns true for the confirm answer.
#include "confirm_dialog.hpp"
namespace ui {
inline bool notice(const wchar_t* config, HWND owner, const std::wstring& text, const std::wstring& confirm,
                   const std::wstring& cancel = L"") {
    render::Device device;
    if (device.factories()) {
        Style st;
        st.init(config ? config : L"", GetDpiForSystem());
        filesdialog::Spec spec{L"NotNow Shell", text, confirm, cancel};
        spec.primary = true;
        bool answer = filesdialog::ask(device, st, owner, spec);
        device.reset();
        return answer;
    }
    return MessageBoxW(owner, text.c_str(), L"NotNow Shell", cancel.empty() ? MB_OK | MB_ICONERROR : MB_YESNO | MB_ICONQUESTION) == IDYES;
}
} // namespace ui
