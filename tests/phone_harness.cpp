// A PC server for trying a phone client (the Java link test, or a real phone) against the real protocol code: pairing opens at start and
// both numbers are accepted at once, every message is printed. Not part of the product. Usage: phone-harness.exe <tcp port> <discovery port> <seconds>
#include "../src/phone_server.hpp"
#include <cstdio>
using namespace phone;
struct Print : Actions {
    Server* server = nullptr;
    void clipboardText(const std::string& t) override { printf("EVENT clip %s\n", t.c_str()); }
    void notify(const std::string&, const std::string& k, const std::string& a, const std::string& t, const std::string& x) override { printf("EVENT notify %s|%s|%s|%s\n", k.c_str(), a.c_str(), t.c_str(), x.c_str()); }
    void notifyGone(const std::string& k) override { printf("EVENT gone %s\n", k.c_str()); }
    void key(const std::string& n) override { printf("EVENT key %s\n", n.c_str()); }
    void mouse(int dx, int dy) override { printf("EVENT mouse %d,%d\n", dx, dy); }
    void click(int b, int c) override { printf("EVENT click %d,%d\n", b, c); }
    void scroll(int t) override { printf("EVENT scroll %d\n", t); }
    void typeText(const std::string& t) override { printf("EVENT type %s\n", t.c_str()); }
    void typeKey(const std::string& n) override { printf("EVENT typekey %s\n", n.c_str()); }
    bool openUrl(const std::string& u) override { printf("EVENT url %s\n", u.c_str()); return true; }
    bool launch(const std::string& n) override { printf("EVENT launch %s\n", n.c_str()); return true; }
    std::vector<std::string> apps() override { return {"Notepad", "Calculator"}; }
    bool fileOpen(const std::string& n, uint64_t s) override { printf("EVENT file-open %s %llu\n", n.c_str(), (unsigned long long)s); return true; }
    bool fileWrite(const std::string&) override { return true; }
    void fileClose(bool ok) override { printf("EVENT file-close %d\n", ok); }
    void pairNumber(const std::string& n, const std::string& num) override { printf("EVENT pair-number %s %s\n", n.c_str(), num.c_str()); fflush(stdout); server->answerPairing(true); }
    void pairEnded(bool ok, const std::string& n) override { printf("EVENT pair-ended %d %s\n", ok, n.c_str()); }
    void connected(const std::string&, const std::string& n, bool yes) override { printf("EVENT connected %d %s\n", yes, n.c_str()); }
    void phoneInfo(const std::string&, int b, bool c) override { printf("EVENT info %d %d\n", b, c); }
};
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    uint16_t tcp = argc > 1 ? (uint16_t)_wtoi(argv[1]) : 41990, udp = argc > 2 ? (uint16_t)_wtoi(argv[2]) : 41991;
    int seconds = argc > 3 ? _wtoi(argv[3]) : 60;
    Store store(L"C:/notnow/nnbuild-phone/harness.phone");
    Print print;
    Server server(store, print, "Harness PC", tcp, udp);
    print.server = &server;
    if (!server.start()) { printf("EVENT cannot listen\n"); return 1; }
    server.openPairing();
    printf("EVENT listening %u\n", tcp);
    for (int i = 0; i < seconds * 10; ++i) {
        Sleep(100);
        if (i == 150 || (i > 150 && i % 600 == 0)) server.openPairing();
    }
    server.stop();
    return 0;
}
