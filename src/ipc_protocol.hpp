#pragma once
// Commands, queries and events for the local IPC pipe (docs/IPC.md).
// No Win32 here: the same rules are unit-tested on their own (tests/ipc_protocol_main.cpp).
// Command numbers are the Command enum in common.hpp. ipc_server.hpp static_asserts that they still match.
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ipc {
inline constexpr int Launch = 1;
inline constexpr int ToggleTile = 2;
inline constexpr int ToggleFloat = 3;
inline constexpr int FocusNext = 4;
inline constexpr int FocusPrevious = 5;
inline constexpr int NextLayout = 6;
inline constexpr int GrowMaster = 7;
inline constexpr int ShrinkMaster = 8;
inline constexpr int ShowSettings = 9;
inline constexpr int ReloadConfig = 10;
inline constexpr int OpenFiles = 11;
inline constexpr int OpenSound = 12;
inline constexpr int OpenNetwork = 13;
inline constexpr int OpenPower = 14;
inline constexpr int LayoutMaster = 20;
inline constexpr int LayoutGrid = 21;
inline constexpr int LayoutColumns = 22;
inline constexpr int LayoutMonocle = 23;
inline constexpr int LayoutSmart = 24;
inline constexpr int LayoutRibbon = 25;
inline constexpr int LayoutGroups = 26;
inline constexpr int FocusLeft = 30;
inline constexpr int FocusRight = 31;
inline constexpr int FocusUp = 32;
inline constexpr int FocusDown = 33;
inline constexpr int SwapLeft = 34;
inline constexpr int SwapRight = 35;
inline constexpr int SwapUp = 36;
inline constexpr int SwapDown = 37;
inline constexpr int UndoTiling = 38;
inline constexpr int RetryTiling = 39;
inline constexpr int SaveTilingLayout = 40;
inline constexpr int RestoreTilingLayout = 41;
inline constexpr int MinimizeManaged = 42;
inline constexpr int GroupBegin = 43;
inline constexpr int GroupJoin = 44;
inline constexpr int GroupLeave = 45;
inline constexpr int GroupDissolve = 46;
inline constexpr int GroupPrevious = 47;
inline constexpr int GroupNext = 48;
inline constexpr int GroupSelect = 49;
inline constexpr int Scratchpad = 50;
inline constexpr int Scratchpad2 = 51;
inline constexpr int Scratchpad3 = 52;
inline constexpr int TogglePin = 53;
inline constexpr int DisableTiling = 55;
inline constexpr int Workspace = 100;
inline constexpr int MoveWorkspace = 200;
inline constexpr int Quit = 300;

// Hotkey ids for [binds]. Unbind walks 1..255, and the tiling chords already use 2..55, 100..108 and 200..208.
inline constexpr int ScriptBindFirst = 160;
inline constexpr int ScriptBindMax = 40;

inline constexpr unsigned EvWindow = 1u << 0;
inline constexpr unsigned EvWorkspace = 1u << 1;
inline constexpr unsigned EvMonitor = 1u << 2;
inline constexpr unsigned EvConfig = 1u << 3;
inline constexpr unsigned EvBinding = 1u << 4;
inline constexpr unsigned EvAll = EvWindow | EvWorkspace | EvMonitor | EvConfig | EvBinding;

inline constexpr int SnapTree = 1;
inline constexpr int SnapWindows = 2;
inline constexpr int SnapWorkspaces = 3;
inline constexpr int SnapMonitors = 4;
inline constexpr int SnapBinds = 5;

inline constexpr int IpcVersion = 1;
inline constexpr size_t MaxMessage = 65536;

enum class Kind { Shell, Exec, Query, Subscribe, Help, Error };

struct Request {
    Kind kind = Kind::Error;
    int command = 0;
    int relative = 0; // workspace / move workspace: +1 next, -1 previous. command is the base (Workspace or MoveWorkspace).
    std::string exec;
    std::string query; // tree, windows, workspaces, monitors, version, binds, ping
    unsigned events = 0;
    std::string line; // the command line, for a round trip onto the pipe
    std::string error;
};

inline bool windowsCommand(int command) {
    if (command == ToggleTile || command == ToggleFloat || command == FocusNext || command == FocusPrevious ||
        command == NextLayout || command == GrowMaster || command == ShrinkMaster || command == DisableTiling ||
        command == TogglePin || command == MinimizeManaged || command == UndoTiling || command == RetryTiling ||
        command == SaveTilingLayout || command == RestoreTilingLayout)
        return true;
    if (command >= LayoutMaster && command <= LayoutGroups) return true;
    if (command >= FocusLeft && command <= SwapDown) return true;
    if (command >= GroupBegin && command <= GroupSelect) return true;
    if (command >= Scratchpad && command <= Scratchpad3) return true;
    if (command >= Workspace && command < Workspace + 9) return true;
    if (command >= MoveWorkspace && command < MoveWorkspace + 9) return true;
    return false;
}

inline void appendUtf8(std::string& out, uint32_t code) {
    if (code < 0x80) out.push_back((char)code);
    else if (code < 0x800) {
        out.push_back((char)(0xC0 | (code >> 6)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
        out.push_back((char)(0xE0 | (code >> 12)));
        out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (code >> 18)));
        out.push_back((char)(0x80 | ((code >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
}

inline void appendJsonString(std::string& out, std::string_view text) {
    out.push_back('"');
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else
                    out.push_back((char)c);
        }
    }
    out.push_back('"');
}

inline std::string okJson() { return "{\"ipc\":1,\"success\":true}"; }

inline std::string errorJson(std::string_view message) {
    std::string json = "{\"ipc\":1,\"success\":false,\"error\":";
    appendJsonString(json, message);
    json += "}";
    return json;
}

inline std::string lowerAscii(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return text;
}

inline std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace((unsigned char)text.front())) text.remove_prefix(1);
    while (!text.empty() && std::isspace((unsigned char)text.back())) text.remove_suffix(1);
    return text;
}

// Words split on whitespace. Inside quotes, \\ and \" are escapes; a backslash elsewhere stays a backslash,
// so a Windows path is not eaten.
inline std::vector<std::string> tokenize(std::string_view text) {
    std::vector<std::string> words;
    std::string word;
    bool any = false, quoted = false;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (quoted) {
            if (c == '\\' && i + 1 < text.size() && (text[i + 1] == '\\' || text[i + 1] == '"')) {
                word.push_back(text[++i]);
                any = true;
            } else if (c == '"')
                quoted = false;
            else {
                word.push_back(c);
                any = true;
            }
            continue;
        }
        if (c == '"') {
            quoted = true;
            any = true;
            continue;
        }
        if (std::isspace((unsigned char)c)) {
            if (any) words.push_back(std::move(word));
            word.clear();
            any = false;
            continue;
        }
        word.push_back(c);
        any = true;
    }
    if (quoted) return {};
    if (any) words.push_back(std::move(word));
    return words;
}

inline std::string joinQuoted(const std::vector<std::string>& words) {
    std::string line;
    for (const auto& word : words) {
        if (!line.empty()) line.push_back(' ');
        if (word.empty() || word.find_first_of(" \t\"") != std::string::npos) {
            line.push_back('"');
            for (char c : word) {
                if (c == '"' || c == '\\') line.push_back('\\');
                line.push_back(c);
            }
            line.push_back('"');
        } else
            line += word;
    }
    return line;
}

inline unsigned eventBit(std::string_view name) {
    name = trim(name);
    if (name == "window") return EvWindow;
    if (name == "workspace") return EvWorkspace;
    if (name == "monitor" || name == "output") return EvMonitor;
    if (name == "config") return EvConfig;
    if (name == "binding") return EvBinding;
    if (name == "all" || name == "*") return EvAll;
    return 0;
}

inline std::string eventNameList(unsigned mask) {
    std::string line = "subscribe";
    const std::pair<unsigned, const char*> names[] = {{EvWindow, "window"}, {EvWorkspace, "workspace"}, {EvMonitor, "monitor"},
                                                      {EvConfig, "config"},  {EvBinding, "binding"}};
    if ((mask & EvAll) == EvAll) return line;
    for (const auto& name : names)
        if (mask & name.first) {
            line.push_back(' ');
            line += name.second;
        }
    return line;
}

inline Request fail(std::string message) {
    Request request;
    request.kind = Kind::Error;
    request.error = std::move(message);
    return request;
}

inline bool workspaceNumber(std::string_view word, int& index) {
    if (word.size() != 1 || word[0] < '1' || word[0] > '9') return false;
    index = word[0] - '1';
    return true;
}

inline bool direction(std::string_view word, bool swap, int& command) {
    if (word == "left") command = swap ? SwapLeft : FocusLeft;
    else if (word == "right") command = swap ? SwapRight : FocusRight;
    else if (word == "up") command = swap ? SwapUp : FocusUp;
    else if (word == "down") command = swap ? SwapDown : FocusDown;
    else
        return false;
    return true;
}

inline bool layoutCommand(std::string_view word, int& command) {
    if (word == "next" || word == "toggle" || word == "cycle") command = NextLayout;
    else if (word == "master") command = LayoutMaster;
    else if (word == "grid") command = LayoutGrid;
    else if (word == "columns") command = LayoutColumns;
    else if (word == "monocle") command = LayoutMonocle;
    else if (word == "smart") command = LayoutSmart;
    else if (word == "ribbon") command = LayoutRibbon;
    else if (word == "groups") command = LayoutGroups;
    else if (word == "save") command = SaveTilingLayout;
    else if (word == "restore") command = RestoreTilingLayout;
    else
        return false;
    return true;
}

inline Request parseCommandLine(const std::vector<std::string>& wordsIn) {
    if (wordsIn.empty()) return fail("missing command");
    if (wordsIn[0] == "-t" || wordsIn[0] == "--type") {
        if (wordsIn.size() < 2) return fail("missing command after -t");
        std::vector<std::string> rest;
        rest.push_back(lowerAscii(wordsIn[1]));
        for (size_t i = 2; i < wordsIn.size(); ++i) rest.push_back(wordsIn[i]);
        return parseCommandLine(rest);
    }
    std::vector<std::string> words = wordsIn;
    words[0] = lowerAscii(words[0]);
    Request request;
    request.line = joinQuoted(words);
    const std::string& verb = words[0];
    size_t i = 1;
    auto need = [&](std::string_view what) -> bool {
        if (i < words.size()) return true;
        request = fail(std::string("missing ") + std::string(what));
        return false;
    };
    auto done = [&]() -> bool {
        if (i == words.size()) return true;
        request = fail("unexpected extra words");
        return false;
    };
    auto takeWord = [&]() {
        auto word = lowerAscii(words[i++]);
        return word;
    };

    if (verb == "help" || verb == "--help" || verb == "-h") {
        if (!done()) return request;
        request.kind = Kind::Help;
        return request;
    }
    if (verb == "ping") {
        if (!done()) return request;
        request.kind = Kind::Query;
        request.query = "ping";
        return request;
    }
    if (verb == "get_tree" || verb == "get_windows" || verb == "get_workspaces" || verb == "get_monitors" || verb == "get_version" ||
        verb == "get_binds") {
        if (!done()) return request;
        request.kind = Kind::Query;
        request.query = verb.substr(4); // drop "get_"
        if (verb == "get_version") request.query = "version";
        return request;
    }
    if (verb == "subscribe") {
        request.kind = Kind::Subscribe;
        if (i == words.size()) {
            request.events = EvAll;
            request.line = "subscribe";
            return request;
        }
        for (; i < words.size(); ++i) {
            unsigned bit = eventBit(lowerAscii(words[i]));
            if (!bit && words[i].find(',') != std::string::npos) {
                size_t p = 0;
                auto list = lowerAscii(words[i]);
                while (p <= list.size()) {
                    auto comma = list.find(',', p);
                    auto part = list.substr(p, comma == std::string::npos ? std::string::npos : comma - p);
                    bit = eventBit(part);
                    if (!bit) return fail("unknown event: " + part);
                    request.events |= bit;
                    if (comma == std::string::npos) break;
                    p = comma + 1;
                }
                continue;
            }
            if (!bit) return fail("unknown event: " + words[i]);
            request.events |= bit;
        }
        request.line = eventNameList(request.events);
        return request;
    }
    if (verb == "exec" || verb == "run") {
        if (!need("program")) return request;
        request.kind = Kind::Exec;
        request.exec = joinQuoted(std::vector<std::string>(words.begin() + (std::ptrdiff_t)i, words.end()));
        if (request.exec.empty() || request.exec.size() > 32768) return fail("missing program");
        return request;
    }
    if (verb == "workspace" || verb == "workspace_next" || verb == "workspace_prev") {
        int index = 0;
        if (verb != "workspace") {
            request.relative = verb == "workspace_next" ? 1 : -1;
        } else {
            if (!need("workspace number")) return request;
            auto word = takeWord();
            if (word == "next") request.relative = 1;
            else if (word == "prev" || word == "previous") request.relative = -1;
            else if (!workspaceNumber(word, index)) return fail("workspace is a number from 1 to 9, or next, or prev");
        }
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = request.relative ? Workspace : Workspace + index;
        return request;
    }
    if (verb == "move") {
        if (!need("direction or workspace")) return request;
        auto word = takeWord();
        if (word == "window" || word == "container") {
            if (!need("direction")) return request;
            word = takeWord();
        }
        if (word == "to") {
            if (!need("workspace")) return request;
            word = takeWord();
        }
        if (word == "workspace" || word == "to") {
            if (word == "to") {
                if (!need("workspace")) return request;
                word = takeWord();
            }
            if (!need("workspace number")) return request;
            word = takeWord();
            int index = 0;
            if (word == "next") request.relative = 1;
            else if (word == "prev" || word == "previous") request.relative = -1;
            else if (!workspaceNumber(word, index)) return fail("workspace is a number from 1 to 9, or next, or prev");
            if (!done()) return request;
            request.kind = Kind::Shell;
            request.command = request.relative ? MoveWorkspace : MoveWorkspace + index;
            return request;
        }
        int command = 0;
        if (!direction(word, true, command) || !done()) return direction(word, true, command) ? request : fail("move left, right, up, down, or workspace N");
        request.kind = Kind::Shell;
        request.command = command;
        return request;
    }
    if (verb == "focus") {
        if (!need("direction")) return request;
        auto word = takeWord();
        if (word == "window") {
            if (!need("direction")) return request;
            word = takeWord();
        }
        int command = 0;
        if (word == "next") command = FocusNext;
        else if (word == "prev" || word == "previous") command = FocusPrevious;
        else if (!direction(word, false, command)) return fail("focus left, right, up, down, next or prev");
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = command;
        return request;
    }
    if (verb == "layout") {
        if (!need("layout name")) return request;
        int command = 0;
        if (!layoutCommand(takeWord(), command) || !done()) return fail("layout master, grid, columns, monocle, smart, ribbon, groups, next, save or restore");
        request.kind = Kind::Shell;
        request.command = command;
        return request;
    }
    if (verb == "float" || verb == "toggle_float") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = ToggleFloat;
        return request;
    }
    if (verb == "tile" || verb == "tiling") {
        int command = ToggleTile;
        if (i < words.size()) {
            auto word = takeWord();
            if (word == "off" || word == "disable") command = DisableTiling;
            else if (word == "toggle" || word == "on") command = ToggleTile;
            else if (word == "retry") command = RetryTiling;
            else
                return fail("tile, tile off, or tile retry");
        }
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = command;
        return request;
    }
    if (verb == "pin" || verb == "toggle_pin") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = TogglePin;
        return request;
    }
    if (verb == "scratchpad") {
        int which = 0;
        if (i < words.size()) {
            auto word = takeWord();
            if (word == "1") which = 0;
            else if (word == "2") which = 1;
            else if (word == "3") which = 2;
            else
                return fail("scratchpad is 1, 2 or 3");
        }
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = Scratchpad + which;
        return request;
    }
    if (verb == "grow" || verb == "grow_master") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = GrowMaster;
        return request;
    }
    if (verb == "shrink" || verb == "shrink_master") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = ShrinkMaster;
        return request;
    }
    if (verb == "minimize") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = MinimizeManaged;
        return request;
    }
    if (verb == "undo") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = UndoTiling;
        return request;
    }
    if (verb == "group") {
        if (!need("group action")) return request;
        auto word = takeWord();
        int command = 0;
        if (word == "begin" || word == "start") command = GroupBegin;
        else if (word == "join") command = GroupJoin;
        else if (word == "leave") command = GroupLeave;
        else if (word == "dissolve" || word == "close") command = GroupDissolve;
        else if (word == "prev" || word == "previous") command = GroupPrevious;
        else if (word == "next") command = GroupNext;
        else if (word == "select") command = GroupSelect;
        else
            return fail("group begin, join, leave, dissolve, next, prev or select");
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = command;
        return request;
    }
    if (verb == "reload") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = ReloadConfig;
        return request;
    }
    if (verb == "quit" || verb == "exit") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = Quit;
        return request;
    }
    if (verb == "settings") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = ShowSettings;
        return request;
    }
    if (verb == "launcher") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = Launch;
        return request;
    }
    if (verb == "files") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = OpenFiles;
        return request;
    }
    if (verb == "sound" || verb == "mixer") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = OpenSound;
        return request;
    }
    if (verb == "network") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = OpenNetwork;
        return request;
    }
    if (verb == "power") {
        if (!done()) return request;
        request.kind = Kind::Shell;
        request.command = OpenPower;
        return request;
    }
    return fail("unknown command: " + verb);
}

inline Request parseCommandText(std::string_view text) {
    auto words = tokenize(text);
    if (words.empty() && trim(text).size()) return fail("could not read the command (an unclosed quote?)");
    return parseCommandLine(words);
}

struct JsonValue {
    enum class Type { Bad, Null, String, Number, Bool, Array, Object } type = Type::Bad;
    std::string text;
    bool flag = false;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> fields;
    const JsonValue* field(std::string_view key) const {
        for (const auto& item : fields)
            if (item.first == key) return &item.second;
        return nullptr;
    }
};

inline bool parseJsonValue(std::string_view in, size_t& i, JsonValue& out, int depth, std::string& error);

inline void skipSpace(std::string_view in, size_t& i) {
    while (i < in.size() && std::isspace((unsigned char)in[i])) ++i;
}

inline bool parseJsonString(std::string_view in, size_t& i, std::string& out, std::string& error) {
    if (i >= in.size() || in[i] != '"') {
        error = "expected a string";
        return false;
    }
    ++i;
    out.clear();
    while (i < in.size()) {
        unsigned char c = (unsigned char)in[i++];
        if (c == '"') return true;
        if (c == '\\') {
            if (i >= in.size()) break;
            char e = in[i++];
            switch (e) {
                case '"':
                case '\\':
                case '/': out.push_back(e); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 > in.size()) {
                        error = "bad unicode escape";
                        return false;
                    }
                    uint32_t code = 0;
                    for (int n = 0; n < 4; ++n) {
                        char h = in[i++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= (uint32_t)(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= (uint32_t)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= (uint32_t)(h - 'A' + 10);
                        else {
                            error = "bad unicode escape";
                            return false;
                        }
                    }
                    if (code >= 0xD800 && code <= 0xDBFF) {
                        if (i + 6 <= in.size() && in[i] == '\\' && in[i + 1] == 'u') {
                            size_t save = i;
                            i += 2;
                            uint32_t low = 0;
                            bool ok = true;
                            for (int n = 0; n < 4; ++n) {
                                char h = in[i++];
                                low <<= 4;
                                if (h >= '0' && h <= '9') low |= (uint32_t)(h - '0');
                                else if (h >= 'a' && h <= 'f') low |= (uint32_t)(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') low |= (uint32_t)(h - 'A' + 10);
                                else ok = false;
                            }
                            if (ok && low >= 0xDC00 && low <= 0xDFFF) {
                                appendUtf8(out, 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00)));
                                break;
                            }
                            i = save;
                        }
                        error = "bad unicode escape";
                        return false;
                    }
                    if (code >= 0xDC00 && code <= 0xDFFF) {
                        error = "bad unicode escape";
                        return false;
                    }
                    appendUtf8(out, code);
                    break;
                }
                default: error = "bad escape"; return false;
            }
            continue;
        }
        if (c < 0x20) {
            error = "raw control character in a string";
            return false;
        }
        out.push_back((char)c);
    }
    error = "unclosed string";
    return false;
}

inline bool parseJsonValue(std::string_view in, size_t& i, JsonValue& out, int depth, std::string& error) {
    if (depth > 8) {
        error = "json is nested too deep";
        return false;
    }
    skipSpace(in, i);
    if (i >= in.size()) {
        error = "unexpected end of json";
        return false;
    }
    char c = in[i];
    if (c == '"') {
        out.type = JsonValue::Type::String;
        return parseJsonString(in, i, out.text, error);
    }
    if (c == '{') {
        out.type = JsonValue::Type::Object;
        ++i;
        skipSpace(in, i);
        if (i < in.size() && in[i] == '}') {
            ++i;
            return true;
        }
        while (i < in.size()) {
            std::string key;
            if (!parseJsonString(in, i, key, error)) return false;
            skipSpace(in, i);
            if (i >= in.size() || in[i] != ':') {
                error = "expected ':'";
                return false;
            }
            ++i;
            JsonValue child;
            if (!parseJsonValue(in, i, child, depth + 1, error)) return false;
            out.fields.emplace_back(std::move(key), std::move(child));
            skipSpace(in, i);
            if (i < in.size() && in[i] == ',') {
                ++i;
                continue;
            }
            if (i < in.size() && in[i] == '}') {
                ++i;
                return true;
            }
            error = "expected ',' or '}'";
            return false;
        }
        error = "unclosed object";
        return false;
    }
    if (c == '[') {
        out.type = JsonValue::Type::Array;
        ++i;
        skipSpace(in, i);
        if (i < in.size() && in[i] == ']') {
            ++i;
            return true;
        }
        while (i < in.size()) {
            JsonValue child;
            if (!parseJsonValue(in, i, child, depth + 1, error)) return false;
            out.array.push_back(std::move(child));
            skipSpace(in, i);
            if (i < in.size() && in[i] == ',') {
                ++i;
                continue;
            }
            if (i < in.size() && in[i] == ']') {
                ++i;
                return true;
            }
            error = "expected ',' or ']'";
            return false;
        }
        error = "unclosed array";
        return false;
    }
    if (c == 't' || c == 'f' || c == 'n') {
        std::string_view word = c == 't' ? "true" : c == 'f' ? "false" : "null";
        if (in.substr(i, word.size()) != word) {
            error = "bad json literal";
            return false;
        }
        i += word.size();
        if (c == 'n') out.type = JsonValue::Type::Null;
        else {
            out.type = JsonValue::Type::Bool;
            out.flag = c == 't';
        }
        return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        size_t start = i++;
        while (i < in.size() && (std::isdigit((unsigned char)in[i]) || in[i] == '.' || in[i] == 'e' || in[i] == 'E' || in[i] == '+' || in[i] == '-'))
            ++i;
        out.type = JsonValue::Type::Number;
        out.text = std::string(in.substr(start, i - start));
        return true;
    }
    error = "unexpected json";
    return false;
}

inline std::string jsonScalar(const JsonValue& value) {
    if (value.type == JsonValue::Type::String || value.type == JsonValue::Type::Number) return value.text;
    return {};
}

inline Request parseJson(std::string_view text) {
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        text.remove_prefix(3);
    if (text.size() > MaxMessage) return fail("message is too long");
    size_t i = 0;
    JsonValue root;
    std::string error;
    if (!parseJsonValue(text, i, root, 0, error)) return fail(error.empty() ? "bad json" : error);
    skipSpace(text, i);
    if (i != text.size()) return fail("trailing data after json");
    if (root.type != JsonValue::Type::Object) return fail("expected a json object");
    auto* command = root.field("command");
    if (!command || (command->type != JsonValue::Type::String && command->type != JsonValue::Type::Number))
        return fail("missing command");
    std::string verb = jsonScalar(*command);
    std::vector<std::string> words;
    auto* args = root.field("args");
    auto* events = root.field("events");
    if (args || events) {
        if (verb.find_first_of(" \t") != std::string::npos) return fail("command must be one word when args or events is set");
        words.push_back(verb);
        if (args) {
            if (args->type != JsonValue::Type::Array) return fail("args must be an array");
            for (const auto& item : args->array) {
                if (item.type != JsonValue::Type::String && item.type != JsonValue::Type::Number)
                    return fail("args must be strings or numbers");
                words.push_back(jsonScalar(item));
            }
        }
        if (events) {
            if (lowerAscii(verb) != "subscribe") return fail("events is only for subscribe");
            if (events->type != JsonValue::Type::Array) return fail("events must be an array");
            for (const auto& item : events->array) {
                if (item.type != JsonValue::Type::String) return fail("events must be strings");
                words.push_back(item.text);
            }
        }
        return parseCommandLine(words);
    }
    return parseCommandText(verb);
}

inline std::string encodeRequest(const Request& request) {
    std::string json = "{\"ipc\":1,\"command\":";
    appendJsonString(json, request.line);
    json += "}";
    return json;
}

struct Bind {
    std::string chord;
    std::string command;
    bool ipc = false;
    Request request;
};

// One `chord=command` per line. A command that starts with "msg " is an IPC command; anything else is a program.
// Empty commands are skipped (the bind is off). At most ScriptBindMax entries are returned.
inline std::vector<Bind> parseBindLines(std::string_view text) {
    std::vector<Bind> binds;
    size_t p = 0;
    while (p <= text.size() && binds.size() < (size_t)ScriptBindMax) {
        auto end = text.find('\n', p);
        auto raw = text.substr(p, end == std::string_view::npos ? std::string_view::npos : end - p);
        p = end == std::string_view::npos ? text.size() + 1 : end + 1;
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
        raw = trim(raw);
        if (raw.empty() || raw.front() == ';' || raw.front() == '#') continue;
        auto eq = raw.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;
        auto chord = trim(raw.substr(0, eq));
        auto command = trim(raw.substr(eq + 1));
        if (chord.empty() || command.empty()) continue;
        Bind bind;
        bind.chord = std::string(chord);
        bind.command = std::string(command);
        auto head = lowerAscii(bind.command.substr(0, bind.command.size() < 4 ? bind.command.size() : 4));
        bool msg = (bind.command.size() >= 4 && (head == "msg " || head == "msg\t")) ||
                   (bind.command.size() == 3 && lowerAscii(bind.command) == "msg");
        if (msg) {
            auto rest = trim(std::string_view(bind.command).substr(3));
            bind.ipc = true;
            bind.request = parseCommandText(rest);
            if (bind.request.kind == Kind::Subscribe || bind.request.kind == Kind::Query || bind.request.kind == Kind::Help)
                bind.request = fail("a key cannot subscribe or query; run NotNow.exe msg for that");
        } else {
            bind.request.kind = Kind::Exec;
            bind.request.exec = bind.command;
            bind.request.line = "exec " + joinQuoted({bind.command});
            if (bind.command.size() > 32768) bind.request = fail("command is too long");
        }
        binds.push_back(std::move(bind));
    }
    return binds;
}

inline const char* helpText() {
    return
        "NotNow.exe msg <command>\n"
        "Talks to the running shell. Commands are the same ones the hotkeys use.\n"
        "\n"
        "  msg workspace 3              switch to workspace 3 (1-9, or next / prev)\n"
        "  msg move left                move the focused window left (right, up, down)\n"
        "  msg move workspace 2         move it to workspace 2\n"
        "  msg focus next               focus next (prev, left, right, up, down)\n"
        "  msg layout grid              master, grid, columns, monocle, smart, ribbon, groups, next\n"
        "  msg float                    float or tile the focused window\n"
        "  msg tile                     tiling on or off (tile off, tile retry)\n"
        "  msg pin                      pin or unpin the focused window\n"
        "  msg scratchpad               show or hide scratchpad 1 (or 2, 3)\n"
        "  msg grow / msg shrink        master width\n"
        "  msg exec notepad.exe         start a program (not through cmd.exe)\n"
        "  msg launcher / files / settings / sound / network / power\n"
        "  msg reload / msg quit\n"
        "\n"
        "  msg get_workspaces           JSON\n"
        "  msg get_windows\n"
        "  msg get_monitors\n"
        "  msg get_tree                 workspaces, windows and monitors\n"
        "  msg get_binds                key binds that are armed\n"
        "  msg get_version\n"
        "  msg ping\n"
        "  msg subscribe [window workspace monitor config binding]\n"
        "\n"
        "  msg -t get_tree              same queries, swaymsg-style\n"
        "  msg --json {\"command\":\"workspace\",\"args\":[\"3\"]}\n"
        "\n"
        "The pipe is \\\\.\\pipe\\NotNow.IPC, current user only. See docs/IPC.md.\n"
        "Exit 0: success. 1: the shell refused. 2: the shell is not running. 3: bad usage.\n";
}
} // namespace ipc
