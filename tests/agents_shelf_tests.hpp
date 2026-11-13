#pragma once
// Unit checks for agents_model.hpp (the Claude Code hooks in its settings, session records) and shelf_model.hpp (the file shelf).
#include "../src/agents_model.hpp"
#include "../src/shelf_model.hpp"
template <class Check> void runAgentsShelfTests(Check check) {
    using namespace agents;
    // JSON: everything we do not touch survives, numbers and escapes stay as written
    const std::string user = "{\n  \"model\": \"opus\",\n  \"n\": 1.50e2,\n  \"path\": \"C:\\\\dev\\\\x \\u00e9\",\n  \"flag\": true,\n"
                             "  \"hooks\": {\n    \"Stop\": [ { \"hooks\": [ { \"type\": \"command\", \"command\": \"say done\" } ] } ]\n  }\n}";
    Json root;
    check(parse(user, root) && root.type == Json::Object, "the user's settings read as JSON");
    check(text(root, "path") == "C:\\dev\\x \xC3\xA9", "escapes and \\u read as UTF-8 text");
    check(!installed(root), "a file without our hooks is not connected");
    check(install(root, "C:\\Program Files\\NotNow\\NotNowAgent.exe") && installed(root), "install adds our hooks to every event");
    Json again;
    check(parse(dump(root), again) && installed(again), "the written file reads back connected");
    check(dump(again).find("\"n\": 1.50e2") != std::string::npos && dump(again).find("C:\\\\dev\\\\x \\u00e9") != std::string::npos,
          "numbers and escaped strings are written exactly as they were");
    auto stop = again.find("hooks")->find("Stop");
    check(stop && stop->items.size() == 2 && text(stop->items[0].find("hooks")->items[0], "command") == "say done", "the user's own Stop hook stays first");
    check(dump(again).find("\\\"C:/Program Files/NotNow/NotNowAgent.exe\\\" --hook done") != std::string::npos, "the command uses forward slashes and quotes the path");
    install(again, "D:\\Other\\NotNowAgent.exe");
    check(again.find("hooks")->find("Stop")->items.size() == 2, "installing twice replaces our hook instead of adding a second one");
    uninstall(again);
    check(!installed(again) && again.find("hooks") && again.find("hooks")->find("Stop")->items.size() == 1 && !again.find("hooks")->find("PreToolUse"),
          "uninstall leaves the user's hooks and drops the events that only had ours");
    Json empty;
    check(parse("{}", empty) && install(empty, "x\\NotNowAgent.exe") && (uninstall(empty), empty.members.empty()), "a file that had nothing goes back to {}");
    Json bad;
    check(!parse("{\"a\": }", bad) && !parse("{\"a\":1} x", bad) && !parse("", bad), "broken JSON is refused (never rewritten)");
    check(parse("\xEF\xBB\xBF{\"a\":[1,2,{}]}", bad) && bad.find("a")->items.size() == 3, "a byte order mark and nested arrays read");
    Json notObject;
    check(parse("[1]", notObject) && !install(notObject, "x"), "a settings file that is not an object is left alone");
    // session records
    Record r;
    r.state = State::Waiting;
    r.folder = "C:\\dev\\Shop";
    r.window = 123456;
    r.time = 133000000000000000ull;
    Record back;
    check(parseRecord(format(r), back) && back.state == State::Waiting && back.folder == r.folder && back.window == 123456 && back.time == r.time,
          "a record reads back as written");
    check(!parseRecord("busy\nx\n0\n0\n", back) && !parseRecord("idle\n", back), "a broken record is ignored");
    check(folderName("C:\\dev\\Shop\\") == "Shop" && folderName("/home/a/b") == "b" && folderName("x") == "x", "the session name is the project folder");
    check(fileNameOf("1b2c-3D/../x") == "1b2c-3Dx", "a session id cannot leave the records folder");
    check(next(State::Done, State::Waiting, "idle_prompt", "") == State::Done, "the idle reminder does not wake a finished session");
    check(next(State::Working, State::Waiting, "permission_prompt", "") == State::Waiting, "a permission question means waiting");
    check(next(State::Done, State::Waiting, "", "Claude is waiting for your input") == State::Done, "the old idle message reads as the reminder too");
    check(next(State::Waiting, State::Working, "", "") == State::Working, "a tool running after the answer means working again");
    std::vector<Record> list(3);
    list[0].state = State::Done;
    list[1].state = State::Working;
    check(summary(list) == State::Working, "working beats done and ready");
    list[2].state = State::Waiting;
    check(summary(list) == State::Waiting && summary({}) == State::Idle, "a session waiting for you beats everything");
    Record old;
    old.time = 1;
    check(stale(old, StaleAfter + 2) && !stale(old, 2) && !stale(Record{}, StaleAfter * 2), "records untouched for 12 hours are stale");
    // the shelf
    std::vector<std::wstring> items;
    check(shelf::add(items, {L"C:\\a.txt", L"C:\\B.png"}) == 2 && shelf::add(items, {L"c:\\A.TXT", L"", L"C:\\c"}) == 1 && items.size() == 3,
          "the shelf keeps each file once, whatever the case");
    check(shelf::add(items, {L"C:\\d"}, 3) == 0, "the shelf stops at its limit");
    check(shelf::nameOf(L"C:\\dev\\x.txt") == L"x.txt" && shelf::nameOf(L"C:\\dev\\folder\\") == L"folder", "row names are the last part");
    check(shelf::folderOf(L"C:\\dev\\x.txt") == L"C:\\dev" && shelf::folderOf(L"C:\\x.txt") == L"C:\\", "the second line is the folder");
    check(shelf::kindOf(L"a.PNG", false) == 2 && shelf::kindOf(L"a.mp4", false) == 3 && shelf::kindOf(L"a.zip", false) == 4 &&
              shelf::kindOf(L"a.pdf", false) == 5 && shelf::kindOf(L"x.y\\file", false) == 0 && shelf::kindOf(L"any", true) == 1,
          "rows get a glyph by kind");
    check(shelf::countText(1, true) == L"1 файл" && shelf::countText(3, true) == L"3 файла" && shelf::countText(12, true) == L"12 файлов" &&
              shelf::countText(21, true) == L"21 файл" && shelf::countText(2, false) == L"2 files",
          "the file count reads in both languages");
    RECT monitor{0, 0, 1000, 500};
    auto strip = shelf::strip(monitor, false, 8);
    check(strip.left == 992 && strip.right == 1000 && strip.top == 100 && strip.bottom == 400, "the strip waits on the right edge, middle 60 %");
    check(shelf::strip(monitor, true, 8).left == 0, "with the panel on the right the strip is on the left");
    auto card = shelf::card(RECT{0, 40, 1000, 500}, false, 30, 300, 200, 12);
    check(card.right == 988 && card.top == 52 && card.bottom == 252, "the card stays inside the work area beside the edge");
    check(shelf::dragging({10, 10}, {14, 10}, 4) == false && shelf::dragging({10, 10}, {10, 15}, 4), "a drag starts past the threshold");
}
