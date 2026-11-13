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
#include <string>
#include <utility>
#include <vector>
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

// ---- Hooks in the Claude Code settings ----------------------------------------------------------------------------------
// Event -> the state our command writes. SessionEnd removes the record.
struct HookEvent {
    const char* event;
    const char* state;
};
inline const std::vector<HookEvent>& hookEvents() {
    static const std::vector<HookEvent> list = {{"SessionStart", "idle"},    {"UserPromptSubmit", "working"}, {"PreToolUse", "working"},
                                                {"PostToolUse", "working"},  {"Notification", "waiting"},     {"Stop", "done"},
                                                {"SubagentStop", "working"}, {"SessionEnd", "end"}};
    return list;
}
constexpr const char* ProgramName = "NotNowAgent.exe";
// The command for one event. `exe` is the full path in UTF-8; forward slashes, so it runs the same through Git Bash
// (Claude Code on Windows uses it when present) and through cmd.
inline std::string hookCommand(std::string exe, const char* state) {
    std::replace(exe.begin(), exe.end(), '\\', '/');
    return "\"" + exe + "\" --hook " + state;
}
inline bool isOurs(const Json& group) {
    auto hooks = group.find("hooks");
    if (!hooks || hooks->type != Json::Array) return false;
    for (auto& h : hooks->items)
        if (text(h, "command").find(ProgramName) != std::string::npos) return true;
    return false;
}
// True when every event has our command (a settings file from an older install with a missing event reads as "not connected").
inline bool installed(const Json& root) {
    auto hooks = root.find("hooks");
    if (!hooks || hooks->type != Json::Object) return false;
    for (auto& e : hookEvents()) {
        auto list = hooks->find(e.event);
        if (!list || list->type != Json::Array) return false;
        bool found = false;
        for (auto& g : list->items) found |= isOurs(g);
        if (!found) return false;
    }
    return true;
}
// Takes our hooks out (other hooks stay); events and the "hooks" object left empty by that go too.
inline void uninstall(Json& root) {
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
    if (hooks->members.empty())
        root.members.erase(std::remove_if(root.members.begin(), root.members.end(), [](const auto& m) { return m.first == "hooks"; }),
                           root.members.end());
}
// Puts our hooks in (replacing older ones of ours, e.g. with another program path). False when the root is not an object.
inline bool install(Json& root, const std::string& exe) {
    if (root.type == Json::Null) root = Json::object();
    if (root.type != Json::Object) return false;
    uninstall(root);
    auto& hooks = root.at("hooks", Json::Object);
    if (hooks.type != Json::Object) return false;
    for (auto& e : hookEvents()) {
        auto& list = hooks.at(e.event, Json::Array);
        if (list.type != Json::Array) return false;
        Json command = Json::object();
        command.members.push_back({"type", Json::str("command")});
        command.members.push_back({"command", Json::str(hookCommand(exe, e.state))});
        Json timeout;
        timeout.type = Json::Number;
        timeout.raw = "5";
        command.members.push_back({"timeout", timeout});
        Json group = Json::object();
        Json inner = Json::array();
        inner.items.push_back(command);
        group.members.push_back({"hooks", inner});
        list.items.push_back(group);
    }
    return true;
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
// One record per session: four lines of UTF-8 (state, project folder, the window as a number, the time as Windows file time).
struct Record {
    State state = State::Idle;
    std::string folder;            // the working folder of the session (UTF-8)
    unsigned long long window = 0; // the window the prompt was typed in (0 = not known)
    unsigned long long time = 0;   // file time of the last event
};
inline std::string format(const Record& r) {
    return std::string(stateName(r.state)) + "\n" + r.folder + "\n" + std::to_string(r.window) + "\n" + std::to_string(r.time) + "\n";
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
    return true;
}
// A safe file name for a session id (Claude Code uses UUIDs; anything else is reduced to letters, digits and '-').
inline std::string fileNameOf(const std::string& session) {
    std::string out;
    for (char c : session)
        if (isalnum((unsigned char)c) || c == '-') out += c;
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
// The last part of a folder path ("C:\dev\Shop" -> "Shop").
inline std::string folderName(const std::string& path) {
    auto end = path.find_last_not_of("\\/");
    if (end == std::string::npos) return path;
    auto slash = path.find_last_of("\\/", end);
    size_t from = slash == std::string::npos ? 0 : slash + 1;
    return path.substr(from, end - from + 1);
}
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
// A record not touched for this long is a session that ended without saying so (a closed terminal): 12 hours in file time.
constexpr unsigned long long StaleAfter = 12ull * 3600 * 10000000;
inline bool stale(const Record& r, unsigned long long now) { return r.time && now > r.time && now - r.time > StaleAfter; }
} // namespace agents
