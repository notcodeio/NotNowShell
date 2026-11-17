#pragma once
// Pure part of the AI agent status (the "agents" panel icon, tray_agents.hpp, and its hook program NotNowAgent.exe,
// src/agent.cpp). No Windows calls: unit-tested in tests/unit.cpp.
//
// How it works: Claude Code runs a command on its events ("hooks", listed in %USERPROFILE%\.claude\settings.json). We add
// one command per event, `NotNowAgent.exe --hook <state>`; it writes one small file per session into
// %LOCALAPPDATA%\NotNow\agents and the panel reads that folder. Nothing leaves the PC.
//
//  * a small JSON reader/writer that keeps every value it does not touch as it was written (strings and numbers stay raw
//    text), so merging our hooks into the user's settings changes nothing else but the indentation;
//  * install/uninstall of our hooks in that JSON (ours are found by the program name in the command);
//  * the session record file and what the icon shows.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>
#include "strings.hpp"
namespace agents {
// ---- JSON ---------------------------------------------------------------------------------------------------------------
struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    std::string raw;                                   // String: the escaped text between the quotes; Bool/Number/Null: the token
    std::vector<Json> items;                           // Array
    std::vector<std::pair<std::string, Json>> members; // Object: raw (escaped) keys in their order
    Json* find(const std::string& key) {
        for (auto& m : members)
            if (m.first == key) return &m.second;
        return nullptr;
    }
    const Json* find(const std::string& key) const {
        for (auto& m : members)
            if (m.first == key) return &m.second;
        return nullptr;
    }
    Json& at(const std::string& key, Type made) { // the member, created with type `made` when missing
        if (auto j = find(key)) return *j;
        Json j;
        j.type = made;
        members.push_back({key, j});
        return members.back().second;
    }
    static Json str(const std::string& unescaped);
    static Json object() {
        Json j;
        j.type = Object;
        return j;
    }
    static Json array() {
        Json j;
        j.type = Array;
        return j;
    }
};
inline std::string escape(const std::string& text) {
    std::string out;
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += (char)c;
        } else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) {
            static const char* hex = "0123456789abcdef";
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else out += (char)c;
    }
    return out;
}
inline Json Json::str(const std::string& unescaped) {
    Json j;
    j.type = String;
    j.raw = escape(unescaped);
    return j;
}
inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}
// The text of a raw (escaped) JSON string, in UTF-8.
inline std::string unescape(const std::string& raw) {
    std::string out;
    auto hex4 = [&](size_t at, uint32_t& v) {
        if (at + 4 > raw.size()) return false;
        v = 0;
        for (size_t k = at; k < at + 4; ++k) {
            char c = raw[k];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
            else return false;
        }
        return true;
    };
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        if (c != '\\' || i + 1 >= raw.size()) {
            out += c;
            continue;
        }
        char e = raw[++i];
        switch (e) {
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                uint32_t v = 0;
                if (!hex4(i + 1, v)) break;
                i += 4;
                if (v >= 0xD800 && v < 0xDC00 && i + 2 < raw.size() && raw[i + 1] == '\\' && raw[i + 2] == 'u') {
                    uint32_t low = 0;
                    if (hex4(i + 3, low) && low >= 0xDC00 && low < 0xE000) {
                        v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
                        i += 6;
                    }
                }
                appendUtf8(out, v);
                break;
            }
            case '"':
            case '\\':
            case '/': out += e; break;
            default: // not a JSON escape (a hand-written Windows path): keep it as it was
                out += '\\';
                out += e;
        }
    }
    return out;
}
namespace detail {
struct Reader {
    const std::string& s;
    size_t i = 0;
    int depth = 0;
    void space() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool string(std::string& raw) {
        if (i >= s.size() || s[i] != '"') return false;
        size_t start = ++i;
        while (i < s.size() && s[i] != '"') {
            if ((unsigned char)s[i] < 0x20) return false;
            i += s[i] == '\\' ? 2 : 1;
        }
        if (i >= s.size()) return false;
        raw = s.substr(start, i - start);
        ++i;
        return true;
    }
    bool value(Json& out) {
        if (++depth > 200) return false;
        space();
        if (i >= s.size()) return false;
        char c = s[i];
        bool ok = false;
        if (c == '{') {
            out.type = Json::Object;
            ++i;
            space();
            if (i < s.size() && s[i] == '}') {
                ++i;
                ok = true;
            } else
                while (true) {
                    space();
                    std::string key;
                    if (!string(key)) break;
                    space();
                    if (i >= s.size() || s[i] != ':') break;
                    ++i;
                    Json v;
                    if (!value(v)) break;
                    out.members.push_back({key, std::move(v)});
                    space();
                    if (i < s.size() && s[i] == ',') {
                        ++i;
                        continue;
                    }
                    if (i < s.size() && s[i] == '}') {
                        ++i;
                        ok = true;
                    }
                    break;
                }
        } else if (c == '[') {
            out.type = Json::Array;
            ++i;
            space();
            if (i < s.size() && s[i] == ']') {
                ++i;
                ok = true;
            } else
                while (true) {
                    Json v;
                    if (!value(v)) break;
                    out.items.push_back(std::move(v));
                    space();
                    if (i < s.size() && s[i] == ',') {
                        ++i;
                        continue;
                    }
                    if (i < s.size() && s[i] == ']') {
                        ++i;
                        ok = true;
                    }
                    break;
                }
        } else if (c == '"') {
            out.type = Json::String;
            ok = string(out.raw);
        } else {
            size_t start = i;
            while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '+' || s[i] == '.')) ++i;
            out.raw = s.substr(start, i - start);
            if (out.raw == "true" || out.raw == "false") out.type = Json::Bool, ok = true;
            else if (out.raw == "null") out.type = Json::Null, ok = true;
            else if (!out.raw.empty() && (out.raw[0] == '-' || isdigit((unsigned char)out.raw[0]))) out.type = Json::Number, ok = true;
        }
        --depth;
        return ok;
    }
};
inline void write(const Json& j, std::string& out, int indent) {
    auto pad = [&](int n) { out.append((size_t)n * 2, ' '); };
    switch (j.type) {
        case Json::String: out += '"' + j.raw + '"'; break;
        case Json::Array:
            if (j.items.empty()) {
                out += "[]";
                break;
            }
            out += "[\n";
            for (size_t k = 0; k < j.items.size(); ++k) {
                pad(indent + 1);
                write(j.items[k], out, indent + 1);
                out += k + 1 < j.items.size() ? ",\n" : "\n";
            }
            pad(indent);
            out += ']';
            break;
        case Json::Object:
            if (j.members.empty()) {
                out += "{}";
                break;
            }
            out += "{\n";
            for (size_t k = 0; k < j.members.size(); ++k) {
                pad(indent + 1);
                out += '"' + j.members[k].first + "\": ";
                write(j.members[k].second, out, indent + 1);
                out += k + 1 < j.members.size() ? ",\n" : "\n";
            }
            pad(indent);
            out += '}';
            break;
        default: out += j.raw;
    }
}
} // namespace detail
// Parses the whole text (a UTF-8 byte order mark is skipped); false on any error or trailing text.
inline bool parse(const std::string& text, Json& out) {
    std::string body = text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF
                           ? text.substr(3)
                           : text;
    detail::Reader r{body};
    out = Json{};
    if (!r.value(out)) return false;
    r.space();
    return r.i == body.size();
}
inline std::string dump(const Json& j) {
    std::string out;
    detail::write(j, out, 0);
    return out + "\n";
}
// The unescaped text of string member `key`, or "".
inline std::string text(const Json& object, const char* key) {
    auto j = object.find(key);
    return j && j->type == Json::String ? unescape(j->raw) : std::string();
}

// ---- Agents and their hooks ---------------------------------------------------------------------------------------------
// Each supported agent has a hooks file and a list of events. Our command per event is `NotNowAgent.exe --hook <state>`
// (plus `--agent <id>` for every agent but Claude Code, whose hooks were written before there were others).
//  * Claude Code: %USERPROFILE%\.claude\settings.json, {"hooks": {"<Event>": [{"hooks": [handler]}]}}.
//  * Codex: %USERPROFILE%\.codex\hooks.json, the same shape. Codex asks the user once to trust new hooks (its /hooks review).
//  * Antigravity (IDE, app and CLI): %USERPROFILE%\.gemini\config\hooks.json, {"<hook name>": {"<Event>": [...]}}: ours is one
//    named entry, "notnow-status". Tool events wrap handlers in {"matcher", "hooks"}, the others list handlers directly.
//    It has no "waiting for you" event, so its sessions only work and finish.
enum class Agent { Claude, Codex, Antigravity };
struct HookEvent {
    const char* event;
    const char* state;   // the state written; "end" removes the record
    bool matcher = false; // Antigravity: a tool event (handlers inside a matcher group)
};
struct AgentSpec {
    Agent agent;
    const char* id;   // `--agent` value and record field
    const char* name; // shown to the user
    std::vector<HookEvent> events;
    bool named = false; // Antigravity layout: one named entry instead of per-event lists under "hooks"
};
inline const std::vector<AgentSpec>& agentSpecs() {
    static const std::vector<AgentSpec> list = {
        {Agent::Claude, "claude", "Claude Code",
         {{"SessionStart", "idle"}, {"UserPromptSubmit", "working"}, {"PreToolUse", "working"}, {"PostToolUse", "working"},
          {"Notification", "waiting"}, {"Stop", "done"}, {"SubagentStop", "working"}, {"SessionEnd", "end"}}},
        {Agent::Codex, "codex", "Codex",
         {{"SessionStart", "idle"}, {"UserPromptSubmit", "working"}, {"PreToolUse", "working"}, {"PostToolUse", "working"},
          {"PermissionRequest", "waiting"}, {"Stop", "done"}, {"SessionEnd", "end"}}},
        {Agent::Antigravity, "antigravity", "Antigravity",
         {{"SessionStart", "idle"}, {"PreInvocation", "working"}, {"PostToolUse", "working", true}, {"Stop", "done"}},
         true},
    };
    return list;
}
inline const AgentSpec& specOf(Agent a) {
    for (auto& s : agentSpecs())
        if (s.agent == a) return s;
    return agentSpecs().front();
}
inline const AgentSpec* specById(const std::string& id) {
    for (auto& s : agentSpecs())
        if (id == s.id) return &s;
    return nullptr;
}
// Custom user-defined agents (added from the card or CLI).
struct CustomAgent {
    std::string id;
    std::string name;
};
inline std::string formatCustomAgents(const std::vector<CustomAgent>& list) {
    std::string out;
    for (auto& a : list)
        if (!a.id.empty()) out += a.id + "\t" + (a.name.empty() ? a.id : a.name) + "\n";
    return out;
}
inline std::vector<CustomAgent> parseCustomAgents(const std::string& text) {
    std::vector<CustomAgent> list;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        auto line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        start = end + 1;
        if (line.empty() || line[0] == '#') continue;
        auto tab = line.find('\t');
        if (tab != std::string::npos) {
            auto id = line.substr(0, tab);
            auto name = line.substr(tab + 1);
            if (!id.empty()) list.push_back({id, name.empty() ? id : name});
        } else if (!line.empty()) {
            list.push_back({line, line});
        }
    }
    return list;
}
// The old name of the Claude Code list (kept for the tests and callers that only know Claude).
inline const std::vector<HookEvent>& hookEvents() { return specOf(Agent::Claude).events; }
constexpr const char* ProgramName = "NotNowAgent.exe";
constexpr const char* AliasName = "notnow-agent.exe"; // the Store copy's execution alias (store_package.hpp)
inline bool mentionsUs(const std::string& command) { return command.find(ProgramName) != std::string::npos || command.find(AliasName) != std::string::npos; }
constexpr const char* NamedEntry = "notnow-status";
// The command for one event. `exe` is the full path in UTF-8; forward slashes, so it runs the same through Git Bash
// (Claude Code on Windows uses it when present), sh and cmd.
inline std::string hookCommand(std::string exe, const char* state, const char* agent = "claude") {
    std::replace(exe.begin(), exe.end(), '\\', '/');
    std::string line = "\"" + exe + "\" --hook " + state;
    if (std::string(agent) != "claude") line += std::string(" --agent ") + agent;
    return line;
}
inline bool isOurs(const Json& group) {
    auto hooks = group.find("hooks");
    if (!hooks || hooks->type != Json::Array) return mentionsUs(text(group, "command")); // a flat handler
    for (auto& h : hooks->items)
        if (mentionsUs(text(h, "command"))) return true;
    return false;
}
inline Json handler(const std::string& exe, const HookEvent& e, const char* agent) {
    Json command = Json::object();
    command.members.push_back({"type", Json::str("command")});
    command.members.push_back({"command", Json::str(hookCommand(exe, e.state, agent))});
    Json timeout;
    timeout.type = Json::Number;
    timeout.raw = "5";
    command.members.push_back({"timeout", timeout});
    return command;
}
// True when every event of `spec` has our command (an older install with a missing event reads as "not connected").
inline bool installed(const Json& root, const AgentSpec& spec) {
    auto hooks = root.find(spec.named ? NamedEntry : "hooks");
    if (!hooks || hooks->type != Json::Object) return false;
    for (auto& e : spec.events) {
        auto list = hooks->find(e.event);
        if (!list || list->type != Json::Array) return false;
        bool found = false;
        for (auto& g : list->items) found |= isOurs(g);
        if (!found) return false;
    }
    return true;
}
inline bool installed(const Json& root) { return installed(root, specOf(Agent::Claude)); }
// Our command as the agent's file has it (the first one found), or "": "Test connection" runs exactly this, so it checks the real
// program path written into the agent's settings.
inline std::string ourCommand(const Json& root, const AgentSpec& spec) {
    auto hooks = root.find(spec.named ? NamedEntry : "hooks");
    if (!hooks || hooks->type != Json::Object) return "";
    for (auto& e : spec.events) {
        auto list = hooks->find(e.event);
        if (!list || list->type != Json::Array) continue;
        for (auto& g : list->items) {
            if (mentionsUs(text(g, "command"))) return text(g, "command");
            if (auto inner = g.find("hooks"); inner && inner->type == Json::Array)
                for (auto& h : inner->items)
                    if (mentionsUs(text(h, "command"))) return text(h, "command");
        }
    }
    return "";
}
// The session id of "Test connection": the hook program answers it with a probe file next to the "last signal" markers and never
// makes a session record of it (so it neither shows in the list nor counts as a real signal).
constexpr const char* TestSession = "notnow-test";
inline bool isTestSession(const std::string& session) { return session == TestSession; }
inline std::string testEvent() { return std::string("{\"session_id\":\"") + TestSession + "\",\"hook_event_name\":\"Stop\"}"; }
// Takes our hooks out (other hooks stay); events and the "hooks" object left empty by that go too.
inline void uninstall(Json& root, const AgentSpec& spec) {
    auto drop = [&](const char* key) {
        root.members.erase(std::remove_if(root.members.begin(), root.members.end(), [&](const auto& m) { return m.first == key; }), root.members.end());
    };
    if (spec.named) {
        drop(NamedEntry);
        return;
    }
    auto hooks = root.find("hooks");
    if (!hooks || hooks->type != Json::Object) return;
    for (auto& m : hooks->members) {
        if (m.second.type != Json::Array) continue;
        auto& items = m.second.items;
        bool had = !items.empty();
        items.erase(std::remove_if(items.begin(), items.end(), [](const Json& g) { return isOurs(g); }), items.end());
        if (had && items.empty()) m.first.clear(); // marked: removed below
    }
    hooks->members.erase(std::remove_if(hooks->members.begin(), hooks->members.end(), [](const auto& m) { return m.first.empty(); }),
                         hooks->members.end());
    if (hooks->members.empty()) drop("hooks");
}
inline void uninstall(Json& root) { uninstall(root, specOf(Agent::Claude)); }
// Puts our hooks in (replacing older ones of ours, e.g. with another program path). False when the root is not an object.
inline bool install(Json& root, const std::string& exe, const AgentSpec& spec) {
    if (root.type == Json::Null) root = Json::object();
    if (root.type != Json::Object) return false;
    uninstall(root, spec);
    auto& hooks = root.at(spec.named ? NamedEntry : "hooks", Json::Object);
    if (hooks.type != Json::Object) return false;
    for (auto& e : spec.events) {
        auto& list = hooks.at(e.event, Json::Array);
        if (list.type != Json::Array) return false;
        Json one = handler(exe, e, spec.id);
        if (spec.named && !e.matcher) { // a flat event
            list.items.push_back(one);
            continue;
        }
        Json group = Json::object();
        if (spec.named) group.members.push_back({"matcher", Json::str(".*")});
        Json inner = Json::array();
        inner.items.push_back(one);
        group.members.push_back({"hooks", inner});
        list.items.push_back(group);
    }
    return true;
}
inline bool install(Json& root, const std::string& exe) { return install(root, exe, specOf(Agent::Claude)); }
// What a hook must print: Antigravity reads a decision from Stop ("continue" would keep it running) and an object from the
// others; Claude Code and Codex want nothing.
inline std::string hookOutput(const AgentSpec& spec, const std::string& event) {
    if (spec.agent != Agent::Antigravity) return "";
    return event == "Stop" ? "{\"decision\": \"stop\"}" : "{}";
}

// ---- Session records ----------------------------------------------------------------------------------------------------
enum class State { Idle, Working, Waiting, Done };
inline bool stateFrom(const std::string& name, State& out) {
    if (name == "idle") out = State::Idle;
    else if (name == "working") out = State::Working;
    else if (name == "waiting") out = State::Waiting;
    else if (name == "done") out = State::Done;
    else return false;
    return true;
}
inline const char* stateName(State s) {
    return s == State::Working ? "working" : s == State::Waiting ? "waiting" : s == State::Done ? "done" : "idle";
}
// One record per session, lines of UTF-8: state, project folder, the window as a number, the time of the last event (Windows
// file time); then (newer records) the agent id, a legacy line that is always empty (older versions wrote a command or the start
// of a prompt there: it is never read), and when the current state began; then the name of the tool in use, the pid of the agent
// process and its start time (to notice an agent that died); then `1` when the user removed the session from the card. NotNow never
// stores the text of prompts, commands or file names.
struct Record {
    State state = State::Idle;
    std::string folder;            // the working folder of the session (UTF-8)
    unsigned long long window = 0; // the window the prompt was typed in (0 = not known)
    unsigned long long time = 0;   // file time of the last event
    std::string agent = "claude";
    std::string detail;            // the tool in use ("Bash", "Edit"): a name only, see toolName
    unsigned long long since = 0;  // file time the current state began
    unsigned long long pid = 0;    // the agent process (0 = not known) and when it started: a dead process ends the session
    unsigned long long pidStarted = 0;
    bool quiet = false;            // not stored: "working" but silent for QuietAfter (set when the records are read)
    // Removed from the card by the user (14.11.2026): the record stays, so a late reminder of the same turn does not bring it back,
    // until the session does something new (stillDismissed).
    bool dismissed = false;
    std::vector<std::string> files; // not stored: the record files this row stands for (dedupe joins several)
};
// A row the user may remove from the card: finished, ready or long silent. Never one that works or waits for an answer.
inline bool removable(const Record& r) { return r.state == State::Done || r.state == State::Idle; }
inline int removableCount(const std::vector<Record>& records) {
    return (int)std::count_if(records.begin(), records.end(), [](const Record& r) { return removable(r); });
}
// After an event: a removed session stays removed while its state is the same (a "your turn" reminder, a second "done"); a
// new state (a new prompt, a question) shows it again.
inline bool stillDismissed(bool dismissed, bool stateChanged) { return dismissed && !stateChanged; }
// A tool name and nothing else: letters, digits, '_', '-', '.' (so "Bash", "Edit", "mcp__github__create_issue"); anything with
// other characters (a sentence, a path, a command) is not a tool name and gives "".
inline std::string toolName(const std::string& s) {
    if (s.empty() || s.size() > 64) return "";
    for (unsigned char c : s)
        if (!(isalnum(c) && c < 128) && c != '_' && c != '-' && c != '.') return "";
    return s;
}
inline std::string oneLine(std::string s, size_t limit = 140) {
    for (auto& c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    while (s.find("  ") != std::string::npos) s.erase(s.find("  "), 1);
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    if (s.size() > limit) {
        size_t cut = limit;
        while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) --cut; // not inside a UTF-8 letter
        s = s.substr(0, cut) + "\xE2\x80\xA6";
    }
    return s;
}
inline std::string format(const Record& r) {
    return std::string(stateName(r.state)) + "\n" + r.folder + "\n" + std::to_string(r.window) + "\n" + std::to_string(r.time) + "\n" + r.agent + "\n" +
           "\n" + std::to_string(r.since) + "\n" + toolName(r.detail) + "\n" + std::to_string(r.pid) + "\n" + std::to_string(r.pidStarted) + "\n" + (r.dismissed ? "1" : "") + "\n";
}
inline bool parseRecord(const std::string& text, Record& r) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        auto line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        start = end + 1;
    }
    if (lines.size() < 4 || !stateFrom(lines[0], r.state)) return false;
    r.folder = lines[1];
    r.window = strtoull(lines[2].c_str(), nullptr, 10);
    r.time = strtoull(lines[3].c_str(), nullptr, 10);
    r.agent = lines.size() > 4 && !lines[4].empty() ? lines[4] : "claude";
    r.detail = lines.size() > 7 ? toolName(lines[7]) : ""; // line 5 is never read: older versions kept prompt and command text there
    r.since = lines.size() > 6 ? strtoull(lines[6].c_str(), nullptr, 10) : r.time;
    if (!r.since) r.since = r.time;
    r.pid = lines.size() > 8 ? strtoull(lines[8].c_str(), nullptr, 10) : 0;
    r.pidStarted = lines.size() > 9 ? strtoull(lines[9].c_str(), nullptr, 10) : 0;
    r.dismissed = lines.size() > 10 && lines[10] == "1";
    return true;
}
// A safe file name for a session id (UUIDs; anything else is reduced to letters, digits, '-' and '_').
inline std::string fileNameOf(const std::string& session) {
    std::string out;
    for (char c : session)
        if (isalnum((unsigned char)c) || c == '-' || c == '_') out += c;
    if (out.size() > 80) out.resize(80);
    return out;
}
// The state after an event. A "your turn" reminder that only says the session is idle does not turn a finished session into a waiting one.
inline State next(State before, State incoming, const std::string& notificationType, const std::string& message) {
    if (incoming == State::Waiting) {
        bool idleReminder = notificationType == "idle_prompt" ||
                            (notificationType.empty() && message.find("waiting for your input") != std::string::npos);
        if (idleReminder) return before == State::Working ? State::Waiting : before;
        if (notificationType == "auth_success") return before;
    }
    return incoming;
}
// What one event says about the session, whatever agent sent it: the session id, the folder and the tool name. The message is
// only read for its meaning (an idle reminder) and never stored.
struct EventInfo {
    std::string session, folder, eventName, detail, notificationType, message;
};
inline std::string lastPart(const std::string& path) {
    auto end = path.find_last_not_of("\\/");
    if (end == std::string::npos) return path;
    auto slash = path.find_last_of("\\/", end);
    size_t from = slash == std::string::npos ? 0 : slash + 1;
    return path.substr(from, end - from + 1);
}
inline EventInfo eventInfo(const Json& event, const AgentSpec& spec) {
    EventInfo info;
    info.session = text(event, "session_id");
    if (info.session.empty()) info.session = text(event, "conversationId");
    info.folder = text(event, "cwd");
    if (info.folder.empty())
        if (auto ws = event.find("workspacePaths"); ws && ws->type == Json::Array && !ws->items.empty() && ws->items[0].type == Json::String)
            info.folder = unescape(ws->items[0].raw);
    info.eventName = text(event, "hook_event_name");
    info.notificationType = text(event, "notification_type");
    info.message = text(event, "message");
    if (spec.agent == Agent::Antigravity) {
        if (auto call = event.find("toolCall"); call && call->type == Json::Object) info.detail = toolName(text(*call, "name"));
    } else
        info.detail = toolName(text(event, "tool_name"));
    return info;
}
// The last part of a folder path ("C:\dev\Shop" -> "Shop").
inline std::string folderName(const std::string& path) { return lastPart(path); }
// What the panel icon shows for all sessions together: someone waiting beats working, working beats the rest.
inline State summary(const std::vector<Record>& records) {
    State s = State::Idle;
    for (auto& r : records) {
        if (r.state == State::Waiting) return State::Waiting;
        if (r.state == State::Working) s = State::Working;
        else if (r.state == State::Done && s != State::Working) s = State::Done;
    }
    return s;
}
inline int waitingCount(const std::vector<Record>& records) {
    return (int)std::count_if(records.begin(), records.end(), [](const Record& r) { return r.state == State::Waiting; });
}
// The same session can reach us as two files (a script that reports with a changing key). Records that agree on agent, folder,
// window, state and line are one session: the newest stays. Run before sortForCard.
inline void dedupe(std::vector<Record>& records) {
    std::vector<Record> kept;
    for (auto& r : records) {
        auto same = [&](const Record& o) {
            return o.agent == r.agent && o.folder == r.folder && o.window == r.window && o.state == r.state && o.detail == r.detail;
        };
        auto it = std::find_if(kept.begin(), kept.end(), same);
        if (it == kept.end()) kept.push_back(r);
        else {
            auto files = it->files; // the row keeps every file behind it, so removing it removes them all
            files.insert(files.end(), r.files.begin(), r.files.end());
            if (r.time > it->time) *it = r;
            it->files = files;
        }
    }
    records = kept;
}
// The key of a session that a direct `report` makes when the caller gives none: the agent and the folder (stable between calls;
// the parent process of a script changes with every call and used to make one file per call).
inline std::string reportSessionId(const std::string& agent, const std::string& folder) {
    unsigned long long h = 1469598103934665603ull; // FNV-1a
    for (unsigned char c : folder) h = (h ^ (c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
    static const char* hex = "0123456789abcdef";
    std::string out = agent + "-";
    for (int s = 60; s >= 0; s -= 4) out += hex[(h >> s) & 15];
    return out;
}
// A short ASCII id from a name ("My Bot!" -> "my-bot"); "" when the name has no letters or digits of ASCII.
inline std::string slugOf(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (isalnum(c) && c < 128) out += (char)tolower(c);
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    if (out.size() > 24) out.resize(24);
    return out;
}
// Agents pinned to the panel: `[agents] pinned=claude,codex`.
inline std::vector<std::string> parsePins(const std::string& text) {
    std::vector<std::string> list;
    size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find(',', start);
        if (end == std::string::npos) end = text.size();
        std::string id = text.substr(start, end - start);
        while (!id.empty() && id.front() == ' ') id.erase(0, 1);
        while (!id.empty() && id.back() == ' ') id.pop_back();
        if (!id.empty() && std::find(list.begin(), list.end(), id) == list.end()) list.push_back(id);
        start = end + 1;
    }
    return list;
}
inline std::string formatPins(const std::vector<std::string>& list) {
    std::string out;
    for (auto& id : list) out += (out.empty() ? "" : ",") + id;
    return out;
}
inline bool isPinned(const std::vector<std::string>& list, const std::string& id) { return std::find(list.begin(), list.end(), id) != list.end(); }
inline std::vector<std::string> togglePin(std::vector<std::string> list, const std::string& id) {
    auto it = std::find(list.begin(), list.end(), id);
    if (it != list.end()) list.erase(it);
    else list.push_back(id);
    return list;
}
// What one agent's panel icon shows: its sessions only. A finished turn shows the tick for a minute, then the icon rests.
constexpr unsigned long long DoneTickFor = 60ull * 10000000;
inline State summaryFor(const std::vector<Record>& records, const std::string& agent, unsigned long long now) {
    std::vector<Record> mine;
    for (auto& r : records)
        if (r.agent == agent) mine.push_back(r);
    State s = summary(mine);
    if (s == State::Done) {
        bool fresh = std::any_of(mine.begin(), mine.end(), [&](const Record& r) { return r.state == State::Done && now >= r.since && now - r.since < DoneTickFor; });
        if (!fresh) s = State::Idle;
    }
    return s;
}
// The one session of `agent` that waits for an answer, or nullptr when there are none or several.
inline const Record* onlyWaiting(const std::vector<Record>& records, const std::string& agent) {
    const Record* found = nullptr;
    for (auto& r : records)
        if (r.agent == agent && r.state == State::Waiting) {
            if (found) return nullptr;
            found = &r;
        }
    return found;
}
// The card order: waiting first, then working, finished, long silent, waiting for a task; newest first inside each.
inline void sortForCard(std::vector<Record>& records) {
    auto rank = [](const Record& r) { return r.state == State::Waiting ? 0 : r.state == State::Working ? 1 : r.state == State::Done ? 2 : r.quiet ? 3 : 4; };
    std::stable_sort(records.begin(), records.end(), [&](const Record& a, const Record& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.time > b.time;
    });
}
// "4 min", "1 h 5 min" / "4 мин", "1 ч 5 мин" between two file times.
inline std::wstring durationText(unsigned long long from, unsigned long long now, bool russian) {
    unsigned long long minutes = now > from ? (now - from) / 600000000ull : 0;
    if (minutes < 1) return russian ? L"сейчас" : tr::translate(L"now");
    if (minutes < 60) return std::to_wstring(minutes) + (russian ? L" мин" : tr::translate(L" min"));
    return std::to_wstring(minutes / 60) + (russian ? L" ч " : tr::translate(L" h ")) + std::to_wstring(minutes % 60) + (russian ? L" мин" : tr::translate(L" min"));
}
// How long ago a file time was, for "last signal 2 min ago": "just now", "N min ago", "N h ago", "N d ago" (and Russian).
inline std::wstring agoText(unsigned long long from, unsigned long long now, bool russian) {
    unsigned long long minutes = now > from ? (now - from) / 600000000ull : 0;
    wchar_t out[64];
    if (minutes < 1) return russian ? L"только что" : tr::translate(L"just now");
    if (minutes < 60) swprintf(out, 64, russian ? L"%d мин назад" : tr::translate(L"%d min ago"), (int)minutes);
    else if (minutes < 24 * 60) swprintf(out, 64, russian ? L"%d ч назад" : tr::translate(L"%d h ago"), (int)(minutes / 60));
    else swprintf(out, 64, russian ? L"%d дн. назад" : tr::translate(L"%d d ago"), (int)(minutes / (24 * 60)));
    return out;
}
// A record not touched for this long is a session that ended without saying so (a closed terminal): 12 hours in file time.
constexpr unsigned long long StaleAfter = 12ull * 3600 * 10000000;
inline bool stale(const Record& r, unsigned long long now) { return r.time && now > r.time && now - r.time > StaleAfter; }
// "Working" with no event for this long (Esc in Claude Code sends no "Stop"; a hung agent sends nothing): shown as silent, not as working.
constexpr unsigned long long QuietAfter = 30ull * 60 * 10000000;
inline bool quiet(const Record& r, unsigned long long now) { return r.state == State::Working && r.time && now > r.time && now - r.time > QuietAfter; }
} // namespace agents
