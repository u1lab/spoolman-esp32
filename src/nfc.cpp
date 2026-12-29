#include "nfc.h"
#include "platform.h"
#include "spoolman.h"
#include <ArduinoJson.h>
#include <mutex>
#include <string.h>
using std::string;
static std::recursive_mutex mN;
using Lock = std::lock_guard<std::recursive_mutex>;
static NfcCard card;
static uint32_t counter = 0, since = 0;
static int lang = -1;

bool polish() {
    Lock l(mN);
    if (lang < 0)
        lang = sys::wczytaj("lang") == "pl";
    return lang;
}
void setPolish(bool pl) {
    Lock l(mN);
    if (polish() != pl && sys::zapisz("lang", pl ? "pl" : "en"))
        lang = pl;
}
static bool api(const char *method, const string &path, const string &query, JsonDocument &out, JsonDocument *in = nullptr) {
    string body;
    if (in)
        serializeJson(*in, body);
    const SpOdp o = spoolman(method, path, query, body);
    return o.kod / 100 == 2 && !deserializeJson(out, o.tresc);
}
int spoolCount() {
    JsonDocument d;
    return api("GET", "/spool", "", d) ? (int)d.size() : 0;
}
static string clean(const char *t, size_t max) { // tag content is foreign: no control characters, cut on a whole letter
    string o;
    for (; t && *t; t++)
        if ((uint8_t)*t >= 32 && *t != 127)
            o += *t;
    if (o.size() > max) {
        while (max && ((uint8_t)o[max] & 0xC0) == 0x80)
            max--;
        o.resize(max);
    }
    return o;
}
static string lower(string t) {
    for (char &c : t)
        c = tolower((uint8_t)c);
    return t;
}
static string hex6(const char *t) {
    string o = clean(t, 16);
    if (!o.empty() && o[0] == '#')
        o.erase(0, 1);
    for (char &c : o)
        c = toupper((uint8_t)c);
    return o.size() >= 6 && o.find_first_not_of("0123456789ABCDEF") == o.npos ? o.substr(0, 6) : "";
}
static float number(JsonVariantConst v) { return v.is<const char *>() ? atof(v | "0") : v | 0.f; }
static void fill(NfcCard &c, JsonVariantConst s) {
    JsonVariantConst f = s["filament"];
    c.id = s["id"] | 0;
    c.vendor = clean(f["vendor"]["name"] | "", 64);
    c.material = clean(f["material"] | "", 32);
    c.name = clean(f["name"] | "", 64);
    c.location = clean(s["location"] | "", 64);
    c.color = hex6(f["color_hex"] | "");
    if (c.color.empty())
        c.color = hex6(string(f["multi_color_hexes"] | "").substr(0, 6).c_str());
    c.left = s["remaining_weight"] | 0.f;
    c.total = s["initial_weight"].isNull() ? f["weight"] | 0.f : s["initial_weight"] | 0.f;
}
static int numberAfter(const string &t, const char *what) {
    const size_t i = t.find(what);
    return i == t.npos ? 0 : atoi(t.c_str() + i + strlen(what));
}
static string decode(const string &t) { // form encoding: content=...
    string o;
    for (size_t i = 0; i < t.size(); i++)
        if (t[i] == '%' && i + 2 < t.size() && isxdigit((uint8_t)t[i + 1]) && isxdigit((uint8_t)t[i + 2])) {
            o += (char)strtol(t.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else
            o += t[i] == '+' ? ' ' : t[i];
    return o;
}
static string fingerprint(string m) { // first 8 bytes of SHA-256, in the form of a tag number
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t H[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto r = [](uint32_t x, int k) { return x >> k | x << (32 - k); };
    const uint64_t bits = m.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56)
        m += '\0';
    for (int i = 7; i >= 0; i--)
        m += (char)(bits >> i * 8);
    for (size_t o = 0; o < m.size(); o += 64) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)(uint8_t)m[o + i * 4] << 24 | (uint8_t)m[o + i * 4 + 1] << 16 | (uint8_t)m[o + i * 4 + 2] << 8 |
                   (uint8_t)m[o + i * 4 + 3];
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + (r(w[i - 15], 7) ^ r(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (r(w[i - 2], 17) ^ r(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(v, H, sizeof v);
        for (int i = 0; i < 64; i++) {
            const uint32_t a = v[7] + (r(v[4], 6) ^ r(v[4], 11) ^ r(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
            const uint32_t b = (r(v[0], 2) ^ r(v[0], 13) ^ r(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 28);
            v[4] += a;
            v[0] = a + b;
        }
        for (int i = 0; i < 8; i++)
            H[i] += v[i];
    }
    char u[17];
    snprintf(u, sizeof u, "%08X%08X", (unsigned)H[0], (unsigned)H[1]);
    return u;
}
string nfcScan(const string &body) {
    string t = body;
    if (!t.compare(0, 8, "content="))
        t = decode(t.substr(8));
    while (!t.empty() && (uint8_t)t.back() <= ' ')
        t.pop_back();
    if (t.size() < 3)
        return "Empty tag";
    NfcCard c;
    JsonDocument tag;
    const size_t a = t.find('{'), b = t.rfind('}');
    const bool json = a != t.npos && b != t.npos && b > a && !deserializeJson(tag, t.substr(a, b - a + 1));
    c.described = json && !strcmp(tag["protocol"] | "", "openspool");
    // the content names the tag, so any tag works, also one with only a link or a text on it
    c.uid = fingerprint(c.described ? t.substr(a, b - a + 1) : t);
    if (json) { // an app that knows the number of the tag sends it as "uid"
        string n;
        for (const char *p = tag["uid"] | ""; *p; p++)
            if (isxdigit((uint8_t)*p))
                n += toupper((uint8_t)*p);
        if (n.size() >= 8 && n.size() <= 32 && n.size() % 2 == 0)
            c.uid = n;
    }

    JsonDocument d;
    bool known = api("GET", "/spool", "allow_archived=true&tag=" + c.uid, d) && d.size();
    if (known)
        fill(c, d[0]);
    if (!known) { // Spoolman labels and links to a spool
        int id = numberAfter(t, "spoolman:s-");
        if (!id)
            id = numberAfter(t, "/spool/show/");
        if (!id)
            id = numberAfter(t, "/spool/");
        if (id && api("GET", "/spool/" + std::to_string(id), "", d)) {
            fill(c, d.as<JsonVariantConst>());
            known = true;
        }
    }
    if (!known && c.described) {
        c.vendor = clean(tag["brand"] | "", 64);
        c.material = clean(tag["type"] | "", 32);
        c.color = hex6(tag["color_hex"] | "");
        const float w = number(tag["weight"]);
        c.left = c.total = w >= 50 && w <= 10000 ? w : 1000;
        int match = -1, exact = -1;
        const int nr = (int)number(tag["nr"]);
        if (api("GET", "/spool", "", d))
            for (size_t i = 0; i < d.size(); i++) {
                NfcCard x;
                fill(x, d[i]);
                if (lower(x.vendor) == lower(c.vendor) && lower(x.material) == lower(c.material) && x.color == c.color) {
                    if (nr && string(d[i]["comment"] | "") == "nr " + std::to_string(nr))
                        exact = i; // tags may carry a number that the owner wrote in the comment
                    match = i;
                    c.similar++;
                }
            }
        if (exact >= 0 || c.similar == 1)
            fill(c, d[exact >= 0 ? exact : match]); // only one can be meant
    }
    Lock l(mN);
    c.nr = ++counter;
    card = c;
    since = sys::ms();
    printf("nfc: %u bytes, %s\n", (unsigned)t.size(), c.id ? ("spool " + std::to_string(c.id)).c_str() : "new spool");
    return "";
}
NfcCard nfcCard() {
    Lock l(mN);
    if (card.nr && sys::ms() - since > 90000)
        card = NfcCard();
    return card;
}
static string show(int id, const string &uid) {
    JsonDocument d;
    if (!api("GET", "/spool/" + std::to_string(id), "", d))
        return "No such spool";
    NfcCard c;
    fill(c, d.as<JsonVariantConst>());
    c.uid = uid;
    c.nr = ++counter;
    card = c;
    since = sys::ms();
    return "";
}
string nfcLink(uint32_t nr, int spool) {
    Lock l(mN);
    if (!nr || card.nr != nr)
        return "Scan the tag again";
    JsonDocument d, q;
    q["uid"] = card.uid;
    if (!api("POST", "/spool/" + std::to_string(spool) + "/tag", "", d, &q))
        return d["message"] | "Could not link the tag";
    return show(spool, card.uid);
}
static float density(const string &m) {
    static const struct {
        const char *name;
        float d;
    } T[] = {{"PETG", 1.27}, {"TPU", 1.21}, {"ABS", 1.04}, {"ASA", 1.07}, {"PA", 1.14}, {"PC", 1.20}, {"PVA", 1.23}};
    for (auto &x : T)
        if (!strncasecmp(m.c_str(), x.name, strlen(x.name)))
            return x.d;
    return 1.24;
}
string nfcAdd(uint32_t nr) {
    Lock l(mN);
    if (!nr || card.nr != nr || !card.described || card.id)
        return "Scan the tag again";
    const NfcCard c = card;
    JsonDocument d;
    int vendor = 0, filament = 0;
    if (!c.vendor.empty()) {
        if (api("GET", "/vendor", "", d))
            for (JsonVariantConst v : d.as<JsonArrayConst>())
                if (lower(v["name"] | "") == lower(c.vendor))
                    vendor = v["id"];
        if (!vendor) {
            JsonDocument q;
            q["name"] = c.vendor;
            if (!api("POST", "/vendor", "", d, &q))
                return "Could not save";
            vendor = d["id"];
        }
    }
    if (api("GET", "/filament", "", d))
        for (JsonVariantConst f : d.as<JsonArrayConst>())
            if ((f["vendor"]["id"] | 0) == vendor && lower(f["material"] | "") == lower(c.material) && hex6(f["color_hex"] | "") == c.color)
                filament = f["id"];
    if (!filament) {
        JsonDocument q;
        q["name"] = c.material + (c.color.empty() ? "" : " " + c.color);
        if (vendor)
            q["vendor_id"] = vendor;
        q["material"] = c.material;
        if (!c.color.empty())
            q["color_hex"] = c.color;
        q["density"] = density(c.material);
        q["diameter"] = 1.75;
        q["weight"] = c.total;
        if (!api("POST", "/filament", "", d, &q))
            return "Could not save";
        filament = d["id"];
    }
    JsonDocument q;
    q["filament_id"] = filament;
    q["initial_weight"] = c.total;
    q["remaining_weight"] = c.left;
    if (!api("POST", "/spool", "", d, &q))
        return "Could not save";
    return nfcLink(nr, d["id"]);
}

// ---- a spool chosen in the web page, waiting for a phone to write it ----
static NfcWrite job;
static uint32_t jobSince = 0;
NfcWrite nfcWrite() {
    Lock l(mN);
    if (job.nr && sys::ms() - jobSince > (job.done ? 30000u : 180000u))
        job = NfcWrite();
    return job;
}
string nfcWriteStart(int spool) {
    Lock l(mN);
    if (!spool) {
        job = NfcWrite();
        return "";
    }
    const string e = show(spool, "");
    if (!e.empty())
        return e;
    job.nr = ++counter;
    job.id = spool;
    job.done = false;
    jobSince = sys::ms();
    return "";
}
string nfcWritten(uint32_t nr, const string &tag) {
    Lock l(mN);
    if (!nr || nfcWrite().nr != nr || job.done)
        return "Choose the spool again";
    string uid;
    for (char ch : tag)
        if (isxdigit((uint8_t)ch))
            uid += toupper((uint8_t)ch);
    if (uid.size() < 8 || uid.size() > 32 || uid.size() % 2)
        return "Not a tag number";
    const string to = "/spool/" + std::to_string(job.id);
    JsonDocument d, q, x;
    if (!api("GET", to, "", d))
        return "No such spool";
    for (const char *k : {"spool", "filament"}) // a tag names one thing: take it away from the previous one
        if (api("GET", string("/") + k, "allow_archived=true&tag=" + uid, d))
            for (JsonVariantConst z : d.as<JsonArrayConst>())
                if (*k == 'f' || (z["id"] | 0) != job.id)
                    spoolman("DELETE", string("/") + k + "/" + std::to_string(z["id"] | 0) + "/tag/" + uid, "", "");
    q["uid"] = uid;
    if (!api("POST", to + "/tag", "", x, &q))
        return "Could not link the tag";
    job.done = true;
    jobSince = sys::ms();
    return show(job.id, uid);
}
