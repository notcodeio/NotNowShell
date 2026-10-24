#pragma once
#include "ui_menu.hpp"
namespace ui {
// Bounded nested pages keep every overflow action reachable without a screen-high popup or panel scrolling.
inline std::vector<MenuItem> menuPages(const std::wstring& caption, std::vector<MenuItem> items, size_t offset=0) {
    constexpr size_t limit=12;
    if(items.size()<=limit)return items;
    const size_t span=(items.size()+limit-1)/limit;
    std::vector<MenuItem> pages;
    for(size_t first=0;first<items.size();first+=span) {
        const size_t last=std::min(items.size(),first+span);
        MenuItem page;page.label=caption+L" "+std::to_wstring(offset+first+1)+L"–"+std::to_wstring(offset+last);
        std::vector<MenuItem> children;
        for(size_t i=first;i<last;++i)children.push_back(std::move(items[i]));
        page.sub=menuPages(caption,std::move(children),offset+first);pages.push_back(std::move(page));
    }
    return pages;
}
}
