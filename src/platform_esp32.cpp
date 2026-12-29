#ifdef ARDUINO
#include "platform.h"
#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <algorithm>
#include <esp_heap_caps.h>
static const char AP_NAME[] = "Spoolman-ESP32", AP_PASS[] = "spoolman";
static DNSServer dns;
static bool ap = false, mdns = false;
static uint32_t lostSince = 0, onlineSince = 0;
static std::vector<std::string> found; // scanned before the access point starts: scanning later can drop the phone
namespace sys {
uint32_t ms() { return millis(); }
void sleep(uint32_t t) { delay(t); }
int port() { return 80; }
std::string wczytaj(const char *n) {
    File f = LittleFS.open(String("/") + n, "r");
    std::string o;
    if (!f || f.isDirectory())
        return o;
    o.resize(f.size());
    f.read((uint8_t *)&o[0], o.size());
    return o;
}
bool zapisz(const char *n, const std::string &t) {
    const String p = String("/") + n, tmp = p + ".tmp";
    {
        File f = LittleFS.open(tmp, "w");
        if (!f || f.write((const uint8_t *)t.data(), t.size()) != t.size())
            return false;
    }
    return LittleFS.rename(tmp, p);
}
static void startAp() {
    if (ap)
        return;
    WiFi.mode(WIFI_STA);
    const int n = WiFi.scanNetworks();
    found.clear();
    for (int i = 0; i < n && found.size() < 20; i++) {
        std::string s = WiFi.SSID(i).c_str();
        if (!s.empty() && std::find(found.begin(), found.end(), s) == found.end())
            found.push_back(s);
    }
    WiFi.scanDelete();
    WiFi.mode(WIFI_AP_STA);
    ap = WiFi.softAP(AP_NAME, AP_PASS);
    if (ap)
        dns.start(53, "*", WiFi.softAPIP());
    Serial.printf("Setup: join Wi-Fi \"%s\" (password \"%s\") and open http://192.168.4.1\n", AP_NAME, AP_PASS);
    const std::string s = wczytaj("wifi");
    if (const size_t k = s.find('\n'); k != s.npos)
        WiFi.begin(s.substr(0, k).c_str(), s.substr(k + 1).c_str()); // the scan stopped the previous attempt
}
void start() {
    Serial.begin(115200);
    heap_caps_malloc_extmem_enable(256);
    LittleFS.begin(true);
    WiFi.persistent(false);
    WiFi.setHostname("spoolman");
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    const std::string w = wczytaj("wifi");
    const size_t k = w.find('\n');
    if (k == w.npos)
        return startAp();
    WiFi.mode(WIFI_STA);
    WiFi.begin(w.substr(0, k).c_str(), w.substr(k + 1).c_str());
    lostSince = millis() | 1;
}
bool setupMode() { return ap; }
std::vector<std::string> networks() { return found; }
void connect(const std::string &s, const std::string &p) {
    zapisz("wifi", s + "\n" + p);
    WiFi.disconnect();
    WiFi.begin(s.c_str(), p.c_str());
}
std::string ip() { return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : ""; }
void loop() {
    if (ap)
        dns.processNextRequest();
    if (WiFi.status() == WL_CONNECTED) {
        lostSince = 0;
        if (!onlineSince) {
            onlineSince = millis() | 1;
            Serial.printf("Spoolman: http://%s  or  http://spoolman.local\n", ip().c_str());
        }
        if (!mdns)
            WiFi.enableIpV6(); // without an IPv6 answer computers wait 5 seconds for spoolman.local
        if (!mdns && MDNS.begin("spoolman")) {
            mdns = true;
            MDNS.addService("http", "tcp", 80);
        }
        if (ap && millis() - onlineSince > 90000) {
            dns.stop();
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
            ap = false;
        } // the phone had time to read the new address
        return;
    }
    onlineSince = 0;
    if (!lostSince)
        lostSince = millis() | 1;
    if (!ap && millis() - lostSince > 120000)
        startAp();
}
} // namespace sys
#endif
