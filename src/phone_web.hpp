#pragma once
// Phone link without the app: a short-lived web page on the home network. A share is a random address (shown as a QR code): "download"
// lists files of this PC for a phone to take, "upload" lets a phone (any phone, iPhone too) send files and text to this PC. Plain HTTP, no
// account, no app. The address is the secret: 128 random bits, valid for ten minutes or until it is closed, only the files that were put in
// the share can be fetched, and nothing listens while there is no share. Used by NotNowPhone.exe --serve (phone.cpp); tests/phone_web_tests.cpp.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include "phone_server.hpp"

namespace phoneweb {
using namespace phone;
constexpr int DefaultPort = 47392;
constexpr int Minutes = 10;
constexpr size_t MaxHead = 16384;

struct File {
    std::wstring path;
    std::string name; // UTF-8, what the phone shows and saves
    uint64_t size = 0;
};
struct Share {
    bool upload = false;
    std::vector<File> files;
    std::chrono::steady_clock::time_point expires;
};

inline std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
inline std::string htmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}
inline std::string percentEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    return out;
}
inline std::string sizeText(uint64_t size) {
    char text[32];
    if (size >= (1ull << 30)) snprintf(text, sizeof text, "%.1f GB", size / 1073741824.0);
    else if (size >= (1ull << 20)) snprintf(text, sizeof text, "%.1f MB", size / 1048576.0);
    else snprintf(text, sizeof text, "%.0f KB", std::max(1.0, size / 1024.0));
    return text;
}
// The address of this PC on the local network: an IPv4 address of an adapter that is up and has a gateway, a private one first.
inline std::string localAddress() {
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS; // the gateways are only listed on request
    ULONG size = 0;
    GetAdaptersAddresses(AF_INET, flags, nullptr, nullptr, &size);
    std::vector<char> buffer(size + 1024);
    auto* list = (IP_ADAPTER_ADDRESSES*)buffer.data();
    if (GetAdaptersAddresses(AF_INET, flags, nullptr, list, &size) != NO_ERROR) return {};
    std::string best, withGateway, any;
    for (auto* a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            char text[32];
            auto* in = (sockaddr_in*)u->Address.lpSockaddr;
            inet_ntop(AF_INET, &in->sin_addr, text, sizeof text);
            unsigned b0 = in->sin_addr.S_un.S_un_b.s_b1, b1 = in->sin_addr.S_un.S_un_b.s_b2;
            bool priv = b0 == 10 || (b0 == 192 && b1 == 168) || (b0 == 172 && b1 >= 16 && b1 <= 31), linkLocal = b0 == 169 && b1 == 254;
            if (linkLocal) continue;
            if (priv && a->FirstGatewayAddress && best.empty()) best = text; // the home network: private and routed
            if (a->FirstGatewayAddress && withGateway.empty()) withGateway = text;
            if (any.empty()) any = text;
        }
    }
    return !best.empty() ? best : !withGateway.empty() ? withGateway : any;
}

class Web {
public:
    explicit Web(Actions& actions, int port = DefaultPort, std::string address = "") : actions_(actions), port_(port), address_(std::move(address)) {}
    ~Web() { stop(); }
    // Returns the token of the new share, "" when it cannot listen. A share lives `seconds` seconds (tests use short ones).
    std::string addDownload(std::vector<File> files, int seconds = Minutes * 60) { return add(false, std::move(files), seconds); }
    std::string addUpload(int seconds = Minutes * 60) { return add(true, {}, seconds); }
    void closeAll() {
        std::lock_guard<std::mutex> l(m_);
        shares_.clear();
    }
    int port() const { return port_; }
    // What the Phone page shows: the newest live share (kind, address, seconds left, files).
    bool current(bool& upload, std::string& url, int& secondsLeft, size_t& files) {
        std::lock_guard<std::mutex> l(m_);
        expire();
        if (shares_.empty()) return false;
        auto newest = shares_.begin();
        for (auto it = shares_.begin(); it != shares_.end(); ++it)
            if (it->second.expires > newest->second.expires) newest = it;
        upload = newest->second.upload;
        url = address_ + (upload ? "/u/" : "/d/") + newest->first;
        secondsLeft = (int)std::chrono::duration_cast<std::chrono::seconds>(newest->second.expires - std::chrono::steady_clock::now()).count();
        files = newest->second.files.size();
        return true;
    }
    void stop() {
        std::lock_guard<std::mutex> lk(lifecycle_);
        stopLocked();
    }
    // Housekeeping the owner calls now and then: stops listening when no share is left.
    void tick() {
        std::lock_guard<std::mutex> lk(lifecycle_);
        bool empty;
        {
            std::lock_guard<std::mutex> l(m_);
            expire();
            empty = shares_.empty();
        }
        if (empty && running_) stopLocked();
    }

private:
    void stopLocked() {
        if (!running_.exchange(false)) return;
        if (listener_ != INVALID_SOCKET) closesocket(listener_);
        listener_ = INVALID_SOCKET;
        if (acceptor_.joinable()) acceptor_.join();
        {
            std::lock_guard<std::mutex> l(m_);
            for (auto& s : sessions_) shutdown(s.second, SD_BOTH);
        }
        {
            std::unique_lock<std::mutex> l(m_);
            liveCv_.wait(l, [this] { return live_.load() == 0; });
        }
        if (wsaStarted_) {
            WSACleanup();
            wsaStarted_ = false;
        }
    }
    std::string add(bool upload, std::vector<File> files, int seconds) {
        std::lock_guard<std::mutex> lk(lifecycle_);
        if (!start()) return {};
        std::string token = hexOf(crypto::random(16));
        std::lock_guard<std::mutex> l(m_);
        Share s;
        s.upload = upload;
        s.files = std::move(files);
        s.expires = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        shares_[token] = std::move(s);
        return token;
    }
    void expire() {
        auto now = std::chrono::steady_clock::now();
        for (auto it = shares_.begin(); it != shares_.end();) it = it->second.expires <= now ? shares_.erase(it) : std::next(it);
    }
    bool start() {
        if (running_) return true;
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsaStarted_ = true;
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener_ == INVALID_SOCKET) {
            WSACleanup();
            wsaStarted_ = false;
            return false;
        }
        BOOL once = TRUE;
        setsockopt(listener_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&once, sizeof once);
        bool bound = false;
        for (int tryPort = port_; tryPort < port_ + (port_ ? 8 : 1) && !bound; ++tryPort) {
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons((uint16_t)tryPort);
            a.sin_addr.s_addr = htonl(INADDR_ANY);
            bound = bind(listener_, (sockaddr*)&a, sizeof a) == 0;
            if (bound && port_ == 0) {
                int len = sizeof a;
                getsockname(listener_, (sockaddr*)&a, &len);
                port_ = ntohs(a.sin_port);
            } else if (bound)
                port_ = tryPort;
        }
        if (!bound || listen(listener_, 8) != 0) {
            closesocket(listener_);
            listener_ = INVALID_SOCKET;
            WSACleanup();
            wsaStarted_ = false;
            return false;
        }
        if (address_.empty()) address_ = "http://" + localAddress() + ":" + std::to_string(port_);
        else if (address_.find(':', 7) == std::string::npos) address_ += ":" + std::to_string(port_);
        running_ = true;
        acceptor_ = std::thread([this] { acceptLoop(); });
        return true;
    }
    void acceptLoop() {
        while (running_) {
            sockaddr_in peer{};
            int len = sizeof peer;
            SOCKET c = accept(listener_, (sockaddr*)&peer, &len);
            if (c == INVALID_SOCKET) {
                if (!running_) break;
                Sleep(20);
                continue;
            }
            if (live_ >= 8 || blocked(peer.sin_addr.s_addr)) {
                static const char busy[] = "HTTP/1.1 429 Too Many Requests\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
                send(c, busy, sizeof busy - 1, 0);
                closesocket(c);
                continue;
            }
            ++live_;
            unsigned long address = peer.sin_addr.s_addr;
            std::thread([this, c, address] {
                {
                    std::lock_guard<std::mutex> l(m_);
                    sessions_[c] = c;
                }
                serve(c, address);
                {
                    std::lock_guard<std::mutex> l(m_);
                    sessions_.erase(c);
                    --live_;
                }
                closesocket(c);
                liveCv_.notify_all();
            }).detach();
        }
    }
    // More than twenty requests with an address that does not exist in a minute from one address: that address waits.
    bool blocked(unsigned long address) {
        std::lock_guard<std::mutex> l(m_);
        auto now = std::chrono::steady_clock::now();
        for (auto it = failures_.begin(); it != failures_.end();) {
            auto& vec = it->second;
            while (!vec.empty() && now - vec.front() > std::chrono::minutes(1)) vec.erase(vec.begin());
            it = vec.empty() ? failures_.erase(it) : std::next(it);
        }
        auto it = failures_.find(address);
        return it != failures_.end() && it->second.size() >= 20;
    }
    void failed(unsigned long address) {
        std::lock_guard<std::mutex> l(m_);
        failures_[address].push_back(std::chrono::steady_clock::now());
    }
    static bool sendAll(SOCKET s, const char* data, size_t size) {
        size_t at = 0;
        while (at < size) {
            int n = send(s, data + at, (int)std::min<size_t>(size - at, 1 << 16), 0);
            if (n <= 0) return false;
            at += (size_t)n;
        }
        return true;
    }
    static void reply(SOCKET s, int code, const char* reason, const std::string& type, const std::string& body, const std::string& extra = "") {
        std::string head = "HTTP/1.1 " + std::to_string(code) + " " + reason + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
                           "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n" + extra + "\r\n";
        sendAll(s, head.data(), head.size());
        sendAll(s, body.data(), body.size());
    }
    static std::string page(const std::string& body, bool russian) {
        return std::string("<!doctype html><html lang=\"") + (russian ? "ru" : "en") +
               "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>NotNow</title><style>"
               ":root{color-scheme:light dark;--bg:#fff;--fg:#14161c;--card:#f1f3f8;--accent:#4a68d8}@media(prefers-color-scheme:dark){:root{--bg:#0e1015;--fg:#e8eaf0;--card:#1a1d25;--accent:#8aa4f0}}"
               "body{margin:0;padding:20px;background:var(--bg);color:var(--fg);font:16px system-ui,sans-serif}h1{font-size:22px;margin:0 0 14px}"
               ".card{background:var(--card);border-radius:16px;padding:14px 16px;margin:10px 0;display:flex;gap:12px;align-items:center;justify-content:space-between}"
               "a.b,button{display:block;text-align:center;background:var(--accent);color:#fff;border:0;border-radius:14px;padding:14px;font:600 16px system-ui;text-decoration:none;width:100%;box-sizing:border-box;margin-top:12px}"
               "a.s{background:none;color:var(--accent);padding:6px 10px;width:auto;margin:0;border:1px solid var(--accent);border-radius:10px;font-weight:600}"
               "textarea,input[type=file]{width:100%;box-sizing:border-box;background:var(--card);color:var(--fg);border:0;border-radius:14px;padding:14px;font:16px system-ui}"
               ".m{opacity:.7;font-size:13px}</style></head><body>" +
               body + "</body></html>";
    }
    struct Request {
        std::string method, target, headers, raw; // the header lines, joined by \n: lower-cased (to find a name) and as sent (for a value: a boundary is case sensitive)
        size_t bodyStart = 0;
    };
    static std::string header(const Request& r, const std::string& name) {
        std::string key = "\n" + name + ":";
        size_t at = r.headers.find(key);
        if (at == std::string::npos) return {};
        size_t start = at + key.size(), end = r.headers.find('\n', start);
        std::string value = r.raw.substr(start, end == std::string::npos ? std::string::npos : end - start);
        size_t first = value.find_first_not_of(" \t"), last = value.find_last_not_of(" \t\r");
        return first == std::string::npos ? std::string() : value.substr(first, last - first + 1);
    }
    void serve(SOCKET s, unsigned long address) {
        DWORD timeout = 15000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof timeout);
        std::string buffer;
        char chunk[8192];
        size_t headEnd = std::string::npos;
        while (headEnd == std::string::npos) {
            int n = recv(s, chunk, sizeof chunk, 0);
            if (n <= 0) return;
            buffer.append(chunk, (size_t)n);
            headEnd = buffer.find("\r\n\r\n");
            if ((headEnd != std::string::npos && headEnd > MaxHead) || (buffer.size() > MaxHead && headEnd == std::string::npos)) {
                reply(s, 431, "Request Header Fields Too Large", "text/plain", "too big");
                return;
            }
        }
        Request r;
        size_t eol = buffer.find("\r\n");
        std::string line = buffer.substr(0, eol);
        size_t sp1 = line.find(' '), sp2 = line.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) {
            reply(s, 400, "Bad Request", "text/plain", "bad request");
            return;
        }
        r.method = line.substr(0, sp1);
        r.target = line.substr(sp1 + 1, sp2 - sp1 - 1);
        r.raw = "\n" + buffer.substr(eol + 2, headEnd - eol - 2);
        for (auto& c : r.raw)
            if (c == '\r') c = '\n';
        r.headers = lower(r.raw);
        r.bodyStart = headEnd + 4;
        bool russian = header(r, "accept-language").rfind("ru", 0) == 0;
        // /d/<token>[/<index>] or /u/<token>
        std::string path = r.target.substr(0, r.target.find('?'));
        if (path.size() < 4 || path[0] != '/' || (path[1] != 'd' && path[1] != 'u') || path[2] != '/') {
            failed(address);
            reply(s, 404, "Not Found", "text/plain", "not found");
            return;
        }
        bool upload = path[1] == 'u';
        std::string rest = path.substr(3), token = rest.substr(0, rest.find('/')), tail = rest.size() > token.size() ? rest.substr(token.size() + 1) : "";
        Share share;
        bool found = false;
        {
            std::lock_guard<std::mutex> l(m_);
            expire();
            auto it = token.size() == 32 ? shares_.find(token) : shares_.end();
            if (it != shares_.end() && it->second.upload == upload) {
                share = it->second;
                found = true;
            }
        }
        if (!found) {
            failed(address);
            reply(s, 404, "Not Found", "text/html", page(std::string("<h1>NotNow</h1><p>") + (russian ? "Эта ссылка больше не действует. Покажите QR-код на компьютере ещё раз." : "This link no longer works. Show the QR code on the computer again.") + "</p>", russian));
            return;
        }
        if (!upload) {
            if (r.method != "GET") return reply(s, 405, "Method Not Allowed", "text/plain", "method");
            if (tail.empty()) return reply(s, 200, "OK", "text/html; charset=utf-8", downloadPage(token, share, russian));
            // /d/<token>/<index>: only an index of the share, never a path
            bool digits = !tail.empty() && tail.size() < 6;
            for (char c : tail) digits = digits && isdigit((unsigned char)c);
            size_t index = digits ? (size_t)atoi(tail.c_str()) : (size_t)-1;
            if (index >= share.files.size()) return reply(s, 404, "Not Found", "text/plain", "not found");
            return sendFile(s, share.files[index]);
        }
        if (r.method == "GET") return reply(s, 200, "OK", "text/html; charset=utf-8", uploadPage(token, russian, ""));
        if (r.method != "POST") return reply(s, 405, "Method Not Allowed", "text/plain", "method");
        receive(s, r, buffer, russian, token);
    }
    std::string downloadPage(const std::string& token, const Share& share, bool russian) {
        std::string body = std::string("<h1>") + (russian ? "Файлы с компьютера" : "Files from the computer") + "</h1>";
        for (size_t i = 0; i < share.files.size(); ++i)
            body += "<div class=\"card\"><div><div>" + htmlEscape(share.files[i].name) + "</div><div class=\"m\">" + sizeText(share.files[i].size) + "</div></div><a class=\"b s\" href=\"/d/" +
                    token + "/" + std::to_string(i) + "\">" + (russian ? "Скачать" : "Download") + "</a></div>";
        body += std::string("<p class=\"m\">") + (russian ? "Ссылка действует несколько минут." : "This link works for a few minutes.") + "</p>";
        return page(body, russian);
    }
    std::string uploadPage(const std::string& token, bool russian, const std::string& note) {
        std::string body = std::string("<h1>") + (russian ? "Отправить на компьютер" : "Send to the computer") + "</h1>";
        if (!note.empty()) body += "<div class=\"card\">" + htmlEscape(note) + "</div>";
        body += "<form method=\"post\" action=\"/u/" + token + "\" enctype=\"multipart/form-data\"><input type=\"file\" name=\"file\" multiple><p></p><textarea name=\"text\" rows=\"3\" placeholder=\"" +
                std::string(russian ? "Или текст, который нужно скопировать на компьютер" : "Or text to copy to the computer") + "\"></textarea><button type=\"submit\">" +
                (russian ? "Отправить" : "Send") + "</button></form><p class=\"m\">" +
                (russian ? "Файлы попадут в «Загрузки» на компьютере." : "Files go to Downloads on the computer.") + "</p>";
        return page(body, russian);
    }
    static void sendFile(SOCKET s, const File& f) {
        HANDLE h = CreateFileW(f.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return reply(s, 404, "Not Found", "text/plain", "the file is gone");
        LARGE_INTEGER size{};
        GetFileSizeEx(h, &size);
        std::string head = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string((unsigned long long)size.QuadPart) +
                           "\r\nContent-Disposition: attachment; filename*=UTF-8''" + percentEncode(f.name) + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
        if (sendAll(s, head.data(), head.size())) {
            std::vector<char> buffer(1 << 16);
            DWORD got = 0;
            while (ReadFile(h, buffer.data(), (DWORD)buffer.size(), &got, nullptr) && got > 0)
                if (!sendAll(s, buffer.data(), got)) break;
        }
        CloseHandle(h);
    }
    // POST /u/<token>: multipart/form-data, streamed: files go to Actions::file*, the text field to the clipboard.
    void receive(SOCKET s, const Request& r, std::string& buffer, bool russian, const std::string& token) {
        std::string type = header(r, "content-type"), boundary;
        size_t at = type.find("boundary=");
        if (lower(type).rfind("multipart/form-data", 0) != 0 || at == std::string::npos) return reply(s, 400, "Bad Request", "text/plain", "not a form");
        boundary = type.substr(at + 9);
        if (!boundary.empty() && boundary[0] == '"') {
            size_t endq = boundary.find('"', 1);
            if (endq == std::string::npos) return reply(s, 400, "Bad Request", "text/plain", "bad boundary");
            boundary = boundary.substr(1, endq - 1);
        }
        if (boundary.empty() || boundary.size() > 100) return reply(s, 400, "Bad Request", "text/plain", "bad boundary");
        std::string lengthText = header(r, "content-length");
        if (lengthText.empty()) return reply(s, 413, "Payload Too Large", "text/plain", "too large");
        unsigned long long length = 0;
        const unsigned long long maxLen = MaxFile + (1ull << 20);
        for (unsigned char c : lengthText) {
            if (!isdigit(c)) return reply(s, 400, "Bad Request", "text/plain", "bad content-length");
            unsigned d = (unsigned)(c - '0');
            if (length > (maxLen - d) / 10) return reply(s, 413, "Payload Too Large", "text/plain", "too large");
            length = length * 10 + d;
        }
        const std::string delimiter = "\r\n--" + boundary, first = "--" + boundary;
        std::string data = buffer.substr(r.bodyStart);
        unsigned long long got = data.size();
        enum { Preamble, Headers, Body, Done } state = Preamble;
        bool isFile = false, fileOk = false, sawAny = false, bad = false;
        std::string text, name;
        int files = 0;
        auto sink = [&](const char* bytes, size_t size) {
            if (isFile) {
                if (fileOk && !actions_.fileWrite(std::string(bytes, size))) fileOk = false;
            } else if (text.size() < MaxText * 4)
                text.append(bytes, size);
        };
        auto finishPart = [&] {
            if (isFile) {
                if (!name.empty() || sawAny) {
                    actions_.fileClose(fileOk);
                    if (fileOk) ++files;
                }
            } else if (!text.empty() && name == "text") {
                actions_.clipboardText(text);
                ++files;
            }
            text.clear();
            isFile = fileOk = false;
        };
        bool more = true;
        while (more && !bad) {
            bool progress = true;
            while (progress && !bad) {
                progress = false;
                if (state == Preamble) {
                    size_t p = data.find(first);
                    if (p != std::string::npos && data.size() >= p + first.size() + 2) {
                        data.erase(0, p + first.size());
                        if (data.compare(0, 2, "--") == 0) { state = Done; break; }
                        data.erase(0, 2); // the line break after the delimiter
                        state = Headers;
                        progress = true;
                    } else if (data.size() > 4096) data.erase(0, data.size() - first.size());
                } else if (state == Headers) {
                    size_t p = data.find("\r\n\r\n");
                    if (p != std::string::npos) {
                        std::string head = lower(data.substr(0, p)), original = data.substr(0, p);
                        data.erase(0, p + 4);
                        name.clear();
                        std::string filename;
                        size_t d = head.find("content-disposition:");
                        if (d != std::string::npos) {
                            size_t e = head.find("\r\n", d);
                            std::string cd = original.substr(d, e == std::string::npos ? std::string::npos : e - d);
                            auto field = [&](const char* key) {
                                std::string k = std::string(key) + "=\"";
                                size_t a = lower(cd).find(k);
                                if (a == std::string::npos) return std::string();
                                a += k.size();
                                size_t b = cd.find('"', a);
                                return b == std::string::npos ? std::string() : cd.substr(a, b - a);
                            };
                            name = field("name");
                            filename = field("filename");
                        }
                        isFile = !filename.empty();
                        sawAny = false;
                        if (isFile) fileOk = actions_.fileOpen(safeFileName(filename), 0);
                        else if (name != "text") name = "other";
                        if (isFile) name = filename;
                        state = Body;
                        progress = true;
                    } else if (data.size() > MaxHead) bad = true;
                } else if (state == Body) {
                    size_t p = data.find(delimiter);
                    if (p != std::string::npos) {
                        if (p) { sawAny = true; sink(data.data(), p); }
                        finishPart();
                        data.erase(0, p + delimiter.size());
                        if (data.size() < 2) { // the two bytes after the delimiter are not here yet
                            data.insert(0, delimiter);
                            state = Body;
                            break;
                        }
                        if (data.compare(0, 2, "--") == 0) { state = Done; break; }
                        data.erase(0, 2);
                        state = Headers;
                        progress = true;
                    } else if (data.size() > delimiter.size()) { // everything but a tail that may be the start of the delimiter
                        size_t keep = delimiter.size();
                        sawAny = true;
                        sink(data.data(), data.size() - keep);
                        data.erase(0, data.size() - keep);
                    }
                }
            }
            if (state == Done || bad || got >= length) break;
            char chunk[1 << 16];
            int n = recv(s, chunk, sizeof chunk, 0);
            if (n <= 0) {
                bad = true;
                break;
            }
            got += (unsigned long long)n;
            data.append(chunk, (size_t)n);
        }
        // The closing delimiter is not always the last byte (a final line break may still be on its way): the rest of the body is read and dropped, so the
        // reply is not lost to a connection that is closed with unread data.
        while (!bad && got < length) {
            char rest[4096];
            int n = recv(s, rest, sizeof rest, 0);
            if (n <= 0) break;
            got += (unsigned long long)n;
        }
        if (state != Done && !bad) { // the body ended without the closing delimiter: one more look at what is left
            if (state == Body && isFile) actions_.fileClose(false);
            bad = state != Done;
        }
        if (bad) return reply(s, 400, "Bad Request", "text/plain", "bad form");
        std::string note = files ? (russian ? "Готово: получено " : "Done: received ") + std::to_string(files) : (russian ? "Ничего не получено (приём файлов выключен или пустая форма)" : "Nothing was received (receiving is off or the form is empty)");
        reply(s, 200, "OK", "text/html; charset=utf-8", uploadPage(token, russian, note));
    }

    Actions& actions_;
    int port_;
    std::string address_;
    SOCKET listener_ = INVALID_SOCKET;
    std::thread acceptor_;
    std::atomic<bool> running_{false};
    bool wsaStarted_ = false;
    std::atomic<int> live_{0};
    std::mutex lifecycle_;
    std::mutex m_;
    std::condition_variable liveCv_;
    std::map<SOCKET, SOCKET> sessions_;
    std::map<std::string, Share> shares_;
    std::map<unsigned long, std::vector<std::chrono::steady_clock::time_point>> failures_;
};
} // namespace phoneweb
