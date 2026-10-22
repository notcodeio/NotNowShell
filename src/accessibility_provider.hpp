#pragma once
#include "accessibility_types.hpp"
#include <map>
#include <limits>

namespace a11y {
struct PhysicalPixels {
    DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ~PhysicalPixels() { if (previous) SetThreadDpiAwarenessContext(previous); }
};
inline std::wstring copy(const wchar_t* text) { return text ? text : L""; }
struct Node {
    LONG id, role, state;
    UINT actions;
    RECT bounds;
    std::wstring name, value, description, defaultAction, shortcut;
    explicit Node(const Item& item) : id(item.id), role(item.role), state(item.state), actions(item.actions), bounds(item.bounds),
        name(copy(item.name)), value(copy(item.value)), description(copy(item.description)),
        defaultAction(copy(item.defaultAction)), shortcut(copy(item.shortcut)) {}
};
class Enumeration final : public IEnumVARIANT {
    LONG references_ = 1;
    std::vector<LONG> ids_;
    size_t position_ = 0;
public:
    explicit Enumeration(std::vector<LONG> ids) : ids_(std::move(ids)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (iid != IID_IUnknown && iid != IID_IEnumVARIANT) return E_NOINTERFACE;
        *result = static_cast<IEnumVARIANT*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references_); }
    ULONG STDMETHODCALLTYPE Release() override { auto remaining = InterlockedDecrement(&references_); if (!remaining) delete this; return remaining; }
    HRESULT STDMETHODCALLTYPE Next(ULONG count, VARIANT* values, ULONG* fetched) override {
        if (!values || (!fetched && count != 1)) return E_POINTER;
        ULONG received = 0;
        while (received < count && position_ < ids_.size()) {
            VariantInit(&values[received]); values[received].vt = VT_I4; values[received++].lVal = ids_[position_++];
        }
        if (fetched) *fetched = received;
        return received == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG count) override {
        auto remaining = ids_.size() - position_;
        position_ += std::min<size_t>(count, remaining);
        return count <= remaining ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override { position_ = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE Clone(IEnumVARIANT** result) override {
        if (!result) return E_POINTER;
        auto clone = new Enumeration(ids_); clone->position_ = position_; *result = clone; return S_OK;
    }
};
struct PendingAction { HWND window; UINT_PTR cookie; LONG child; UINT action; std::wstring value; };
inline std::map<UINT_PTR, PendingAction> actions;
inline UINT_PTR nextAction = 0, nextCookie = 0;
inline HRESULT typeInfo(ITypeInfo** result) {
    if (!result) return E_POINTER;
    *result = nullptr;
    ITypeLib* library = nullptr;
    auto status = LoadRegTypeLib(LIBID_Accessibility, 1, 1, LOCALE_SYSTEM_DEFAULT, &library);
    if (FAILED(status)) return status;
    status = library->GetTypeInfoOfGuid(IID_IAccessible, result);
    library->Release(); return status;
}
class Provider final : public IAccessible {
    LONG references_ = 1;
    HRESULT text(VARIANT child, BSTR* result, int property) {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (child.vt != VT_I4) return E_INVALIDARG;
        const std::wstring* value = nullptr;
        if (!child.lVal) value = property == 0 ? &name : property == 2 ? &description : nullptr;
        else {
            auto item = node(child.lVal);
            if (!item) return E_INVALIDARG;
            value = property == 0 ? &item->name : property == 1 ? &item->value : property == 2 ? &item->description :
                    property == 3 ? &item->defaultAction : &item->shortcut;
        }
        if (!value || value->empty()) return S_FALSE;
        *result = SysAllocStringLen(value->data(), (UINT)value->size());
        return *result ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT perform(VARIANT child, UINT action, BSTR value = nullptr) {
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (child.vt != VT_I4) return E_INVALIDARG;
        auto item = node(child.lVal);
        if (!item) return E_INVALIDARG;
        if (!(item->actions & action) || !active || !IsWindowVisible(window) || (item->state & STATE_SYSTEM_UNAVAILABLE)) return E_ACCESSDENIED;
        if (action == SetValue && value && SysStringLen(value) > 4095) return E_INVALIDARG;
        if (nextAction == std::numeric_limits<UINT_PTR>::max()) return E_FAIL;
        auto token = ++nextAction;
        actions.emplace(token, PendingAction{window, cookie, child.lVal, action, value ? std::wstring(value, SysStringLen(value)) : L""});
        auto result = SendMessageW(window, ActionMessage, cookie, (LPARAM)token);
        actions.erase(token);
        return result ? S_OK : E_INVALIDARG;
    }
public:
    HWND window;
    UINT_PTR cookie;
    bool connected = true, active = false, hadFocus = false;
    LONG focus = 0, role = ROLE_SYSTEM_PROPERTYPAGE;
    std::wstring name, description;
    std::vector<Node> nodes;
    Provider(HWND target, UINT_PTR identity) : window(target), cookie(identity) {}
    const Node* node(LONG id) const { for (auto& item : nodes) if (item.id == id) return &item; return nullptr; }
    bool focused() const { auto current = GetFocus(); return current == window || IsChild(window, current); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (iid == IID_IEnumVARIANT) {
            std::vector<LONG> ids; for (auto& item : nodes) ids.push_back(item.id);
            *result = static_cast<IEnumVARIANT*>(new Enumeration(std::move(ids))); return S_OK;
        }
        if (iid != IID_IUnknown && iid != IID_IDispatch && iid != IID_IAccessible) return E_NOINTERFACE;
        *result = static_cast<IAccessible*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references_); }
    ULONG STDMETHODCALLTYPE Release() override { auto remaining = InterlockedDecrement(&references_); if (!remaining) delete this; return remaining; }
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* result) override {
        if (!result) return E_POINTER;
        ITypeInfo* info = nullptr; *result = SUCCEEDED(typeInfo(&info)) ? 1 : 0; if (info) info->Release(); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT index, LCID, ITypeInfo** result) override {
        if (index) { if (result) *result = nullptr; return DISP_E_BADINDEX; } return typeInfo(result);
    }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID, DISPID* ids) override {
        ITypeInfo* info = nullptr; auto status = typeInfo(&info); if (FAILED(status)) return status;
        status = DispGetIDsOfNames(info, names, count, ids); info->Release(); return status;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID id, REFIID, LCID, WORD flags, DISPPARAMS* parameters, VARIANT* result, EXCEPINFO* exception, UINT* argument) override {
        ITypeInfo* info = nullptr; auto status = typeInfo(&info); if (FAILED(status)) return status;
        status = DispInvoke(this, info, id, flags, parameters, result, exception, argument); info->Release(); return status;
    }
    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch** result) override {
        if (!result) return E_POINTER; *result = nullptr;
        return connected ? AccessibleObjectFromWindow(window, OBJID_WINDOW, IID_IAccessible, (void**)result) : CO_E_OBJNOTCONNECTED;
    }
    HRESULT STDMETHODCALLTYPE get_accChildCount(LONG* result) override {
        if (!result) return E_POINTER; *result = (LONG)nodes.size(); return connected ? S_OK : CO_E_OBJNOTCONNECTED;
    }
    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT child, IDispatch** result) override {
        if (!result) return E_POINTER; *result = nullptr;
        if (!connected) return CO_E_OBJNOTCONNECTED;
        return child.vt == VT_I4 && node(child.lVal) ? S_FALSE : E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE get_accName(VARIANT child, BSTR* result) override { return text(child, result, 0); }
    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT child, BSTR* result) override { return text(child, result, 1); }
    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT child, BSTR* result) override { return text(child, result, 2); }
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT child, BSTR* result) override { return text(child, result, 2); }
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT child, BSTR* result) override { return text(child, result, 4); }
    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT child, BSTR* result) override { return text(child, result, 3); }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR* file, VARIANT, LONG* topic) override {
        if (!file || !topic) return E_POINTER; *file = nullptr; *topic = -1; return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT child, VARIANT* result) override {
        if (!result) return E_POINTER; VariantInit(result);
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (child.vt != VT_I4 || (child.lVal && !node(child.lVal))) return E_INVALIDARG;
        result->vt = VT_I4; result->lVal = child.lVal ? node(child.lVal)->role : role; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT child, VARIANT* result) override {
        if (!result) return E_POINTER; VariantInit(result);
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (child.vt != VT_I4 || (child.lVal && !node(child.lVal))) return E_INVALIDARG;
        result->vt = VT_I4; result->lVal = child.lVal ? node(child.lVal)->state : 0;
        if (!active || !IsWindowVisible(window)) result->lVal |= STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_UNAVAILABLE;
        if (active && child.lVal == focus && focused()) result->lVal |= STATE_SYSTEM_FOCUSED;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT* result) override {
        if (!result) return E_POINTER; VariantInit(result);
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (!active || !focused()) return S_FALSE;
        result->vt = VT_I4; result->lVal = focus; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT* result) override { if (!result) return E_POINTER; VariantInit(result); return S_FALSE; }
    HRESULT STDMETHODCALLTYPE accSelect(LONG flags, VARIANT child) override {
        return flags == SELFLAG_TAKEFOCUS ? perform(child, Focus) : E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE accLocation(LONG* left, LONG* top, LONG* width, LONG* height, VARIANT child) override {
        PhysicalPixels pixels;
        if (!left || !top || !width || !height) return E_POINTER;
        *left = *top = *width = *height = 0;
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (child.vt != VT_I4 || (child.lVal && !node(child.lVal))) return E_INVALIDARG;
        RECT bounds{};
        if (child.lVal) bounds = node(child.lVal)->bounds; else GetClientRect(window, &bounds);
        POINT origin{bounds.left, bounds.top}; ClientToScreen(window, &origin);
        *left = origin.x; *top = origin.y; *width = bounds.right - bounds.left; *height = bounds.bottom - bounds.top; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accNavigate(LONG direction, VARIANT start, VARIANT* result) override {
        if (!result) return E_POINTER; VariantInit(result);
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (start.vt != VT_I4 || (start.lVal && !node(start.lVal))) return E_INVALIDARG;
        if (nodes.empty()) return S_FALSE;
        LONG id = 0;
        if (!start.lVal && direction == NAVDIR_FIRSTCHILD) id = nodes.front().id;
        else if (!start.lVal && direction == NAVDIR_LASTCHILD) id = nodes.back().id;
        else {
            for (size_t index = 0; index < nodes.size(); ++index) if (nodes[index].id == start.lVal) {
                if ((direction == NAVDIR_NEXT || direction == NAVDIR_DOWN) && index + 1 < nodes.size()) id = nodes[index + 1].id;
                if ((direction == NAVDIR_PREVIOUS || direction == NAVDIR_UP) && index) id = nodes[index - 1].id;
            }
        }
        if (!id) return S_FALSE; result->vt = VT_I4; result->lVal = id; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accHitTest(LONG x, LONG y, VARIANT* result) override {
        PhysicalPixels pixels;
        if (!result) return E_POINTER; VariantInit(result);
        if (!connected) return CO_E_OBJNOTCONNECTED;
        if (!active || !IsWindowVisible(window)) return S_FALSE;
        POINT point{x, y}; ScreenToClient(window, &point); RECT client{}; GetClientRect(window, &client);
        if (!PtInRect(&client, point)) return S_FALSE;
        result->vt = VT_I4; result->lVal = CHILDID_SELF;
        for (auto& item : nodes) if (!(item.state & STATE_SYSTEM_OFFSCREEN) && PtInRect(&item.bounds, point)) { result->lVal = item.id; break; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT child) override { return perform(child, Activate); }
    HRESULT STDMETHODCALLTYPE put_accName(VARIANT, BSTR) override { return E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT child, BSTR value) override { return perform(child, SetValue, value); }
};
inline std::map<HWND, Provider*> providers;
inline LONG serviceThread = 0;
inline Provider* find(HWND window, UINT_PTR cookie) {
    if ((DWORD)serviceThread != GetCurrentThreadId()) return nullptr;
    auto found = providers.find(window);
    return found != providers.end() && found->second->cookie == cookie && found->second->connected ? found->second : nullptr;
}
}

extern "C" __declspec(dllexport) UINT_PTR ShellarchyAccessAttach(HWND window) {
    ULONG_PTR apartment = 0;
    DWORD process = 0;
    if (GetWindowThreadProcessId(window, &process) != GetCurrentThreadId() || process != GetCurrentProcessId() ||
        FAILED(CoGetContextToken(&apartment)) || a11y::nextCookie == std::numeric_limits<UINT_PTR>::max()) return 0;
    InterlockedCompareExchange(&a11y::serviceThread, (LONG)GetCurrentThreadId(), 0);
    if ((DWORD)a11y::serviceThread != GetCurrentThreadId()) return 0;
    auto existing = a11y::providers.find(window);
    if (existing != a11y::providers.end()) {
        auto previous = existing->second;
        a11y::providers.erase(existing); previous->connected = false; previous->nodes.clear(); previous->Release();
    }
    auto cookie = ++a11y::nextCookie;
    a11y::providers.emplace(window, new a11y::Provider(window, cookie)); return cookie;
}
extern "C" __declspec(dllexport) void ShellarchyAccessDetach(HWND window, UINT_PTR cookie) {
    auto provider = a11y::find(window, cookie);
    if (!provider) return;
    a11y::providers.erase(window); provider->connected = false; provider->nodes.clear(); provider->Release();
}
extern "C" __declspec(dllexport) BOOL ShellarchyAccessUpdate(HWND window, UINT_PTR cookie, const a11y::View* view) {
    auto provider = a11y::find(window, cookie);
    if (!provider || !view || view->size != sizeof(a11y::View) || view->count > 256 || (view->count && !view->items)) return FALSE;
    std::vector<a11y::Node> nodes;
    for (UINT index = 0; index < view->count; ++index) {
        const auto& item = view->items[index];
        if (item.id < 1 || std::any_of(nodes.begin(), nodes.end(), [&](const auto& node) { return node.id == item.id; })) return FALSE;
        nodes.emplace_back(item);
    }
    if (view->focus && std::none_of(nodes.begin(), nodes.end(), [&](const auto& item) { return item.id == view->focus; })) return FALSE;
    auto previous = std::move(provider->nodes);
    bool reordered = previous.size() != nodes.size();
    if (!reordered) for (size_t index = 0; index < nodes.size(); ++index) reordered |= nodes[index].id != previous[index].id;
    bool focused = provider->focused();
    bool focusChanged = provider->focus != view->focus || provider->hadFocus != focused;
    provider->focus = view->focus; provider->hadFocus = focused; provider->active = view->active; provider->role = view->role;
    provider->name = a11y::copy(view->name); provider->description = a11y::copy(view->description);
    provider->nodes = std::move(nodes);
    std::vector<std::pair<DWORD, LONG>> events;
    if (reordered) events.push_back({EVENT_OBJECT_REORDER, CHILDID_SELF});
    for (auto& item : provider->nodes) {
        auto old = std::find_if(previous.begin(), previous.end(), [&](const auto& node) { return node.id == item.id; });
        if (old == previous.end()) continue;
        if (old->name != item.name) events.push_back({EVENT_OBJECT_NAMECHANGE, item.id});
        if (old->value != item.value) events.push_back({EVENT_OBJECT_VALUECHANGE, item.id});
        if (old->state != item.state || old->description != item.description) events.push_back({EVENT_OBJECT_STATECHANGE, item.id});
    }
    if (focusChanged && focused && provider->active) events.push_back({EVENT_OBJECT_FOCUS, provider->focus});
    provider->AddRef();
    for (auto event : events) {
        if (!provider->connected) break;
        NotifyWinEvent(event.first, window, OBJID_CLIENT, event.second);
    }
    provider->Release();
    return TRUE;
}
extern "C" __declspec(dllexport) LRESULT ShellarchyAccessObject(HWND window, UINT_PTR cookie, WPARAM first, LPARAM second) {
    auto provider = a11y::find(window, cookie);
    return provider && (LONG)second == OBJID_CLIENT ? LresultFromObject(IID_IAccessible, first, provider) : 0;
}
extern "C" __declspec(dllexport) BOOL ShellarchyAccessRequest(HWND window, UINT_PTR cookie, UINT_PTR token, a11y::Request* result) {
    if (!result || result->size != sizeof(a11y::Request) || !a11y::find(window, cookie)) return FALSE;
    auto request = a11y::actions.find(token);
    if (request == a11y::actions.end() || request->second.window != window || request->second.cookie != cookie) return FALSE;
    result->child = request->second.child; result->action = request->second.action; result->value = request->second.value.c_str();
    result->length = (UINT)request->second.value.size(); return TRUE;
}
