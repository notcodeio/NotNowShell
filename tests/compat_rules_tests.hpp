#pragma once
// Unit checks for src/tiling_compat_rules.hpp: PiP, auxiliary popups/dialogs, and normal app windows.

#include "../src/tiling_compat_rules.hpp"

template <class Check> void runCompatRulesTests(Check check) {
    using namespace compat;

    const LONG_PTR normalStyle = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    const LONG_PTR normalEx = WS_EX_APPWINDOW;

    {
        auto d = classify(L"Chrome_WidgetWin_1", L"Google - Google Chrome", normalStyle, normalEx, false);
        check(!d.floating && d.reason == Reason::None, "compat: normal Chromium browser window stays tiled");
    }
    {
        auto d = classify(L"SunAwtFrame", L"NotNowShell - IntelliJ IDEA", normalStyle, 0, false);
        check(!d.floating && d.reason == Reason::None, "compat: JetBrains/Java main frame stays tiled");
    }
    {
        auto d = classify(L"ApplicationFrameWindow", L"Settings", normalStyle, 0, false);
        check(!d.floating && d.reason == Reason::None, "compat: resizable UWP ApplicationFrameWindow stays tiled");
    }
    {
        auto d = classify(L"Chrome_WidgetWin_1", L"  Picture in picture ", normalStyle, WS_EX_TOPMOST, false);
        check(d.floating && d.reason == Reason::PictureInPicture, "compat: Chrome PiP floats automatically");
    }
    {
        auto d = classify(L"MozillaWindowClass", L"Picture-in-Picture", normalStyle, 0, false);
        check(d.floating && d.reason == Reason::PictureInPicture, "compat: Firefox PiP floats automatically");
    }
    {
        auto d = classify(L"Chrome_WidgetWin_1", L"КАРТИНКА В КАРТИНКЕ", normalStyle, 0, false);
        check(d.floating && d.reason == Reason::PictureInPicture, "compat: localized Russian PiP floats case-insensitively");
    }
    {
        auto d = classify(L"Chrome_WidgetWin_1", L"Picture in picture Tutorial - YouTube", normalStyle, 0, false);
        check(!d.floating, "compat: web page whose article mentions PiP stays tiled");
    }
    {
        const wchar_t* aux[] = {L"OperationStatusWindow", L"Credential Dialog Xaml Host", L"Xaml_WindowedPopupClass",
                                L"Ghost", L"MozillaDialogClass", L"SunAwtDialog"};
        for (const auto* cls : aux) {
            auto d = classify(cls, L"Progress", normalStyle, 0, false);
            check(d.floating && d.reason == Reason::AuxiliaryClass, "compat: known auxiliary/dialog class floats");
        }
    }
    {
        auto d = classify(L"MyAppDialog", L"Options", normalStyle, WS_EX_DLGMODALFRAME, false);
        check(d.floating && d.reason == Reason::ModalFrame, "compat: modal dialog frame floats");
    }
    {
        auto d = classify(L"CustomPopup", L"Quick Pick", WS_POPUP | WS_THICKFRAME | WS_VISIBLE, 0, true);
        check(d.floating && d.reason == Reason::OwnedPopup, "compat: owned popup without maximize button floats");
    }
    {
        auto d = classify(L"CustomPopup", L"Tear-off Workspace", WS_POPUP | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_VISIBLE, 0, true);
        check(!d.floating, "compat: owned popup with maximize box stays tileable");
    }
    {
        auto d = classify(L"CalcFrame", L"Fixed", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, 0, false);
        check(d.floating && d.whySourceFrame(), "compat: fixed-frame window without thickframe reports SourceFrame");
    }
}
