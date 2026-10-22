#pragma once
// Unit checks for run_model.hpp (the Run window: parsing, history, suggestions).
#include "../src/run_model.hpp"

template <class Check> void runRunModelTests(Check check) {
    using namespace runcmd;
    check(isUrl(L"brave://settings") && isUrl(L"ms-settings:display") && isUrl(L"https://example.com") && !isUrl(L"C:\\Windows") &&
              !isUrl(L"notepad") && !isUrl(L"c:") && !isUrl(L"1abc:x"),
          "run: urls need a scheme of two characters, a drive is no url");
    check(looksLikePath(L"C:\\Users\\x") && looksLikePath(L"%APPDATA%\\x") && looksLikePath(L"\\\\server\\share") && looksLikePath(L"..\\x") &&
              !looksLikePath(L"brave") && !looksLikePath(L"brave://settings"),
          "run: what looks like a path");
    auto p = split(L"  \"C:\\Program Files\\App\\a.exe\"  -v --x  ");
    check(p.file == L"C:\\Program Files\\App\\a.exe" && p.args == L"-v --x", "run: a quoted program may hold spaces");
    p = split(L"cmd /k dir");
    check(p.file == L"cmd" && p.args == L"/k dir", "run: first word is the program");
    p = split(L"calc");
    check(p.file == L"calc" && p.args.empty(), "run: a bare program has no arguments");
    p = split(L"\"unfinished path");
    check(p.file == L"unfinished path" && p.args.empty(), "run: an unclosed quote takes the rest");
    check(split(L"   ").file.empty(), "run: a blank line is nothing");

    std::vector<std::wstring> history = parseHistory(L"notepad\r\nBRAVE://settings\n\nnotepad\ncmd /k dir\n");
    check(history.size() == 3 && history[0] == L"notepad" && history[1] == L"BRAVE://settings" && history[2] == L"cmd /k dir",
          "run: history lines are trimmed and not repeated");
    remember(history, L"  Notepad ");
    check(history.size() == 3 && history[0] == L"Notepad", "run: a started command moves to the top, case-insensitively");
    remember(history, L"calc");
    check(history.size() == 4 && history[0] == L"calc", "run: a new command is added at the top");
    for (int i = 0; i < 60; ++i) remember(history, L"c" + std::to_wstring(i));
    check(history.size() == HistoryLimit && history[0] == L"c59", "run: history is capped");
    forget(history, L"C59");
    check(history[0] == L"c58" && parseHistory(formatHistory(history)) == history, "run: forgotten, and the file format round-trips");

    std::vector<Program> programs = {{L"brave.exe", L"C:\\Program Files\\BraveSoftware"}, {L"bravia-tool.exe", L"C:\\Tools"},
                                     {L"notepad.exe", L"C:\\Windows"}, {L"notepad++.exe", L"C:\\Program Files\\Notepad++"},
                                     {L"subrave.exe", L"C:\\X"}};
    std::vector<std::wstring> recent = {L"brave://settings", L"notepad", L"cmd /k dir"};
    auto none = [](const std::wstring&) { return std::vector<Entry>{}; };
    auto items = suggest(L"brave", recent, programs, none);
    check(items.size() >= 3 && items[0].kind == Kind::Program && items[0].title == L"brave.exe" && items[0].detail == L"C:\\Program Files\\BraveSoftware",
          "run: the program whose name starts with the text comes first");
    check(items[1].kind == Kind::Url && items[1].run == L"brave://settings", "run: then the history entries that start with it");
    bool sub = false;
    for (auto& i : items) sub |= i.title == L"subrave.exe";
    check(sub && items.back().title == L"subrave.exe", "run: a name that only contains the text comes last");
    items = suggest(L"NOTEPAD", recent, programs, none);
    check(items[0].title == L"notepad.exe" && items.size() >= 2, "run: matching ignores case, shorter names first");
    int notepads = 0;
    for (auto& i : items) notepads += lower(i.run) == L"notepad";
    check(notepads == 1, "run: history entry is listed once");
    {
        std::vector<Program> mixed = {{L"nohup.exe", L"C:\\Program Files\\Git\\usr\\bin", 2}, {L"nano.exe", L"C:\\Program Files\\Git\\usr\\bin", 2},
                                      {L"notepad.exe", L"C:\\Windows\\System32", 1}};
        auto ranked = suggest(L"no", recent, mixed, none);
        check(ranked.size() == 4 && ranked[0].title == L"notepad.exe" && ranked[1].run == L"notepad" && ranked[2].title == L"nohup.exe",
              "run: Windows' own tools and history come before the tools of any other PATH folder");
    }
    items = suggest(L"", recent, programs, none);
    check(items.size() == 3 && items[0].run == L"brave://settings", "run: an empty field lists the history");
    items = suggest(L"zzz", recent, programs, none);
    check(items.empty(), "run: nothing matches, nothing is listed");
    items = suggest(L"b", {}, programs, none, 2);
    check(items.size() == 2, "run: the list is capped");

    std::vector<Entry> files = {{L"readme.txt", false}, {L"Reports", true}, {L"report.docx", false}, {L"src", true}};
    std::wstring asked;
    auto list = [&](const std::wstring& dir) {
        asked = dir;
        return files;
    };
    items = suggest(L"C:\\Users\\me\\re", {}, {}, list);
    check(asked == L"C:\\Users\\me\\" && items.size() == 3 && items[0].kind == Kind::Folder && items[0].run == L"C:\\Users\\me\\Reports\\" &&
              items[1].title == L"readme.txt" && items[2].title == L"report.docx",
          "run: a path lists its folder, folders first, and keeps what was typed");
    items = suggest(L"%APPDATA%\\", {}, {}, list);
    check(asked == L"%APPDATA%\\" && items.size() == 4 && items[0].fill == L"%APPDATA%\\Reports\\", "run: a folder typed with a variable is listed as typed");
    items = suggest(L"C:\\Users\\me\\re", {L"C:\\Users\\me\\readme.txt --open"}, {}, list, 4);
    check(items.back().run == L"C:\\Users\\me\\readme.txt --open", "run: history that starts with the typed path follows the folder entries");
}
