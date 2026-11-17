#pragma once
// Unit checks for agents_model.hpp (the Claude Code hooks in its settings, session records) and shelf_model.hpp (the file shelf).
#include "../src/agents_model.hpp"
#include "../src/agents_install.hpp"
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
    // Codex: the same layout in its own hooks.json, with --agent and its permission event
    Json codex;
    auto& codexSpec = specOf(Agent::Codex);
    check(install(codex, "C:/x/NotNowAgent.exe", codexSpec) && installed(codex, codexSpec) && !installed(codex), "Codex hooks install apart from Claude's list");
    check(dump(codex).find("--hook waiting --agent codex") != std::string::npos && codex.find("hooks")->find("PermissionRequest"),
          "Codex waits on PermissionRequest and says which agent it is");
    // Antigravity: one named entry, flat handlers for lifecycle events, a matcher group for tool events
    Json ag;
    parse("{\"user-hook\": {\"Stop\": [{\"type\": \"command\", \"command\": \"x\"}]}}", ag);
    auto& agSpec = specOf(Agent::Antigravity);
    check(install(ag, "C:/x/NotNowAgent.exe", agSpec) && installed(ag, agSpec), "Antigravity hooks install as a named entry");
    auto entry = ag.find(NamedEntry);
    check(entry && entry->find("Stop")->items[0].find("command") && entry->find("PostToolUse")->items[0].find("matcher"),
          "lifecycle events are flat handlers, tool events sit in a matcher group");
    uninstall(ag, agSpec);
    check(!ag.find(NamedEntry) && ag.find("user-hook"), "uninstall removes only our named entry");
    check(hookOutput(agSpec, "Stop") == "{\"decision\": \"stop\"}" && hookOutput(codexSpec, "Stop").empty(), "only Antigravity gets an answer on stdout");
    // what an event says, whatever agent sent it
    Json ev;
    parse("{\"session_id\":\"s1\",\"cwd\":\"C:/dev/Shop\",\"hook_event_name\":\"PreToolUse\",\"tool_name\":\"Edit\",\"tool_input\":{\"file_path\":\"C:/dev/Shop/cart.ts\"}}", ev);
    auto info = eventInfo(ev, specOf(Agent::Claude));
    check(info.session == "s1" && info.folder == "C:/dev/Shop" && info.detail == "Edit", "a tool call reads as the tool name only (never the file)");
    parse("{\"conversationId\":\"c9\",\"workspacePaths\":[\"D:/proj\"],\"toolCall\":{\"name\":\"run_command\",\"args\":{\"CommandLine\":\"npm test\"}}}", ev);
    info = eventInfo(ev, agSpec);
    check(info.session == "c9" && info.folder == "D:/proj" && info.detail == "run_command", "Antigravity's own field names are read, the command is not");
    parse("{\"session_id\":\"s2\",\"message\":\"Claude needs your permission to use Bash\",\"notification_type\":\"permission_prompt\"}", ev);
    check(eventInfo(ev, specOf(Agent::Claude)).detail.empty() && eventInfo(ev, specOf(Agent::Claude)).message.find("permission") != std::string::npos,
          "a notification's text is read for its meaning only and never becomes a detail");
    parse("{\"session_id\":\"s3\",\"hook_event_name\":\"UserPromptSubmit\",\"prompt\":\"fix the login, my password is hunter2\"}", ev);
    check(eventInfo(ev, specOf(Agent::Claude)).detail.empty(), "the text of a prompt is never kept");
    parse("{\"session_id\":\"s4\",\"tool_name\":\"Bash\",\"tool_input\":{\"command\":\"npm publish --token abc\"}}", ev);
    check(eventInfo(ev, specOf(Agent::Claude)).detail == "Bash", "a command is never kept, only the tool name");
    check(toolName("mcp__github__create_issue") == "mcp__github__create_issue" && toolName("Bash: npm test").empty() && toolName("C:\\a\\b.txt").empty() &&
              toolName(std::string(80, 'x')).empty(),
          "only a tool name passes (no spaces, paths or sentences)");
    check(oneLine("a\n b\t\tc") == "a b c" && oneLine(std::string(200, 'x'), 10).size() == 13, "oneLine keeps one short line");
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
    check(parseRecord("done\nC:\\a\n0\n55\n", back) && back.agent == "claude" && back.since == 55 && back.detail.empty(), "an older four-line record still reads");
    r.agent = "codex";
    r.detail = "Bash";
    r.since = 77;
    r.pid = 4242;
    r.pidStarted = 99;
    check(parseRecord(format(r), back) && back.agent == "codex" && back.detail == "Bash" && back.since == 77 && back.pid == 4242 && back.pidStarted == 99,
          "agent, tool, start time and the agent process are kept");
    r.detail = "Bash: npm publish --token abc";
    check(format(r).find("npm") == std::string::npos && parseRecord(format(r), back) && back.detail.empty(), "text that is no tool name is never written");
    // an older record kept a command or the start of a prompt on its sixth line: it is never read (and the next write drops it)
    check(parseRecord("working\nC:\\a\n0\n55\ncodex\nBash: npm publish --token abc\n60\n", back) && back.detail.empty() && back.agent == "codex",
          "an older record's command or prompt text is ignored when read");
    check(quiet(Record{State::Working, "", 0, 100}, 100 + QuietAfter + 1) && !quiet(Record{State::Working, "", 0, 100}, 100 + QuietAfter - 5) &&
              !quiet(Record{State::Done, "", 0, 100}, 100 + QuietAfter + 1),
          "a working session silent for half an hour is quiet; others are not");
    std::vector<Record> ordered(3);
    ordered[0].state = State::Done, ordered[0].time = 9;
    ordered[1].state = State::Waiting, ordered[1].time = 1;
    ordered[2].state = State::Working, ordered[2].time = 5;
    sortForCard(ordered);
    check(ordered[0].state == State::Waiting && ordered[1].state == State::Working && ordered[2].state == State::Done && waitingCount(ordered) == 1,
          "the card lists waiting, then working, then finished sessions");
    check(durationText(0, 600000000ull * 4, true) == L"4 мин" && durationText(0, 600000000ull * 65, false) == L"1 h 5 min" && durationText(5, 5, true) == L"сейчас",
          "durations read in minutes and hours");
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
    // one session must not show twice; pins; per-agent icon state
    std::vector<Record> twins(3);
    for (int k = 0; k < 3; ++k) twins[k].state = State::Working, twins[k].agent = "aider", twins[k].folder = "C:\\notnow", twins[k].detail = "Refactoring", twins[k].time = 10 + k;
    twins[2].agent = "goose";
    dedupe(twins);
    check(twins.size() == 2 && twins[0].time == 11 && twins[1].agent == "goose", "the same session in two files is listed once (the newest stays)");
    check(reportSessionId("aider", "C:\\Notnow") == reportSessionId("aider", "c:\\notnow") && reportSessionId("aider", "C:\\a") != reportSessionId("aider", "C:\\b") &&
              reportSessionId("aider", "C:\\a") != reportSessionId("goose", "C:\\a") && fileNameOf(reportSessionId("aider", "C:\\a")) == reportSessionId("aider", "C:\\a"),
          "a report without a session id is keyed by agent and folder, not by the calling process");
    check(slugOf("My Bot!") == "my-bot" && slugOf("Мой агент").empty() && slugOf("  a  b ") == "a-b", "an agent's id is a short ASCII slug of its name");
    auto pins = parsePins("claude, codex,,claude");
    check(pins.size() == 2 && formatPins(pins) == "claude,codex" && isPinned(pins, "codex"), "pins read from the ini value");
    check(formatPins(togglePin(pins, "codex")) == "claude" && formatPins(togglePin(pins, "aider")) == "claude,codex,aider", "a pin toggles");
    std::vector<Record> mine(3);
    mine[0].agent = "claude", mine[0].state = State::Working;
    mine[1].agent = "codex", mine[1].state = State::Waiting, mine[1].since = 1000;
    mine[2].agent = "aider", mine[2].state = State::Done, mine[2].since = 1000;
    check(summaryFor(mine, "claude", 5) == State::Working && summaryFor(mine, "codex", 5) == State::Waiting && summaryFor(mine, "goose", 5) == State::Idle,
          "an agent's icon looks at its own sessions only");
    check(summaryFor(mine, "aider", 1000 + DoneTickFor - 1) == State::Done && summaryFor(mine, "aider", 1000 + DoneTickFor + 1) == State::Idle, "the done tick shows briefly");
    check(onlyWaiting(mine, "codex") == &mine[1] && onlyWaiting(mine, "claude") == nullptr, "one waiting session is found; none gives nothing");
    mine.push_back(mine[1]);
    check(onlyWaiting(mine, "codex") == nullptr, "two waiting sessions are not guessed between");
    // removing a finished session from the card (14.11.2026)
    Record gone;
    gone.state = State::Done, gone.folder = "C:\\a", gone.time = 50, gone.dismissed = true;
    check(parseRecord(format(gone), back) && back.dismissed && back.state == State::Done, "a removed session stays marked in its file");
    gone.dismissed = false;
    check(parseRecord(format(gone), back) && !back.dismissed && parseRecord("done\nC:\\a\n0\n55\n", back) && !back.dismissed,
          "an ordinary record (and an older one without the line) is not removed");
    Record row;
    check(removable([] { Record x; x.state = State::Done; return x; }()) && removable(row) && !removable([] { Record x; x.state = State::Working; return x; }()) &&
              !removable([] { Record x; x.state = State::Waiting; return x; }()),
          "finished and ready rows can be removed; a working or waiting one cannot");
    check(removableCount(mine) == 1, "the card counts the rows it may clear");
    check(stillDismissed(true, false) && !stillDismissed(true, true) && !stillDismissed(false, false),
          "a reminder of the same turn keeps it removed; a new state shows it again");
    check(next(State::Done, State::Waiting, "idle_prompt", "") == State::Done && !stillDismissed(true, State::Working != State::Done),
          "the idle reminder after a finished turn changes nothing; a new prompt does");
    std::vector<Record> files(2);
    for (int k = 0; k < 2; ++k) files[k].state = State::Done, files[k].folder = "C:\\b", files[k].time = 5 + k, files[k].files = {"f" + std::to_string(k) + ".txt"};
    dedupe(files);
    check(files.size() == 1 && files[0].files.size() == 2 && files[0].time == 6, "a row made of two files removes both");
    // custom agents
    std::vector<CustomAgent> ca = {{"aider", "Aider"}, {"mybot", "My Bot"}};
    auto formatted = formatCustomAgents(ca);
    check(formatted.find("aider\tAider\n") != std::string::npos, "custom agents format as tsv");
    auto parsed = parseCustomAgents(formatted);
    check(parsed.size() == 2 && parsed[0].id == "aider" && parsed[1].name == "My Bot", "custom agents parse back");
    check(parseCustomAgents("single\n").size() == 1 && parseCustomAgents("single\n")[0].name == "single", "single-token lines use id as name");
    // AI agents window (17.11.2026): our command for "Test connection", the test session, "last signal N min ago", the order
    {
        Json mine = Json::object();
        install(mine, "C:\\Program Files\\NotNow Shell\\NotNowAgent.exe", specOf(Agent::Codex));
        check(ourCommand(mine, specOf(Agent::Codex)) == "\"C:/Program Files/NotNow Shell/NotNowAgent.exe\" --hook idle --agent codex",
              "Test connection runs our command exactly as the agent's file has it");
        Json anti = Json::object();
        install(anti, "C:\\n\\NotNowAgent.exe", specOf(Agent::Antigravity));
        check(ourCommand(anti, specOf(Agent::Antigravity)).find("--agent antigravity") != std::string::npos, "our command is found in the Antigravity layout too");
        Json other;
        parse(user, other);
        check(ourCommand(other, specOf(Agent::Claude)).empty(), "someone else's hook is never taken for ours");
        Json event;
        check(parse(testEvent(), event) && isTestSession(eventInfo(event, specOf(Agent::Claude)).session) && !isTestSession("abc"),
              "the test event carries the test session, which never becomes a record");
        unsigned long long minute = 600000000ull, t0 = 1000 * minute;
        check(agoText(t0, t0 + 30 * 10000000ull, true) == L"только что" && agoText(t0, t0 + 2 * minute, true) == L"2 мин назад" &&
                  agoText(t0, t0 + 125 * minute, true) == L"2 ч назад" && agoText(t0, t0 + 3 * 1440 * minute, true) == L"3 дн. назад" &&
                  agoText(t0, t0 + 2 * minute, false) == L"2 min ago" && agoText(t0, t0, false) == L"just now",
              "the last signal reads as minutes, hours or days ago");
        std::vector<Record> order(3);
        order[0].state = State::Idle, order[0].time = 9;
        order[1].state = State::Idle, order[1].quiet = true, order[1].time = 1;
        order[2].state = State::Done, order[2].time = 2;
        sortForCard(order);
        check(order[0].state == State::Done && order[1].quiet && !order[2].quiet, "the card order: done, then long silent, then waiting for a task");
    }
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
    // Connecting in a fake user folder (NOTNOW_AGENTS_HOME / NOTNOW_AGENTS_DATA): the real agents' settings are never touched;
    // a fresh connection forgets the old "last signal"; disconnecting keeps the other settings and the copy.
    {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        std::wstring root = std::wstring(temp) + L"nn-agents-unit-" + std::to_wstring(GetCurrentProcessId());
        std::wstring home = root + L"\\home", data = root + L"\\data";
        CreateDirectoryW(root.c_str(), nullptr);
        CreateDirectoryW(home.c_str(), nullptr);
        CreateDirectoryW((home + L"\\.claude").c_str(), nullptr);
        SetEnvironmentVariableW(L"NOTNOW_AGENTS_HOME", home.c_str());
        SetEnvironmentVariableW(L"NOTNOW_AGENTS_DATA", data.c_str());
        auto settings = home + L"\\.claude\\settings.json";
        HANDLE f = CreateFileW(settings.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        const char* mineText = "{\"model\": \"opus\"}";
        DWORD put = 0;
        WriteFile(f, mineText, (DWORD)strlen(mineText), &put, nullptr);
        CloseHandle(f);
        std::wstring self = root + L"\\NotNowAgent.exe"; // an empty file stands in for the hook program (ours are found by its name)
        CloseHandle(CreateFileW(self.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
        check(agentfiles::hooksFile(Agent::Claude) == settings && agentfiles::present(Agent::Claude) && !agentfiles::present(Agent::Codex),
              "the fake user folder replaces the real one");
        agentfiles::markSeen("claude");
        check(agentfiles::lastSignal("claude") != 0, "a hook event leaves the agent's last signal");
        check(agentfiles::connect(Agent::Claude, true, self) && agentfiles::connected(Agent::Claude) && agentfiles::lastSignal("claude") == 0,
              "a fresh connection waits for its own first signal");
        agentfiles::markSeen("claude");
        check(agentfiles::connect(Agent::Claude, true, self) && agentfiles::lastSignal("claude") != 0, "connecting again keeps the signal");
        check(agentfiles::connect(Agent::Claude, false, self) && !agentfiles::connected(Agent::Claude) &&
                  agentfiles::readBytes(settings).find("\"model\": \"opus\"") != std::string::npos &&
                  GetFileAttributesW((settings + L".notnow-backup").c_str()) != INVALID_FILE_ATTRIBUTES,
              "disconnecting keeps the other settings and the copy");
        check(agentfiles::recordsFolder() == data + L"\\agents", "session records follow the fake data folder");
        SetEnvironmentVariableW(L"NOTNOW_AGENTS_HOME", nullptr);
        SetEnvironmentVariableW(L"NOTNOW_AGENTS_DATA", nullptr);
        for (auto file : {settings, settings + L".notnow-backup", data + L"\\agents\\seen\\claude", self}) DeleteFileW(file.c_str());
        for (auto dir : {data + L"\\agents\\seen", data + L"\\agents", data, home + L"\\.claude", home, root}) RemoveDirectoryW(dir.c_str());
    }
}
