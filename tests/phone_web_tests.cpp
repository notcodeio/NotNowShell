// The phone link without the app (src/phone_web.hpp), over a real loopback connection: the download page and files, the upload form with a
// file and text, and every refusal (wrong or old address, a path that is not in the share, a broken or huge form, a flood of wrong addresses).
#include "../src/phone_web.hpp"
#include <cstdio>
static int checks = 0, failed = 0;
static void check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        ++failed;
        printf("FAIL %s\n", text);
    }
}
using namespace phone;
using namespace phoneweb;
struct Fake : Actions {
    std::mutex m;
    std::string clip, fileName, fileData;
    std::vector<std::string> names;
    int closed = 0;
    bool accept = true;
    void clipboardText(const std::string& t) override { std::lock_guard<std::mutex> l(m); clip = t; }
    void notify(const std::string&, const std::string&, const std::string&, const std::string&, const std::string&) override {}
    void notifyGone(const std::string&) override {}
    void key(const std::string&) override {}
    void mouse(int, int) override {}
    void click(int, int) override {}
    void scroll(int) override {}
    void typeText(const std::string&) override {}
    void typeKey(const std::string&) override {}
    bool openUrl(const std::string&) override { return true; }
    bool launch(const std::string&) override { return true; }
    std::vector<std::string> apps() override { return {}; }
    bool fileOpen(const std::string& n, uint64_t) override { std::lock_guard<std::mutex> l(m); if (!accept) return false; fileName = n; names.push_back(n); fileData.clear(); return true; }
    bool fileWrite(const std::string& b) override { std::lock_guard<std::mutex> l(m); fileData += b; return true; }
    void fileClose(bool ok) override { std::lock_guard<std::mutex> l(m); if (ok) ++closed; }
    void pairNumber(const std::string&, const std::string&) override {}
    void pairEnded(bool, const std::string&) override {}
    void connected(const std::string&, const std::string&, bool) override {}
    void phoneInfo(const std::string&, int, bool) override {}
};
static std::string http(int port, const std::string& request, size_t limit = 1 << 20) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (connect(s, (sockaddr*)&a, sizeof a) != 0) { closesocket(s); return "CONNECT FAILED"; }
    DWORD timeout = 4000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof timeout);
    send(s, request.data(), (int)request.size(), 0);
    std::string out;
    char buf[8192];
    int n;
    while (out.size() < limit && (n = recv(s, buf, sizeof buf, 0)) > 0) out.append(buf, (size_t)n);
    closesocket(s);
    return out;
}
static std::string get(int port, const std::string& path, const std::string& extra = "") { return http(port, "GET " + path + " HTTP/1.1\r\nHost: x\r\n" + extra + "\r\n"); }
static std::string body(const std::string& response) { size_t p = response.find("\r\n\r\n"); return p == std::string::npos ? std::string() : response.substr(p + 4); }
static std::string status(const std::string& response) { return response.substr(0, response.find("\r\n")); }
static std::string multipart(const std::string& boundary, const std::vector<std::string>& parts) {
    std::string out;
    for (auto& p : parts) out += "--" + boundary + "\r\n" + p + "\r\n";
    return out + "--" + boundary + "--\r\n";
}
static std::string post(int port, const std::string& token, const std::string& boundary, const std::string& payload) {
    return http(port, "POST /u/" + token + " HTTP/1.1\r\nHost: x\r\nContent-Type: multipart/form-data; boundary=" + boundary + "\r\nContent-Length: " + std::to_string(payload.size()) + "\r\n\r\n" + payload);
}
int wmain() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring file = std::wstring(temp) + L"nn-web-test-" + std::to_wstring(GetCurrentProcessId()) + L".bin";
    std::string content(300000, 'q');
    content[0] = 'A';
    content.back() = 'Z';
    {
        FILE* f = _wfopen(file.c_str(), L"wb");
        fwrite(content.data(), 1, content.size(), f);
        fclose(f);
    }
    {
        Fake fake;
        Web web(fake, 0, "http://127.0.0.1"); // port 0: any free one
        // ---- download ----
        std::string token = web.addDownload({{file, "photo <1>.jpg", content.size()}});
        int port = web.port();
        check(token.size() == 32 && port > 0, "a share has a 128 bit address");
        auto page = get(port, "/d/" + token);
        check(status(page) == "HTTP/1.1 200 OK" && body(page).find("photo &lt;1&gt;.jpg") != std::string::npos, "the page lists the file with its name escaped");
        check(body(page).find("/d/" + token + "/0") != std::string::npos, "and a link to take it");
        check(page.find("Content-Type: text/html") != std::string::npos && page.find("X-Content-Type-Options: nosniff") != std::string::npos, "the page is html and not sniffed");
        auto fileResponse = get(port, "/d/" + token + "/0");
        check(status(fileResponse) == "HTTP/1.1 200 OK" && body(fileResponse) == content, "the file arrives whole");
        check(fileResponse.find("filename*=UTF-8''photo%20%3C1%3E.jpg") != std::string::npos && fileResponse.find("attachment") != std::string::npos, "with a download name that is encoded");
        check(fileResponse.find("Content-Length: 300000") != std::string::npos, "and its length");
        check(status(get(port, "/d/" + token + "/1")) == "HTTP/1.1 404 Not Found", "an index outside the share is refused");
        check(status(get(port, "/d/" + token + "/../x")) == "HTTP/1.1 404 Not Found", "a path that goes up is refused");
        check(status(get(port, "/d/" + token + "/0x10")) == "HTTP/1.1 404 Not Found", "an index that is not plain digits is refused");
        check(status(get(port, "/d/" + std::string(32, 'a'))) == "HTTP/1.1 404 Not Found", "a wrong address is refused");
        check(status(get(port, "/u/" + token)) == "HTTP/1.1 404 Not Found", "a download address does not open the upload form");
        check(status(get(port, "/")) == "HTTP/1.1 404 Not Found" && status(get(port, "/d/")) == "HTTP/1.1 404 Not Found", "nothing else is served");
        check(status(http(port, "POST /d/" + token + " HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n")) == "HTTP/1.1 405 Method Not Allowed", "a download address takes no POST");
        check(status(http(port, "GET /d/" + token + " HTTP/1.1\r\nX: " + std::string(20000, 'a') + "\r\n\r\n")) == "HTTP/1.1 431 Request Header Fields Too Large", "a huge header is refused");
        check(get(port, "/d/" + token, "Accept-Language: ru-RU,ru\r\n").find("Файлы с компьютера") != std::string::npos, "the page speaks Russian to a Russian phone");
        // ---- upload ----
        std::string up = web.addUpload();
        check(!up.empty() && up != token, "an upload share is another address");
        auto form = get(port, "/u/" + up);
        check(status(form) == "HTTP/1.1 200 OK" && body(form).find("enctype=\"multipart/form-data\"") != std::string::npos, "the upload form opens");
        std::string data(200000, 'x');
        auto payload = multipart("XyZ", {"Content-Disposition: form-data; name=\"file\"; filename=\"..\\\\evil.txt\"\r\nContent-Type: text/plain\r\n\r\n" + data,
                                         "Content-Disposition: form-data; name=\"text\"\r\n\r\nпривет с телефона"});
        auto sent = post(port, up, "XyZ", payload);
        check(status(sent) == "HTTP/1.1 200 OK" && body(sent).find("Done: received 2") != std::string::npos, "a file and a text are received");
        {
            std::lock_guard<std::mutex> l(fake.m);
            check(fake.fileName == "evil.txt" && fake.fileData == data && fake.closed == 1, "the file arrives whole under a safe name");
            check(fake.clip == "привет с телефона", "the text goes to the clipboard");
        }
        auto two = post(port, up, "b0und", multipart("b0und", {"Content-Disposition: form-data; name=\"file\"; filename=\"a.bin\"\r\n\r\n", "Content-Disposition: form-data; name=\"file\"; filename=\"b.bin\"\r\n\r\n1234"}));
        {
            std::lock_guard<std::mutex> l(fake.m);
            check(status(two) == "HTTP/1.1 200 OK" && fake.names.size() >= 3 && fake.names.back() == "b.bin" && fake.fileData == "1234" && fake.closed == 3, "several files in one form, an empty one too");
        }
        // a body that falls in many small pieces
        {
            std::string small = multipart("sp", {"Content-Disposition: form-data; name=\"file\"; filename=\"slow.txt\"\r\n\r\nhello world"});
            SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons((uint16_t)port);
            inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
            connect(sock, (sockaddr*)&a, sizeof a);
            std::string request = "POST /u/" + up + " HTTP/1.1\r\nHost: x\r\nContent-Type: multipart/form-data; boundary=sp\r\nContent-Length: " + std::to_string(small.size()) + "\r\n\r\n" + small;
            for (size_t i = 0; i < request.size(); i += 7) {
                send(sock, request.data() + i, (int)std::min<size_t>(7, request.size() - i), 0);
                Sleep(1);
            }
            std::string out;
            char buf[4096];
            int n;
            while ((n = recv(sock, buf, sizeof buf, 0)) > 0) out.append(buf, (size_t)n);
            closesocket(sock);
            std::lock_guard<std::mutex> l(fake.m);
            check(status(out) == "HTTP/1.1 200 OK" && fake.fileName == "slow.txt" && fake.fileData == "hello world", "a form that arrives in pieces of seven bytes");
        }
        check(status(post(port, up, "XyZ", "garbage without any boundary")) == "HTTP/1.1 400 Bad Request", "a body without the boundary is a bad form");
        check(status(http(port, "POST /u/" + up + " HTTP/1.1\r\nHost: x\r\nContent-Type: text/plain\r\nContent-Length: 3\r\n\r\nabc")) == "HTTP/1.1 400 Bad Request", "a form that is not multipart is refused");
        check(status(http(port, "POST /u/" + up + " HTTP/1.1\r\nHost: x\r\nContent-Type: multipart/form-data; boundary=q\r\nContent-Length: 99999999999\r\n\r\n")) == "HTTP/1.1 413 Payload Too Large", "a form of more than 2 GB is refused at once");
        check(status(post(port, std::string(32, 'b'), "XyZ", payload)) == "HTTP/1.1 404 Not Found", "an upload to a wrong address is refused");
        fake.accept = false;
        auto off = post(port, up, "o", multipart("o", {"Content-Disposition: form-data; name=\"file\"; filename=\"no.txt\"\r\n\r\ndata"}));
        check(status(off) == "HTTP/1.1 200 OK" && body(off).find("Nothing was received") != std::string::npos, "with receiving switched off the form says nothing came");
        fake.accept = true;
        // ---- what the Phone page shows ----
        bool isUpload = false;
        std::string url;
        int left = 0;
        size_t count = 0;
        check(web.current(isUpload, url, left, count) && left > 500 && left <= 600, "the newest share has about ten minutes");
        // ---- closing ----
        web.closeAll();
        check(status(get(port, "/d/" + token)) == "HTTP/1.1 404 Not Found" && status(get(port, "/u/" + up)) == "HTTP/1.1 404 Not Found", "a closed share is gone");
        check(!web.current(isUpload, url, left, count), "and nothing is shown");
        // ---- a share that runs out ----
        std::string brief = web.addUpload(1);
        check(status(get(port, "/u/" + brief)) == "HTTP/1.1 200 OK", "a short share works");
        Sleep(1300);
        check(status(get(port, "/u/" + brief)) == "HTTP/1.1 404 Not Found", "and stops working when its time is over");
        web.tick();
        // ---- the wait after wrong addresses ----
        {
            Fake other;
            Web flood(other, 0, "http://127.0.0.1");
            std::string live = flood.addUpload();
            for (int i = 0; i < 22; ++i) get(flood.port(), "/u/" + std::string(32, 'c'));
            check(status(get(flood.port(), "/u/" + live)) == "HTTP/1.1 429 Too Many Requests", "after many wrong addresses the address waits a minute");
        }
        web.stop();
    }
    {
        auto address = localAddress(); // this PC's address on the home network: when there is one, it is a real IPv4 address (not loopback, not link-local)
        unsigned a = 0, b = 0, c = 0, d = 0;
        check(address.empty() || (sscanf(address.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a != 127 && !(a == 169 && b == 254) && a < 256 && d < 256), "the address of this PC is a usable IPv4 address (or none)");
    }
    DeleteFileW(file.c_str());
    printf("%d phone web checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
