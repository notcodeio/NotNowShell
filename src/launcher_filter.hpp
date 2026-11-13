#pragma once
// Part of launcher.cpp: file search over pipe, query filtering, calculator and quick notes
// ---- File search: NotNowIndex.exe answers over a pipe; replies arrive asynchronously ---------------------------------
static constexpr UINT FilesReady = WM_APP + 77;
static bool fileSearch = true;
static std::atomic<unsigned> fileGeneration{0};
static std::atomic<unsigned> helperGeneration{0};
static std::mutex fileReplyLock;
static ULONGLONG helperStarted = 0;
struct FileReply {
    HWND target = nullptr;
    std::wstring query;
    unsigned generation = 0;
    fileindex::Reply reply;
    bool answered = false, content = false;
};
static void cancelFileRequests() {
    std::lock_guard<std::mutex> lock(fileReplyLock);
    ++fileGeneration;
    ++helperGeneration;
    if (!window) return;
    MSG message;
    while (PeekMessageW(&message, window, FilesReady, FilesReady, PM_REMOVE)) delete (FileReply*)message.lParam;
}
struct HelperRequest {
    std::wstring config;
    unsigned generation;
};
static constexpr UINT_PTR ContentTimer = 8; // content search starts a moment after the last key
static std::wstring pendingContent;
static bool contentPending = false;
static bool contentUnanswered = false; // the last content search got no answer in time (not the same as "found nothing")
static std::vector<history::Record> recentFiles; // files opened from the launcher (own list: apps keep their history)
static bool recentFilesLoaded = false;
static std::wstring recentFilesPath() { return std::wstring(host.config) + L".files.history.ini"; }
static void loadRecentFiles() {
    if (recentFilesLoaded) return;
    recentFilesLoaded = true;
    if (!GetPrivateProfileIntW(L"launcher", L"history", 1, host.config)) return; // history off: nothing is read or kept for files either
    recentFiles = history::load(recentFilesPath());
}
static int fileState = 0; // last state the helper reported: 0 unknown / off, 1 building, 2 ready
// Work for the thread pool; the environment pins this DLL until the callback has returned, so Stop() can unload safely.
static bool submitPinned(PTP_SIMPLE_CALLBACK callback, void* context) {
    static TP_CALLBACK_ENVIRON environment = [] {
        TP_CALLBACK_ENVIRON value;
        InitializeThreadpoolEnvironment(&value);
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&submitPinned), &module))
            SetThreadpoolCallbackLibrary(&value, module);
        return value;
    }();
    return TrySubmitThreadpoolCallback(callback, context, &environment) != 0;
}
static void ensureIndexHelper(bool mayAsk = true) { // mayAsk: the elevated start of the MFT index may show the UAC prompt
    if (!fileSearch || GetTickCount64() - helperStarted < 30000) return;
    helperStarted = GetTickCount64();
    auto config = new HelperRequest{host.config, helperGeneration.load()};
    if (mayAsk && GetPrivateProfileIntW(L"launcher", L"fileIndexMft", 0, host.config)) config->config.insert(0, L"\x01"); // elevated start asked for
    if (!submitPinned([](PTP_CALLBACK_INSTANCE, void* context) {
            std::unique_ptr<HelperRequest> config((HelperRequest*)context);
            bool elevated = !config->config.empty() && config->config[0] == L'\x01';
            if (elevated) config->config.erase(0, 1);
            fileindex::Reply status;
            if (!fileindex::status(status, &helperGeneration, config->generation) && helperGeneration == config->generation) {
                wchar_t path[MAX_PATH];
                GetModuleFileNameW(nullptr, path, MAX_PATH);
                std::wstring directory = path;
                directory.resize(directory.find_last_of(L"\\/"));
                // Administrator rights read the master file table; declined at the prompt, a normal start follows.
                if (!(elevated && fileindex::start(directory, config->config, true))) fileindex::start(directory, config->config);
            }
        }, config))
        delete config;
}
static void requestFiles(const std::wstring& query, bool content = false) {
    auto work = new FileReply;
    work->target = window;
    work->query = query;
    work->content = content;
    work->generation = ++fileGeneration;
    if (!submitPinned([](PTP_CALLBACK_INSTANCE, void* context) {
            std::unique_ptr<FileReply> work((FileReply*)context);
            // A content search may take the helper up to 8 s: the client waits a little longer than that.
            work->answered = fileindex::query(work->query, work->content ? 40 : 60, work->reply, work->content, work->content ? 9500 : 1500,
                                              &fileGeneration, work->generation);
            std::lock_guard<std::mutex> lock(fileReplyLock);
            if (work->generation == fileGeneration && work->target == window &&
                PostMessageW(work->target, FilesReady, 0, (LPARAM)work.get())) work.release();
        }, work))
        delete work;
}
// The decimal sign of the user's own number format (the calculator answers the way a spreadsheet of theirs would).
static wchar_t decimalMark() {
    wchar_t sign[8]{};
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, sign, 8) > 1 && sign[0] && !sign[1]) return sign[0];
    return L'.';
}
// An unchecked answer to an older query must not be opened for the new one: while the reply is on its way the file rows
// are held to the new text by name (a longer query only narrows the list), and Enter never runs the typed text meanwhile.
static bool filesStale = false;
// A recent file is checked only on a fixed disk: a dead network folder or an unplugged stick can block for seconds.
static bool cheapToCheck(const std::wstring& path) {
    if (path.size() < 3 || path[1] != L':') return false;
    wchar_t root[4] = {path[0], L':', L'\\', 0};
    return GetDriveTypeW(root) == DRIVE_FIXED;
}
static void filter(bool keepSelection) {
    std::wstring preservedTarget;
    preservedTarget.swap(selectionHint);
    if (!keepSelection) preservedTarget.clear();
    else if (preservedTarget.empty() && selected >= 0 && selected < (int)results.size())
        preservedTarget = entry(results[selected]).target;
    if (renameTab >= 0) { // the box holds a tab name, not a search
        ++fileGeneration;
        results.clear();
        hits.clear();
        specials.clear();
        selected = scroll = 0;
        InvalidateRect(window, nullptr, FALSE);
        return;
    }
    auto raw = queryText();
    // "? text" searches the web, "c text" the contents of text files.
    int only = 0;
    std::wstring fileText = raw;
    specials.clear();
    filesStale = false;
    // "c text" searches contents unless "c text" is itself the start of a program name ("C Cleaner"); a lone "c " is a plain query.
    bool contentPrefix = !lq::contentText(raw).empty();
    if (contentPrefix && renameTab < 0 && tabKind() == CatAll) {
        auto whole = searchFold(raw);
        for (auto& app : apps)
            if (!app.hidden && !systemRow(app) && appMatch(app.folded, whole) >= 1000) { contentPrefix = false; break; }
    }
    if (contentPrefix) { // "c text": file contents
        only = 5;
        fileText = raw.substr(2);
    } else if (!lq::webText(raw).empty()) { // "? text" and "?text": web search only
        only = 4;
        fileText.clear();
        auto webText = lq::webText(raw);
        App web;
        web.special = 2;
        web.target = lq::webUrl(webPattern, webText);
        // the row names the engine the query goes to ("Search Google: …"); a custom address has no name to show
        web.name = (webEngineName.empty() ? std::wstring(tr::pick(L"Search the web for ", L"Искать в сети: "))
                                          : std::wstring(tr::pick(L"Search ", L"Искать в ")) + webEngineName + L": ") + webText;
        web.folded = searchFold(web.name);
        web.detail = tr::pick(L"Web search · Enter opens the browser", L"Веб-поиск · Enter открывает браузер");
        if (!web.target.empty()) specials.push_back(std::move(web));
    } else if (calculatorOn && tabKind() == CatAll) {
        double value = 0;
        std::wstring converted, answer, note, emojiWords;
        SYSTEMTIME clock;
        GetLocalTime(&clock);
        lq::Civil now{clock.wYear, clock.wMonth, clock.wDay, clock.wHour, clock.wMinute};
        auto add = [&](int kind, std::wstring name, std::wstring target, std::wstring detail) {
            App row;
            row.special = kind;
            row.name = std::move(name);
            row.target = std::move(target);
            row.folded = searchFold(row.name);
            row.detail = std::move(detail);
            specials.push_back(std::move(row));
        };
        auto copies = [](const wchar_t* en, const wchar_t* ru) { return std::wstring(tr::pick(en, ru)) + tr::pick(L" · Enter copies the result", L" · Enter копирует результат"); };
        if (lq::convert(raw, converted)) add(1, L"= " + converted, converted, copies(L"Calculator", L"Калькулятор"));
        else if (lq::percent(raw, answer)) add(1, L"= " + answer, answer, copies(L"Percentage", L"Проценты"));
        else if (lq::whenIs(raw, now, tr::russian(), answer)) add(1, answer, answer, copies(L"Date", L"Дата"));
        else if (bool divisionByZero = false; lq::Calculator::evaluate(raw, value, &divisionByZero)) {
            answer = lq::formatNumber(value, decimalMark());
            add(1, L"= " + answer, answer, copies(L"Calculator", L"Калькулятор"));
        } else if (divisionByZero)
            add(3, tr::pick(L"Division by zero", L"Деление на ноль"), L"", tr::pick(L"Calculator", L"Калькулятор"));
        if (lq::emojiQuery(raw, emojiWords))
            for (auto* e : lq::emojiFind(emojiWords)) {
                std::wstring label; // the first key word in the script of the interface
                for (auto& w : lq::words(e->keys))
                    if ((w[0] >= 0x400 && w[0] < 0x500) == tr::russian()) { label = w; break; }
                add(6, label, e->glyph, copies(L"Emoji", L"Эмодзи"));
            }
        if (lq::noteText(raw, note))
            add(4, std::wstring(tr::pick(L"Save note: ", L"Сохранить заметку: ")) + note, note,
                tr::pick(L"Notes · Enter adds it to the notes file in Documents", L"Заметки · Enter добавляет в файл заметок в «Документах»"));
        else if (lq::notesOpen(raw))
            add(5, tr::pick(L"Open the notes file", L"Открыть файл заметок"), L"", tr::pick(L"Notes · Enter opens it", L"Заметки · Enter открывает файл"));
    }
    while (!fileText.empty() && iswspace(fileText.back())) fileText.pop_back();
    auto query = searchFold(only ? std::wstring() : raw);
    int tabNow = tabKind();
    bool filesAllowed = tabNow == CatAll || tabNow == CatFiles;
    bool wantFiles = fileSearch && only != 4 && only != 5 && fileText.size() >= 2 && filesAllowed;
    bool wantContent = fileSearch && only == 5 && fileText.size() >= 2 && filesAllowed;
    bool recentView = false; // the Files tab with an empty box: files opened from here lately
    if (wantContent) {
        auto marker = L"\x01" + fileText;
        contentPending = hitsQuery != marker;
        if (contentPending) {
            contentUnanswered = false;
            pendingContent = fileText;
            SetTimer(window, ContentTimer, 350, nullptr);
        }
        if (hits.size() && !hits[0].file) hits.clear();
        App row;
        row.special = 3;
        row.name = contentPending ? std::wstring(tr::pick(L"Searching file contents…", L"Ищу в содержимом файлов…"))
                   : contentUnanswered ? std::wstring(tr::pick(L"The search did not finish: try a more exact word", L"Поиск не успел закончиться: уточните слово"))
                   : std::wstring(tr::pick(L"Nothing found in file contents", L"В содержимом файлов ничего не найдено"));
        row.detail = tr::pick(L"Text files in your folders · c text", L"Текстовые файлы в ваших папках · c текст");
        row.folded = searchFold(row.name);
        if (hits.empty()) specials.push_back(std::move(row));
    } else if (wantFiles) {
        contentPending = false;
        KillTimer(window, ContentTimer);
        if (hitsQuery != fileText) {
            filesStale = true;
            requestFiles(fileText);
        }
    } else {
        contentPending = false;
        KillTimer(window, ContentTimer);
        if (only == 5) { // "c " alone: say what the prefix does
            App row;
            row.special = 3;
            row.name = tr::pick(L"Type text to look for inside files", L"Введите текст для поиска внутри файлов");
            row.detail = tr::pick(L"c text · text files in your folders", L"c текст · текстовые файлы в ваших папках");
            row.folded = searchFold(row.name);
            specials.push_back(std::move(row));
        }
        ++fileGeneration; // an answer still on its way is stale now
        hits.clear();
        hitsQuery.clear();
        if (tabNow == CatFiles && !only && raw.empty()) {
            recentView = true;
            loadRecentFiles();
            auto newest = recentFiles;
            std::stable_sort(newest.begin(), newest.end(), [](auto& a, auto& b) { return a.last > b.last; });
            for (auto& r : newest) {
                if (hits.size() >= 30) break;
                DWORD attributes = 0;
                if (cheapToCheck(r.target)) {
                    attributes = GetFileAttributesW(r.target.c_str());
                    if (attributes == INVALID_FILE_ATTRIBUTES) continue;
                }
                App hit;
                auto cut = r.target.find_last_of(L'\\');
                hit.name = r.target.substr(cut == std::wstring::npos ? 0 : cut + 1);
                hit.detail = cut == std::wstring::npos ? L"" : r.target.substr(0, cut == 2 ? 3 : cut);
                hit.target = r.target;
                hit.folded = searchFold(hit.name);
                hit.file = true;
                hit.dir = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                hit.last = r.last;
                hit.uses = r.uses;
                hits.push_back(std::move(hit));
            }
        }
    }
    std::vector<std::pair<int, size_t>> scored;
    bool browsing = query.empty();
    int kind = tabKind();
    // The empty "All" tab is a start page: what is pinned and what was used lately. The full list is the Programs tab.
    bool startPage = browsing && kind == CatAll;
    if (startPage) {
        startPage = false;
        for (auto& app : apps)
            if (!systemRow(app) && !app.hidden && (app.pinned || app.last)) startPage = true;
    }
    for (size_t i = 0; i < apps.size() && !only && kind != CatFiles; ++i) {
        if (!inTab(apps[i])) continue;
        if (browsing && apps[i].hidden) continue; // hidden apps only come back through search
        if (browsing && kind != CatCustom && systemRow(apps[i])) continue; // settings rows are for search and the gear
        if (startPage && !apps[i].pinned && !apps[i].last) continue;
        auto s = appMatch(apps[i].folded, query);
        if (!apps[i].aliasFolded.empty()) s = std::max(s, appMatch(apps[i].aliasFolded, query));
        // What is used often and lately beats a shorter name that merely matches as well ("c" → Command Prompt, not Chess).
        if (s >= 1000 && !browsing) s += lq::usageBonus(apps[i].uses, apps[i].last != 0);
        // A Windows settings page has a long list of synonyms: only a real substring hit counts, not a loose letter match.
        bool page = apps[i].target.size() > 12 && apps[i].target.rfind(L"ms-settings:", 0) == 0;
        if (page && !browsing && s < 1000) s = -1;
        if (page && s >= 0 && !browsing) s = std::max(0, s - 150);
        // Programs and games come before NotNow Shell's own actions that match equally well.
        if (s >= 0 && !browsing && apps[i].target.rfind(L"action:", 0) == 0) s = std::max(0, s - 150);
        if (s >= 0) scored.push_back({s, i});
    }
    std::stable_sort(scored.begin(), scored.end(), [browsing](auto a, auto b) {
        if (a.first != b.first) return a.first > b.first;
        if (browsing && apps[a.second].pinned != apps[b.second].pinned) return apps[a.second].pinned;
        if (apps[a.second].last != apps[b.second].last) return apps[a.second].last > apps[b.second].last;
        return apps[a.second].uses > apps[b.second].uses;
    });
    // The index of file names is still being built: an empty answer is not "nothing found". Shown after everything else.
    size_t buildingRow = SIZE_MAX;
    if (wantFiles && !filesStale && fileState == 1 && hits.empty() && hitsQuery == fileText) {
        App row;
        row.special = 3;
        row.name = tr::pick(L"Building the file index…", L"Индекс файлов ещё строится…");
        row.detail = tr::pick(L"Files will appear here in a few minutes", L"Файлы появятся здесь через несколько минут");
        row.folded = searchFold(row.name);
        buildingRow = specials.size();
        specials.push_back(std::move(row));
    }
    results.clear();
    // A program that matches the typed text for real ("notes", "today") stays above the helper rows of the calculator and the notes.
    bool appFirst = !scored.empty() && !only && scored[0].first >= 1000 && !specials.empty() && specials[0].special != 2;
    for (size_t i = 0; i < specials.size(); ++i)
        if (i != buildingRow) results.push_back(apps.size() + hits.size() + i);
    // With files on the way the apps keep the first rows (at most a handful) and the files follow.
    size_t appLimit = wantFiles && !only ? 8 : startPage ? 12 : 300;
    size_t shownApps = 0;
    for (auto p : scored) {
        results.insert(results.begin() + (appFirst && shownApps == 0 ? 0 : results.size()), p.second);
        ++shownApps;
        if (results.size() <= (size_t)maxResults) requestIcon(apps[p.second].target);
        if (results.size() >= appLimit + specials.size()) break;
    }
    auto staleText = filesStale ? searchFold(fileText) : std::wstring();
    auto answersNow = [&](const App& hit) { return lq::answersText(searchFold(hit.target), staleText); }; // every word is in the name or the folder
    if (wantFiles || wantContent || recentView)
        for (size_t i = 0; i < hits.size() && results.size() < 300; ++i) {
            if (filesStale && !answersNow(hits[i])) continue; // an answer to an older query
            results.push_back(apps.size() + i);
            if (results.size() <= (size_t)maxResults) requestIcon(hits[i].target);
        }
    if (buildingRow != SIZE_MAX) results.push_back(apps.size() + hits.size() + buildingRow);
    if (keepSelection && !preservedTarget.empty()) {
        bool found = false;
        for (size_t i = 0; i < results.size(); ++i) {
            if (entry(results[i]).target == preservedTarget) {
                selected = (int)i;
                found = true;
                break;
            }
        }
        if (!found && selected >= (int)results.size()) selected = 0;
    } else if (!keepSelection || selected >= (int)results.size()) {
        selected = 0;
        scroll = 0;
    }
    ensureVisible();
    fitHeight();
    animKick();
    InvalidateRect(window, nullptr, FALSE);
}
static void revealFile(const std::wstring& path) {
    run(window, L"explorer.exe", (L"/select,\"" + path + L"\"").c_str());
}
static void copyText(const std::wstring& text) {
    if (!OpenClipboard(window)) return;
    EmptyClipboard();
    if (auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        if (auto data = (wchar_t*)GlobalLock(memory)) {
            memcpy(data, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(memory);
            if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
        } else
            GlobalFree(memory);
    }
    CloseClipboard();
}
// The notes file: one line per note, "[date time] text", in the user's Documents folder (the "note ..." row of the search box).
static std::wstring notesPath() {
    PWSTR folder = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &folder)) && folder) path = std::wstring(folder) + L"\\NotNow-notes.txt";
    CoTaskMemFree(folder);
    return path;
}
static void saveNote(const std::wstring& text) { // empty text: the file is only created, with no entry that says nothing
    auto path = notesPath();
    if (path.empty()) return;
    SYSTEMTIME clock;
    GetLocalTime(&clock);
    auto line = text.empty() ? std::wstring() : lq::noteLine({clock.wYear, clock.wMonth, clock.wDay, clock.wHour, clock.wMinute}, text);
    std::string utf8((size_t)WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), utf8.data(), (int)utf8.size(), nullptr, nullptr);
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    GetFileSizeEx(file, &size);
    DWORD put = 0;
    if (!size.QuadPart) WriteFile(file, "\xEF\xBB\xBF", 3, &put, nullptr); // a new file: UTF-8 with a BOM, so Notepad reads Cyrillic
    WriteFile(file, utf8.data(), (DWORD)utf8.size(), &put, nullptr);
    CloseHandle(file);
}
