#pragma once
// Built-in window compatibility rules: picture-in-picture windows and transient dialogs float automatically
// unless an explicit user rule overrides them. Keep dependency-free for unit tests.

#include <windows.h>
#include <cwchar>
#include <string>

namespace compat {

enum class Reason {
    None = 0,
    Dialog,
    PictureInPicture,
    AuxiliaryClass,
    ModalFrame,
    OwnedPopup,
    FixedFrame,
};

struct Decision {
    bool floating = false;
    Reason reason = Reason::None;
    bool whySourceFrame() const { return reason == Reason::FixedFrame; }
};

inline std::wstring lowercaseTrimmed(const wchar_t* raw) {
    if (!raw || !*raw) return {};
    std::wstring s(raw);
    auto trimChar = [](wchar_t ch) { return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n'; };
    while (!s.empty() && trimChar(s.front())) s.erase(s.begin());
    while (!s.empty() && trimChar(s.back())) s.pop_back();
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

inline bool isPictureInPictureTitle(const wchar_t* title) {
    auto s = lowercaseTrimmed(title);
    if (s.empty()) return false;
    return s == L"picture in picture" || s == L"picture-in-picture" || s == L"картинка в картинке";
}

inline bool isAuxiliaryClass(const wchar_t* cls) {
    if (!cls || !*cls) return false;
    static constexpr const wchar_t* kClasses[] = {
        L"OperationStatusWindow",
        L"Credential Dialog Xaml Host",
        L"Xaml_WindowedPopupClass",
        L"Ghost",
        L"MozillaDialogClass",
        L"SunAwtDialog",
    };
    for (const auto* item : kClasses)
        if (!wcscmp(cls, item)) return true;
    return false;
}

inline Decision classify(const wchar_t* cls, const wchar_t* title, LONG_PTR style, LONG_PTR exStyle, bool owned) {
    if (cls && !wcscmp(cls, L"#32770")) return {true, Reason::Dialog};
    if (isPictureInPictureTitle(title)) return {true, Reason::PictureInPicture};
    if (isAuxiliaryClass(cls)) return {true, Reason::AuxiliaryClass};
    if (exStyle & WS_EX_DLGMODALFRAME) return {true, Reason::ModalFrame};
    if (owned && (style & WS_POPUP) && !(style & WS_MAXIMIZEBOX)) return {true, Reason::OwnedPopup};
    if (!(style & WS_THICKFRAME)) return {true, Reason::FixedFrame};
    return {false, Reason::None};
}

} // namespace compat
