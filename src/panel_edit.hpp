#pragma once
// Part of panel.cpp: edit mode: draft, undo, editor card, keyboard in edit mode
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
[[maybe_unused]] static bool saveOrder() {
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
    std::vector<Tasks> tasks;
};
// The settings of the editor card besides the bar shape (5.11.2026, owner): INI key and range per ui::PanelEditorCard::Option.
// Opacity and the margin show on the bar at once; the rest is written by Done and takes effect with the config reload.
struct EditOptionKey { const wchar_t* section; const wchar_t* key; int fallback, low, high; };
static const EditOptionKey editOptionKeys[ui::PanelEditorCard::OptionCount] = {
    {L"appearance", L"panelOpacity", 88, 40, 100}, {L"appearance", L"panelMargin", 8, 0, 24},
    {L"appearance", L"panelAutoHide", 0, 0, 2},    {L"appearance", L"glass", 0, 0, 1},
    {L"windows", L"workspaces", 5, 1, 9},          {L"mouse", L"workspaceWheel", 1, 0, 1},
    {L"mouse", L"taskGroup", 1, 0, 1},             {L"mouse", L"taskAllSpaces", 0, 0, 1},
    {L"mouse", L"taskPreview", 1, 0, 1},           {L"mouse", L"taskMiddleClose", 0, 0, 1},
    {L"tray", L"collapse", 0, 0, 1},               {L"clock", L"seconds", 0, 0, 1},
    {L"clock", L"date", 1, 0, 1},                  {L"appearance", L"panelIslands", 0, 0, 1},
    // The widgets are names in one list (`[tray] indicators=`), not keys of their own: widgetNames below, composed by finishEditing.
    {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1},
    {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1}, {L"tray", L"", 0, 0, 1},
    // Settings of one part, shown when that part is picked on the bar (Parts tab of the card).
    {L"clock", L"hour12", 0, 0, 1}, {L"appearance", L"panelTitleWidth", 220, 120, 400}, {L"appearance", L"panelTitleColor", 0, 0, 2}, {L"clock", L"color", 0, 0, 2}};
static const wchar_t* widgetNames[] = {L"layout", L"network", L"speed", L"sound", L"battery", L"files", L"quick", L"system"};
static bool isWidgetOption(int i) { return i >= ui::PanelEditorCard::OptWidgetLayout && i <= ui::PanelEditorCard::OptWidgetSystem; }
static int editOptions[ui::PanelEditorCard::OptionCount]{};
static const wchar_t* autoHideNames[3] = {L"off", L"maximized", L"always"};
static void readEditOptions() {
    auto widgets = traylayout::parse(ini(host.config, L"tray", L"indicators", L""));
    for (int i = 0; i < ui::PanelEditorCard::OptionCount; ++i) {
        const auto& k = editOptionKeys[i];
        if (isWidgetOption(i)) {
            editOptions[i] = std::find(widgets.begin(), widgets.end(), widgetNames[i - ui::PanelEditorCard::OptWidgetLayout]) != widgets.end();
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
    glassOn = editOptions[C::OptGlass] != 0;
    panelIslands = editOptions[C::OptIslands] != 0;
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
    for (auto p : panels) {
        if (!glassOn) p->backdrop.hide();
        if (regroup) refresh(p);
        if (seconds) SetTimer(p->w, 1, 1000, nullptr);
    }
}
static EditSnapshot editOriginal;
static std::vector<EditSnapshot> editUndo;
static HWND editPreviousFocus=nullptr;
static int editSelected=0;
static bool releasingEditCapture=false;
static EditSnapshot snapshotEdit() {
    EditSnapshot s; s.order=blockOrder; s.height=panelHeight;
    s.hidden=partsHidden; s.lengthContent=lengthContent; s.lengthPercent=lengthPercent; s.align=panelAlign; s.radius=panelRadius; s.edgeValue=(int)edge;
    std::copy(std::begin(editOptions),std::end(editOptions),s.options);
    s.zoned=zonedBar; std::copy(std::begin(blockZone),std::end(blockZone),s.zone);
    for(auto p:panels) s.tasks.push_back({p->w,p->order,p->tasks,p->customOrder});
    return s;
}
static bool closingEdit=false; // restoreEdit runs on the way out of edit mode: the card is closing, not following
static void restoreEdit(const EditSnapshot& s) {
    bool moved=(int)edge!=s.edgeValue;
    bool resized=panelHeight!=s.height || moved || panelMargin!=s.options[ui::PanelEditorCard::OptMargin];
    if(moved) edge=(panel::Edge)s.edgeValue;
    blockOrder=s.order; panelHeight=s.height; zonedBar=s.zoned; std::copy(std::begin(s.zone),std::end(s.zone),blockZone);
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
static void setEditing(bool on) {
    if (editing == on) return;
    if (on) {
        readEditOptions(); // the INI values, not the live ones: high contrast forces the opacity to 100
        editOriginal=snapshotEdit(); editUndo.clear(); editSelected=0; editPreviousFocus=GetForegroundWindow();
        trayKept = 0;
        trayKeptOn = nullptr;
        for (auto p : panels)
            if (int length = liveTrayLength(p)) {
                trayKept = length;
                trayKeptOn = p->monitor;
            }
    } else { closingEdit=true; restoreEdit(editOriginal); closingEdit=false; }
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
        if (on)
            SetPropW(p->w, L"NotNow.PanelEditing", (HANDLE)1); // the tray window hides itself meanwhile (tray.cpp)
        else
            RemovePropW(p->w, L"NotNow.PanelEditing");
    }
    repaintAll();
    if (on) editorShow(); else editorCard.hide();
    PostMessageW(host.window, EV_REFRESH, 0, 0);
    if(on && !panels.empty()) { SetForegroundWindow(panels.front()->w); SetFocus(panels.front()->w); }
    if(!on) {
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
static bool finishEditing() {
    if(!editing)return false;
    ConfigTransaction tx(host.config);
    auto text=panel::formatOrder(blockOrder);
    // The shape keys are written only when the draft changed them, so an untouched INI stays as it was.
    bool lengthChanged=lengthContent!=editOriginal.lengthContent || lengthPercent!=editOriginal.lengthPercent;
    bool ok=tx.begin() && (blockOrder==panel::defaultOrder() ? tx.remove(L"appearance",L"panelOrder") : tx.write(L"appearance",L"panelOrder",text)) &&
            tx.write(L"appearance",L"panelHeight",std::to_wstring(panelHeight)) &&
            (partsHidden==editOriginal.hidden || (partsHidden ? tx.write(L"appearance",L"panelHidden",panel::formatMask(partsHidden)) : tx.remove(L"appearance",L"panelHidden"))) &&
            (!lengthChanged || (tx.write(L"appearance",L"panelLength",lengthContent ? L"content" : lengthPercent<100 ? L"percent" : L"full") &&
                                (lengthContent || lengthPercent>=100 || tx.write(L"appearance",L"panelLengthPercent",std::to_wstring(lengthPercent))))) &&
            (zoneSame(editOriginal) || (zonedBar ? tx.write(L"appearance",L"panelZones",panel::formatZones(blockZone)) : tx.remove(L"appearance",L"panelZones"))) &&
            (panelAlign==editOriginal.align || tx.write(L"appearance",L"panelAlign",panelAlign==0 ? L"start" : panelAlign==2 ? L"end" : L"center")) &&
            (panelRadius==editOriginal.radius || tx.write(L"appearance",L"panelRadius",std::to_wstring(panelRadius))) &&
            ((int)edge==editOriginal.edgeValue || tx.write(L"appearance",L"panelPosition",edge==panel::Edge::Bottom ? L"bottom" : edge==panel::Edge::Left ? L"left" : edge==panel::Edge::Right ? L"right" : L"top"));
    {   // Widgets: the names stay in the list in their order; a switched-off one leaves it, a switched-on one joins at the end.
        bool changed=false;
        for(int i=0; i<ui::PanelEditorCard::OptionCount; ++i)
            if(isWidgetOption(i) && editOptions[i]!=editOriginal.options[i]) changed=true;
        if(ok && changed) {
            auto names=traylayout::parse(ini(host.config,L"tray",L"indicators",L""));
            for(int i=ui::PanelEditorCard::OptWidgetLayout; i<=ui::PanelEditorCard::OptWidgetSystem; ++i) {
                std::wstring name=widgetNames[i-ui::PanelEditorCard::OptWidgetLayout];
                auto at=std::find(names.begin(),names.end(),name);
                if(editOptions[i]==0 && at!=names.end()) names.erase(at);
                else if(editOptions[i]!=0 && at==names.end()) names.push_back(name);
            }
            ok=tx.write(L"tray",L"indicators",traylayout::join(names));
        }
    }
    for(int i=0; ok && i<ui::PanelEditorCard::OptionCount; ++i) {
        if(isWidgetOption(i)) continue;
        if(editOptions[i]==editOriginal.options[i]) continue;
        auto value=i==ui::PanelEditorCard::OptAutoHide ? std::wstring(autoHideNames[std::clamp(editOptions[i],0,2)]) : std::to_wstring(editOptions[i]);
        ok=tx.write(editOptionKeys[i].section,editOptionKeys[i].key,value);
    }
    ok=ok && tx.commit();
    if(!saveResult(ok))return false;
    editOriginal=snapshotEdit(); // End through the same cleanup, accepting this draft instead of restoring the old one.
    setEditing(false); command(host,ReloadConfig); return true;
}
static void resetDraftOrder() {
    if(blockOrder==panel::defaultOrder() && partsHidden==0 && !zonedBar)return;
    rememberEdit(); blockOrder=panel::defaultOrder(); partsHidden=0; zonedBar=false; repaintAll();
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
// The zone of the selected part (picked on the bar): the first change turns the bar into a zoned one that looks the same, then the part
// moves. Going towards the end of the bar it becomes the first part of the new zone, going towards the start the last one.
static void changeDraftZone(int zone) {
    int sel=editSelected;
    if(sel<0 || sel>=panel::BlockCount || zone<0 || zone>2) return;
    auto held=(panel::Block)sel;
    if(std::find(blockOrder.begin(),blockOrder.end(),held)==blockOrder.end()) return;
    int classic[panel::BlockCount]; panel::classicZones(blockOrder,classic);
    if((zonedBar ? blockZone[sel] : classic[sel])==zone) return;
    rememberEdit();
    if(!zonedBar) { zonedBar=true; std::copy(std::begin(classic),std::end(classic),blockZone); }
    int old=blockZone[sel];
    blockZone[sel]=zone;
    std::vector<panel::Block> rest;
    for(auto b:blockOrder) if(b!=held) rest.push_back(b);
    rest=panel::zoneSorted(rest,blockZone);
    size_t at=0;
    for(auto b:rest) if(blockZone[(int)b]<zone || (zone<old && blockZone[(int)b]==zone)) ++at;
    rest.insert(rest.begin()+at,held);
    blockOrder=rest;
    repaintAll();
}
static void changeDraftLength(bool content,int percent) {
    if(lengthContent==content && lengthPercent==percent)return;
    rememberEdit(); lengthContent=content; lengthPercent=percent; repaintAll();
}
static void changeDraftAlign(int align) { if(panelAlign==align)return; rememberEdit(); panelAlign=align; repaintAll(); }
static void changeDraftRadius(int radius) { if(panelRadius==radius)return; rememberEdit(); panelRadius=radius; repaintAll(); }
// Another side of the screen: the bar moves there at once (the work area follows, like the thickness slider); Cancel and Undo bring it back.
static void changeDraftEdge(int side) {
    auto next=(panel::Edge)std::clamp(side,0,3);
    if(next==edge)return;
    rememberEdit(); edge=next; // the kept tray length stays: the bar keeps room for the tray, so it is as long now as it will be after Done
    for(auto p:panels)place(p);
    repaintAll();
    editorShow();
}
static void changeDraftHeight(int delta) {
    int next=std::clamp(panelHeight+delta,28,90);
    if(next==panelHeight)return;
    rememberEdit(); panelHeight=next; for(auto p:panels)place(p); repaintAll();
}
// ---- the card with the sliders (ui_panel_editor.hpp): it only passes numbers, the draft lives here ----
static ui::PanelEditorCard::Values editorValues() {
    ui::PanelEditorCard::Values v;
    v.height = panelHeight;
    v.content = lengthContent;
    v.percent = lengthPercent;
    v.align = panelAlign;
    v.edge = (int)edge;
    v.radius = panelRadius;
    v.selected=std::find(blockOrder.begin(),blockOrder.end(),(panel::Block)editSelected)!=blockOrder.end() ? editSelected : -1;
    if(v.selected>=0) {
        int classic[panel::BlockCount]; panel::classicZones(blockOrder,classic);
        v.selectedZone=zonedBar ? blockZone[v.selected] : classic[v.selected];
        v.selectedName=partName((panel::Block)v.selected);
    }
    v.hidden = partsHidden | (std::find(blockOrder.begin(),blockOrder.end(),panel::Block::Title)==blockOrder.end() ? 1u<<(int)panel::Block::Title : 0u); // a part that is not on the bar reads as hidden
    std::copy(std::begin(editOptions), std::end(editOptions), v.option);
    v.canUndo = !editUndo.empty();
    for (int i = 0; i < ui::PanelEditorCard::PartCount && i < panel::BlockCount; ++i) v.parts[i] = partName((panel::Block)i);
    return v;
}
static void editorSync() { editorCard.update(editorValues()); }
static void editorShow() {
    if (panels.empty()) return;
    auto p = panels.front();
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
    actions.zone = [](int value) { changeDraftZone(value); };
    actions.undo = [] { undoEdit(); };
    actions.reset = [] { resetDraftOrder(); };
    actions.cancel = [] { setEditing(false); };
    actions.done = [] { finishEditing(); };
    editorCard.show(device, style, editorValues(), bar, side, actions);
}
static void cancelForDisplayChange() { if(editing)setEditing(false); }
static bool editKey(HWND,WPARAM key,bool ctrl,bool shift) {
    if(!editing)return false;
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
