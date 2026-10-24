#include "../src/panel_layout.hpp"
#include <cstdio>
static bool nonempty(RECT r) { return r.right > r.left && r.bottom > r.top; }
static bool inside(RECT r, RECT b) { return !nonempty(r) || (r.left >= b.left && r.top >= b.top && r.right <= b.right && r.bottom <= b.bottom); }
int main() {
    size_t cases = 0;
    bool ok = true;
    std::vector<panel::Block> order = panel::defaultOrder();
    do {
        for (int width : {320, 480, 720, 960, 1280, 1920}) for (int dpi : {96, 144, 192})
        for (int tasks : {0, 1, 60, 1000}) for (int tray : {0, 150}) for (bool edit : {false, true}) for (bool vertical : {false, true}) {
            panel::Metrics m;
            m.width = panel::scale(vertical ? 58 : width, dpi);
            m.height = panel::scale(vertical ? width : 58, dpi);
            m.dpi = dpi; m.tasks = tasks; m.tray = panel::scale(tray, dpi); m.order = order; m.editing = edit; m.vertical = vertical;
            auto l = panel::compute(m);
#ifdef SHELLARCHY_PANEL_OVERFLOW
            auto old=panel::computeLegacy(m);
            bool usable=!edit;
            for (auto r:old.block) usable &= inside(r,old.bar);
            for (auto r:old.tasks) usable &= (vertical?r.bottom-r.top:r.right-r.left)>=panel::scale(24,dpi);
            if (usable) {
                for (int i=0;i<panel::BlockCount;++i) ok &= EqualRect(&l.block[i],&old.block[i])!=0;
                ok &= l.tasks.size()==old.tasks.size() && l.spaces.size()==old.spaces.size();
                for(size_t i=0;i<l.tasks.size() && i<old.tasks.size();++i) ok &= EqualRect(&l.tasks[i],&old.tasks[i])!=0;
                for(size_t i=0;i<l.spaces.size() && i<old.spaces.size();++i) ok &= EqualRect(&l.spaces[i],&old.spaces[i])!=0;
            }
#endif
            std::vector<RECT> boxes;
            for (auto r : l.block) if (nonempty(r)) boxes.push_back(r);
            if (edit) boxes.push_back(l.done);
#ifdef SHELLARCHY_PANEL_OVERFLOW
            if (edit) { boxes.push_back(l.cancel); boxes.push_back(l.reset); }
            if (nonempty(l.more)) boxes.push_back(l.more);
#endif
            for (auto r : boxes) ok &= nonempty(r) && inside(r, l.bar);
            for (size_t i=0;i<boxes.size();++i) for (size_t j=0;j<i;++j) { RECT r; ok &= !IntersectRect(&r, &boxes[i], &boxes[j]); }
            for (auto r : l.tasks) ok &= inside(r, l.bar) && (vertical ? r.bottom-r.top : r.right-r.left) >= panel::scale(24,dpi);
            for (auto r : l.spaces) ok &= inside(r, l.bar) && (vertical ? r.bottom-r.top : r.right-r.left) >= panel::scale(24,dpi);
            ++cases;
        }
    } while (std::next_permutation(order.begin(), order.end()));
    panel::Metrics compact;compact.vertical=true;compact.width=44;compact.height=1080;compact.cellPercent=86;
    auto compactLayout=panel::compute(compact);
    ok &= compactLayout.clock.top-panel::scale(8,96)==compact.height-panel::trayInsetVertical(compact.margin,96);
    printf("%s %zu panel layout cases plus empty compact task area\n", ok ? "PASS" : "FAIL", cases);
    return ok ? 0 : 1;
}
