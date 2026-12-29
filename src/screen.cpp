// Optional screen: Wi-Fi setup, address of the board and the spool scanned with a phone.
#ifdef SCREEN
#include "screen.h"
#include "nfc.h"
#include "platform.h"
#include <M5GFX.h>
#include <math.h>
#include <mutex>
extern "C" {
extern const unsigned char FONT_18[], FONT_24[], FONT_34[], FONT_76[];
}
using std::string;
static constexpr int W = 368, H = 448;
static constexpr uint32_t INK = 0xF2F2F2, DIM = 0xA8A8A8, ACCENT = 0xDC7734;
static M5Canvas *c;
static std::mutex drawing;
static const char *tr(const char *en, const char *pl) { return polish() ? pl : en; }
static void font(const unsigned char *f) {
    static const unsigned char *now = nullptr;
    if (now != f)
        c->loadFont(now = f);
}
static string cut(string t, int w) { // shorten to the width, on a whole letter
    if (c->textWidth(t.c_str()) <= w)
        return t;
    while (!t.empty() && c->textWidth((t + "…").c_str()) > w) {
        while (!t.empty() && ((uint8_t)t.back() & 0xC0) == 0x80)
            t.pop_back();
        if (!t.empty())
            t.pop_back();
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
    }
    return t + "…";
}
static void text(const string &t, int y, const unsigned char *f, uint32_t color) {
    font(f);
    c->setTextDatum(textdatum_t::middle_center);
    c->setTextColor(c->color24to16(color));
    c->drawString(cut(t, W - 36).c_str(), W / 2, y);
}
static void qr(const string &t, int y, int size) {
    c->fillRoundRect((W - size) / 2 - 12, y - 12, size + 24, size + 24, 14, c->color24to16(0xFFFFFF));
    c->qrcode(t.c_str(), (W - size) / 2, y, size, 3);
}
static uint32_t rgb(const string &h) { return h.size() == 6 ? strtoul(h.c_str(), nullptr, 16) : 0x808080; }
static void spool(uint32_t color, int cy) {
    const int r = 62, x = W / 2;
    c->fillSmoothCircle(x, cy, r + 4, c->color24to16(0x8A8A8A)); // a rim keeps dark filament visible on a black screen
    c->fillSmoothCircle(x, cy, r, c->color24to16(color));
    c->fillSmoothCircle(x, cy, 24, c->color24to16(0x8A8A8A));
    c->fillSmoothCircle(x, cy, 20, 0);
}
static string join(const string &a, const string &b) { return a.empty() ? b : b.empty() ? a : a + " " + b; }
static void drawCard(const NfcCard &k, const string &ip) {
    if (k.id) {
        spool(rgb(k.color), 84);
        text(join(k.material, "#" + std::to_string(k.id)), 186, FONT_34, INK);
        text(k.vendor.empty() ? k.name : k.name.empty() ? k.vendor : k.vendor + " · " + k.name, 226, FONT_24, DIM);
        text(std::to_string((int)lroundf(k.left)) + "g", 296, FONT_76, INK);
        if (k.total > 0) {
            const float p = std::min(1.f, std::max(0.f, k.left / k.total));
            c->fillRoundRect(44, 352, W - 88, 16, 8, c->color24to16(0x333333));
            if (p > 0)
                c->fillRoundRect(44, 352, std::max(16, (int)((W - 88) * p)), 16, 8, c->color24to16(p < .15f ? 0xE5533D : ACCENT));
        }
        text(k.location.empty() ? tr("left on the spool", "zostało na szpuli") : k.location, 400, FONT_24, DIM);
        return;
    }
    text(tr("New spool", "Nowa szpula"), 44, FONT_34, ACCENT);
    if (k.described) {
        c->fillSmoothCircle(54, 96, 17, c->color24to16(0x8A8A8A));
        c->fillSmoothCircle(54, 96, 15, c->color24to16(rgb(k.color)));
        font(FONT_24);
        c->setTextDatum(textdatum_t::middle_left);
        c->setTextColor(c->color24to16(INK));
        c->drawString(cut(join(k.vendor, k.material), W - 110).c_str(), 84, 96);
    } else
        text(tr("I do not know this tag", "Nie znam tego tagu"), 96, FONT_24, INK);
    qr("http://" + ip + "/nfc", 144, 210);
    text(tr("Scan to add it", "Zeskanuj, żeby dodać"), 400, FONT_24, DIM);
}
static void drawIdle(const string &ip, int spools, int shift) {
    if (sys::setupMode() && ip.empty()) {
        text(tr("Join this Wi-Fi", "Połącz się z Wi-Fi"), 42, FONT_34, INK);
        qr("WIFI:T:WPA;S:Spoolman-ESP32;P:spoolman;;", 92, 210);
        text("Spoolman-ESP32", 346, FONT_24, ACCENT);
        text(tr("password: spoolman", "hasło: spoolman"), 378, FONT_24, DIM);
        text("192.168.4.1", 410, FONT_24, DIM);
        return;
    }
    text("Spoolman", 86 + shift, FONT_34, ACCENT);
    if (ip.empty())
        text(tr("Connecting…", "Łączę z Wi-Fi…"), 150 + shift, FONT_24, DIM);
    else {
        text("spoolman.local", 134 + shift, FONT_24, INK);
        text(ip, 166 + shift, FONT_24, INK);
        text(string(tr("Spools: ", "Szpule: ")) + std::to_string(spools), 202 + shift, FONT_24, DIM);
        text(tr("Hold your phone", "Przyłóż telefon"), 246 + shift, FONT_24, DIM);
        text(tr("to a spool", "do szpuli"), 274 + shift, FONT_24, DIM);
    }
    // credits: who made Spoolman and who made this port
    c->drawFastHLine(84, 312 + shift, W - 168, c->color24to16(0x444444));
    text(tr("Spoolman by Daniel Hultgren", "Autor Spoolmana: Daniel Hultgren"), 334 + shift, FONT_18, DIM);
    text(tr("MIT licence", "licencja MIT"), 357 + shift, FONT_18, DIM);
    text(tr("ESP32 version and server: U1LAB", "Wersja na ESP32 i serwer: U1LAB"), 380 + shift, FONT_18, ACCENT);
    text("v" PORT_VERSION, 403 + shift, FONT_18, DIM);
}
string screenPng() {
    std::lock_guard<std::mutex> l(drawing);
    size_t n = 0;
    void *p = c ? c->createPng(&n, 0, 0, W, H) : nullptr;
    string o = p ? string((char *)p, n) : "";
    free(p);
    return o;
}
#ifdef ARDUINO
// Waveshare ESP32-S3-Touch-AMOLED-1.8. V1: SH8601 panel, touch at 0x38. V2: CO5300 panel, touch at 0x15. Pins from the maker's examples.
#include <lgfx/v1/panel/Panel_CO5300.hpp>
namespace board {
constexpr int PORT = 1;
constexpr uint32_t HZ = 400000;
static bool put(uint8_t addr, uint8_t reg, uint8_t v) {
    const uint8_t b[2] = {reg, v};
    return lgfx::i2c::transactionWrite(PORT, addr, b, 2, HZ).has_value();
}
static bool there(uint8_t addr) { return lgfx::i2c::transactionWrite(PORT, addr, nullptr, 0, 100000).has_value(); }
template <bool V2> struct Panel : lgfx::Panel_CO5300 {
    Panel() {
        _cfg.memory_width = V2 ? 480 : W;
        _cfg.memory_height = V2 ? 480 : H;
        _cfg.panel_width = W;
        _cfg.panel_height = H;
        _cfg.offset_x = V2 ? 16 : 0;
        _cfg.pin_cs = 12;
        _cfg.pin_rst = _cfg.pin_busy = -1;
        _cfg.readable = _cfg.bus_shared = false;
    }
    const uint8_t *getInitCommands(uint8_t n) const override {
        static constexpr uint8_t v2[] = {0x11, 0 + CMD_INIT_DELAY,
                                         150,  0xFE,
                                         1,    0x00,
                                         0xC4, 1,
                                         0x80, 0x3A,
                                         1,    0x55,
                                         0x53, 1,
                                         0x20, 0x63,
                                         1,    0xFF,
                                         0x36, 1,
                                         0,    0x29,
                                         0,    0x51,
                                         1,    0xA0,
                                         0xff, 0xff};
        static constexpr uint8_t v1[] = {
            0x11, 0 + CMD_INIT_DELAY, 150, 0x13, 0, 0x20, 0, 0x3A, 1, 0x55, 0x36, 1, 0, 0x29, 0, 0x53, 1, 0x28, 0x51, 1, 0xA0, 0xff, 0xff};
        return n ? nullptr : V2 ? v2 : v1;
    }
};
struct Display : lgfx::LGFX_Device {
    lgfx::Bus_SPI bus;
    bool on() {
        lgfx::i2c::init(PORT, 15, 14);
        for (int i = 0; i < 2; i++) { // TCA9554 expander: power and reset of the panel
            put(0x20, 1, i ? 0xC7 : 0x80);
            put(0x20, 3, uint8_t(~0xC7));
            lgfx::delay(i ? 120 : 20);
        }
        bool v1 = false;
        for (int i = 0; i < 8 && !(v1 = there(0x38)) && !there(0x15); i++)
            lgfx::delay(10);
        auto b = bus.config();
        b.spi_host = SPI2_HOST;
        b.freq_write = 40000000;
        b.spi_3wire = b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = 11;
        b.pin_mosi = b.pin_miso = b.pin_dc = -1;
        b.pin_io0 = 4;
        b.pin_io1 = 5;
        b.pin_io2 = 6;
        b.pin_io3 = 7;
        bus.config(b);
        lgfx::Panel_CO5300 *p = v1 ? (lgfx::Panel_CO5300 *)new Panel<false> : new Panel<true>;
        p->setBus(&bus);
        setPanel(p);
        return init();
    }
};
static Display display;
} // namespace board
static bool ready = false;
void screenStart() {
    ready = board::display.on();
    if (!ready)
        return;
    c = new M5Canvas(&board::display);
    c->setPsram(true);
    c->setColorDepth(16);
    ready = c->createSprite(W, H) != nullptr;
}
void screenLoop() {
    static uint32_t last = 0, count = 0;
    static string shown;
    static int spools = 0;
    if (!ready || (last && millis() - last < 250))
        return;
    last = millis() | 1;
    const NfcCard k = nfcCard();
    const string ip = sys::ip();
    if (count++ % 20 == 0)
        spools = spoolCount();
    const int shift = (int)(millis() / 60000 % 9 - 4) * 12; // the still picture moves a little, so it does not burn in
    const string now = std::to_string(k.nr) + "|" + ip + "|" + std::to_string(spools) + "|" + std::to_string(shift) +
                       (polish() ? "p" : "e") + (sys::setupMode() ? "s" : "") + std::to_string(k.id);
    if (now == shown)
        return;
    shown = now;
    std::lock_guard<std::mutex> l(drawing);
    c->fillScreen(0);
    k.nr ? drawCard(k, ip) : drawIdle(ip, spools, shift);
    c->pushSprite(0, 0);
    board::display.setBrightness(k.nr ? 200 : 90);
}
#else
#include <fstream>
void screenStart() { // tests: draws every screen to PNG files
    c = new M5Canvas();
    c->setColorDepth(16);
    c->createSprite(W, H);
    NfcCard a, b, d;
    a.nr = b.nr = d.nr = 1;
    a.id = 12;
    a.vendor = "Rosa3D";
    a.material = "PETG";
    a.name = "Jungle Green, a long filament name";
    a.color = "1B8A3C";
    a.left = 640;
    a.total = 1000;
    a.location = "Shelf A";
    b.described = true;
    b.vendor = "Polymaker";
    b.material = "PLA";
    b.color = "111111";
    const auto save = [](const char *n) {
        size_t z = 0;
        void *p = c->createPng(&z, 0, 0, W, H);
        std::ofstream(string(n) + ".png", std::ios::binary).write((char *)p, z);
    };
    for (int pl = 0; pl < 2; pl++) {
        setPolish(pl);
        const string s = pl ? "pl-" : "en-";
        const auto go = [&](const char *n, auto f) {
            c->fillScreen(0);
            f();
            save((s + n).c_str());
        };
        go("known", [&] { drawCard(a, "192.168.0.10"); });
        go("new", [&] { drawCard(b, "192.168.0.10"); });
        go("unknown", [&] { drawCard(d, "192.168.0.10"); });
        go("setup", [&] { drawIdle("", 0, 0); });
        go("idle", [&] { drawIdle("192.168.0.10", 23, 0); });
    }
    exit(0);
}
void screenLoop() {}
#endif
#endif
