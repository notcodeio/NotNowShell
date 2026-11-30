#pragma once
#include "ui_menu.hpp"
#include "strings.hpp"
#include "tiling_group_ui_types.hpp"
#include <memory>
#include <map>

namespace ui {
class TilingGroups {
    static int pagedPopup(render::Device& device,const Style& style,HWND owner,const std::vector<MenuItem>& options,
                          const std::vector<MenuItem>& tail,const MenuPlacement& placement,const wchar_t* heading=nullptr) {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromPoint(placement.at,MONITOR_DEFAULTTONEAREST),&monitor);
        int reserve=(int)style.px(36+32*(tail.size()+4));
        int pageSize=std::clamp((int)((monitor.rcWork.bottom-monitor.rcWork.top-reserve)/std::max(1.f,style.px(30))),1,10);
        int pages=std::max(1,((int)options.size()+pageSize-1)/pageSize),page=0;
        for(;;) {
            std::vector<MenuItem> items;
            if(heading){MenuItem hint;hint.label=heading;hint.disabled=true;items.push_back(std::move(hint));items.push_back(MenuItem::line());}
            int end=std::min((int)options.size(),(page+1)*pageSize);
            for(int index=page*pageSize;index<end;++index)items.push_back(options[index]);
            if(pages>1) {
                items.push_back(MenuItem::line());
                MenuItem previous;previous.id=9001;previous.label=tr::get(tr::FilesBack);previous.disabled=page==0;
                previous.detail=std::to_wstring(page+1)+L" / "+std::to_wstring(pages);items.push_back(std::move(previous));
                MenuItem next;next.id=9002;next.label=tr::get(tr::FilesForward);next.disabled=page+1==pages;items.push_back(std::move(next));
            }
            if(!tail.empty()){items.push_back(MenuItem::line());items.insert(items.end(),tail.begin(),tail.end());}
            int result=popup(device,style,owner,items,placement);
            if(result==9001&&page>0){--page;continue;}
            if(result==9002&&page+1<pages){++page;continue;}
            return result;
        }
    }
    struct Tab {
        groupui::Member member;
        LONG id;
        RECT bounds{};
    };
    struct Strip {
        TilingGroups* owner = nullptr;
        groupui::Card card{};
        HWND window = nullptr;
        std::vector<Tab> tabs;
        LONG nextId = 1, focused = 0, hot = 0;
        RECT previous{}, next{}, more{};
        Style style;
        render::Surface surface;
        a11y::Bridge accessible;
        HFONT font = nullptr;
        bool direct = false, busy = false, motion = false;
        std::map<LONG, float> hovers;
        Press press;
        double hoverAt = 0;
        vsync::Pump frames; // hover fade at the display refresh rate
        static constexpr LONG Previous = INT_MAX-3, Next = INT_MAX-2, More = INT_MAX-1;
        ~Strip() {
            frames.stop();
            accessible.detach();
            surface.detach();
            if (window) DestroyWindow(window);
            if (font) DeleteObject(font);
        }
        void configure() {
            auto dpi = GetDpiForWindow(window);
            style.init(owner->host_.config,dpi);
            HIGHCONTRASTW contrast{sizeof(contrast)};
            SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0);
            BOOL animations = FALSE;
            SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
            motion = animations && !(contrast.dwFlags&HCF_HIGHCONTRASTON) && ini(owner->host_.config,L"windows",L"motion") != L"off";
            if (contrast.dwFlags&HCF_HIGHCONTRASTON) {
                style.bg = GetSysColor(COLOR_WINDOW); style.fg = GetSysColor(COLOR_WINDOWTEXT);
                style.accent = GetSysColor(COLOR_HIGHLIGHT); style.muted = style.fg;
            }
            if (font) DeleteObject(font);
            font = CreateFontW(-(int)style.px(font::Caption),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,style.face.c_str());
        }
        void layout() {
            RECT client{};GetClientRect(window,&client);
            previous = next = more = {};
            for (auto& tab : tabs) tab.bounds = {};
            int side = std::min(client.bottom,(LONG)style.px(28));
            if (client.right < (int)style.px(160)) {more=client;publish();return;}
            previous={0,0,side,client.bottom}; next={client.right-2*side,0,client.right-side,client.bottom};
            more={client.right-side,0,client.right,client.bottom};
            int capacity=std::max(1,((int)client.right-3*side)/std::max(1,(int)style.px(110)));
            capacity=std::min(capacity,(int)tabs.size());
            int selected=0;
            for(std::size_t index=0;index<tabs.size();++index)
                if(tabs[index].member.window==card.selected||(GetFocus()==window&&tabs[index].id==focused))selected=(int)index;
            int first=std::clamp(selected-capacity/2,0,std::max(0,(int)tabs.size()-capacity));
            for(int offset=0;offset<capacity;++offset) {
                int left=side+(client.right-3*side)*offset/capacity;
                int right=side+(client.right-3*side)*(offset+1)/capacity;
                tabs[first+offset].bounds={left,0,right,client.bottom};
            }
            publish();
        }
        void publish() {
            std::vector<a11y::Item> items;
            for(const auto& tab:tabs) {
                LONG state=STATE_SYSTEM_FOCUSABLE;
                if(!tab.member.available)state|=STATE_SYSTEM_UNAVAILABLE;
                if(tab.member.window==card.selected)state|=STATE_SYSTEM_SELECTED;
                if(tab.bounds.right<=tab.bounds.left)state|=STATE_SYSTEM_OFFSCREEN;
                if(focused==tab.id)state|=STATE_SYSTEM_FOCUSED;
                items.push_back({tab.id,ROLE_SYSTEM_PAGETAB,state,tab.member.available?(UINT)(a11y::Focus|a11y::Activate):0,
                    tab.bounds,tab.member.title,L"",tr::get(tr::GroupTabHint),tr::get(tr::TaskActivate),L""});
            }
            for(auto control:{std::make_pair(Previous,previous),std::make_pair(Next,next),std::make_pair(More,more)}) {
                if(control.second.right<=control.second.left)continue;
                auto label=control.first==Previous?tr::GroupPreviousTab:control.first==Next?tr::GroupNextTab:tr::GroupAllTabs;
                items.push_back({control.first,ROLE_SYSTEM_PUSHBUTTON,STATE_SYSTEM_FOCUSABLE|(focused==control.first?STATE_SYSTEM_FOCUSED:0),
                    a11y::Focus|a11y::Activate,control.second,tr::get(label),L"",L"",tr::get(label),L""});
            }
            a11y::View view;
            view.active=!busy;view.role=ROLE_SYSTEM_PAGETABLIST;view.name=tr::get(tr::GroupsLayout);
            view.description=tr::get(tr::GroupTabHint);view.focus=focused;view.items=items.data();view.count=(UINT)items.size();
            accessible.update(view);
        }
        LONG hit(POINT point) const {
            if(PtInRect(&more,point))return More;
            if(PtInRect(&previous,point))return Previous;
            if(PtInRect(&next,point))return Next;
            for(const auto& tab:tabs)if(PtInRect(&tab.bounds,point))return tab.id;
            return 0;
        }
        const Tab* selected() const {
            for(const auto& tab:tabs)if(tab.member.window==card.selected)return &tab;
            return nullptr;
        }
        bool request(int operation,const Tab& tab) {
            groupui::Request request;
            request.operation=operation;request.source=tab.member.window;request.generation=tab.member.generation;
            return groupui::execute(request);
        }
        void activateTab(const Tab& tab,bool fromClick=false) {
            if(IsWindow(tab.member.window)&&(std::uint64_t)(UINT_PTR)GetPropW(tab.member.window,L"NotNow.Generation")==tab.member.generation)
                activate(tab.member.window,fromClick);
        }
        void step(int direction) {
            auto current=std::find_if(tabs.begin(),tabs.end(),[&](const auto& tab){return tab.id==focused;});
            if(current==tabs.end())current=std::find_if(tabs.begin(),tabs.end(),[&](const auto& tab){return tab.member.window==card.selected;});
            if(current==tabs.end()||tabs.empty())return;
            auto index=std::size_t(current-tabs.begin());
            for(std::size_t offset=1;offset<=tabs.size();++offset) {
                auto next=direction>0?(index+offset)%tabs.size():(index+tabs.size()-offset)%tabs.size();
                if(tabs[next].member.available){focused=tabs[next].id;request(GroupSelect,tabs[next]);layout();wake();break;}
            }
        }
        void menu(bool all,LONG context=0) {
            const auto* current=selected();
            for(const auto& tab:tabs)if(tab.id==context)current=&tab;
            if(!current)return;
            auto captured=*current;
            std::vector<MenuItem> items;
            if(all)for(std::size_t index=0;index<tabs.size();++index) {
                MenuItem item;item.id=(int)index+1;item.label=tabs[index].member.title;
                item.disabled=!tabs[index].member.available;
                if(tabs[index].member.window==card.selected)item.detail=L"✓";
                items.push_back(std::move(item));
            }
            std::vector<MenuItem> actions;
            for(auto action:{std::make_pair(1001,tr::GroupDetach),std::make_pair(1002,tr::GroupUngroup),std::make_pair(1003,tr::SmartUndo)}) {
                MenuItem item;item.id=action.first;item.label=tr::get(action.second);actions.push_back(std::move(item));
            }
            busy=true;publish();
            RECT bounds{};GetWindowRect(window,&bounds);
            MenuPlacement placement;placement.at={bounds.left,bounds.bottom};
            auto choice=pagedPopup(*owner->device_,style,window,items,actions,placement);
            busy=false;
            if(choice>0&&choice<=(int)tabs.size()) {
                auto chosen=tabs[choice-1];
                if(request(GroupSelect,chosen))activateTab(chosen,true);
            } else if(choice>=1001&&choice<=1003)
                request(choice==1001?GroupLeave:choice==1002?GroupDissolve:UndoTiling,captured);
            publish();PostMessageW(owner->host_.window,EV_GROUPS,0,0);
        }
        bool invoke(LONG id,bool focusOnly=false,bool fromClick=false) {
            if(id==More){if(!focusOnly)menu(true);else focused=id;return true;}
            if(id==Previous||id==Next) {
                focused=id;
                if(!focusOnly)if(auto tab=selected())return request(id==Previous?GroupPrevious:GroupNext,*tab);
                return true;
            }
            for(const auto& tab:tabs)if(tab.id==id&&tab.member.available) {
                focused=id;
                if(!focusOnly&&request(GroupSelect,tab))activateTab(tab,fromClick);
                return true;
            }
            return false;
        }
        void wake() {
            hovers[hot];
            if(!hoverAt)hoverAt=vsync::nowMs();
            if(!frames.running())frames.start(window,WM_TIMER,1);
            frames.enable(true);
            InvalidateRect(window,nullptr,FALSE);
        }
        void paint(HDC fallback) {
            RECT client{};GetClientRect(window,&client);
            auto context=direct?surface.begin():nullptr;
            if(context)context->Clear(render::color(style.bg));
            else {auto brush=CreateSolidBrush(style.bg);FillRect(fallback,&client,brush);DeleteObject(brush);}
            auto draw=[&](LONG id,const RECT& bounds,const std::wstring& text,bool active,bool available) {
                if(bounds.right<=bounds.left)return;
                RECT box=bounds;InflateRect(&box,-(int)style.px(2),-(int)style.px(3));
                bool highlighted=id==hot||id==focused;
                if(context) {
                    Canvas canvas{context,owner->device_->write,style};
                    auto backing=pressedBox(render::rect(box),press.of((int)id),style.s);
                    float hover=hovers[id];
                    if(active||hover>0)canvas.fill(backing,radius::Chip,active?canvas.accent(.18f):canvas.fg(alpha::Hover*ease(hover)));
                    pressShade(canvas,backing,radius::Chip,press.of((int)id));
                    RECT caption=box;InflateRect(&caption,-(int)style.px(6),0);
                    canvas.text(text,caption,font::Caption,active?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                        active?canvas.accent():canvas.fg(available?.9f:.4f));
                    if(focused==id&&GetFocus()==window)canvas.stroke(render::rect(box),radius::Chip,canvas.accent(.8f));
                } else {
                    if(active||highlighted){auto brush=CreateSolidBrush(blend(style.bg,active?style.accent:style.fg,active?18:8));FillRect(fallback,&box,brush);DeleteObject(brush);}
                    auto old=SelectObject(fallback,font);SetBkMode(fallback,TRANSPARENT);SetTextColor(fallback,active?style.accent:available?style.fg:style.muted);
                    box.left+=(LONG)style.px(6);DrawTextW(fallback,text.c_str(),(int)text.size(),&box,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(fallback,old);
                }
            };
            draw(Previous,previous,L"‹",false,true);draw(Next,next,L"›",false,true);draw(More,more,L"⋯",false,true);
            for(const auto& tab:tabs)draw(tab.id,tab.bounds,tab.member.title,tab.member.window==card.selected,tab.member.available!=FALSE);
            if(context)surface.end();
        }
    };
    Host host_{};
    render::Device* device_=nullptr;
    std::vector<std::unique_ptr<Strip>> strips_;
    bool choosing_=false;
    std::wstring className_;
    static LRESULT CALLBACK proc(HWND window,UINT message,WPARAM first,LPARAM second) {
        auto strip=(Strip*)GetWindowLongPtrW(window,GWLP_USERDATA);
        if(message==WM_NCCREATE) {strip=(Strip*)((CREATESTRUCTW*)second)->lpCreateParams;SetWindowLongPtrW(window,GWLP_USERDATA,(LONG_PTR)strip);strip->window=window;}
        if(!strip)return DefWindowProcW(window,message,first,second);
        Activity active(strip->owner->host_);
        if(message==WM_GETOBJECT)if(auto object=strip->accessible.object(first,second))return object;
        if(message==a11y::ActionMessage) {
            a11y::Request request;
            if(strip->busy||!strip->accessible.request(first,second,request))return FALSE;
            if(request.action!=a11y::Focus&&request.action!=a11y::Activate)return FALSE;
            if(request.action==a11y::Focus){SetForegroundWindow(window);SetFocus(window);}
            bool accepted=strip->invoke(request.child,request.action==a11y::Focus);
            if(accepted){strip->layout();strip->wake();}
            return accepted;
        }
        if(message==WM_ERASEBKGND)return 1;
        if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(message==WM_CLOSE){if(auto tab=strip->selected())strip->activateTab(*tab);return 0;}
        if(message==WM_PAINT){PAINTSTRUCT paint;auto dc=BeginPaint(window,&paint);strip->paint(dc);EndPaint(window,&paint);return 0;}
        if(message==WM_TIMER&&first==1){
            strip->frames.ack();double now=vsync::nowMs();
            float dt=(float)std::clamp((now-strip->hoverAt)/1000,0.0,.05);strip->hoverAt=now;
            bool moving=strip->press.step(dt,!strip->motion||reducedMotion());
            for(auto& item:strip->hovers) {
                float goal=item.first==strip->hot?1.f:0.f;
                if(!strip->motion)item.second=goal;
                else moving|=approach(item.second,goal,dt,time::Hover);
            }
            if(!moving){strip->frames.enable(false);strip->hoverAt=0;}
            InvalidateRect(window,nullptr,FALSE);return 0;
        }
        if(message==WM_MOUSEMOVE){LONG id=strip->hit({GET_X_LPARAM(second),GET_Y_LPARAM(second)});if(id!=strip->hot){strip->hot=id;strip->wake();}TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};TrackMouseEvent(&track);return 0;}
        if(message==WM_MOUSELEAVE){strip->hot=0;strip->wake();return 0;}
        if(message==WM_LBUTTONDOWN){auto id=strip->hit({GET_X_LPARAM(second),GET_Y_LPARAM(second)});if(id){strip->press.down((int)id);SetCapture(window);strip->wake();}return 0;}
        if(message==WM_LBUTTONUP){
            auto id=strip->hit({GET_X_LPARAM(second),GET_Y_LPARAM(second)});
            // Release-only messages remain the established automation entry point; an actual tracked press
            // still has to end on the same tab, and a cancelled press must not activate its neighbour.
            bool invoke=strip->press.key==Press::None||(strip->press.held&&strip->press.key==id);
            strip->press.up();if(GetCapture()==window)ReleaseCapture();
            if(invoke)strip->invoke(id,false,true);strip->publish();strip->wake();return 0;
        }
        if(message==WM_CAPTURECHANGED){strip->press.up();strip->wake();return 0;}
        if(message==WM_RBUTTONUP){strip->menu(false,strip->hit({GET_X_LPARAM(second),GET_Y_LPARAM(second)}));return 0;}
        if(message==WM_CONTEXTMENU){strip->menu(false);return 0;}
        if(message==WM_MOUSEWHEEL){if(auto tab=strip->selected())strip->request(GET_WHEEL_DELTA_WPARAM(first)>0?GroupPrevious:GroupNext,*tab);return 0;}
        if(message==WM_SETFOCUS||message==WM_KILLFOCUS){strip->publish();InvalidateRect(window,nullptr,FALSE);return 0;}
        if(message==WM_KEYDOWN) {
            if(first==VK_ESCAPE){if(auto tab=strip->selected())strip->activateTab(*tab);return 0;}
            if(first==VK_LEFT||first==VK_RIGHT){strip->step(first==VK_LEFT?-1:1);return 0;}
            if(first==VK_RETURN||first==VK_SPACE){strip->invoke(strip->focused?strip->focused:Strip::More);return 0;}
            if(first==VK_TAB){
                std::vector<LONG> ids;
                for(const auto& tab:strip->tabs)if(tab.member.available)ids.push_back(tab.id);
                if(strip->previous.right>strip->previous.left)ids.push_back(Strip::Previous);
                if(strip->next.right>strip->next.left)ids.push_back(Strip::Next);
                ids.push_back(Strip::More);
                auto found=std::find(ids.begin(),ids.end(),strip->focused);
                auto index=found==ids.end()?0:std::size_t(found-ids.begin());
                index=(index+((GetKeyState(VK_SHIFT)&0x8000)?ids.size()-1:1))%ids.size();
                strip->focused=ids[index];strip->layout();strip->wake();return 0;
            }
            if(first==VK_APPS||(first==VK_F10&&(GetKeyState(VK_SHIFT)&0x8000))){strip->menu(false);return 0;}
        }
        if(message==WM_DPICHANGED){strip->configure();PostMessageW(strip->owner->host_.window,EV_REFRESH,0,0);return 0;}
        if(message==WM_DESTROY){strip->frames.enable(false);strip->accessible.detach();return 0;}
        return DefWindowProcW(window,message,first,second);
    }
    static HMODULE module() {
        HMODULE result = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&proc), &result);
        return result;
    }
public:
    explicit TilingGroups(std::wstring className=L"NotNow.GroupTabs") : className_(std::move(className)) {}
    void destroy() {
        if(choosing_)return;
        for(const auto& strip:strips_)if(strip->busy)return;
        strips_.clear();UnregisterClassW(className_.c_str(),module());
    }
    void manage(render::Device& device,const Host& host,HWND owner,HWND sourceHint=nullptr,std::uint64_t generation=0) {
        if(choosing_)return;
        auto snapshot=std::make_unique<groupui::Snapshot>();
        if(!groupui::query(*snapshot)||snapshot->candidates>256)return;
        choosing_=true;
        struct Finish {
            bool& choosing; HWND controller;
            ~Finish(){choosing=false;PostMessageW(controller,EV_GROUPS,0,0);}
        } finish{choosing_,host.window};
        Style style;style.init(host.config,GetDpiForWindow(owner));
        MenuPlacement placement;GetCursorPos(&placement.at);
        auto choose=[&](const groupui::Member* source) {
            std::vector<MenuItem> items;
            for(UINT index=0;index<snapshot->candidates;++index) {
                const auto& member=snapshot->choices[index];
                if(source&&(member.window==source->window||member.monitor!=source->monitor))continue;
                MenuItem item;item.id=(int)index+1;item.label=member.title[0]?member.title:tr::get(tr::GroupUntitled);
                item.disabled=!member.available;items.push_back(std::move(item));
            }
            return pagedPopup(device,style,owner,items,{},placement,tr::get(source?tr::GroupPickTarget:tr::GroupPickSource));
        };
        int first=0;
        if(sourceHint) {
            for(UINT index=0;index<snapshot->candidates;++index)
                if(snapshot->choices[index].window==sourceHint&&snapshot->choices[index].generation==generation)first=(int)index+1;
        } else first=choose(nullptr);
        if(first<1||first>(int)snapshot->candidates)return;
        auto source=snapshot->choices[first-1];
        auto second=choose(&source);
        if(second<1||second>(int)snapshot->candidates)return;
        auto target=snapshot->choices[second-1];
        groupui::Request request;request.operation=GroupJoin;request.source=source.window;request.generation=source.generation;
        request.target=target.window;request.targetGeneration=target.generation;groupui::execute(request);
    }
    void update(render::Device& device,const Host& host,bool reset=false) {
        if(choosing_)return;
        for(const auto& strip:strips_)if(strip->busy)return;
        host_=host;device_=&device;
        if(reset)destroy();
        auto snapshot=std::make_unique<groupui::Snapshot>();
        if(!groupui::query(*snapshot)||snapshot->count>128||snapshot->members>256){destroy();return;}
        auto previous=std::move(strips_);
        for(UINT index=0;index<snapshot->count;++index) {
            const auto& card=snapshot->cards[index];
            if(card.count<2||card.first>snapshot->members||card.count>snapshot->members-card.first||card.header.right<=card.header.left||card.header.bottom<=card.header.top)continue;
            auto found=std::find_if(previous.begin(),previous.end(),[&](const auto& strip){return strip&&strip->card.space==card.space&&strip->card.monitor==card.monitor&&strip->card.group==card.group;});
            std::unique_ptr<Strip> strip=found==previous.end()?std::make_unique<Strip>():std::move(*found);
            strip->owner=this;
            bool changed=strip->card.selected!=card.selected||strip->tabs.size()!=card.count;
            strip->card=card;
            if(!strip->window) {
                WNDCLASSW definition{};definition.hInstance=module();definition.lpfnWndProc=proc;definition.hCursor=LoadCursorW(nullptr,IDC_ARROW);definition.lpszClassName=className_.c_str();
                RegisterClassW(&definition);
                strip->window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP,definition.lpszClassName,tr::get(tr::GroupsLayout),WS_POPUP,
                    card.header.left,card.header.top,card.header.right-card.header.left,card.header.bottom-card.header.top,host.window,nullptr,definition.hInstance,strip.get());
                if(!strip->window)continue;
                strip->configure();strip->direct=strip->surface.attach(device,strip->window);
                if(!strip->direct)SetWindowLongPtrW(strip->window,GWL_EXSTYLE,GetWindowLongPtrW(strip->window,GWL_EXSTYLE)&~WS_EX_NOREDIRECTIONBITMAP);
                strip->accessible.attach(strip->window);changed=true;
            }
            auto old=std::move(strip->tabs);
            for(UINT member=card.first;member<card.first+card.count;++member) {
                auto entry=snapshot->windows[member];entry.title[159]=0;
                auto same=std::find_if(old.begin(),old.end(),[&](const auto& tab){return tab.member.generation==entry.generation&&tab.member.window==entry.window;});
                if(same==old.end()&&strip->nextId>=Strip::Previous)break;
                LONG id=same==old.end()?strip->nextId++:same->id;
                if(same==old.end()||same->member.available!=entry.available||wcscmp(same->member.title,entry.title)||
                    strip->tabs.size()>=old.size()||old[strip->tabs.size()].id!=id)changed=true;
                strip->tabs.push_back({entry,id,same==old.end()?RECT{}:same->bounds});
            }
            RECT bounds{};GetWindowRect(strip->window,&bounds);
            if(!EqualRect(&bounds,&card.header)) {
                SetWindowPos(strip->window,nullptr,card.header.left,card.header.top,card.header.right-card.header.left,card.header.bottom-card.header.top,SWP_NOACTIVATE|SWP_NOZORDER);
                changed=true;
            }
            auto above=GetWindow(card.selected,GW_HWNDPREV);
            if(above!=strip->window)SetWindowPos(strip->window,above?above:HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            if(changed){strip->layout();InvalidateRect(strip->window,nullptr,FALSE);}
            if(!IsWindowVisible(strip->window))ShowWindow(strip->window,SW_SHOWNOACTIVATE);
            strips_.push_back(std::move(strip));
        }
    }
};
}
