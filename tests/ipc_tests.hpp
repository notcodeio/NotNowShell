#pragma once
// Pure checks for the IPC command language (src/ipc_protocol.hpp). No window, no pipe.
#include "../src/ipc_protocol.hpp"

template <class Check> void runIpcTests(Check check) {
    using namespace ipc;
    check(Workspace == 100 && MoveWorkspace == 200 && FocusLeft == 30 && SwapLeft == 34 && Quit == 300 && ToggleTile == 2 &&
              Scratchpad2 == 51 && LayoutGrid == 21,
          "command numbers stay the ones the shell already uses");

    auto workspace = parseCommandLine({"workspace", "3"});
    check(workspace.kind == Kind::Shell && workspace.command == Workspace + 2 && workspace.relative == 0, "workspace 3");
    auto round = parseJson(encodeRequest(workspace));
    check(round.kind == Kind::Shell && round.command == Workspace + 2 && round.relative == 0, "workspace 3 survives a trip through json");

    auto next = parseCommandText("Workspace Next");
    check(next.kind == Kind::Shell && next.command == Workspace && next.relative == 1, "workspace next, any case");
    auto prev = parseCommandLine({"-t", "workspace", "prev"});
    check(prev.kind == Kind::Shell && prev.command == Workspace && prev.relative == -1, "-t workspace prev");

    auto move = parseCommandLine({"move", "window", "left"});
    check(move.kind == Kind::Shell && move.command == SwapLeft, "move window left is a swap");
    check(parseCommandText("move right").command == SwapRight, "move right");
    check(parseCommandText("move container up").command == SwapUp, "move container up");
    auto moved = parseCommandText("move to workspace 2");
    check(moved.kind == Kind::Shell && moved.command == MoveWorkspace + 1 && moved.relative == 0, "move to workspace 2");
    auto moveNext = parseCommandText("move workspace next");
    check(moveNext.command == MoveWorkspace && moveNext.relative == 1, "move workspace next");

    check(parseCommandText("focus left").command == FocusLeft, "focus left");
    check(parseCommandText("focus window down").command == FocusDown, "focus window down");
    check(parseCommandText("focus next").command == FocusNext && parseCommandText("focus previous").command == FocusPrevious,
          "focus next and previous");

    check(parseCommandText("layout grid").command == LayoutGrid, "layout grid");
    check(parseCommandText("layout next").command == NextLayout, "layout next");
    check(parseCommandText("layout save").command == SaveTilingLayout && parseCommandText("layout restore").command == RestoreTilingLayout,
          "layout save and restore");
    check(parseCommandText("float").command == ToggleFloat, "float");
    check(parseCommandText("tile").command == ToggleTile && parseCommandText("tile off").command == DisableTiling &&
              parseCommandText("tile retry").command == RetryTiling,
          "tile, tile off, tile retry");
    check(parseCommandText("pin").command == TogglePin, "pin");
    check(parseCommandText("scratchpad").command == Scratchpad && parseCommandText("scratchpad 2").command == Scratchpad2 &&
              parseCommandText("scratchpad 3").command == Scratchpad3,
          "scratchpads 1, 2 and 3");
    check(parseCommandText("grow").command == GrowMaster && parseCommandText("shrink").command == ShrinkMaster, "grow and shrink");
    check(parseCommandText("minimize").command == MinimizeManaged && parseCommandText("undo").command == UndoTiling, "minimize and undo");
    check(parseCommandText("group join").command == GroupJoin && parseCommandText("group dissolve").command == GroupDissolve,
          "group commands");
    check(parseCommandText("reload").command == ReloadConfig && parseCommandText("quit").command == Quit && parseCommandText("exit").command == Quit,
          "reload and quit");
    check(parseCommandText("settings").command == ShowSettings && parseCommandText("launcher").command == Launch &&
              parseCommandText("files").command == OpenFiles && parseCommandText("sound").command == OpenSound &&
              parseCommandText("network").command == OpenNetwork && parseCommandText("power").command == OpenPower,
          "the shell windows open through the same commands as the hotkeys");

    auto program = parseCommandLine({"exec", "C:\\Program Files\\wt.exe", "-d", "C:\\work"});
    check(program.kind == Kind::Exec && program.exec == "\"C:\\\\Program Files\\\\wt.exe\" -d C:\\work", "exec keeps a path that contains spaces");
    auto again = parseJson(encodeRequest(program));
    check(again.kind == Kind::Exec && again.exec == program.exec, "exec survives a trip through json");

    auto tree = parseCommandLine({"-t", "get_tree"});
    check(tree.kind == Kind::Query && tree.query == "tree", "sway-style -t get_tree");
    check(parseCommandText("get_windows").query == "windows" && parseCommandText("get_workspaces").query == "workspaces" &&
              parseCommandText("get_monitors").query == "monitors" && parseCommandText("get_version").query == "version" &&
              parseCommandText("get_binds").query == "binds" && parseCommandText("ping").query == "ping",
          "queries");

    auto sub = parseCommandText("subscribe window,workspace");
    check(sub.kind == Kind::Subscribe && (sub.events & EvWindow) && (sub.events & EvWorkspace) && !(sub.events & EvConfig),
          "subscribe takes a comma list");
    check(parseCommandText("subscribe").events == EvAll, "subscribe with no names listens to everything");
    check(parseCommandText("subscribe output").events == EvMonitor, "output is the monitor event");
    auto subRound = parseJson(encodeRequest(sub));
    check(subRound.kind == Kind::Subscribe && subRound.events == sub.events, "subscribe survives a trip through json");

    auto structured = parseJson("{\"command\":\"workspace\",\"args\":[3]}");
    check(structured.kind == Kind::Shell && structured.command == Workspace + 2, "a json number is a workspace");
    auto structuredExec = parseJson("{\"ipc\":1,\"command\":\"exec\",\"args\":[\"notepad.exe\"]}");
    check(structuredExec.kind == Kind::Exec && structuredExec.exec == "notepad.exe", "structured exec");
    auto structuredSub = parseJson("{\"command\":\"subscribe\",\"events\":[\"config\",\"binding\"]}");
    check(structuredSub.kind == Kind::Subscribe && structuredSub.events == (EvConfig | EvBinding), "structured subscribe");

    check(parseCommandText("").kind == Kind::Error, "an empty command is an error");
    check(parseCommandText("workspace").kind == Kind::Error, "workspace needs a number");
    check(parseCommandText("workspace 0").kind == Kind::Error && parseCommandText("workspace 12").kind == Kind::Error,
          "workspace is 1 to 9");
    check(parseCommandText("move sideways").kind == Kind::Error, "unknown direction");
    check(parseCommandText("nope").kind == Kind::Error, "unknown command");
    check(parseCommandText("focus next please").kind == Kind::Error, "extra words");
    check(parseCommandText("exec").kind == Kind::Error, "exec needs a program");
    check(parseJson("{").kind == Kind::Error && parseJson("[]").kind == Kind::Error && parseJson("{\"args\":[]}").kind == Kind::Error,
          "bad json is refused");
    check(parseJson("{\"command\":\"workspace\",\"args\":[\"3\"],\"extra\":true}").command == Workspace + 2,
          "unknown json fields are ignored");
    auto escaped = errorJson("say \"hi\"\\");
    check(escaped.find("say \\\"hi\\\"\\\\") != std::string::npos && escaped.find("\"success\":false") != std::string::npos,
          "errors are json strings");
    check(parseJson("{\"command\":\"say \\\"hi\\\"\"}").kind == Kind::Error, "a decoded quote does not break out of json");
    auto decoded = parseJson("{\"command\":\"\\u0041\"}");
    check(decoded.kind == Kind::Error && decoded.error.find("unknown command") != std::string::npos, "unicode escapes decode (A is not a command)");
    check(std::string(helpText()).find("get_tree") != std::string::npos && std::string(helpText()).find("subscribe") != std::string::npos,
          "help mentions queries and subscribe");

    auto binds = parseBindLines(
        "; comment\n"
        "\n"
        "Mod+Shift+Return=wt.exe\n"
        "Mod+Alt+3=msg workspace 3\n"
        "Mod+Alt+X=msg no-such\n"
        "Mod+Alt+Q=msg subscribe window\n"
        "Mod+Alt+E=msg exec \"C:\\\\Program Files\\\\wt.exe\"\n"
        "Off=\n"
        "# skipped\n");
    check(binds.size() == 5, "empty, comments and a blank command are not binds");
    check(!binds[0].ipc && binds[0].request.kind == Kind::Exec && binds[0].request.exec == "wt.exe" && binds[0].chord == "Mod+Shift+Return",
          "a bind without msg starts a program");
    check(binds[1].ipc && binds[1].request.kind == Kind::Shell && binds[1].request.command == Workspace + 2,
          "a bind that starts with msg is an ipc command");
    check(binds[2].request.kind == Kind::Error && binds[3].request.kind == Kind::Error, "a bad msg bind and a subscribe bind are refused");
    check(binds[4].ipc && binds[4].request.kind == Kind::Exec && binds[4].request.exec.find("Program Files") != std::string::npos,
          "msg exec in a bind keeps the path");

    auto quoted = tokenize("exec \"C:\\\\Program Files\\\\wt.exe\" -d x");
    check(quoted.size() == 4 && quoted[1] == "C:\\Program Files\\wt.exe" && quoted[3] == "x", "quotes keep a path, backslashes stay");
    check(tokenize("exec \"unterminated").empty(), "an open quote is not a command");
    check(windowsCommand(SwapLeft) && windowsCommand(Workspace + 4) && !windowsCommand(Quit) && !windowsCommand(ShowSettings),
          "window commands are the ones the tiler runs; quit and settings are the core's");
}
