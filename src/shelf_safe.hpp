#pragma once
// Part of shelf.cpp: the Safe tab of the shelf window (R57). Logins and passwords behind a master password (safe_model.hpp): the
// create / unlock screens, the list (search, copy the login or the password), the edit form (generator, show / hide), and the import of
// the CSV a browser exports. The file is `<ini>.safe`. It locks itself after three idle minutes, when the card goes, and by the lock button.
// A copied password is marked for the clipboard history (neither ours nor Windows' keeps it) and is taken off the clipboard after 20 seconds.
#include "safe_model.hpp"
#include "text_field.hpp"
#include <map>
#include <set>
namespace shelfsafe {
enum class Screen { Create, Locked, List, Edit, Change };
enum Id {
    Field0 = 10, // + the index of the field
    Primary = 100, Back, Delete, Add, Import, Lock, Eye, Generate, DeleteFile, KeepFile, ChangePassword, SelectAll, BulkDelete, BulkClear,
    RowOpen = 200, RowUser = 300, RowPass = 400, RowCheck = 500 // + the index of the row
};
constexpr int BodyPad = 14, FieldH = 36, RowH = 52, MaxRows = 6, ButtonH = 38, IdleLockSeconds = 180, ClipboardClearSeconds = 20;
static Screen screen = Screen::Locked;
static bool entered = false;
static std::wstring master;
static std::vector<safe::Record> records;
static textfield::Field fields[6]; // Create: 0 password, 1 repeat. Locked: 0 password. List: 0 search. Edit: 0 title, 1 login, 2 password, 3 address, 4 note
static int focus = 0;
static bool showPassword = false, deleteArmed = false;
static std::set<unsigned long long> picked; // ids of the entries ticked for a bulk delete
static bool bulkArmed = false;              // "Sure?" on the bulk delete button
static std::wstring message;       // one line under the form / in the footer
static bool messageBad = false;
static std::wstring importedFile;  // the CSV just imported: offered for deletion
static int editing = -1;           // index in `records` of the one being edited; -1 a new one
static int scroll = 0, selectedRow = -1;
static double lastActivity = 0, clipboardSetAt = 0, messageAt = 0;
static DWORD clipboardSequence = 0;
struct Hit {
    RECT box;
    int id;
};
static std::vector<Hit> hits; // what the last frame drew: the pointer reads it
static int hoverId = 0, pressId = 0;
static std::map<int, float> hotAmount;
static std::vector<int> visible; // indices in `records` that the search keeps
static std::wstring path() { return configPath + L".safe"; }
static bool passwordless() { return GetPrivateProfileIntW(L"safe", L"masterPassword", 1, configPath.c_str()) == 0; }
static bool vaultExists() { return GetFileAttributesW(path().c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool unlocked() { return screen == Screen::List || screen == Screen::Edit || screen == Screen::Change; }
static unsigned long long fileTimeNow() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
}
static void touch() { lastActivity = nowMs(); }
static void say(const std::wstring& text, bool bad = false) {
    message = text;
    messageBad = bad;
    messageAt = nowMs();
}
static void clearFields() {
    for (auto& f : fields) {
        safe::wipe(f.text);
        f.clear();
    }
    focus = 0;
    showPassword = false; // the eye starts closed on every screen
}
// ---- The file ------------------------------------------------------------------------------------------------------------------
static std::string readAll(const std::wstring& file) {
    std::string bytes;
    HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return bytes;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (64ll << 20)) {
        bytes.resize((size_t)size.QuadPart);
        DWORD got = 0;
        if (!ReadFile(f, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(f);
    return bytes;
}
static bool writeAtomic(const std::wstring& file, const std::string& bytes) {
    auto temp = file + L".tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &put, nullptr) && put == bytes.size();
    ok = ok && FlushFileBuffers(f);
    CloseHandle(f);
    return ok && MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
static bool save() {
    auto plain = safe::serialize(records);
    auto file = safe::encrypt(plain, master);
    safe::wipe(plain);
    if (file.empty() || !writeAtomic(path(), file)) {
        say(tr::pick(L"Could not save the safe.", L"Не удалось сохранить сейф."), true);
        return false;
    }
    return true;
}
static void filter() {
    visible.clear();
    std::wstring query = safe::lower(fields[0].text);
    for (size_t i = 0; i < records.size(); ++i) {
        auto& r = records[i];
        if (query.empty() || safe::lower(r.title).find(query) != std::wstring::npos || safe::lower(r.user).find(query) != std::wstring::npos ||
            safe::lower(r.url).find(query) != std::wstring::npos)
            visible.push_back((int)i);
    }
    std::sort(visible.begin(), visible.end(), [&](int a, int b) { return safe::lower(records[a].title) < safe::lower(records[b].title); });
    for (auto it = picked.begin(); it != picked.end();) { // a tick on an entry the search hides is dropped: only what is seen is deleted
        bool seen = false;
        for (int v : visible) seen |= records[v].id == *it;
        it = seen ? std::next(it) : picked.erase(it);
    }
    if (picked.empty()) bulkArmed = false;
    selectedRow = visible.empty() ? -1 : std::clamp(selectedRow, 0, (int)visible.size() - 1);
    scroll = std::clamp(scroll, 0, std::max(0, (int)visible.size() - MaxRows));
}
// ---- State changes -----------------------------------------------------------------------------------------------------------------
static void lock() {
    for (auto& r : records) {
        safe::wipe(r.password);
        safe::wipe(r.user);
        safe::wipe(r.note);
    }
    records.clear();
    safe::wipe(master);
    clearFields();
    importedFile.clear();
    editing = -1;
    scroll = 0;
    selectedRow = -1;
    showPassword = deleteArmed = bulkArmed = false;
    picked.clear();
    screen = vaultExists() ? Screen::Locked : Screen::Create;
    message.clear();
}
// The Safe tab was chosen: a locked safe asks for its password unless `[safe] masterPassword=0` uses Windows DPAPI alone.
static void enter() {
    touch();
    if (!entered || !unlocked()) {
        entered = true;
        lock();
        if (passwordless()) {
            if (!vaultExists()) {
                master.clear();
                records.clear();
                if (save()) {
                    screen = Screen::List;
                    message.clear();
                    filter();
                    touch();
                }
            } else {
                auto file = readAll(path());
                std::string plain;
                auto result = safe::decrypt(file, L"", plain);
                if (result == safe::Open::Ok) {
                    master.clear();
                    records = safe::parse(plain);
                    safe::wipe(plain);
                    clearFields();
                    screen = Screen::List;
                    message.clear();
                    filter();
                    touch();
                } else if (result == safe::Open::Damaged) {
                    say(tr::pick(L"The safe file cannot be opened: it is damaged or belongs to another Windows user.", L"Файл сейфа не открывается: он повреждён или создан другим пользователем Windows."), true);
                }
            }
        }
    }
}
static void unlockWith() {
    auto file = readAll(path());
    std::string plain;
    auto result = safe::decrypt(file, fields[0].text, plain);
    if (result == safe::Open::Wrong) {
        say(tr::pick(L"Wrong master password.", L"Неверный мастер-пароль."), true);
        fields[0].clear();
        return;
    }
    if (result == safe::Open::Damaged) {
        say(tr::pick(L"The safe file cannot be opened: it is damaged or belongs to another Windows user.", L"Файл сейфа не открывается: он повреждён или создан другим пользователем Windows."), true);
        return;
    }
    master = fields[0].text;
    records = safe::parse(plain);
    safe::wipe(plain);
    clearFields();
    screen = Screen::List;
    message.clear();
    filter();
    touch();
}
static void createWith() {
    const auto& a = fields[0].text;
    if (a.size() < 8) return say(tr::pick(L"Use at least 8 characters.", L"Нужно не меньше 8 символов."), true);
    if (a != fields[1].text) return say(tr::pick(L"The two passwords differ.", L"Пароли не совпадают."), true);
    master = a;
    records.clear();
    if (!save()) {
        safe::wipe(master);
        return;
    }
    clearFields();
    screen = Screen::List;
    message.clear();
    filter();
    touch();
}
static void openEdit(int index) {
    clearFields();
    editing = index;
    if (index >= 0) {
        auto& r = records[index];
        fields[0].setText(r.title);
        fields[1].setText(r.user);
        fields[2].setText(r.password);
        fields[3].setText(r.url);
        fields[4].setText(r.note);
        fields[4].limit = 2000;
    } else {
        fields[4].limit = 2000;
    }
    showPassword = deleteArmed = false;
    screen = Screen::Edit;
    message.clear();
    touch();
}
static void closeEdit() {
    clearFields();
    editing = -1;
    showPassword = deleteArmed = false;
    screen = Screen::List;
    message.clear();
    filter();
    touch();
}
static void saveEdit() {
    safe::Record r;
    r.title = fields[0].text;
    r.user = fields[1].text;
    r.password = fields[2].text;
    r.url = fields[3].text;
    r.note = fields[4].text;
    if (r.title.empty()) r.title = safe::hostOf(r.url);
    if (r.title.empty()) r.title = r.user;
    if (r.title.empty() && r.password.empty()) return say(tr::pick(L"Fill in a name or a password.", L"Заполните название или пароль."), true);
    if (r.title.empty()) r.title = tr::pick(L"Untitled", L"Без названия");
    r.time = fileTimeNow();
    auto before = records;
    if (editing >= 0) {
        r.id = records[editing].id;
        records[editing] = r;
    } else {
        r.id = safe::nextId(records);
        records.push_back(r);
    }
    if (!save()) {
        records = before; // not saved: the list stays as it was
        return;
    }
    closeEdit();
}
static void deleteEdit() {
    if (editing < 0) return;
    if (!deleteArmed) {
        deleteArmed = true;
        return;
    }
    auto before = records;
    records.erase(records.begin() + editing);
    if (!save()) {
        records = before;
        return;
    }
    closeEdit();
    say(tr::pick(L"Deleted.", L"Удалено."));
}
static void togglePick(int index) {
    if (index < 0 || index >= (int)records.size()) return;
    auto id = records[index].id;
    if (!picked.erase(id)) picked.insert(id);
    bulkArmed = false;
}
static void pickAll() {
    for (int v : visible) picked.insert(records[v].id);
    bulkArmed = false;
}
// Two presses: the first asks "Sure?", the second deletes every ticked entry and writes the file once.
static void deletePicked() {
    if (picked.empty()) return;
    if (!bulkArmed) {
        bulkArmed = true;
        return;
    }
    auto before = records;
    size_t count = picked.size();
    records.erase(std::remove_if(records.begin(), records.end(), [&](const safe::Record& r) { return picked.count(r.id) != 0; }), records.end());
    if (!save()) {
        records = before;
        bulkArmed = false;
        return;
    }
    picked.clear();
    bulkArmed = false;
    filter();
    say(tr::pick(L"Deleted: ", L"Удалено: ") + std::to_wstring(count));
}
// The master password is changed from the open safe: the old one is asked again, the file is written anew under the new one.
static void openChange() {
    clearFields();
    screen = Screen::Change;
    message.clear();
    touch();
}
static void closeChange() {
    clearFields();
    screen = Screen::List;
    message.clear();
    filter();
    touch();
}
static void changeWith() {
    if (fields[0].text != master) return say(tr::pick(L"Wrong master password.", L"Неверный мастер-пароль."), true);
    if (fields[1].text.size() < 8) return say(tr::pick(L"Use at least 8 characters.", L"Нужно не меньше 8 символов."), true);
    if (fields[1].text != fields[2].text) return say(tr::pick(L"The two passwords differ.", L"Пароли не совпадают."), true);
    std::wstring old = master;
    master = fields[1].text;
    if (!save()) { // not written: the old password still opens the file
        master = old;
        return;
    }
    safe::wipe(old);
    closeChange();
    say(tr::pick(L"Master password changed.", L"Мастер-пароль изменён."));
}
// ---- Clipboard -----------------------------------------------------------------------------------------------------------------------
static std::wstring clipboardText() {
    std::wstring out;
    if (!OpenClipboard(card)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto p = (const wchar_t*)GlobalLock(h)) {
            out = p;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}
// `secret`: marked so neither the history of NotNow nor the one of Windows keeps it; taken off the clipboard after 20 seconds.
static bool setClipboard(const std::wstring& text, bool secret) {
    if (!OpenClipboard(card)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (auto p = (wchar_t*)GlobalLock(h)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        } else
            GlobalFree(h);
    }
    if (secret) {
        static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
        static const UINT history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
        static const UINT cloud = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
        for (UINT format : {exclude, history, cloud}) {
            if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD))) {
                if (auto p = (DWORD*)GlobalLock(h)) {
                    *p = format == exclude ? 1 : 0;
                    GlobalUnlock(h);
                    SetClipboardData(format, h);
                } else
                    GlobalFree(h);
            }
        }
    }
    CloseClipboard();
    if (secret) {
        clipboardSequence = GetClipboardSequenceNumber();
        clipboardSetAt = nowMs();
    }
    return true;
}
static void copyOf(int index, bool password) {
    if (index < 0 || index >= (int)records.size()) return;
    auto& r = records[index];
    const auto& text = password ? r.password : r.user;
    if (text.empty()) return say(password ? tr::pick(L"This entry has no password.", L"У записи нет пароля.") : tr::pick(L"This entry has no login.", L"У записи нет логина."), true);
    if (!setClipboard(text, password)) return say(tr::pick(L"The clipboard is busy. Try again.", L"Буфер занят. Попробуйте ещё раз."), true);
    say(password ? tr::pick(L"Password copied. It leaves the clipboard in 20 s.", L"Пароль скопирован. Из буфера он уйдёт через 20 с.") : tr::pick(L"Login copied.", L"Логин скопирован."));
    touch();
}
// Every second: the password leaves the clipboard (when it is still what we put there), the safe locks after idle minutes.
static void tick() {
    double now = nowMs();
    if (clipboardSetAt && now - clipboardSetAt > ClipboardClearSeconds * 1000.0) {
        clipboardSetAt = 0;
        if (GetClipboardSequenceNumber() == clipboardSequence && OpenClipboard(card)) {
            EmptyClipboard();
            CloseClipboard();
        }
    }
    if (unlocked() && !(passwordless() && master.empty()) && now - lastActivity > IdleLockSeconds * 1000.0) lock();
    if (!message.empty() && now - messageAt > 6000.0 && importedFile.empty()) message.clear();
}
// ---- Import of a browser's CSV -------------------------------------------------------------------------------------------------------
static std::wstring chooseCsv() {
    std::wstring result;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) || !dialog) return result;
    COMDLG_FILTERSPEC types[] = {{L"CSV", L"*.csv"}, {L"*", L"*.*"}};
    dialog->SetFileTypes(2, types);
    dialog->SetTitle(tr::pick(L"Passwords exported by a browser (CSV)", L"Пароли, выгруженные браузером (CSV)"));
    if (SUCCEEDED(dialog->Show(card))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            PWSTR name = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) {
                result = name;
                CoTaskMemFree(name);
            }
            item->Release();
        }
    }
    dialog->Release();
    return result;
}
static void importFrom(const std::wstring& file) {
    auto bytes = readAll(file);
    if (bytes.empty()) return say(tr::pick(L"The file is empty or cannot be read.", L"Файл пуст или не читается."), true);
    size_t skip = bytes.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    auto text = safe::wide(bytes.substr(skip));
    safe::wipe(bytes);
    auto imported = safe::importCsv(text);
    safe::wipe(text);
    if (!imported.known) return say(tr::pick(L"This is not a passwords file: no password column.", L"Это не файл паролей: нет столбца с паролем."), true);
    auto before = records;
    int added = safe::merge(records, std::move(imported.records), fileTimeNow());
    if (added > 0 && !save()) {
        records = before;
        return;
    }
    filter();
    importedFile = file;
    std::wstring line = tr::pick(L"Added: ", L"Добавлено: ") + std::to_wstring(added);
    if (imported.skipped) line += tr::pick(L", skipped: ", L", пропущено: ") + std::to_wstring(imported.skipped);
    say(line);
    touch();
}
// The file the browser wrote holds every password in the clear: it goes to the Recycle Bin when the user says so (never deleted for good).
static void trashImported() {
    if (importedFile.empty()) return;
    std::wstring from = importedFile;
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    bool ok = SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
    importedFile.clear();
    say(ok ? tr::pick(L"The file is in the Recycle Bin. Empty it to remove it for good.", L"Файл в корзине. Очистите корзину, чтобы удалить его насовсем.") : tr::pick(L"Could not move the file.", L"Не удалось убрать файл."), !ok);
}
// "1 entry", "2 entries"; Russian has its own three forms.
static std::wstring entriesText(size_t n) {
    if (tr::russian()) {
        size_t m10 = n % 10, m100 = n % 100;
        const wchar_t* word = m10 == 1 && m100 != 11 ? L" запись" : (m10 >= 2 && m10 <= 4 && (m100 < 10 || m100 >= 20)) ? L" записи" : L" записей";
        return std::to_wstring(n) + word;
    }
    return std::to_wstring(n) + std::wstring(n == 1 ? tr::pick(L" entry", L" запись") : tr::pick(L" entries", L" записей"));
}
// ---- Size ----------------------------------------------------------------------------------------------------------------------------
static int bodyHeightDip() {
    switch (screen) {
        case Screen::Create: return 276;
        case Screen::Locked: return 214;
        case Screen::Change: return 14 + 48 + 3 * (FieldH + 8) + 34 + ButtonH + 14;
        case Screen::Edit: return 16 + 5 * (16 + FieldH + 8) + 8 + ButtonH + (message.empty() ? 14 : 34);
        case Screen::List: {
            int rows = visible.empty() ? 0 : std::min<int>((int)visible.size(), MaxRows);
            return 56 + (rows ? rows * RowH : 120) + 40 + (importedFile.empty() ? 0 : 60);
        }
    }
    return 200;
}
static int bodyHeight() { return px(bodyHeightDip()); }
// ---- Drawing ---------------------------------------------------------------------------------------------------------------------------
static D2D1_RECT_F fr(const RECT& r) { return D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom); }
static float amountOf(int id) {
    auto it = hotAmount.find(id);
    return it == hotAmount.end() ? 0.f : it->second;
}
static void addHit(const RECT& box, int id) { hits.push_back({box, id}); }
static void drawField(const ui::Canvas& c, const RECT& box, int index, const wchar_t* placeholder, bool secret, int rightInset = 0) {
    float s = style.s;
    bool focused = focus == index;
    auto& f = fields[index];
    c.fill(fr(box), ui::radius::Base, c.fg(.08f));
    c.stroke(fr(box), ui::radius::Base, focused ? c.accent(.85f) : c.fg(.12f), focused ? 1.5f : 1.f);
    RECT text{box.left + px(10), box.top, box.right - px(10) - rightInset, box.bottom};
    float size = ui::font::Paragraph;
    bool masked = secret && !showPassword;
    std::wstring shown = masked ? std::wstring(f.text.size(), L'•') : f.text;
    if (shown.empty() && placeholder) c.text(placeholder, text, size, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.45f)); // the hint stays until something is typed
    auto width = [&](size_t upTo) { return ui::measure(c.write, shown.substr(0, std::min(upTo, shown.size())), style.face, size * s); };
    float available = (float)(text.right - text.left), caretX = width(f.caret), offset = std::max(0.f, caretX - available + 4 * s);
    c.rt->PushAxisAlignedClip(D2D1::RectF((float)text.left, (float)box.top + 2, (float)text.right, (float)box.bottom - 2), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (focused && f.hasSelection())
        c.fill(D2D1::RectF(text.left + width(f.begin()) - offset, (float)box.top + px(7), text.left + width(f.end()) - offset, (float)box.bottom - px(7)), 3, c.accent(.4f));
    RECT shifted{(LONG)(text.left - offset), text.top, text.right + px(400), text.bottom};
    c.text(shown, shifted, size, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
    if (focused && ((long long)(nowMs() / 530) % 2 == 0))
        c.line(D2D1::Point2F(text.left + caretX - offset, (float)box.top + px(9)), D2D1::Point2F(text.left + caretX - offset, (float)box.bottom - px(9)), c.fg(.85f), 1.f * s);
    c.rt->PopAxisAlignedClip();
}
static void drawButton(const ui::Canvas& c, const RECT& box, int id, const std::wstring& caption, ui::Kind kind) {
    ui::State st;
    st.hot = amountOf(id);
    st.down = pressId == id;
    addHit(box, id);
    ui::button(c, fr(box), caption, kind, st);
}
static void drawIconButton(const ui::Canvas& c, const RECT& box, int id, wchar_t code, float alpha = .8f) {
    float s = style.s;
    addHit(box, id);
    auto b = ui::pressedBox(fr(box), pressId == id ? 1.f : 0.f, s);
    if (amountOf(id) > .01f) c.fill(b, ui::radius::Base, c.fg(ui::alpha::Hover * amountOf(id)));
    if (pressId == id) ui::pressShade(c, b, ui::radius::Base, 1.f);
    const wchar_t* face = ui::icons::family(c.write);
    if (face) {
        RECT glyphBox{(LONG)b.left, (LONG)b.top, (LONG)b.right, (LONG)b.bottom};
        render::text(c.rt, c.write, std::wstring(1, code), glyphBox, face, 13 * s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(alpha + .2f * amountOf(id)), DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
// A password field with the eye at its right end: it shows what was typed (all the secret fields of the screen at once).
static void drawSecretField(const ui::Canvas& c, const RECT& box, int index, const wchar_t* placeholder) {
    int b = px(30);
    RECT eyeBox{box.right - b - px(3), box.top + px(3), box.right - px(3), box.bottom - px(3)};
    drawField(c, box, index, placeholder, true, b + px(4));
    drawIconButton(c, eyeBox, Eye, showPassword ? 0xED1A : 0xE7B3);
}
static void drawMessage(const ui::Canvas& c, const RECT& box) {
    if (message.empty()) return;
    c.text(message, box, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, messageBad ? render::color(style.danger) : c.fg(.7f));
}
static void drawLabel(const ui::Canvas& c, int left, int right, int top, const wchar_t* en, const wchar_t* ru) {
    c.text(tr::pick(en, ru), RECT{left, top, right, top + px(16)}, ui::font::Label, DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.6f));
}
static void drawBody(const ui::Canvas& c, const RECT& client, int top) {
    float s = style.s;
    hits.clear();
    int left = px(BodyPad), right = client.right - px(BodyPad);
    int y = top;
    if (screen == Screen::Create || screen == Screen::Locked) {
        bool create = screen == Screen::Create;
        const wchar_t* face = ui::icons::family(c.write);
        if (face) render::text(c.rt, c.write, std::wstring(1, (wchar_t)0xE72E), RECT{left, y + px(10), right, y + px(46)}, face, 24 * s, DWRITE_FONT_WEIGHT_NORMAL, c.accent(.9f), DWRITE_TEXT_ALIGNMENT_CENTER);
        y += px(50);
        if (create) {
            RECT intro{left, y, right, y + px(40)};
            c.paragraph(tr::pick(L"Make a master password. Everything in the safe is locked with it. If you forget it, the data cannot be recovered.",
                                 L"Придумайте мастер-пароль: им запирается всё в сейфе. Если забудете его, данные не восстановить."),
                        intro, ui::font::Caption, c.fg(.7f));
            y += px(46);
        } else {
            c.text(tr::pick(L"The safe is locked", L"Сейф закрыт"), RECT{left, y, right, y + px(22)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
            y += px(30);
        }
        RECT first{left, y, right, y + px(FieldH)};
        addHit(first, Field0);
        drawSecretField(c, first, 0, tr::pick(L"Master password", L"Мастер-пароль"));
        y += px(FieldH + 8);
        if (create) {
            RECT second{left, y, right, y + px(FieldH)};
            addHit(second, Field0 + 1);
            drawSecretField(c, second, 1, tr::pick(L"Repeat it", L"Повторите его"));
            y += px(FieldH + 6);
        }
        drawMessage(c, RECT{left, y, right, y + px(30)});
        y = top + px(bodyHeightDip()) - px(BodyPad) - px(ButtonH);
        drawButton(c, RECT{left, y, right, y + px(ButtonH)}, Primary, create ? tr::pick(L"Create the safe", L"Создать сейф") : tr::pick(L"Open", L"Открыть"), ui::Kind::Primary);
        return;
    }
    if (screen == Screen::Change) {
        c.text(tr::pick(L"Change master password", L"Смена мастер-пароля"), RECT{left, y + px(12), right, y + px(34)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(), DWRITE_TEXT_ALIGNMENT_CENTER);
        y += px(48);
        static const wchar_t* en[3] = {L"Current password", L"New password", L"Repeat it"};
        static const wchar_t* ru[3] = {L"Текущий пароль", L"Новый пароль", L"Повторите его"};
        for (int i = 0; i < 3; ++i) {
            RECT box{left, y, right, y + px(FieldH)};
            addHit(box, Field0 + i);
            drawSecretField(c, box, i, tr::pick(en[i], ru[i]));
            y += px(FieldH + 8);
        }
        drawMessage(c, RECT{left, y, right, y + px(30)});
        y = top + px(bodyHeightDip()) - px(14) - px(ButtonH);
        int gap = px(6), half = (right - left - gap) / 2;
        drawButton(c, RECT{left, y, left + half, y + px(ButtonH)}, Back, tr::pick(L"Cancel", L"Отмена"), ui::Kind::Normal);
        drawButton(c, RECT{right - half, y, right, y + px(ButtonH)}, Primary, tr::pick(L"Change", L"Изменить"), ui::Kind::Primary);
        return;
    }
    if (screen == Screen::List) {
        // the toolbar: search, add, import, lock (lock hidden in DPAPI-only mode)
        bool noPass = passwordless() && master.empty();
        int button = px(32), gap = px(4);
        RECT lockBox{right - button, y + px(12), right, y + px(12) + px(FieldH)};
        RECT importBox = noPass ? lockBox : RECT{lockBox.left - gap - button, lockBox.top, lockBox.left - gap, lockBox.bottom};
        RECT addBox{importBox.left - gap - button, importBox.top, importBox.left - gap, importBox.bottom};
        RECT search{left, addBox.top, addBox.left - px(6), addBox.bottom};
        if (picked.empty()) {
            addHit(search, Field0);
            drawField(c, search, 0, tr::pick(L"Search", L"Поиск"), false);
            drawIconButton(c, addBox, Add, 0xE710);
            drawIconButton(c, importBox, Import, 0xE896);
            if (!noPass) drawIconButton(c, lockBox, Lock, 0xE72E);
        } else { // entries are ticked: the toolbar turns into the bulk bar
            RECT clearBox{right - button, lockBox.top, right, lockBox.bottom};
            RECT delBox{clearBox.left - gap - px(92), lockBox.top, clearBox.left - gap, lockBox.bottom};
            RECT allBox{delBox.left - gap - px(54), lockBox.top, delBox.left - gap, lockBox.bottom};
            c.text(tr::pick(L"Selected: ", L"Выбрано: ") + std::to_wstring(picked.size()), RECT{left, lockBox.top, allBox.left - px(4), lockBox.bottom}, ui::font::Paragraph, DWRITE_FONT_WEIGHT_MEDIUM,
                   c.fg(.9f));
            drawButton(c, allBox, SelectAll, tr::pick(L"All", L"Все"), ui::Kind::Normal);
            drawButton(c, delBox, BulkDelete, bulkArmed ? tr::pick(L"Sure?", L"Точно?") : tr::pick(L"Delete", L"Удалить"), ui::Kind::Danger);
            drawIconButton(c, clearBox, BulkClear, 0xE711);
        }
        y += px(56);
        if (visible.empty()) {
            const wchar_t* face = ui::icons::family(c.write);
            bool none = records.empty();
            if (face) render::text(c.rt, c.write, std::wstring(1, (wchar_t)0xE8D7), RECT{left, y + px(14), right, y + px(46)}, face, 22 * s, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.4f), DWRITE_TEXT_ALIGNMENT_CENTER);
            c.text(none ? tr::pick(L"No passwords yet", L"Паролей пока нет") : tr::pick(L"Nothing found", L"Ничего не найдено"), RECT{left, y + px(50), right, y + px(72)}, ui::font::Text,
                   DWRITE_FONT_WEIGHT_MEDIUM, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
            if (none) {
                c.text(tr::pick(L"Add one with +, or import", L"Добавьте через + или перенесите"), RECT{left, y + px(74), right, y + px(92)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
                c.text(tr::pick(L"the file your browser exports.", L"файл, выгруженный браузером."), RECT{left, y + px(92), right, y + px(110)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f), DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            y += px(120);
        } else {
            int rows = std::min<int>((int)visible.size(), MaxRows);
            for (int k = 0; k < rows; ++k) {
                int vi = scroll + k;
                if (vi >= (int)visible.size()) break;
                int index = visible[vi];
                auto& r = records[index];
                RECT row{px(8), y + k * px(RowH), client.right - px(8), y + (k + 1) * px(RowH)};
                addHit(row, RowOpen + k);
                float amount = amountOf(RowOpen + k);
                bool selected = selectedRow == vi;
                auto box = D2D1::RectF((float)row.left, (float)row.top + 2, (float)row.right, (float)row.bottom - 2);
                if (amount > .01f || selected) c.fill(box, ui::radius::Base, c.fg(ui::alpha::Hover * std::max(amount, selected ? 1.f : 0.f)));
                if (selected) c.stroke(box, ui::radius::Base, c.accent(.5f));
                if (pressId == RowOpen + k) ui::pressShade(c, box, ui::radius::Base, 1.f);
                float cy = (box.top + box.bottom) / 2, tx = box.left + px(8);
                auto tile = D2D1::RectF(tx, cy - px(16), tx + px(32), cy + px(16));
                RECT tileBox{(LONG)tile.left, (LONG)tile.top, (LONG)tile.right, (LONG)tile.bottom};
                addHit(tileBox, RowCheck + k);
                bool ticked = picked.count(r.id) != 0;
                float tileHot = amountOf(RowCheck + k);
                c.fill(tile, ui::radius::Base, ticked ? c.accent(.95f) : c.accent(.16f + .14f * tileHot));
                if (ticked || tileHot > .3f || !picked.empty()) { // the tick box: a hint on hover, a check mark when ticked
                    const wchar_t* face = ui::icons::family(c.write);
                    if (ticked && face)
                        render::text(c.rt, c.write, std::wstring(1, (wchar_t)0xE73E), tileBox, face, 15 * s, DWRITE_FONT_WEIGHT_NORMAL, render::color(skin::onAccent(style.accent)), DWRITE_TEXT_ALIGNMENT_CENTER);
                    else
                        c.stroke(D2D1::RectF(tile.left + px(8), tile.top + px(8), tile.right - px(8), tile.bottom - px(8)), 4, c.accent(.8f), 1.5f);
                } else {
                    std::wstring letter = r.title.empty() ? L"?" : std::wstring(1, (wchar_t)towupper(r.title[0]));
                    c.text(letter, tileBox, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.accent(), DWRITE_TEXT_ALIGNMENT_CENTER);
                }
                bool showButtons = (amount > .3f || selected) && picked.empty();
                float textRight = box.right - px(showButtons ? 76 : 10);
                c.text(r.title, RECT{(LONG)(tx + px(42)), (LONG)box.top + px(5), (LONG)textRight, (LONG)cy + px(2)}, ui::font::Paragraph, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
                c.text(r.user.empty() ? safe::hostOf(r.url) : r.user, RECT{(LONG)(tx + px(42)), (LONG)cy, (LONG)textRight, (LONG)box.bottom - px(5)}, ui::font::Label, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
                if (showButtons) {
                    RECT passBox{(LONG)box.right - px(36), (LONG)cy - px(14), (LONG)box.right - px(6), (LONG)cy + px(14)};
                    RECT userBox{passBox.left - px(32), passBox.top, passBox.left - px(2), passBox.bottom};
                    drawIconButton(c, userBox, RowUser + k, 0xE77B, .7f);
                    drawIconButton(c, passBox, RowPass + k, 0xE8D7, .7f);
                }
            }
            y += rows * px(RowH);
        }
        ui::divider(c, 0, (float)client.right, (float)y);
        if (!importedFile.empty()) { // the browser's file holds every password in the clear: offer to remove it
            c.text(tr::pick(L"The file you imported holds the passwords in the clear.", L"В файле, который вы перенесли, пароли открытым текстом."), RECT{left, y + px(4), right, y + px(22)}, ui::font::Label,
                   DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f));
            RECT keep{right - px(96), y + px(24), right, y + px(24) + px(30)};
            RECT trash{keep.left - px(6) - px(132), keep.top, keep.left - px(6), keep.bottom};
            drawButton(c, trash, DeleteFile, tr::pick(L"To the Recycle Bin", L"В корзину"), ui::Kind::Normal);
            drawButton(c, keep, KeepFile, tr::pick(L"Keep", L"Оставить"), ui::Kind::Normal);
            y += px(60);
        }
        if (!(passwordless() && master.empty())) { // the footer's right end: the master password
            std::wstring caption = tr::pick(L"Change password", L"Сменить пароль");
            float w = ui::measure(c.write, caption, style.face, ui::font::Caption * s) + px(16);
            RECT changeBox{(LONG)(right - w), y + px(8), right, y + px(32)};
            addHit(changeBox, ChangePassword);
            auto cb = ui::pressedBox(fr(changeBox), pressId == ChangePassword ? 1.f : 0.f, s);
            if (amountOf(ChangePassword) > .01f) c.fill(cb, ui::radius::Base, c.fg(ui::alpha::Hover * amountOf(ChangePassword)));
            c.text(caption, changeBox, ui::font::Caption, DWRITE_FONT_WEIGHT_MEDIUM, c.accent(.85f + .15f * amountOf(ChangePassword)), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        RECT status{left, y, (passwordless() && master.empty()) ? right : right - px(110), y + px(40)};
        if (!message.empty()) drawMessage(c, status);
        else c.text(entriesText(records.size()), status, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.55f));
        return;
    }
    // Edit
    static const wchar_t* en[5] = {L"Name", L"Login", L"Password", L"Address", L"Note"};
    static const wchar_t* ru[5] = {L"Название", L"Логин", L"Пароль", L"Адрес", L"Заметка"};
    y += px(10);
    for (int i = 0; i < 5; ++i) {
        drawLabel(c, left, right, y, en[i], ru[i]);
        y += px(16);
        RECT box{left, y, right, y + px(FieldH)};
        addHit(box, Field0 + i);
        if (i == 2) { // the password: show / hide and the generator sit in the field's right end
            int b = px(30);
            RECT genBox{box.right - b - px(3), box.top + px(3), box.right - px(3), box.bottom - px(3)};
            RECT eyeBox{genBox.left - b, genBox.top, genBox.left, genBox.bottom};
            drawField(c, box, 2, nullptr, true, b * 2 + px(4));
            drawIconButton(c, eyeBox, Eye, showPassword ? 0xED1A : 0xE7B3);
            drawIconButton(c, genBox, Generate, 0xE72C);
        } else
            drawField(c, box, i, nullptr, false);
        y += px(FieldH + 8);
    }
    y += px(2);
    if (!message.empty()) {
        drawMessage(c, RECT{left, y, right, y + px(20)});
        y += px(20);
    }
    y += px(8);
    int gap = px(6), small = px(86), mid = px(92);
    RECT save{right - px(104), y, right, y + px(ButtonH)};
    RECT cancel{save.left - gap - mid, y, save.left - gap, y + px(ButtonH)};
    drawButton(c, save, Primary, tr::pick(L"Save", L"Сохранить"), ui::Kind::Primary);
    drawButton(c, cancel, Back, tr::pick(L"Cancel", L"Отмена"), ui::Kind::Normal);
    if (editing >= 0) drawButton(c, RECT{left, y, left + small, y + px(ButtonH)}, Delete, deleteArmed ? tr::pick(L"Sure?", L"Точно?") : tr::pick(L"Delete", L"Удалить"), ui::Kind::Danger);
}
// Under the tabs: the state in words.
static std::wstring subtitle() {
    if (!unlocked()) return screen == Screen::Create ? tr::pick(L"Make the safe", L"Создайте сейф") : tr::pick(L"Locked", L"Закрыт");
    return std::wstring(tr::pick(L"Open · ", L"Открыт · ")) + entriesText(records.size());
}
static void draw(const ui::Canvas& c, const RECT& client, int top) { drawBody(c, client, top); }
// ---- Input -------------------------------------------------------------------------------------------------------------------------------
static int fieldCount() { return screen == Screen::Create ? 2 : screen == Screen::Edit ? 5 : screen == Screen::Change ? 3 : 1; }
static void primaryAction() {
    if (screen == Screen::Create) createWith();
    else if (screen == Screen::Locked) unlockWith();
    else if (screen == Screen::Edit) saveEdit();
    else if (screen == Screen::Change) changeWith();
}
static void importDialog() {
    wchar_t fake[MAX_PATH * 2]{}; // tests: NOTNOW_FAKE_SAFE_IMPORT=<csv path> stands in for the file dialog
    std::wstring file = GetEnvironmentVariableW(L"NOTNOW_FAKE_SAFE_IMPORT", fake, MAX_PATH * 2) ? std::wstring(fake) : chooseCsv();
    if (!file.empty()) importFrom(file);
}
static void act(int id) {
    touch();
    if (id != Delete) deleteArmed = false; // the question "Sure?" is only for the next press of the same button
    if (id != BulkDelete) bulkArmed = false;
    switch (id) {
        case SelectAll: pickAll(); break;
        case BulkDelete: deletePicked(); break;
        case BulkClear: picked.clear(); break;
        case Primary: primaryAction(); break;
        case Back: if (screen == Screen::Change) closeChange(); else closeEdit(); break;
        case ChangePassword: openChange(); break;
        case Delete: deleteEdit(); break;
        case Add: openEdit(-1); break;
        case Import: /* handled by the caller: it needs the modal flag */ break;
        case Lock: lock(); break;
        case Eye: showPassword = !showPassword; break;
        case Generate: {
            fields[2].setText(safe::generate(20, true));
            showPassword = true;
            break;
        }
        case DeleteFile: trashImported(); break;
        case KeepFile: importedFile.clear(); message.clear(); break;
        default:
            if (id >= Field0 && id < Field0 + 6) focus = id - Field0;
            else if (id >= RowOpen && id < RowOpen + MaxRows) {
                int vi = scroll + (id - RowOpen);
                if (vi < (int)visible.size()) {
                    if (!picked.empty() || GetKeyState(VK_CONTROL) < 0) togglePick(visible[vi]); // while ticking, a click ticks
                    else openEdit(visible[vi]);
                }
            } else if (id >= RowCheck && id < RowCheck + MaxRows) {
                int vi = scroll + (id - RowCheck);
                if (vi < (int)visible.size()) togglePick(visible[vi]);
            } else if (id >= RowUser && id < RowUser + MaxRows) {
                int vi = scroll + (id - RowUser);
                if (vi < (int)visible.size()) copyOf(visible[vi], false);
            } else if (id >= RowPass && id < RowPass + MaxRows) {
                int vi = scroll + (id - RowPass);
                if (vi < (int)visible.size()) copyOf(visible[vi], true);
            }
    }
}
static int hitAt(int x, int y) {
    POINT p{x, y};
    for (int i = (int)hits.size() - 1; i >= 0; --i) // later ones lie over the earlier (the row buttons over the row)
        if (PtInRect(&hits[i].box, p)) return hits[i].id;
    return 0;
}
static void field_changed() {
    touch();
    if (screen == Screen::List) filter();
}
static bool onChar(wchar_t ch) {
    if (ch < 32 || ch == 127) return false;
    touch();
    if (screen == Screen::List && !picked.empty()) return true; // the search field is hidden while entries are ticked
    if (fields[focus].insert(std::wstring(1, ch))) field_changed();
    return true;
}
// Returns true when the key was used (so the card does not treat it as its own).
static bool onKey(WPARAM vk, bool ctrl, bool shift, bool& closeCard) {
    touch();
    auto& f = fields[focus];
    switch (vk) {
        case VK_ESCAPE:
            if (screen == Screen::Edit) closeEdit();
            else if (screen == Screen::Change) closeChange();
            else if (screen == Screen::List && !picked.empty()) {
                picked.clear();
                bulkArmed = false;
            } else if (screen == Screen::List && !fields[0].text.empty()) {
                fields[0].clear();
                field_changed();
            } else
                closeCard = true;
            return true;
        case VK_TAB:
            focus = (focus + (shift ? fieldCount() - 1 : 1)) % fieldCount();
            return true;
        case VK_RETURN:
            if (screen == Screen::List) {
                if (selectedRow >= 0 && selectedRow < (int)visible.size()) {
                    if (picked.empty()) openEdit(visible[selectedRow]);
                    else togglePick(visible[selectedRow]);
                }
            } else
                primaryAction();
            return true;
        case VK_DOWN:
        case VK_UP:
            if (screen == Screen::List && !visible.empty()) {
                selectedRow = std::clamp((selectedRow < 0 ? (vk == VK_DOWN ? -1 : (int)visible.size()) : selectedRow) + (vk == VK_DOWN ? 1 : -1), 0, (int)visible.size() - 1);
                if (selectedRow < scroll) scroll = selectedRow;
                if (selectedRow >= scroll + MaxRows) scroll = selectedRow - MaxRows + 1;
            } else if (screen == Screen::Edit || screen == Screen::Create || screen == Screen::Change)
                focus = std::clamp(focus + (vk == VK_DOWN ? 1 : -1), 0, fieldCount() - 1);
            return true;
        case VK_BACK:
            if (f.backspace(ctrl)) field_changed();
            return true;
        case VK_DELETE:
            if (f.del(ctrl)) field_changed();
            return true;
        case VK_LEFT: f.left(shift, ctrl); return true;
        case VK_RIGHT: f.right(shift, ctrl); return true;
        case VK_HOME: f.home(shift); return true;
        case VK_END: f.finish(shift); return true;
        case 'A':
            if (ctrl) {
                f.selectAll();
                return true;
            }
            return false;
        case 'V':
            if (ctrl) {
                if (f.insert(clipboardText())) field_changed();
                return true;
            }
            return false;
        case 'C':
        case 'X':
            if (ctrl) {
                bool secret = screen == Screen::Create || screen == Screen::Locked || screen == Screen::Change || (screen == Screen::Edit && focus == 2 && !showPassword); // a hidden password is never copied out of its field
                if (!secret && f.hasSelection()) {
                    setClipboard(f.selected(), false);
                    if (vk == 'X' && f.insert(L"")) field_changed();
                }
                return true;
            }
            return false;
    }
    return false;
}
static void wheel(int delta) {
    if (screen != Screen::List) return;
    scroll = std::clamp(scroll - delta, 0, std::max(0, (int)visible.size() - MaxRows));
}
// Each frame: the hover of buttons and rows eases (the same speeds as the shelf's rows).
static int hoverRowIndex() { // the row under the pointer, also while the pointer is on one of its buttons
    if (hoverId >= RowOpen && hoverId < RowOpen + MaxRows) return hoverId - RowOpen;
    if (hoverId >= RowUser && hoverId < RowUser + MaxRows) return hoverId - RowUser;
    if (hoverId >= RowPass && hoverId < RowPass + MaxRows) return hoverId - RowPass;
    if (hoverId >= RowCheck && hoverId < RowCheck + MaxRows) return hoverId - RowCheck;
    return -1;
}
static bool step(float dt) {
    bool busy = false;
    for (auto& h : hits) {
        bool on = h.id >= RowOpen && h.id < RowOpen + MaxRows ? hoverRowIndex() == h.id - RowOpen : hoverId == h.id;
        busy |= ui::approach(hotAmount[h.id], on ? 1.f : 0.f, dt, ui::time::Hover);
    }
    for (auto& entry : hotAmount) {
        bool known = false;
        for (auto& h : hits) known |= h.id == entry.first;
        if (!known) entry.second = 0.f;
    }
    return busy;
}
} // namespace shelfsafe
