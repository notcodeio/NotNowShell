#pragma once
#include "common.hpp"

namespace preferences {
inline constexpr UINT CaptureMessage = WM_APP + 79;
class KeyCapture {
    inline static KeyCapture* current = nullptr;
    HHOOK hook = nullptr;
    HWND window = nullptr;
    static LRESULT CALLBACK proc(int code, WPARAM message, LPARAM data) {
        if (code == HC_ACTION && current && (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)) {
            auto key = (KBDLLHOOKSTRUCT*)data;
            UINT value = key->vkCode;
            if (value == 0xE8 || value == VK_CONTROL || value == VK_LCONTROL || value == VK_RCONTROL ||
                value == VK_MENU || value == VK_LMENU || value == VK_RMENU || value == VK_SHIFT ||
                value == VK_LSHIFT || value == VK_RSHIFT || value == VK_LWIN || value == VK_RWIN)
                return CallNextHookEx(nullptr, code, message, data);
            auto modifiers = winkeys::currentMods();
            PostMessageW(current->window, CaptureMessage, value, modifiers);
            if (modifiers & MOD_WIN) {
                INPUT dummy[2]{};
                dummy[0].type = dummy[1].type = INPUT_KEYBOARD;
                dummy[0].ki.wVk = dummy[1].ki.wVk = 0xE8;
                dummy[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(2, dummy, sizeof(INPUT));
            }
            return 1;
        }
        return CallNextHookEx(nullptr, code, message, data);
    }
public:
    void start(HWND target) {
        stop();
        window = target;
        current = this;
        hook = SetWindowsHookExW(WH_KEYBOARD_LL, proc, GetModuleHandleW(nullptr), 0);
    }
    void stop() {
        if (hook) UnhookWindowsHookEx(hook);
        hook = nullptr;
        if (current == this) current = nullptr;
    }
};
}
