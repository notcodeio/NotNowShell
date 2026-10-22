#pragma once
#include "common.hpp"
#include <oleacc.h>

namespace a11y {
inline constexpr UINT ActionMessage = WM_APP + 80;
enum Action : UINT { Focus = 1, Activate = 2, SetValue = 4 };
struct Item {
    LONG id, role, state;
    UINT actions;
    RECT bounds;
    const wchar_t* name;
    const wchar_t* value;
    const wchar_t* description;
    const wchar_t* defaultAction;
    const wchar_t* shortcut;
};
struct View {
    UINT size = sizeof(View);
    BOOL active = FALSE;
    LONG focus = 0;
    LONG role = ROLE_SYSTEM_PROPERTYPAGE;
    const wchar_t* name = L"";
    const wchar_t* description = L"";
    const Item* items = nullptr;
    UINT count = 0;
};
struct Request {
    UINT size = sizeof(Request);
    LONG child = 0;
    UINT action = 0;
    const wchar_t* value = nullptr;
    UINT length = 0;
};
using AttachFn = UINT_PTR (*)(HWND);
using UpdateFn = BOOL (*)(HWND, UINT_PTR, const View*);
using ObjectFn = LRESULT (*)(HWND, UINT_PTR, WPARAM, LPARAM);
using RequestFn = BOOL (*)(HWND, UINT_PTR, UINT_PTR, Request*);
using DetachFn = void (*)(HWND, UINT_PTR);
class Bridge {
    HWND window_ = nullptr;
    UINT_PTR cookie_ = 0;
    UpdateFn update_ = nullptr;
    ObjectFn object_ = nullptr;
    RequestFn request_ = nullptr;
    DetachFn detach_ = nullptr;
public:
    Bridge() = default;
    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;
    ~Bridge() { detach(); }
    void attach(HWND window) {
        detach();
        auto core = GetModuleHandleW(nullptr);
        auto attach = (AttachFn)GetProcAddress(core, "ShellarchyAccessAttach");
        update_ = (UpdateFn)GetProcAddress(core, "ShellarchyAccessUpdate");
        object_ = (ObjectFn)GetProcAddress(core, "ShellarchyAccessObject");
        request_ = (RequestFn)GetProcAddress(core, "ShellarchyAccessRequest");
        detach_ = (DetachFn)GetProcAddress(core, "ShellarchyAccessDetach");
        window_ = window;
        if (attach && update_ && object_ && request_ && detach_) cookie_ = attach(window);
    }
    void update(const View& view) { if (cookie_) update_(window_, cookie_, &view); }
    LRESULT object(WPARAM first, LPARAM second) { return cookie_ ? object_(window_, cookie_, first, second) : 0; }
    bool request(WPARAM cookie, LPARAM token, Request& request) {
        return cookie_ && cookie == cookie_ && request_(window_, cookie_, (UINT_PTR)token, &request);
    }
    void detach() {
        if (cookie_) detach_(window_, cookie_);
        cookie_ = 0;
        window_ = nullptr;
    }
};
}
