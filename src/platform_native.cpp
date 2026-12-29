#ifndef ARDUINO
#include "platform.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>
// Tests: SPOOLMAN_DATA = data directory, SPOOLMAN_PORT = port, SPOOLMAN_SETUP=1 = pretend the setup access point is on
static std::string dir() {
    const char *d = getenv("SPOOLMAN_DATA");
    return std::string(d ? d : ".") + "/";
}
static std::string joined;
namespace sys {
void start() {}
uint32_t ms() {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
}
void sleep(uint32_t t) { std::this_thread::sleep_for(std::chrono::milliseconds(t)); }
int port() {
    const char *p = getenv("SPOOLMAN_PORT");
    return p ? atoi(p) : 7912;
}
std::string wczytaj(const char *n) {
    std::ifstream f(dir() + n, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
bool zapisz(const char *n, const std::string &t) {
    {
        std::ofstream f(dir() + n + ".tmp", std::ios::binary);
        f << t;
        if (!f)
            return false;
    }
    return !rename((dir() + n + ".tmp").c_str(), (dir() + n).c_str());
}
bool setupMode() { return getenv("SPOOLMAN_SETUP") != nullptr; }
std::vector<std::string> networks() { return {"Home", "<b>Neighbour</b> & Co"}; }
void connect(const std::string &s, const std::string &p) {
    zapisz("wifi", s + "\n" + p);
    joined = s;
}
std::string ip() { return setupMode() && joined.empty() ? "" : "127.0.0.1"; }
void loop() { sleep(100); }
} // namespace sys
#endif
