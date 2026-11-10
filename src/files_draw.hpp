#pragma once
// Part of files.cpp: main window rendering, breadcrumbs, sidebar, preview pane, and banner
static void paint() {
    PAINTSTRUCT paintState{};
    BeginPaint(window, &paintState);
    auto context = target.begin(device, window);
    if (!context) { EndPaint(window, &paintState); return; }
    context->Clear(render::color(style.bg));
    ui::Canvas canvas{context, device.write, style};
    hits.clear();
    previewBounds = {};
    auto box = [&](int left, int top, int right, int bottom) { return RECT{px(left), px(top), px(right), px(bottom)}; };
    auto text = [&](const std::wstring& value, RECT bounds, float size = 13, bool muted = false, bool bold = false) {
        canvas.text(value, bounds, size, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                    canvas.fg(muted ? .72f : 1.f));
    };
    auto button = [&](RECT bounds, int command, fileui::Icon icon, const std::wstring& label = L"", bool enabled = true, bool primary = false) {
        hits.push_back({bounds, enabled ? command : 0});
        ui::State state;
        state.hot = hoverAmount(command);
        state.pressed = commandPress.of(command);
        state.disabled = !enabled;
        if (!label.empty()) {
            ui::button(canvas, render::rect(bounds), L"", primary ? ui::Kind::Primary : ui::Kind::Normal, state);
            RECT labelBox = bounds;
            labelBox.left += px(35); labelBox.right -= px(10);
            if (primary) canvas.text(label, labelBox, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, canvas.onAccent());
            else text(label, labelBox, 12);
        } else if (state.hot || state.pressed) {
            auto lit = ui::pressedBox(render::rect(bounds), state.pressed, style.s);
            canvas.fill(lit, ui::radius::Base, command == ExitFiles ? render::color(style.danger, .3f) : canvas.fg(ui::alpha::Hover * .8f * state.hot));
            ui::pressShade(canvas, lit, ui::radius::Base, state.pressed);
        }
        RECT iconBox = bounds;
        if (!label.empty()) iconBox.right = iconBox.left + px(34);
        fileui::icon(canvas, device, icon, iconBox, primary ? canvas.onAccent() : canvas.fg(enabled ? .9f : .25f));
    };
    int width = layout.width, height = layout.height;
    canvas.fill(D2D1::RectF(0, 0, (float)width, (float)px(44)), 0, render::color(style.chrome));
    fileui::icon(canvas, device, fileui::Icon::Folder, box(14, 0, 40, 44), canvas.accent());
    text(tr::pick(L"Files", L"Файлы"), box(48, 0, 110, 44), 13, false, true); // the window speaks the UI language (design pass 7.11.2026)
    int tabWidth = std::min(px(192), (width - px(300)) / std::max(1, (int)tabs.size()));
    for (size_t index = 0; index < tabs.size(); ++index) {
        RECT tabBox{px(126) + (int)index * tabWidth, px(6), px(126) + ((int)index + 1) * tabWidth - px(4), px(43)};
        if (index == activeTab) {
            canvas.fill(render::rect(tabBox), ui::radius::Base, render::color(style.bg));
            canvas.stroke(render::rect(tabBox), ui::radius::Base, canvas.fg(skin::isLight(style.bg) ? 0.20f : ui::alpha::FieldBorder));
        }
        hits.push_back({tabBox, TabBase + (int)index});
        RECT nameBox = tabBox;
        nameBox.left += px(12); nameBox.right -= px(27);
        text(leaf(tabs[index].path), nameBox, 12);
        RECT closeBox = tabBox; closeBox.left = closeBox.right - px(26);
        button(closeBox, TabCloseBase + (int)index, fileui::Icon::Close);
    }
    int plusX = px(126) + (int)tabs.size() * tabWidth;
    button({plusX, px(8), plusX + px(30), px(39)}, NewTab, fileui::Icon::Plus, L"", tabs.size() < 8);
    button({width - px(126), 0, width - px(84), px(44)}, Minimize, fileui::Icon::Minimize);
    button({width - px(84), 0, width - px(42), px(44)}, Maximize, fileui::Icon::Maximize);
    button({width - px(42), 0, width, px(44)}, ExitFiles, fileui::Icon::Close);
    ui::divider(canvas, 0, (float)width, (float)px(44));
    button(box(16, 54, 48, 88), Back, fileui::Icon::Back, L"", !tabs[activeTab].back.empty());
    button(box(52, 54, 84, 88), Forward, fileui::Icon::Forward, L"", !tabs[activeTab].forward.empty());
    button(box(88, 54, 120, 88), Up, fileui::Icon::Up);
    RECT pathBox{px(132), px(50), layout.search.left - px(44), px(92)};
    ui::field(canvas, render::rect(pathBox), addressEditing);
    if (!addressEditing) {
        hits.push_back({pathBox, FocusPath});
        breadcrumbPaths.clear();
        std::vector<std::pair<std::wstring, std::wstring>> crumbs;
        size_t cursor = directory.rfind(L"\\\\", 0) == 0 ? directory.find(L'\\', 2) : directory.find(L'\\');
        if (cursor != std::wstring::npos) {
            size_t rootEnd = cursor + 1;
            if (directory.rfind(L"\\\\", 0) == 0) {
                auto shareEnd = directory.find(L'\\', rootEnd);
                rootEnd = shareEnd == std::wstring::npos ? directory.size() : shareEnd + 1;
            }
            crumbs.push_back({directory.substr(0, rootEnd), directory.substr(0, rootEnd)});
            cursor = rootEnd;
            while (cursor < directory.size()) {
                auto end = directory.find(L'\\', cursor);
                if (end == std::wstring::npos) end = directory.size();
                crumbs.push_back({directory.substr(cursor, end - cursor), directory.substr(0, end)});
                cursor = end + 1;
            }
        } else crumbs.push_back({inBin() ? std::wstring(tr::get(tr::FilesRecycle)) : directory, directory});
        int pathX = pathBox.left + px(12);
        size_t first = 0;
        auto crumbWidth = [&](const std::wstring& label) {
            return std::min(px(150), (int)ui::measure(device.write, label, style.face, px(12) * style.text)) + px(28);
        };
        int needed = 0;
        for (const auto& crumb : crumbs) needed += crumbWidth(crumb.first);
        while (needed > pathBox.right - pathX && first + 1 < crumbs.size()) {
            needed -= crumbWidth(crumbs[first].first); ++first;
        }
        for (size_t index = first; index < crumbs.size(); ++index) {
            int partWidth = std::min<int>(crumbWidth(crumbs[index].first), pathBox.right - pathX - px(4));
            RECT crumbBox{pathX, pathBox.top, pathX + partWidth, pathBox.bottom};
            breadcrumbPaths.push_back(crumbs[index].second);
            hits.push_back({crumbBox, CrumbBase + (int)breadcrumbPaths.size() - 1});
            RECT labelBox = crumbBox; labelBox.right -= px(20);
            text(crumbs[index].first, labelBox, 12, index + 1 < crumbs.size());
            if (index + 1 < crumbs.size())
                ui::chevron(canvas, (float)(crumbBox.right - px(12)), (float)(px(71)), true, canvas.fg(.5f));
            pathX += partWidth;
        }
    }
    RECT searchBox{layout.search.left - px(30), px(50), layout.search.right + px(8), px(92)};
    ui::field(canvas, render::rect(searchBox), GetFocus() == search);
    fileui::icon(canvas, device, fileui::Icon::Search,
                 {searchBox.left + px(4), px(50), searchBox.left + px(28), px(92)}, canvas.fg(.55f));
    if (!IsWindowVisible(search)) text(tr::get(tr::FilesSearch), layout.search, 12, true);
    hits.push_back({searchBox, FocusSearch});
    ui::divider(canvas, 0, (float)width, (float)px(102));
    canvas.fill(D2D1::RectF(0, (float)px(103), (float)layout.sidebar, (float)layout.bottom), 0, render::color(ui::shade(style.chrome, 88)));
    // The list scrolls when the window is too short for it (the wheel over the sidebar): the rows are drawn shifted by sidebarScroll
    // inside a clip, and what is outside the visible part takes no clicks.
    sidebarView = RECT{0, px(103), layout.sidebar, layout.bottom - px(48)};
    canvas.rt->PushAxisAlignedClip(render::rect(sidebarView), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    text(tr::get(tr::FilesFavorites), {px(22), px(116) - sidebarScroll, layout.sidebar, px(148) - sidebarScroll}, 11, true);
    int placeY = 155;
    bool driveHeading = false;
    auto clickable = [&](RECT box) { // the part of a sidebar row that is on screen
        RECT clipped{};
        return IntersectRect(&clipped, &box, &sidebarView) ? clipped : RECT{};
    };
    for (size_t index = 0; index < places.size(); ++index) {
        const auto& place = places[index];
        if (place.drive && !driveHeading) {
            placeY += 14;
            ui::divider(canvas, (float)px(20), (float)(layout.sidebar - px(20)), (float)(px(placeY) - sidebarScroll));
            text(tr::get(tr::FilesDevices), {px(22), px(placeY + 8) - sidebarScroll, layout.sidebar, px(placeY + 40) - sidebarScroll}, 11, true);
            placeY += 48; driveHeading = true;
        }
        int rowHeight = ui::density::rows(place.drive ? 66 : 38);
        RECT row{px(10), px(placeY) - sidebarScroll, layout.sidebar - px(10), px(placeY + rowHeight) - sidebarScroll};
        if (row.bottom < sidebarView.top || row.top > sidebarView.bottom) { // not on screen
            placeY += rowHeight;
            continue;
        }
        bool selected = !_wcsicmp(place.path.c_str(), directory.c_str());
        ui::State state; state.hot = dropCommand == PlaceBase + (int)index ? 1.f : hoverAmount(PlaceBase + (int)index);
        state.pressed = commandPress.of(PlaceBase + (int)index);
        if (style.clarity && selected) state.hot = 1.f; // a sidebar keeps a grey selection, as in Finder
        ui::row(canvas, render::rect(row), L"", L"", nullptr, selected && !style.clarity, state);
        hits.push_back({clickable(row), PlaceBase + (int)index});
        {
            RECT iconBox{px(18), row.top, px(46), row.top + px(36)};
            D2D1_COLOR_F ink = canvas.fg(.85f);
            switch (place.icon) { // every place keeps its own colour, the drives stay neutral
                case fileui::Icon::Home: ink = canvas.accent(); break;
                case fileui::Icon::Desktop: ink = render::color(fileui::tint(style, fileui::Kind::Document)); break;
                case fileui::Icon::Download: ink = render::color(fileui::tint(style, fileui::Kind::Code)); break;
                case fileui::Icon::File: ink = render::color(fileui::tint(style, fileui::Kind::Folder)); break;
                case fileui::Icon::Picture: ink = render::color(fileui::tint(style, fileui::Kind::Image)); break;
                case fileui::Icon::Music: ink = render::color(fileui::tint(style, fileui::Kind::Audio)); break;
                default: break;
            }
            if (place.icon != fileui::Icon::Drive) iconTile(canvas, iconBox, ink);
            fileui::icon(canvas, device, place.icon, iconBox, ink);
        }
        text(place.label, {px(54), row.top, row.right - px(4), row.top + px(36)}, 12);
        if (place.drive && place.total) {
            float left = (float)px(55), right = (float)(row.right - px(10)), top = (float)(row.top + px(38));
            canvas.fill(D2D1::RectF(left, top, right, top + px(3)), 2, canvas.fg(.12f));
            float usedShare = 1.f - (float)place.free / place.total; // the bar turns amber, then red, as the disk fills
            canvas.fill(D2D1::RectF(left, top, left + (right - left) * usedShare, top + px(3)), 2, render::color(usedShare > .9f ? style.danger : usedShare > .75f ? style.warning : fileui::tint(style, fileui::Kind::Program)));
            text(tr::format(tr::get(tr::FilesOf), fileui::size(place.free)),
                 {px(55), row.top + px(44), row.right, row.bottom}, 11, true);
        }
        placeY += rowHeight;
    }
    canvas.rt->PopAxisAlignedClip();
    sidebarContentEnd = px(placeY) + px(12);
    sidebarScroll = std::clamp(sidebarScroll, 0, std::max(0, sidebarContentEnd - (int)sidebarView.bottom));
    { // the recycle bin: a place like the others (selected while shown), with its item count
        RECT binBox{px(10), layout.bottom - px(48), layout.sidebar - px(10), layout.bottom - px(10)};
        hits.push_back({binBox, RecycleView});
        ui::State state;
        state.hot = dropCommand == RecycleView ? 1.f : hoverAmount(RecycleView);
        state.pressed = commandPress.of(RecycleView);
        if (style.clarity && inBin()) state.hot = 1.f;
        ui::row(canvas, render::rect(binBox), L"", L"", nullptr, inBin() && !style.clarity, state);
        fileui::icon(canvas, device, fileui::Icon::Trash, {px(20), binBox.top, px(44), binBox.bottom}, canvas.fg(.85f));
        text(tr::get(tr::FilesRecycle), {px(54), binBox.top, binBox.right - px(40), binBox.bottom}, 12);
        if (binKnown && binItems)
            canvas.text(std::to_wstring(binItems), {binBox.right - px(48), binBox.top, binBox.right - px(10), binBox.bottom}, 11,
                        DWRITE_FONT_WEIGHT_NORMAL, canvas.fg(.6f), DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    canvas.fill(D2D1::RectF((float)layout.sidebar, (float)px(103), (float)layout.sidebar + 1, (float)layout.bottom), 0, canvas.fg(.08f));
    int contentX = layout.sidebar + px(20);
    if (inBin()) { // the bin's own actions instead of the clipboard and "New folder"
        bool any = ListView_GetSelectedCount(list) != 0;
        button({contentX, px(112), contentX + px(150), px(144)}, Restore, fileui::Icon::Back,
               tr::pick(L"Restore", L"Восстановить"), any);
        button({contentX + px(160), px(112), contentX + px(330), px(144)}, DeleteForever, fileui::Icon::Close,
               tr::pick(L"Delete permanently", L"Удалить навсегда"), any);
        RECT emptyBox{layout.right - px(330), px(112), layout.right - px(200), px(144)};
        hits.push_back({emptyBox, contents.empty() ? 0 : EmptyBin});
        ui::State state;
        state.hot = hoverAmount(EmptyBin);
        state.pressed = commandPress.of(EmptyBin);
        state.disabled = contents.empty();
        ui::button(canvas, render::rect(emptyBox), tr::pick(L"Empty bin", L"Очистить"), ui::Kind::Danger, state);
    } else {
        button({contentX, px(112), contentX + px(132 * std::max(1.f, ui::font::Percent / 100.f)), px(144)}, NewFolder, fileui::Icon::Plus, tr::get(tr::FilesNewFolder), true, true);
        button({contentX + px(146), px(112), contentX + px(180), px(144)}, Copy, fileui::Icon::Copy, L"", ListView_GetSelectedCount(list) != 0);
        button({contentX + px(182), px(112), contentX + px(216), px(144)}, Cut, fileui::Icon::Cut, L"", ListView_GetSelectedCount(list) != 0);
        button({contentX + px(218), px(112), contentX + px(252), px(144)}, Paste, fileui::Icon::Paste);
    }
    button({layout.right - px(186), px(112), layout.right - px(152), px(144)}, ToggleGrid,
           gridView ? fileui::Icon::List : fileui::Icon::Grid);
    button({layout.right - px(142), px(112), layout.right - px(108), px(144)}, Sort, fileui::Icon::Sort);
    button({layout.right - px(98), px(112), layout.right - px(64), px(144)}, ToggleDetails, fileui::Icon::Details);
    button({layout.right - px(54), px(112), layout.right - px(20), px(144)}, More, fileui::Icon::More);
    ui::divider(canvas, (float)layout.sidebar, (float)layout.right, (float)px(154));
    text(leaf(directory), {contentX, px(163), layout.right - px(20), px(195)}, 20, false, true);
    int nameWidth = ListView_GetColumnWidth(list, 0), sizeWidth = ListView_GetColumnWidth(list, 1);
    int columnLeft[] = {layout.list.left + px(10), layout.list.left + nameWidth, layout.list.left + nameWidth + sizeWidth};
    int columnRight[] = {layout.list.left + nameWidth, layout.list.left + nameWidth + sizeWidth, layout.list.right};
    if (inBin() && !gridView) { // name | from | deleted | size; "from" sorts as column 3
        RECT listClient{};
        GetClientRect(list, &listClient); // the same width the rows are laid out in (without the scrollbar)
        auto edge = binColumns(listClient.right);
        const struct { int left, right, column; const wchar_t* label; } heads[] = {
            {px(10), edge[0], 0, tr::get(tr::FilesName)},
            {edge[0], edge[1], 3, tr::pick(L"From", L"Откуда")},
            {edge[1], edge[2], 2, tr::pick(L"Deleted", L"Удалено")},
            {edge[2], layout.list.right - layout.list.left, 1, tr::get(tr::FilesSize)}};
        for (auto& head : heads) {
            RECT header{layout.list.left + head.left, px(210), layout.list.left + head.right, px(232)};
            hits.push_back({header, SortBase + head.column});
            std::wstring label = head.label;
            if (sortColumn == head.column) label += descending ? L"  ↓" : L"  ↑";
            text(label, header, 11, true);
        }
    }
    for (int column = 0; !gridView && !inBin() && column < 3; ++column) {
        RECT header{columnLeft[column], px(210), columnRight[column], px(232)};
        hits.push_back({header, SortBase + column});
        std::wstring label = tr::get(column == 0 ? tr::FilesName : column == 1 ? tr::FilesSize : tr::FilesModified);
        if (sortColumn == column) label += descending ? L"  ↓" : L"  ↑";
        text(label, header, 11, true);
    }
    ui::divider(canvas, (float)layout.list.left, (float)layout.list.right, (float)layout.top - 1);
    if (layout.right < width) {
        canvas.fill(D2D1::RectF((float)layout.right, (float)px(103), (float)width, (float)layout.bottom), 0, render::color(style.chrome));
        canvas.fill(D2D1::RectF((float)layout.right, (float)px(103), (float)layout.right + 1, (float)layout.bottom), 0, canvas.fg(.08f));
        int left = layout.right + px(22), right = width - px(22), currentY = px(180);
        text(tr::get(tr::FilesDetails), {left, px(119), right, px(151)}, 14, false, true);
        int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (index >= 0 && index < (int)entries.size()) {
            const auto& entry = entries[index];
            RECT iconBox{left, px(168), left + px(36), px(212)};
            fileui::icon(canvas, device, entry.directory() ? fileui::Icon::Folder : fileui::Icon::File, iconBox, entryInk(canvas, entry));
            canvas.paragraph(entry.name, {left + px(46), px(170), right, px(212)}, 13, canvas.fg());
            text(entry.directory() ? tr::get(tr::FilesFolder) : fileui::size(entry.size),
                 {left, px(218), right, px(240)}, 11, true);
            bool folder = entry.directory(); // a folder has nothing to preview: no empty card, just its facts
            int previewBottom = folder ? px(236) : std::max(px(306), std::min(px(496), layout.bottom - px(180)));
            previewBounds = {left, px(246), right, previewBottom};
            if (!folder) ui::card(canvas, render::rect(previewBounds));
            using PreviewKind = filepreview::Kind;
            if (folder) {
            } else if (preview.kind == PreviewKind::Image) {
                if (previewTarget != context) {
                    render::release(previewBitmap);
                    previewTarget = context;
                }
                if (!previewBitmap && !preview.pixels.empty())
                    context->CreateBitmap(D2D1::SizeU(preview.width, preview.height), preview.pixels.data(), preview.width * 4,
                                          D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                                  D2D1_ALPHA_MODE_PREMULTIPLIED)),
                                          &previewBitmap);
                if (previewBitmap) {
                    float availableWidth = (float)(right - left - px(20));
                    float availableHeight = (float)(previewBottom - px(246) - px(20));
                    float scale = std::min(availableWidth / preview.width, availableHeight / preview.height);
                    float imageWidth = preview.width * scale, imageHeight = preview.height * scale;
                    float imageLeft = left + (right - left - imageWidth) * .5f;
                    float imageTop = px(246) + (previewBottom - px(246) - imageHeight) * .5f;
                    context->DrawBitmap(previewBitmap, D2D1::RectF(imageLeft, imageTop, imageLeft + imageWidth, imageTop + imageHeight));
                }
            } else if (preview.kind == PreviewKind::Text && !preview.text.empty()) {
                float textWidth = (float)(right - left - px(24));
                if (previewText && previewTextWidth != textWidth) render::release(previewText);
                if (!previewText) {
                    IDWriteTextFormat* format = nullptr;
                    if (SUCCEEDED(device.write->CreateTextFormat(style.face.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, (float)px(12), L"", &format)))
                        device.write->CreateTextLayout(preview.text.c_str(), (UINT32)preview.text.size(), format,
                                                        textWidth, 100000.f, &previewText);
                    render::release(format);
                    previewTextWidth = textWidth;
                }
                if (previewText) {
                    DWRITE_TEXT_METRICS metrics{};
                    previewText->GetMetrics(&metrics);
                    previewScrollLimit = std::max(0.f, metrics.height - (previewBottom - px(246) - px(24)));
                    previewScroll = std::clamp(previewScroll, 0.f, previewScrollLimit);
                    ID2D1SolidColorBrush* brush = nullptr;
                    context->CreateSolidColorBrush(canvas.fg(.9f), &brush);
                    context->PushAxisAlignedClip(D2D1::RectF((float)left + px(12), (float)px(258),
                                                            (float)right - px(12), (float)previewBottom - px(12)),
                                                  D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    if (brush) context->DrawTextLayout(D2D1::Point2F((float)left + px(12), px(258) - previewScroll),
                                                        previewText, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    context->PopAxisAlignedClip();
                    render::release(brush);
                }
            } else {
                tr::Id label = preview.kind == PreviewKind::Loading ? tr::FilesPreviewLoading :
                               preview.kind == PreviewKind::Unsupported ? tr::FilesPreviewUnsupported :
                               preview.kind == PreviewKind::Text ? tr::FilesPreviewEmpty :
                               preview.kind == PreviewKind::None ? tr::FilesChoose : tr::FilesPreviewUnavailable;
                canvas.paragraph(tr::get(label), {left + px(12), px(260), right - px(12), previewBottom - px(12)}, 12, canvas.fg(.6f));
            }
            currentY = previewBottom + px(10);
            if (preview.truncated) {
                text(tr::get(tr::FilesPreviewTruncated), {left, currentY, right, currentY + px(20)}, 11, true);
                currentY += px(22);
            }
            if (inBin()) { // where it came from and when, then put it back or look at that folder
                text(tr::pick(L"Original location", L"Исходное расположение"), {left, currentY, right, currentY + px(20)}, 11, true);
                canvas.paragraph(entry.origin, {left, currentY + px(22), right, currentY + px(56)}, 11, canvas.fg(.8f));
                if (currentY + px(104) < layout.bottom - px(100)) {
                    text(tr::pick(L"Deleted", L"Удалено"), {left, currentY + px(62), right, currentY + px(82)}, 11, true);
                    text(fileui::date(entry.deleted), {left, currentY + px(84), right, currentY + px(104)}, 11);
                }
                button({left, layout.bottom - px(92), right, layout.bottom - px(56)}, Restore, fileui::Icon::Back,
                       tr::pick(L"Put back", L"Вернуть на место"));
                button({left, layout.bottom - px(48), right, layout.bottom - px(12)}, OpenOrigin, fileui::Icon::Folder,
                       tr::pick(L"Open folder", L"Открыть папку"));
            } else {
                text(tr::get(tr::FilesModified), {left, currentY, right, currentY + px(20)}, 11, true);
                text(fileui::date(entry.modified), {left, currentY + px(22), right, currentY + px(44)}, 11);
                if (currentY + px(112) < layout.bottom - px(58)) {
                    text(tr::get(tr::FilesLocation), {left, currentY + px(56), right, currentY + px(76)}, 11, true);
                    canvas.paragraph(directory, {left, currentY + px(78), right, currentY + px(112)}, 11, canvas.fg(.8f));
                }
                button({left, layout.bottom - px(48), right, layout.bottom - px(12)},
                       Open, fileui::Icon::Forward, tr::get(tr::FilesOpen));
            }
        } else if (inBin()) { // nothing selected in the bin: how much it holds
            text(tr::pick(L"Recycle Bin", L"Корзина"), {left, currentY, right, currentY + px(20)}, 11, true);
            ULONGLONG total = 0;
            for (auto& item : contents) total += item.size;
            text(tr::pick(L"Items: ", L"Объектов: ") + std::to_wstring(contents.size()) + L" · " + fileui::size(total),
                 {left, currentY + px(22), right, currentY + px(44)}, 11);
        } else { // nothing selected: summarise the folder instead of asking the user to select something
            text(tr::get(tr::FilesLocation), {left, currentY, right, currentY + px(20)}, 11, true);
            canvas.paragraph(directory, {left, currentY + px(22), right, currentY + px(80)}, 11, canvas.fg(.8f));
        }
    }
    ui::divider(canvas, 0, (float)width, (float)layout.bottom);
    auto statusText = tr::format(tr::get(tr::FilesItems), std::to_wstring(entries.size()));
    if (inBin()) {
        ULONGLONG total = 0;
        for (auto& item : entries) total += item.size;
        statusText += L"   ·   " + fileui::size(total);
    }
    int selectedCount = ListView_GetSelectedCount(list);
    if (selectedCount) statusText += L"   ·   " + tr::format(tr::get(tr::FilesSelected), std::to_wstring(selectedCount));
    if (loadingShown) statusText = tr::pick(L"Loading…", L"Загрузка…");
    if (banner.empty()) text(statusText, {px(18), layout.bottom, width / 2, height}, 11, true);
    else {
        int barHeight = height - layout.bottom, buttonHeight = px(26), top = layout.bottom + (barHeight - buttonHeight) / 2;
        int textRight = width - px(18);
        if (!bannerPaths.empty()) {
            RECT no{width - px(18) - px(96), top, width - px(18), top + buttonHeight};
            RECT yes{no.left - px(8) - px(110), top, no.left - px(8), top + buttonHeight};
            hits.push_back({yes, BannerYes});
            hits.push_back({no, BannerNo});
            ui::State yesState, noState;
            yesState.hot = hoverAmount(BannerYes); noState.hot = hoverAmount(BannerNo);
            yesState.pressed = commandPress.of(BannerYes); noState.pressed = commandPress.of(BannerNo);
            ui::button(canvas, render::rect(yes), tr::get(tr::Confirm), ui::Kind::Destructive, yesState);
            ui::button(canvas, render::rect(no), tr::get(tr::Cancel), ui::Kind::Normal, noState);
            textRight = yes.left - px(12);
        }
        canvas.text(banner, {px(18), layout.bottom, textRight, height}, 11, DWRITE_FONT_WEIGHT_NORMAL,
                    bannerPaths.empty() ? render::color(style.danger) : canvas.fg(.9f));
    }
    target.end();
    EndPaint(window, &paintState);
}
