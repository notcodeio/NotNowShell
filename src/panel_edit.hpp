#pragma once
// Part of panel.cpp: edit mode: draft, undo, editor card, keyboard in edit mode
#include "theme_pack.hpp"
#include "ui_settings_model.hpp"
#include <filesystem>
static void loadEditThemes();
static void revertEditTheme();
// ---- the colour theme on the card's Style tab: it shows on the bar at once (a copy of the INI with the theme in it feeds the panel's colours), Done saves it ----
struct ThemeChoice {
    std::wstring name, palette;
    const themepack::Pack* pack = nullptr;
};
static std::vector<themepack::Pack> editPacks;
static std::vector<ThemeChoice> editThemes;
static bool themeReloadGuard = false; // set while a theme step reloads the configuration: the panel in edit mode only recolours itself then
static std::vector<themepack::Change> editThemeBackup;
static int editThemeNow = -1, editThemeOriginal = -1; // the picked one and the one the INI describes (-1: neither is in the list)
// The theme chips of the panel editor change the colours only (owner, 18.11.2026): the bar being shaped, the fonts and
// the blur switch stay as the user set them. The full theme (shape and all) is applied from Settings > Appearance.
static bool colourKey(const themepack::Change& change) {
    static const wchar_t* keys[] = {L"palette", L"background", L"foreground", L"accent", L"muted", L"danger", L"warning", L"accentFrom"};
    return change.section == L"appearance" && std::any_of(std::begin(keys), std::end(keys), [&](const wchar_t* key) { return change.key == key; });
}
static std::vector<themepack::Change> themeChangesOf(const ThemeChoice& choice) {
    std::vector<themepack::Change> changes;
    if (choice.pack) {
        for (const auto& change : choice.pack->changes)
            if (colourKey(change)) changes.push_back(change);
        return changes;
    }
    changes.push_back({L"appearance", L"palette", choice.palette});
    if (choice.palette == L"aether") { // the one palette that carries its colours in the four keys
        const wchar_t* values[4] = {L"181B24", L"C6D0F5", L"8CAAEE", L"8B91AD"};
        const wchar_t* keys[4] = {L"background", L"foreground", L"accent", L"muted"};
        for (int i = 0; i < 4; ++i) changes.push_back({L"appearance", keys[i], values[i]});
    }
    return changes;
}
// ---- Edit mode: the parts of the bar (panel::Block) are dragged into the order the user wants ----
static void repaintAll() {
    for (auto q : panels) {
        updatePanelLayout(q);
        InvalidateRect(q->w, nullptr, FALSE);
    }
    if (editing) editorSync();
}
static bool saveResult(bool ok) {
    saveFailedUntil = ok ? 0 : GetTickCount64()+5000;
    if (!ok) startupLog(host,L"panel: could not save appearance settings; keeping the visible draft");
    for (auto p:panels) {
        if (ok) p->saveNotice.hideNow();
        else {
            RECT anchor; GetWindowRect(p->w,&anchor);
            ui::Style style; style.init(host.config,p->dpi); style.fg=style.danger;
            auto side=panel::isVertical(edge) ? (edge==panel::Edge::Left?ui::TipSide::Right:ui::TipSide::Left)
                                             : (edge==panel::Edge::Bottom?ui::TipSide::Above:ui::TipSide::Below);
            p->saveNotice.notice(device,style,tr::pick(L"Could not save",L"Не удалось сохранить"),anchor,side,5000);
        }
        InvalidateRect(p->w,nullptr,FALSE);
    }
    return ok;
}
static bool saveOrder() {
    auto text = panel::formatOrder(blockOrder);
    bool plain = blockOrder == panel::defaultOrder();
    return saveResult(writeConfigValue(host.config, L"appearance", L"panelOrder", plain ? nullptr : text.c_str()));
}
#define NOTNOW_PANEL_DRAFT 1
struct EditSnapshot {
    struct Tasks { HWND panel; std::vector<HWND> order, tasks; bool custom; };
    std::vector<panel::Block> order;
    int height=42;
    unsigned hidden=0; // the shape of the bar is part of the draft too: hidden parts, length, place, corners
    bool lengthContent=false;
    int lengthPercent=100, align=1, radius=8, edgeValue=0; // edgeValue: panel::Edge
    int options[ui::PanelEditorCard::OptionCount]{}; // the other settings of the card (opacity, margin, functions)
    bool zoned=false; int zone[panel::BlockCount]{}; // the zones of the parts (panelZones)
    int pad[panel::BlockCount]{}; // their free places inside the zones (panelPads)
    std::wstring logoText=L"NOTNOW"; // the word beside the diamond (panelLogoText)
    int logoPos=0; // panelLogoPos
    std::wstring panelWallpaper; // [appearance] panelWallpaper: "", "desktop", or file path
    std::vector<std::wstring> widgets; // the tray widgets that are on, in order
    std::vector<std::wstring> off; // the monitors without a bar (offDraft)
    std::wstring tray; // the monitor of the tray icons (trayScreenDraft)
    std::vector<Tasks> tasks;
};
// The settings of the editor card besides the bar shape (5.11.2026, owner): INI key and range per ui::PanelEditorCard::Option.
// Opacity and the margin show on the bar at once; the rest is written by Done and takes effect with the config reload.
struct EditOptionKey { const wchar_t* section; const wchar_t* key; int fallback, low, high; };
static const EditOptionKey editOptionKeys[ui::PanelEditorCard::OptionCount] = {
    {L"appearance", L"panelOpacity", 88, 40, 100}, {L"appearance", L"panelMargin", 8, 0, 24},
    {L"appearance", L"panelAutoHide", 0, 0, 2},
    {L"windows", L"workspaces", 5, 1, 9},          {L"mouse", L"workspaceWheel", 1, 0, 1},
    {L"mouse", L"taskGroup", 1, 0, 1},             {L"mouse", L"taskAllSpaces", 0, 0, 1},
    {L"mouse", L"taskPreview", 1, 0, 1},           {L"mouse", L"taskMiddleClose", 0, 0, 1},
    {L"tray", L"collapse", 0, 0, 1},               {L"clock", L"seconds", 0, 0, 1},
    {L"clock", L"date", 1, 0, 1},                  {L"appearance", L"panelIslands", 0, 0, 1},
    // The widgets are names in one list (`[tray] indicators=`), not keys of their own: widgetNames below, composed by finishEditing.
    {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1},
    {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1},
    // Settings of one part, shown when that part is picked on the bar (Parts tab of the card).
    {L"clock", L"hour12", 0, 0, 1}, {L"appearance", L"panelTitleWidth", 220, 120, 400}, {L"appearance", L"panelTitleColor", 0, 0, 2}, {L"clock", L"color", 0, 0, 2},
    // The colour of each tray widget, in the order of widgetNames.
    {L"tray", L"layoutColor", 0, 0, 2}, {L"tray", L"networkColor", 0, 0, 2}, {L"tray", L"speedColor", 0, 0, 2}, {L"tray", L"soundColor", 0, 0, 2},
    {L"tray", L"batteryColor", 0, 0, 2}, {L"tray", L"quickColor", 0, 0, 2}, {L"tray", L"systemColor", 0, 0, 2},
    {L"appearance", L"", 0, 0, 1}, // the show-desktop button: written with panelOrder
    {L"tray", L"agents", 0, 0, 1}, {L"shelf", L"enabled", 0, 0, 1}, // the tools of the Widgets tab: the core reloads after Done
    {L"appearance", L"panelWallpaperDim", 55, 0, 90}};
static const wchar_t* widgetNames[] = {L"layout", L"network", L"speed", L"sound", L"battery", L"quick", L"system", L"agents", L"media", L"mic", L"devices", L"shelf", L"drawer"}; // from "agents" on they are not `[tray] indicators=` names: each chip stands for the module's own switch (`[tray] agents`, `[media] mode`, `[tray] micIcon`, `[quick] devices`, `[shelf] enabled`)
constexpr int pseudoWidgetFirst = 7, widgetNameCount = 13; // index of "agents" in widgetNames, and how many names there are
// Is the module behind a chip that has no toggle on the card switched on in the INI (the chip is there then, to be dragged out onto the bar)?
static bool pseudoWidgetOn(const std::wstring& name) {
    if (name == L"agents") return GetPrivateProfileIntW(L"tray", L"agents", 0, host.config) != 0;
    if (name == L"shelf") return GetPrivateProfileIntW(L"shelf", L"enabled", 0, host.config) != 0;
    if (name == L"mic") return GetPrivateProfileIntW(L"tray", L"micIcon", 1, host.config) != 0;
    if (name == L"devices") return GetPrivateProfileIntW(L"quick", L"devices", 1, host.config) != 0;
    if (name == L"drawer") return GetPrivateProfileIntW(L"tray", L"collapse", 0, host.config) != 0; // the button of the drawer of hidden tray icons
    if (name == L"media") return !_wcsicmp(ini(host.config, L"media", L"mode", L"icon").c_str(), L"icon");
    return false;
}
static bool isWidgetOption(int i) { return i >= ui::PanelEditorCard::OptWidgetLayout && i <= ui::PanelEditorCard::OptWidgetSystem; }
static int editOptions[ui::PanelEditorCard::OptionCount]{};
static const wchar_t* autoHideNames[3] = {L"off", L"maximized", L"always"};
// A tray widget standing on the bar as a part of its own (its block is in the order): it is on, but not in the tray row.
static bool widgetDetached(const std::wstring& name) {
    int b = panel::widgetBlock(name);
    return b >= 0 && std::find(blockOrder.begin(), blockOrder.end(), (panel::Block)b) != blockOrder.end();
}
static void readEditOptions() {
    auto widgets = traylayout::parse(ini(host.config, L"tray", L"indicators", L""));
    widgetOrder.clear();
    for (auto& name : widgets)
        for (int k = 0; k < pseudoWidgetFirst; ++k)
            if (name == widgetNames[k] && !widgetDetached(name)) widgetOrder.push_back(name);
    for (int k = pseudoWidgetFirst; k < widgetNameCount; ++k)
        if (pseudoWidgetOn(widgetNames[k]) && !widgetDetached(widgetNames[k])) widgetOrder.push_back(widgetNames[k]);
    auto chipOrder = traylayout::parse(ini(host.config, L"tray", L"widgetOrder", L"")); // the order dragged earlier, all the chips in it (the tray sorts by it too)
    if (!chipOrder.empty())
        std::stable_sort(widgetOrder.begin(), widgetOrder.end(), [&](const std::wstring& a, const std::wstring& b) {
            return (size_t)(std::find(chipOrder.begin(), chipOrder.end(), a) - chipOrder.begin()) < (size_t)(std::find(chipOrder.begin(), chipOrder.end(), b) - chipOrder.begin());
        });
    for (int i = 0; i < ui::PanelEditorCard::OptionCount; ++i) {
        const auto& k = editOptionKeys[i];
        if (isWidgetOption(i)) {
            std::wstring name = widgetNames[i - ui::PanelEditorCard::OptWidgetLayout];
            editOptions[i] = std::find(widgets.begin(), widgets.end(), name) != widgets.end() || widgetDetached(name);
        } else if (i == ui::PanelEditorCard::OptDesktopButton) {
            editOptions[i] = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Desktop) != blockOrder.end();
        } else if (i == ui::PanelEditorCard::OptAutoHide) {
            auto text = ini(host.config, k.section, k.key, L"off");
            editOptions[i] = text == L"always" ? 2 : text == L"maximized" ? 1 : 0;
        } else
            editOptions[i] = number(host.config, k.section, k.key, k.fallback, k.low, k.high);
    }
}
// The draft shows on the bar at once (owner, 5.11.2026: "сразу видно, что меняется"): every option is copied into the
// panel's own variables. Two wait for Done: auto-hide (the bar stays in view while it is edited) and the tray drawer (the
// tray window is hidden during the edit); Cancel puts the original values back through the same function.
static void applyEditOptions() {
    using C = ui::PanelEditorCard;
    bool regroup = groupOn != (editOptions[C::OptGroup] != 0) || allSpaces != (editOptions[C::OptAllSpaces] != 0);
    bool seconds = clockSeconds != (editOptions[C::OptClockSeconds] != 0);
    panelOpacity = ui::highContrast() ? 100 : editOptions[C::OptOpacity];
    panelMargin = editOptions[C::OptMargin];
    panelIslands = editOptions[C::OptIslands] != 0;
    panelWallpaperDim = editOptions[C::OptWallpaperDim];
    spaces = editOptions[C::OptDesktops];
    wheelSwitch = editOptions[C::OptWheel] != 0;
    groupOn = editOptions[C::OptGroup] != 0;
    allSpaces = editOptions[C::OptAllSpaces] != 0;
    previewOn = editOptions[C::OptPreview] != 0;
    middleClose = editOptions[C::OptMiddleClose] != 0;
    clockSeconds = editOptions[C::OptClockSeconds] != 0;
    clockDateShown = editOptions[C::OptClockDate] != 0;
    clock12 = editOptions[C::OptClock12] != 0;
    titleWidth = editOptions[C::OptTitleWidth];
    titleColor = editOptions[C::OptTitleColor];
    clockColor = editOptions[C::OptClockColor];
    { // the show-desktop corner is a part of the bar: the draft order gains or loses it at once
        auto at = std::find(blockOrder.begin(), blockOrder.end(), panel::Block::Desktop);
        if (editOptions[C::OptDesktopButton] && at == blockOrder.end()) {
            blockOrder.push_back(panel::Block::Desktop);
            if (zonedBar) { blockZone[(int)panel::Block::Desktop] = 2; blockOrder = panel::zoneSorted(blockOrder, blockZone); }
        } else if (!editOptions[C::OptDesktopButton] && at != blockOrder.end())
            blockOrder.erase(at);
    }
    for (int i = C::OptWidgetLayout; i <= C::OptWidgetSystem; ++i) { // a widget switched on joins the end of the row, one switched off leaves it
        std::wstring name = widgetNames[i - C::OptWidgetLayout];
        auto at = std::find(widgetOrder.begin(), widgetOrder.end(), name);
        if (editOptions[i] && at == widgetOrder.end() && !widgetDetached(name)) widgetOrder.push_back(name);
        else if (!editOptions[i] && at != widgetOrder.end()) widgetOrder.erase(at);
        else if (!editOptions[i] && widgetDetached(name)) // switched off while on the bar: the part goes too
            blockOrder.erase(std::find(blockOrder.begin(), blockOrder.end(), (panel::Block)panel::widgetBlock(name)));
    }
    { // the AI agents icons: their switch on the Widgets tab adds or takes away the chip (and the island, when it stands on the bar)
        auto at = std::find(widgetOrder.begin(), widgetOrder.end(), L"agents");
        if (editOptions[C::OptAgents] && at == widgetOrder.end() && !widgetDetached(L"agents")) widgetOrder.push_back(L"agents");
        else if (!editOptions[C::OptAgents] && at != widgetOrder.end()) widgetOrder.erase(at);
        else if (!editOptions[C::OptAgents] && widgetDetached(L"agents"))
            blockOrder.erase(std::find(blockOrder.begin(), blockOrder.end(), panel::Block::WAgents));
    }
    { // the file shelf: its switch on the Widgets tab adds or takes away the chip (and the island, when it stands on the bar)
        auto at = std::find(widgetOrder.begin(), widgetOrder.end(), L"shelf");
        if (editOptions[C::OptShelf] && at == widgetOrder.end() && !widgetDetached(L"shelf")) widgetOrder.push_back(L"shelf");
        else if (!editOptions[C::OptShelf] && at != widgetOrder.end()) widgetOrder.erase(at);
        else if (!editOptions[C::OptShelf] && widgetDetached(L"shelf"))
            blockOrder.erase(std::find(blockOrder.begin(), blockOrder.end(), panel::Block::WShelf));
    }
    for (auto p : panels) {
        if (regroup) refresh(p);
        if (seconds) SetTimer(p->w, 1, 1000, nullptr);
    }
}
static int liveWidgetCells(const std::vector<std::wstring>& names); // below
static EditSnapshot editOriginal;
static std::vector<EditSnapshot> editUndo;
static HWND editPreviousFocus=nullptr;
static int editSelected=0;
static int editChip=-1; // the tray widget chip picked on the bar (index into widgetOrder), or -1
static bool releasingEditCapture=false;
static EditSnapshot snapshotEdit() {
    EditSnapshot s; s.order=blockOrder; s.height=panelHeight;
    s.hidden=partsHidden; s.lengthContent=lengthContent; s.lengthPercent=lengthPercent; s.align=panelAlign; s.radius=panelRadius; s.edgeValue=(int)edge;
    std::copy(std::begin(editOptions),std::end(editOptions),s.options);
    s.zoned=zonedBar; std::copy(std::begin(blockZone),std::end(blockZone),s.zone); std::copy(std::begin(blockPad),std::end(blockPad),s.pad); s.logoText=logoText; s.logoPos=logoPos; s.panelWallpaper=panelWallpaper; s.widgets=widgetOrder; s.off=offDraft; s.tray=trayScreenDraft;
    for(auto p:panels) s.tasks.push_back({p->w,p->order,p->tasks,p->customOrder});
    return s;
}
static void syncPanelWallpaper(const std::wstring& next) {
    if(panelWallpaper==next) return;
    panelWallpaper=next;
    cachedDesktopWallAt=0;
    for(auto q:panels) {
        render::release(q->bgBitmap);
        q->bgBitmapKey.clear();
    }
}
static bool closingEdit=false; // restoreEdit runs on the way out of edit mode: the card is closing, not following
static void restoreEdit(const EditSnapshot& s) {
    bool moved=(int)edge!=s.edgeValue;
    bool resized=panelHeight!=s.height || moved || panelMargin!=s.options[ui::PanelEditorCard::OptMargin];
    if(moved) edge=(panel::Edge)s.edgeValue;
    blockOrder=s.order; panelHeight=s.height; zonedBar=s.zoned; std::copy(std::begin(s.zone),std::end(s.zone),blockZone); std::copy(std::begin(s.pad),std::end(s.pad),blockPad); logoText=s.logoText; logoPos=s.logoPos; syncPanelWallpaper(s.panelWallpaper); logoTyping=false; widgetOrder=s.widgets; offDraft=s.off; trayScreenDraft=s.tray;
    partsHidden=s.hidden; lengthContent=s.lengthContent; lengthPercent=s.lengthPercent; panelAlign=s.align; panelRadius=s.radius;
    std::copy(std::begin(s.options),std::end(s.options),editOptions); applyEditOptions();
    for(auto p:panels) {
        auto found=std::find_if(s.tasks.begin(),s.tasks.end(),[&](const auto& t){return t.panel==p->w;});
        if(found!=s.tasks.end()) {
            // Keep newly opened windows, drop destroyed ones; never resurrect stale HWNDs.
            auto live=p->tasks; p->tasks.clear();
            for(auto w:found->tasks) if(IsWindow(w) && std::find(live.begin(),live.end(),w)!=live.end()) p->tasks.push_back(w);
            for(auto w:live) if(IsWindow(w) && std::find(p->tasks.begin(),p->tasks.end(),w)==p->tasks.end()) p->tasks.push_back(w);
            p->customOrder=found->custom; p->order=found->order;
        }
        if(resized) place(p);
    }
    repaintAll();
    if(moved && editing && !closingEdit) editorShow(); // the card follows the bar to its new side
}
static void rememberEdit() {
    if(!editing)return;
    if(editUndo.size()==20) editUndo.erase(editUndo.begin());
    editUndo.push_back(snapshotEdit());
}
static void rememberGesture(Panel* p) { if(editing && !p->editGestureRecorded) { rememberEdit(); p->editGestureRecorded=true; } }
static void undoEdit() {
    if(!editing || editUndo.empty())return;
    auto s=std::move(editUndo.back()); editUndo.pop_back(); restoreEdit(s);
}
static void releasePanelCapture(HWND w) {
    releasingEditCapture=true;
    if(GetCapture()==w)ReleaseCapture();
    releasingEditCapture=false;
}
// The bar to edit on when the edit mode was not opened from a bar (the settings page): the one on the monitor of `window`,
// else the one under the pointer, else the first.
static Panel* panelNear(HWND window) {
    if (panels.empty()) return nullptr;
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR at = window && IsWindow(window) ? MonitorFromWindow(window, MONITOR_DEFAULTTONULL) : nullptr;
    if (!at) at = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    for (auto p : panels)
        if (p->monitor == at) return p;
    return panels.front();
}
static void endLogoTyping(bool keep);
// Ends a gesture that a bar may have started (a part in the hand, a pressed button) without changing the draft.
static void dropEditGesture(Panel* p) {
    p->dragBlock = -1;
    p->dragChip = -1;
    p->donePressed = p->dragging = p->blockMoved = p->editGestureRecorded = false;
    p->overflowPressed=0;
    p->dragWindow=nullptr;
    p->press.up();
    releasePanelCapture(p->w);
}
// Another bar becomes the one edited (a click on it): the frames, the buttons and the card move there, the draft stays.
static void switchEditPanel(Panel* to) {
    if (!editing || !to || to == editPanel) return;
    if (logoTyping) endLogoTyping(true);
    Panel* from = editPanel;
    editPanel = to;
    if (from) {
        dropEditGesture(from);
        RemovePropW(from->w, L"NotNow.PanelEditing");
    }
    // The tray hides on the edited bar: its length is kept from the live tray if it lives on this monitor.
    if (int length = liveTrayLength(to)) {
        trayKept = length;
        trayKeptOn = to->monitor;
        trayKeptCells = liveWidgetCells(widgetOrder);
    }
    SetPropW(to->w, L"NotNow.PanelEditing", (HANDLE)1);
    repaintAll();
    editorShow();
    PostMessageW(host.window, EV_REFRESH, 0, 0);
    SetForegroundWindow(to->w);
    SetFocus(to->w);
}
static void setEditing(bool on, Panel* at = nullptr) {
    if (editing == on) return;
    if (on) {
        editPanel = at ? at : panelNear(GetForegroundWindow());
        offDraft = offMonitors;
        trayScreenDraft = trayScreen;
        readEditOptions(); // the INI values, not the live ones: high contrast forces the opacity to 100
        loadEditThemes();
        editOriginal=snapshotEdit(); editUndo.clear(); editSelected=0; editPreviousFocus=GetForegroundWindow();
        trayKept = 0;
        trayKeptOn = nullptr;
        trayKeptCells = 0;
        for (auto p : panels)
            if (int length = liveTrayLength(p)) {
                trayKept = length;
                trayKeptOn = p->monitor;
                trayKeptCells = liveWidgetCells(widgetOrder);
            }
    } else {
        closingEdit=true; restoreEdit(editOriginal); closingEdit=false;
        revertEditTheme();
        DeleteFileW(logoicon::draftPath(host.config).c_str()); // a picture that was chosen but not kept by Done
        logoIconState=0;
    }
    editing = on;
    for (auto p : panels) {
        p->dragBlock = -1;
        p->donePressed = p->dragging = p->blockMoved = p->editGestureRecorded = false;
        p->overflowPressed=0;
        p->dragWindow=nullptr;
        releasePanelCapture(p->w);
        auto style=GetWindowLongPtrW(p->w,GWL_EXSTYLE);
        if(on) {
            SetPropW(p->w,L"NotNow.EditPreviousNoActivate",(HANDLE)(ULONG_PTR)((style&WS_EX_NOACTIVATE)?2:1));
            SetWindowLongPtrW(p->w,GWL_EXSTYLE,style&~WS_EX_NOACTIVATE);
        } else {
            auto previous=(ULONG_PTR)RemovePropW(p->w,L"NotNow.EditPreviousNoActivate");
            if(previous==2) SetWindowLongPtrW(p->w,GWL_EXSTYLE,style|WS_EX_NOACTIVATE);
        }
        if (on && p == editPanel)
            SetPropW(p->w, L"NotNow.PanelEditing", (HANDLE)1); // the tray window hides itself meanwhile on the edited bar (tray.cpp)
        else
            RemovePropW(p->w, L"NotNow.PanelEditing");
    }
    repaintAll();
    if (on) editorShow(); else editorCard.hide();
    PostMessageW(host.window, EV_REFRESH, 0, 0);
    if(on && editPanel) { SetForegroundWindow(editPanel->w); SetFocus(editPanel->w); }
    if(!on) {
        editPanel = nullptr;
        HWND foreground=GetForegroundWindow();
        bool ours=std::any_of(panels.begin(),panels.end(),[&](auto p){return p->w==foreground;});
        if(ours && IsWindow(editPreviousFocus)) SetForegroundWindow(editPreviousFocus);
        editPreviousFocus=nullptr; editUndo.clear();
    }
}
static bool zoneSame(const EditSnapshot& s) { // the zones of the draft equal those of `s`
    if(s.zoned!=zonedBar) return false;
    return !zonedBar || std::equal(std::begin(s.zone),std::end(s.zone),std::begin(blockZone));
}
static bool padSame(const EditSnapshot& s) { // the free places of the draft equal those of `s`
    return std::equal(std::begin(s.pad),std::end(s.pad),std::begin(blockPad));
}
// The picture the logo shows: the draft while one is chosen, none after "default icon", else the saved file (if the INI says so).
static std::wstring logoIconFile() {
    if(editing && logoIconState==1) return logoicon::draftPath(host.config);
    if(editing && logoIconState==2) return L"";
    return logoIconOn ? logoicon::shownPath(host.config) : L""; // a theme's own logo, else panel-logo.png
}
// A click on the picture of the logo (edit mode) or "Choose a picture" in its menu: any picture file, converted to the small PNG the panel keeps.
static void chooseLogoIcon(HWND w) {
    IFileOpenDialog* dialog=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) return;
    COMDLG_FILTERSPEC pictures[]={{tr::pick(L"Pictures",L"Картинки"),L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.ico;*.tif;*.tiff;*.webp"}};
    dialog->SetFileTypes(1,pictures);
    dialog->SetTitle(tr::pick(L"Picture for the logo",L"Картинка для логотипа"));
    FILEOPENDIALOGOPTIONS options=0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST);
    choosingIcon=true; // the dialog takes the focus: the edit mode stays
    HRESULT shown=dialog->Show(w);
    choosingIcon=false;
    std::wstring path;
    IShellItem* item=nullptr;
    if(SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR text=nullptr;
        if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&text))) { path=text; CoTaskMemFree(text); }
        item->Release();
    }
    dialog->Release();
    if(editing) { SetForegroundWindow(w); SetFocus(w); }
    if(path.empty() || !editing) return;
    if(!logoicon::convert(path,logoicon::draftPath(host.config))) return; // not a picture Windows can read
    logoIconState=1;
    for(auto q:panels) { render::release(q->logoBitmap); q->logoBitmapKey.clear(); }
    repaintAll();
}
static void choosePanelWallpaper(HWND w) {
    choosingIcon=true; // the dialog takes the focus: the edit mode stays
    auto path=panelwallpaper::pickPicture(w,tr::pick(L"Panel wallpaper",L"Обои панели"),tr::pick(L"Pictures",L"Картинки"));
    choosingIcon=false;
    if(editing) { SetForegroundWindow(w); SetFocus(w); }
    if(path.empty() || !editing || !panelwallpaper::validSetting(path)) return;
    UINT pw=0,ph=0; std::vector<uint8_t> pixels;
    if(!panelwallpaper::load(path,64,64,pw,ph,pixels)) return; // verify WIC can decode it before adopting
    if(path==panelWallpaper) return;
    rememberEdit();
    syncPanelWallpaper(path);
    repaintAll();
    editorSync();
}
// The word of the logo is typed on the bar itself: a click on the logo starts it, the first key replaces the old word, Enter or a click
// elsewhere keeps it, Esc brings the old one back. An empty word means the default.
static void endLogoTyping(bool keep) {
    if(!logoTyping) return;
    logoTyping=false;
    if(!keep) logoText=logoTypingStart;
    else if(logoText.empty()) logoText=L"NOTNOW";
    repaintAll();
}
static bool editChar(wchar_t c) {
    if(!editing || !logoTyping) return false;
    auto change=[&] { if(!logoTouched) { rememberEdit(); logoTouched=true; } if(logoFresh) { logoText.clear(); logoFresh=false; } };
    if(c==8) { change(); if(!logoText.empty()) logoText.pop_back(); repaintAll(); return true; }
    if(c<32 || c==127) return true;
    if(!logoFresh && logoText.size()>=14) return true;
    change();
    if(logoText.size()<14) logoText.push_back(c);
    repaintAll();
    return true;
}
// The widgets beside the tray as chips inside the tray frame while editing (the tray window itself is hidden then): drag a chip along the row to
// change the order of the widgets. Horizontal bars only.
static const wchar_t* widgetLabel(const std::wstring& name) {
    static const wchar_t* ru[13] = {L"Язык", L"Сеть", L"Скор.", L"Звук", L"Заряд", L"Быстр.", L"ЦП", L"Агент", L"Плеер", L"Микр.", L"Устр.", L"Полка", L"Скрыто"};
    static const wchar_t* en[13] = {L"Lang", L"Net", L"Speed", L"Sound", L"Battery", L"Quick", L"CPU", L"Agents", L"Player", L"Mic", L"Devs", L"Shelf", L"Hidden"};
    for(int i=0;i<13;++i) if(name==widgetNames[i]) return tr::pick(en[i],ru[i]);
    return L"?";
}
// What the tray module paints (tray_preview.hpp, called on this thread): the editor draws the tray widgets with the tray's own pictures,
// so the bar looks while editing as it does outside it. Missing (tray module not loaded): the short name is drawn instead.
struct TrayPictures {
    int (*paint)(ID2D1DeviceContext*, const wchar_t*, const RECT*, float, float) = nullptr;
    int (*live)(const wchar_t*) = nullptr;
    int (*rest)(ID2D1DeviceContext*, const RECT*, float) = nullptr;
};
static const TrayPictures& trayPictures() {
    static TrayPictures pictures;
    static bool looked = false;
    if (!looked) {
        looked = true;
        if (HMODULE tray = GetModuleHandleW(L"tray.dll")) {
            pictures.paint = (decltype(pictures.paint))GetProcAddress(tray, "PaintWidget");
            pictures.live = (decltype(pictures.live))GetProcAddress(tray, "WidgetLive");
            pictures.rest = (decltype(pictures.rest))GetProcAddress(tray, "PaintTrayRest");
        }
    }
    return pictures;
}
// Cells of a tray widget in the tray row (sound, battery and, on a vertical bar, speed take two; the agents island one per icon).
static int widgetCells(const std::wstring& n, bool vertical) {
    return n==L"agents" ? std::max(1,agentIslandCells()) : n==L"sound" || n==L"battery" || n==L"devices" || (vertical && n==L"speed") ? 2 : 1;
}
// The widgets of the draft that the live tray shows now, in cells: the tray length kept from before editing holds these (panel.cpp trayLength).
static int liveWidgetCells(const std::vector<std::wstring>& names) {
    int n=0;
    auto& pictures=trayPictures();
    for(auto& name:names) if(!pictures.live || pictures.live(name.c_str())==1) n+=widgetCells(name,panel::isVertical(edge));
    return n;
}
static int editTrayDelta(const Panel* p) {
    int cells=0;
    for(auto& n:widgetOrder) cells+=widgetCells(n,panel::isVertical(edge));
    return (cells-trayKeptCells)*MulDiv(30,p->dpi,96);
}
static std::vector<RECT> trayChips(const Panel* p) {
    std::vector<RECT> out;
    const RECT& block=p->layout.block[(int)panel::Block::Tray];
    if(!editing || widgetOrder.empty() || block.right<=block.left || block.bottom<=block.top) return out;
    // As in the tray: the widgets one after the other from the start of its slot, `cell` (30 dp) to a cell, then the drawer button.
    bool v=panel::isVertical(edge);
    long unit=MulDiv(30,p->dpi,96);
    const RECT& bar=p->layout.bar;
    long across=std::max<long>((long)(16*p->dpi/96.f),(v ? bar.right-bar.left : bar.bottom-bar.top)-(long)(14*p->dpi/96.f));
    long side=v ? (bar.left+bar.right-across)/2 : (bar.top+bar.bottom-across)/2;
    long at=v ? block.top : block.left;
    for(auto& n:widgetOrder) {
        long length=widgetCells(n,v)*unit;
        out.push_back(v ? RECT{side,at,side+across,at+length} : RECT{at,side,at+length,side+across});
        at+=length;
    }
    return out;
}
static int chipAt(const Panel* p, POINT pt) {
    auto chips=trayChips(p);
    for(size_t i=0;i<chips.size();++i) if(PtInRect(&chips[i],pt)) return (int)i;
    return -1;
}
static void dragChipTo(Panel* p, POINT pt) {
    auto chips=trayChips(p);
    if(p->dragChip<0 || p->dragChip>=(int)widgetOrder.size() || chips.size()!=widgetOrder.size()) return;
    int where=0;
    for(int i=0;i<(int)chips.size();++i)
        if(i!=p->dragChip && (panel::isVertical(edge) ? (chips[i].top+chips[i].bottom)/2<pt.y : (chips[i].left+chips[i].right)/2<pt.x)) ++where;
    if(where==p->dragChip) return;
    rememberGesture(p);
    auto name=widgetOrder[p->dragChip];
    widgetOrder.erase(widgetOrder.begin()+p->dragChip);
    widgetOrder.insert(widgetOrder.begin()+where,name);
    p->dragChip=where;
    editChip=where;
    repaintAll();
}
static bool finishEditing() {
    if(!editing)return false;
    endLogoTyping(true);
    ConfigTransaction tx(host.config);
    auto text=panel::formatOrder(blockOrder);
    // The shape keys are written only when the draft changed them, so an untouched INI stays as it was.
    bool lengthChanged=lengthContent!=editOriginal.lengthContent || lengthPercent!=editOriginal.lengthPercent;
    bool ok=tx.begin() && (blockOrder==panel::defaultOrder() ? tx.remove(L"appearance",L"panelOrder") : tx.write(L"appearance",L"panelOrder",text)) &&
            (panelHeight==editOriginal.height || tx.write(L"appearance",L"panelHeight",std::to_wstring(panelHeight))) &&
            (partsHidden==editOriginal.hidden || (partsHidden ? tx.write(L"appearance",L"panelHidden",panel::formatMask(partsHidden)) : tx.remove(L"appearance",L"panelHidden"))) &&
            (!lengthChanged || (tx.write(L"appearance",L"panelLength",lengthContent ? L"content" : lengthPercent<100 ? L"percent" : L"full") &&
                                (lengthContent || lengthPercent>=100 || tx.write(L"appearance",L"panelLengthPercent",std::to_wstring(lengthPercent))))) &&
            (zoneSame(editOriginal) || (zonedBar ? tx.write(L"appearance",L"panelZones",panel::formatZones(blockZone)) : tx.remove(L"appearance",L"panelZones"))) &&
            ((zoneSame(editOriginal) && padSame(editOriginal)) || (zonedBar && panel::anyPad(blockPad) ? tx.write(L"appearance",L"panelPads",panel::formatPads(blockZone,blockPad)) : tx.remove(L"appearance",L"panelPads"))) &&
            (trayScreenDraft==editOriginal.tray || (trayScreenDraft.empty() ? tx.remove(L"tray",L"monitor") : tx.write(L"tray",L"monitor",trayScreenDraft))) &&
            (offDraft==editOriginal.off || (offDraft.empty() ? tx.remove(L"appearance",L"panelOffMonitors") : tx.write(L"appearance",L"panelOffMonitors",panel::formatOffMonitors(offDraft)))) &&
            (logoIconState==0 || ((logoIconState==1 ? tx.write(L"appearance",L"panelLogoIcon",L"1") : tx.remove(L"appearance",L"panelLogoIcon")) &&
                                  tx.remove(L"appearance",L"panelLogoImage"))) && // a picture picked (or removed) here replaces a theme's logo
            (logoPos==editOriginal.logoPos || ((logoPos==0 ? tx.remove(L"appearance",L"panelLogoPos") : tx.write(L"appearance",L"panelLogoPos",std::to_wstring(logoPos))) && tx.remove(L"appearance",L"panelLogoAlign"))) &&
            (logoText==editOriginal.logoText || (logoText==L"NOTNOW" ? tx.remove(L"appearance",L"panelLogoText") : tx.write(L"appearance",L"panelLogoText",logoText))) &&
            (panelAlign==editOriginal.align || tx.write(L"appearance",L"panelAlign",panelAlign==0 ? L"start" : panelAlign==2 ? L"end" : L"center")) &&
            (panelRadius==editOriginal.radius || tx.write(L"appearance",L"panelRadius",std::to_wstring(panelRadius))) &&
            (panelWallpaper==editOriginal.panelWallpaper || (panelWallpaper.empty() ? tx.remove(L"appearance",L"panelWallpaper") : tx.write(L"appearance",L"panelWallpaper",panelWallpaper))) &&
            ((int)edge==editOriginal.edgeValue || tx.write(L"appearance",L"panelPosition",edge==panel::Edge::Bottom ? L"bottom" : edge==panel::Edge::Left ? L"left" : edge==panel::Edge::Right ? L"right" : L"top"));
    {   // Widgets: the names stay in the list in their order; a switched-off one leaves it, a switched-on one joins at the end.
        bool changed=widgetOrder!=editOriginal.widgets;
        for(int i=0; i<ui::PanelEditorCard::OptionCount; ++i)
            if(isWidgetOption(i) && editOptions[i]!=editOriginal.options[i]) changed=true;
        if(ok && changed) { // the dragged order, then whatever else the list held (names this editor does not know stay)
            std::vector<std::wstring> names;
            for(auto& n:widgetOrder) { bool listed=true; for(int k=pseudoWidgetFirst;k<widgetNameCount;++k) listed&=n!=widgetNames[k]; if(listed) names.push_back(n); } // the modules with a switch of their own are not in `[tray] indicators=`
            for(auto& name:traylayout::parse(ini(host.config,L"tray",L"indicators",L""))) {
                bool known=false;
                for(auto w:widgetNames) known|=name==w;
                if(!known) names.push_back(name);
            }
            ok=tx.write(L"tray",L"indicators",traylayout::join(names)) && tx.write(L"tray",L"widgetOrder",traylayout::join(widgetOrder));
        }
    }
    for(int i=0; ok && i<ui::PanelEditorCard::OptionCount; ++i) {
        if(isWidgetOption(i) || i==ui::PanelEditorCard::OptDesktopButton) continue;
        if(editOptions[i]==editOriginal.options[i]) continue;
        auto value=i==ui::PanelEditorCard::OptAutoHide ? std::wstring(autoHideNames[std::clamp(editOptions[i],0,2)]) : std::to_wstring(editOptions[i]);
        ok=tx.write(editOptionKeys[i].section,editOptionKeys[i].key,value);
    }
    ok=ok && tx.commit();
    if(!saveResult(ok))return false;
    editThemeOriginal=editThemeNow; // kept: Cancel's revert must not undo it
    offMonitors=offDraft; // the bars that were switched off hide as the edit mode ends, before the config reload
    trayScreen=trayScreenDraft;
    if(logoIconState==1) MoveFileExW(logoicon::draftPath(host.config).c_str(),logoicon::finalPath(host.config).c_str(),MOVEFILE_REPLACE_EXISTING);
    else if(logoIconState==2) DeleteFileW(logoicon::finalPath(host.config).c_str());
    logoIconState=0;
    editOriginal=snapshotEdit(); // End through the same cleanup, accepting this draft instead of restoring the old one.
    setEditing(false); command(host,ReloadConfig); return true;
}
static void resetDraftOrder() {
    bool customIcon=logoIconState==1 || (logoIconState==0 && logoIconOn);
    if(blockOrder==panel::defaultOrder() && partsHidden==0 && !zonedBar && !panel::anyPad(blockPad) && logoText==L"NOTNOW" && logoPos==0 && !customIcon)return;
    rememberEdit();
    std::fill(std::begin(blockPad),std::end(blockPad),0);
    for(auto b:blockOrder) if(panel::isWidget(b)) widgetOrder.push_back(panel::widgetOf(b)); // widgets on the bar go back into the tray
    blockOrder=panel::defaultOrder(); editOptions[ui::PanelEditorCard::OptDesktopButton]=0; partsHidden=0; zonedBar=false; logoText=L"NOTNOW"; logoPos=0; logoTyping=false;
    if(customIcon) logoIconState=2;
    repaintAll();
}
static void changeDraftHidden(int part) {
    if(part==(int)panel::Block::Title) { // not in the default order: the first click puts it after the windows, later clicks hide and show it
        auto at=std::find(blockOrder.begin(),blockOrder.end(),panel::Block::Title);
        if(at==blockOrder.end()) {
            rememberEdit();
            auto tasks=std::find(blockOrder.begin(),blockOrder.end(),panel::Block::Tasks);
            blockOrder.insert(tasks==blockOrder.end() ? blockOrder.end() : tasks+1,panel::Block::Title);
            partsHidden&=~(1u<<part); repaintAll(); return;
        }
    }
    unsigned next=partsHidden^(1u<<part);
    if(panel::parseMask(panel::formatMask(next))!=next)return; // the last part on the bar cannot be hidden
    rememberEdit(); partsHidden=next; repaintAll();
}
static void changeDraftAlign(int align) { if(panelAlign==align)return; rememberEdit(); panelAlign=align; repaintAll(); }
// Another side of the screen: the bar moves there at once (the work area follows, like the thickness slider); Cancel and Undo bring it back.
static void changeDraftEdge(int side) {
    auto next=(panel::Edge)std::clamp(side,0,3);
    if(next==edge)return;
    rememberEdit(); edge=next; // the kept tray length stays: the bar keeps room for the tray, so it is as long now as it will be after Done
    for(auto p:panels)place(p);
    repaintAll();
    editorShow();
}
[[maybe_unused]] static void changeDraftHeight(int delta) {
    int next=std::clamp(panelHeight+delta,28,90);
    if(next==panelHeight)return;
    rememberEdit(); panelHeight=next; for(auto p:panels)place(p); repaintAll();
}
static void loadEditThemes() {
    wchar_t module[32768];
    GetModuleFileNameW(nullptr, module, 32768);
    std::wstring program = module;
    program.resize(program.find_last_of(L"\\/"));
    std::wstring config = host.config;
    auto cut = config.find_last_of(L"\\/");
    std::vector<std::pair<std::filesystem::path, bool>> roots = {{program + L"\\themes", false}};
    if (cut != std::wstring::npos && _wcsicmp((config.substr(0, cut) + L"\\themes").c_str(), roots[0].first.c_str())) roots.push_back({config.substr(0, cut) + L"\\themes", true});
    editPacks = themepack::scan(roots);
    bool russian = tr::russian();
    std::stable_sort(editPacks.begin(), editPacks.end(), [&](const themepack::Pack& a, const themepack::Pack& b) { return themepack::lower(a.shownName(russian)) < themepack::lower(b.shownName(russian)); });
    editThemeBackup.clear(); // every key a theme can set, as it is now: Cancel puts them back
    for (const auto& [section, key] : themepack::allowedKeys())
        if (const auto* field = themepack::fieldFor(section, key)) editThemeBackup.push_back({section, field->key, ini(host.config, section, field->key.c_str(), field->fallback.c_str())});
    editThemes.clear();
    editThemes.push_back({L"NotNow Shell Dark", L"aether", nullptr});
    editThemes.push_back({L"NotNow Shell Light", L"light", nullptr});
    editThemes.push_back({tr::pick(L"Material (wallpaper)", L"Material (по обоям)"), L"material", nullptr});
    editThemes.push_back({L"Liquid", L"clarity", nullptr});
    for (auto& pack : editPacks)
        if (pack.problem.empty() && std::any_of(pack.changes.begin(), pack.changes.end(), colourKey)) // a pack without colours has nothing to show here
            editThemes.push_back({pack.shownName(russian), L"", &pack});
    // Which one is in use: a pack whose every value is in the INI, else the palette.
    editThemeOriginal = -1;
    auto same = [&](const themepack::Change& change) {
        const auto* field = themepack::fieldFor(change.section.c_str(), change.key.c_str());
        return themepack::sameAsTheme(change.section, change.key, ini(host.config, change.section.c_str(), change.key.c_str(), field ? field->fallback.c_str() : L""), change.value);
    };
    for (size_t i = 4; i < editThemes.size() && editThemeOriginal < 0; ++i) { // the colours decide (the chips change only those)
        auto colours = themeChangesOf(editThemes[i]);
        if (!colours.empty() && std::all_of(colours.begin(), colours.end(), same)) editThemeOriginal = (int)i;
    }
    if (editThemeOriginal < 0) {
        auto palette = themepack::lower(ini(host.config, L"appearance", L"palette", L"aether"));
        for (int i = 0; i < 4; ++i)
            if (editThemes[i].palette == palette) editThemeOriginal = i;
    }
    editThemeNow = editThemeOriginal;
}
// The theme goes into the INI at once and every window follows (ReloadConfig); the panel, which is being edited, keeps its draft: its EV_CONFIG
// handler only recolours it while `themeReloadGuard` is set. Cancel writes the values taken at the start back.
static bool writeThemeValues(const std::vector<themepack::Change>& changes) {
    ConfigTransaction tx(host.config);
    bool ok = tx.begin();
    for (auto& change : changes) ok = ok && (change.value.empty() ? tx.remove(change.section.c_str(), change.key.c_str()) : tx.write(change.section.c_str(), change.key.c_str(), change.value));
    return ok && tx.commit();
}
static void revertEditTheme() { // Cancel: the look the editing started with comes back, in every window
    if (editThemeNow != editThemeOriginal && !editThemeBackup.empty() && writeThemeValues(editThemeBackup)) command(host, ReloadConfig);
    editThemeNow = editThemeOriginal;
}
static void stepEditTheme(int direction) {
    if (editThemes.empty()) return;
    int count = (int)editThemes.size();
    int next = editThemeNow < 0 ? (direction > 0 ? 0 : count - 1) : (editThemeNow + direction + count) % count;
    if (!writeThemeValues(themeChangesOf(editThemes[next]))) return;
    editThemeNow = next;
    themeReloadGuard = true;
    command(host, ReloadConfig);
    editorSync();
}
// ---- the card with the sliders (ui_panel_editor.hpp): it only passes numbers, the draft lives here ----
// "Show the panel on this screen" on the card: the bar being edited joins or leaves the monitors without a bar (the draft;
// Done writes it). The bar of the primary monitor holds the tray icons and stays (the card does not offer the switch there).
static void changeDraftScreen(bool shown) {
    if (!editing || !editPanel || editPanel->monitorKey.empty()) return;
    if (!shown && holdsTray(editPanel)) return;
    if (shown == !panel::offMonitor(offDraft, editPanel->monitorKey)) return;
    rememberEdit();
    if (shown) offDraft.erase(std::remove(offDraft.begin(), offDraft.end(), editPanel->monitorKey), offDraft.end());
    else offDraft.push_back(editPanel->monitorKey);
    repaintAll();
}
// "Tray icons on this screen": the icons move to the bar being edited (the draft; Done writes it and the tray moves then).
// The primary monitor is written as no key at all, the default.
static void changeDraftTray() {
    if (!editing || !editPanel || editPanel->monitorKey.empty() || holdsTray(editPanel) || offHere(editPanel)) return;
    rememberEdit();
    MONITORINFO mi{sizeof(mi)};
    bool primary = GetMonitorInfoW(editPanel->monitor, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY);
    trayScreenDraft = primary ? L"" : editPanel->monitorKey;
    repaintAll();
}
static ui::PanelEditorCard::Values editorValues() {
    ui::PanelEditorCard::Values v;
    v.height = panelHeight;
    v.screens = (int)panels.size();
    if (editPanel) {
        v.screenShown = !offHere(editPanel);
        v.screenLocked = holdsTray(editPanel) || editPanel->monitorKey.empty();
        v.trayHere = holdsTray(editPanel);
        v.trayLocked = v.trayHere || !v.screenShown || editPanel->monitorKey.empty();
    }
    v.content = lengthContent;
    v.percent = lengthPercent;
    v.align = panelAlign;
    v.edge = (int)edge;
    v.radius = panelRadius;
    v.wallpaperMode = panelWallpaper.empty() ? 0 : panelwallpaper::isDesktop(panelWallpaper) ? 1 : 2;
    v.selected=std::find(blockOrder.begin(),blockOrder.end(),(panel::Block)editSelected)!=blockOrder.end() ? editSelected : -1;
    if(editChip>=0 && editChip<(int)widgetOrder.size())
        for(int k=0;k<7;++k) if(widgetOrder[editChip]==widgetNames[k]) v.chipWidget=k;
    v.hidden = partsHidden | (std::find(blockOrder.begin(),blockOrder.end(),panel::Block::Title)==blockOrder.end() ? 1u<<(int)panel::Block::Title : 0u); // a part that is not on the bar reads as hidden
    std::copy(std::begin(editOptions), std::end(editOptions), v.option);
    if (editThemeNow >= 0 && editThemeNow < (int)editThemes.size()) v.themeName = editThemes[editThemeNow].name;
    for (int i = 0; i < ui::PanelEditorCard::PartCount && i < panel::BlockCount; ++i) v.parts[i] = partName((panel::Block)i);
    return v;
}
static void editorSync() { editorCard.update(editorValues()); }
static void editorShow() {
    if (panels.empty()) return;
    auto p = editPanel && std::find(panels.begin(), panels.end(), editPanel) != panels.end() ? editPanel : panels.front();
    RECT window{};
    GetWindowRect(p->w, &window);
    if (p->layout.bar.right == 0) p->layout = layoutFor(p);
    RECT bar{window.left + p->layout.bar.left, window.top + p->layout.bar.top, window.left + p->layout.bar.right, window.top + p->layout.bar.bottom};
    ui::Style style;
    style.init(host.config, p->dpi);
    auto side = panel::isVertical(edge) ? (edge == panel::Edge::Left ? ui::TipSide::Right : ui::TipSide::Left)
                                        : (edge == panel::Edge::Bottom ? ui::TipSide::Above : ui::TipSide::Below);
    ui::PanelEditorCard::Actions actions;
    actions.height = [](int value, bool first) {
        if (first) rememberEdit();
        if (value == panelHeight) return;
        panelHeight = value;
        for (auto q : panels) place(q);
        repaintAll();
    };
    actions.length = [](bool content, int percent, bool first) {
        if (first) rememberEdit();
        lengthContent = content;
        lengthPercent = percent;
        repaintAll();
    };
    actions.align = [](int value) { changeDraftAlign(value); };
    actions.edge = [](int value) { changeDraftEdge(value); };
    actions.radius = [](int value, bool first) {
        if (first) rememberEdit();
        panelRadius = value;
        repaintAll();
    };
    actions.option = [](int which, int value, bool first) {
        if (first) rememberEdit();
        if (which < 0 || which >= ui::PanelEditorCard::OptionCount || editOptions[which] == value) return;
        bool margin = which == ui::PanelEditorCard::OptMargin;
        editOptions[which] = value;
        applyEditOptions();
        if (margin) for (auto q : panels) place(q);
        repaintAll();
    };
    actions.togglePart = [](int part) { changeDraftHidden(part); };
    actions.screen = [](bool shown) { changeDraftScreen(shown); };
    actions.trayHere = [] { changeDraftTray(); };
    actions.theme = [](int direction) { stepEditTheme(direction); };
    actions.wallpaper = [](int mode) {
        if (mode == 2) {
            if (!panels.empty()) PostMessageW(editPanel ? editPanel->w : panels.front()->w, MSG_CHOOSE_WALLPAPER, 0, 0);
            return;
        }
        if ((mode == 0 && panelWallpaper.empty()) || (mode == 1 && panelwallpaper::isDesktop(panelWallpaper))) return;
        rememberEdit();
        syncPanelWallpaper(mode == 1 ? L"desktop" : L"");
        repaintAll();
        editorSync();
    };
    actions.reset = [] { resetDraftOrder(); };
    actions.cancel = [] { setEditing(false); };
    actions.done = [] { finishEditing(); };
    editorCard.show(device, style, editorValues(), bar, side, actions);
}
static void cancelForDisplayChange() { if(editing)setEditing(false); }
// The screens changed while the bar was being edited: the draft is dropped (the bars are rebuilt) and the user is told, not left guessing.
static void noticeEditCancelled() {
    if(panels.empty())return;
    auto p=panels.front();
    RECT anchor; GetWindowRect(p->w,&anchor);
    ui::Style style; style.init(host.config,p->dpi);
    auto side=panel::isVertical(edge) ? (edge==panel::Edge::Left?ui::TipSide::Right:ui::TipSide::Left)
                                     : (edge==panel::Edge::Bottom?ui::TipSide::Above:ui::TipSide::Below);
    p->saveNotice.notice(device,style,tr::pick(L"Editing cancelled: the screens changed",L"Правка отменена: изменились экраны"),anchor,side,6000);
}
static bool editKey(HWND,WPARAM key,bool ctrl,bool shift) {
    if(!editing)return false;
    if(logoTyping) { // the keys belong to the word of the logo
        if(key==VK_RETURN) endLogoTyping(true);
        else if(key==VK_ESCAPE) endLogoTyping(false);
        return true;
    }
    if(key==VK_ESCAPE) {setEditing(false);return true;}
    if(key==VK_RETURN) {finishEditing();return true;}
    if(ctrl && key=='Z') {undoEdit();return true;}
    if(key==VK_TAB) {
        for(int tries=0;tries<panel::BlockCount;++tries) { // parts that are not on the bar (the title until it is added) are skipped
            editSelected=(editSelected+(shift?panel::BlockCount-1:1))%panel::BlockCount;
            if(std::find(blockOrder.begin(),blockOrder.end(),(panel::Block)editSelected)!=blockOrder.end()) break;
        }
        repaintAll();return true;
    }
    bool vertical=panel::isVertical(edge);
    int step=key==(vertical?VK_UP:VK_LEFT)?-1:key==(vertical?VK_DOWN:VK_RIGHT)?1:0;
    if(step) {
        auto from=std::find(blockOrder.begin(),blockOrder.end(),(panel::Block)editSelected);
        int index=(int)(from-blockOrder.begin()),next=index+step;
        if(from!=blockOrder.end() && next>=0 && next<(int)blockOrder.size()) { rememberEdit(); std::swap(blockOrder[index],blockOrder[next]); repaintAll(); }
        return true;
    }
    return false;
}
