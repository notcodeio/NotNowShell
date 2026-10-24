#include "../src/ui_menu_pages.hpp"
#include <cstdio>
static bool walk(const std::vector<ui::MenuItem>& items,int& next) {
    if(items.size()>12)return false;
    for(auto& item:items) {if(!item.sub.empty()){if(!walk(item.sub,next))return false;}else if(item.id!=next++)return false;}
    return true;
}
int main() {
    bool ok=true;
    for(int count:{1,12,13,60,256,1000}) {
        std::vector<ui::MenuItem> items;
        for(int i=0;i<count;++i) {ui::MenuItem item;item.id=10000+i;item.label=std::to_wstring(i);items.push_back(std::move(item));}
        auto pages=ui::menuPages(L"Windows",std::move(items));int next=10000;
        ok &= walk(pages,next) && next==10000+count;
    }
    printf("%s six overflow menu sizes, all actions reachable in order\n",ok?"PASS":"FAIL");return ok?0:1;
}
