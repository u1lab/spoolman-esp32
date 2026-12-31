// Logic follows spoolman/database and spoolman/api/v1 from Spoolman 0.27.1 (MIT, (c) 2023 Daniel Hultgren). The database is one JSON file.
#include "spoolman.h"
#include "platform.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <string.h>
#include <time.h>
#ifdef ARDUINO
#include <esp_heap_caps.h>
struct Psram : ArduinoJson::Allocator {
    void *allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
    void deallocate(void *p) override { heap_caps_free(p); }
    void *reallocate(void *p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }
};
static Psram pam;
static ArduinoJson::Allocator *const AL = &pam;
#else
static ArduinoJson::Allocator *const AL = ArduinoJson::detail::DefaultAllocator::instance();
#endif
extern "C" {
extern const char SP_MATERIALY[];
extern const unsigned int SP_KATALOG_R;
}
using std::string;
using O = JsonObject;
using W = JsonVariant;
using WC = JsonVariantConst;
static std::recursive_mutex mB;
static JsonDocument B(AL);
static bool wczytane = false;
static std::vector<SpZdarzenie> zdarz;
static bool sluchaja = false;
struct Zle {
    int kod;
    string t;
}; // error returned to the client

// ---- database ----
static JsonArray tab(const char *n) { return B[n].as<JsonArray>(); }
static O wiersz(const char *t, int id) {
    for (O x : tab(t))
        if ((x["id"] | 0) == id)
            return x;
    return O();
}
static O jest(const char *t, const char *nazwa, int id) {
    O x = wiersz(t, id);
    if (x.isNull())
        throw Zle{404, string("No ") + nazwa + " with ID " + std::to_string(id) + " found."};
    return x;
}
static O nowy(const char *t, int id = 0) {
    if (!id) {
        for (O x : tab(t))
            id = std::max(id, x["id"] | 0);
        id++;
    }
    O x = tab(t).add<O>();
    x["id"] = id;
    return x;
}
static void wyrzuc(const char *t, int id) {
    JsonArray a = tab(t);
    for (size_t i = 0; i < a.size(); i++)
        if ((a[i]["id"] | 0) == id) {
            a.remove(i);
            return;
        }
}
static string teraz() {
    time_t t = time(nullptr);
    tm x;
    gmtime_r(&t, &x);
    char b[24];
    strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &x);
    return b;
}
static void zapisz() {
    string o;
    serializeJson(B, o);
    if (!sys::zapisz("spoolman", o))
        throw Zle{507, "Could not write to flash, the last change is not saved."};
}
static string male(string t) {
    for (char &c : t)
        c = tolower((uint8_t)c);
    return t;
}
static string duze(string t) {
    for (char &c : t)
        c = toupper((uint8_t)c);
    return t;
}
static bool tylko(const string &t, const char *z) { return t.find_first_not_of(z) == t.npos; }

// ---- responses, shaped like models.py ----
static string kolor(const char *k) {
    string c = duze(k ? k : "");
    if (!c.empty() && c[0] == '#')
        c.erase(0, 1);
    return (c.size() == 6 || c.size() == 8) && tylko(c, "0123456789ABCDEF") ? c : "";
}
static std::vector<string> podziel(const string &t, char z = ',') {
    std::vector<string> o;
    size_t a = 0, b;
    while ((b = t.find(z, a)) != t.npos) {
        o.push_back(t.substr(a, b - a));
        a = b + 1;
    }
    o.push_back(t.substr(a));
    return o;
}
static string kolory(const char *k) {
    string o;
    int n = 0;
    for (auto &x : podziel(k ? k : "")) {
        const string c = kolor(x.c_str());
        if (!c.empty()) {
            o += (n++ ? "," : "") + c;
        }
    }
    return n > 1 ? o : "";
}
// Texts in a response point into the database instead of being copied: ArduinoJson compares every copied text with all earlier ones,
// which took seconds with 150 spools on the board. The response is written out before the database can change.
static JsonString bez(JsonString t) { return JsonString(t.c_str(), t.size(), true); }
static void daj(O d, JsonString k, WC v) {
    if (v.is<const char *>())
        d[bez(k)] = bez(v.as<JsonString>());
    else
        d[bez(k)] = v;
}
static void przepisz(O z, O d, std::initializer_list<const char *> l) {
    for (const char *k : l)
        if (WC v = z[k]; !v.isNull())
            daj(d, k, v);
    O e = d["extra"].to<O>();
    for (JsonPair p : z["extra"].as<O>())
        daj(e, p.key(), p.value());
}
static void tagi(O z, O d) {
    auto l = d["tags"].to<JsonArray>();
    for (O t : z["tags"].as<JsonArray>()) {
        O n = l.add<O>();
        for (JsonPair p : t)
            daj(n, p.key(), p.value());
    }
}
static void oVendor(O v, O d) { przepisz(v, d, {"id", "registered", "name", "comment", "empty_spool_weight", "external_id"}); }
static void oFilament(O f, O d) {
    przepisz(f, d,
             {"id", "registered", "name", "material", "price", "density", "diameter", "weight", "spool_weight", "article_number", "comment",
              "settings_extruder_temp", "settings_bed_temp", "multi_color_direction", "external_id"});
    if (O v = wiersz("vendor", f["vendor_id"] | 0); !v.isNull())
        oVendor(v, d["vendor"].to<O>());
    const string k = kolor(f["color_hex"]), w = kolory(f["multi_color_hexes"]);
    if (!k.empty())
        d["color_hex"] = k;
    if (!w.empty())
        d["multi_color_hexes"] = w;
    tagi(f, d);
}
static double dlugosc(double g, double gest, double sr) { return gest > 0 && sr > 0 ? g / gest * 1000 / (M_PI * sr * sr / 4) : 0; }
static void oSpool(O s, O d) {
    przepisz(s, d,
             {"id", "registered", "first_used", "last_used", "price", "initial_weight", "spool_weight", "used_weight", "location", "lot_nr",
              "comment"});
    O f = wiersz("filament", s["filament_id"] | 0);
    if (!f.isNull())
        oFilament(f, d["filament"].to<O>());
    const double g = f["density"] | 1.24, sr = f["diameter"] | 1.75, u = s["used_weight"] | 0.0;
    d["used_length"] = dlugosc(u, g, sr);
    WC w = s["initial_weight"].isNull() ? (WC)f["weight"] : (WC)s["initial_weight"];
    if (!w.isNull()) {
        const double r = std::max(w.as<double>() - u, 0.0);
        d["remaining_weight"] = r;
        d["remaining_length"] = dlugosc(r, g, sr);
    }
    d["archived"] = s["archived"] | false;
    tagi(s, d);
}
static void ksztalt(const char *t, O z, O d) {
    if (*t == 's')
        oSpool(z, d);
    else if (*t == 'f')
        oFilament(z, d);
    else
        oVendor(z, d);
}
// The page asks for the spools of every filament on the screen separately. The rows are built once and kept until something changes.
static JsonDocument gotowe[3] = {JsonDocument(AL), JsonDocument(AL), JsonDocument(AL)};
static bool sa[3];
static void zapomnij() {
    for (int i = 0; i < 3; i++) {
        gotowe[i].clear();
        sa[i] = false;
    }
}
static JsonArray wiersze(const char *t) { // read only; only while answering GET
    const int i = *t == 's' ? 0 : *t == 'f' ? 1 : 2;
    if (!sa[i]) {
        auto a = gotowe[i].to<JsonArray>();
        for (O w : tab(t))
            ksztalt(t, w, a.add<O>());
        sa[i] = !gotowe[i].overflowed();
    }
    return gotowe[i].as<JsonArray>();
}
static void zdarzenie(const char *typ, const char *t, O w) {
    if (!sluchaja)
        return;
    JsonDocument d(AL);
    d["type"] = typ;
    d["resource"] = t;
    d["date"] = teraz();
    ksztalt(t, w, d["payload"].to<O>());
    SpZdarzenie z{t, "", w["id"] | 0, ""};
    serializeJson(d, z.tresc);
    if (zdarz.size() > 60)
        zdarz.erase(zdarz.begin());
    zdarz.push_back(std::move(z));
}

static void wczytajBaze() {
    if (!wczytane) {
        wczytane = true;
        const string t = sys::wczytaj("spoolman");
        if (!t.empty() && deserializeJson(B, t)) {
            sys::zapisz("spoolman.bad", t);
            B.clear();
        } // keep an unreadable database for rescue
        for (const char *t : {"vendor", "filament", "spool"})
            if (!B[t].is<JsonArray>())
                B[t].to<JsonArray>();
        if (!B["setting"].is<O>())
            B["setting"].to<O>();
    }
}
static void zacznij() { wczytajBaze(); }
void spoolmanStart() {
    std::lock_guard<std::recursive_mutex> z(mB);
    wczytajBaze();
}

// ---- input validation ----
static void zlePole(const char *k, const string &t) { throw Zle{422, string(k) + "\n" + t}; }
struct Pole {
    const char *k;
    char typ;
    double min, max;
    bool ostro = false;
}; // t text (max length), l number, c integer, d date, b boolean
static string data(const char *t) {
    int r, m, d, h = 0, mi = 0;
    float s = 0;
    int n = 0;
    if (sscanf(t, "%4d-%2d-%2d%*1[T ]%2d:%2d:%f%n", &r, &m, &d, &h, &mi, &s, &n) < 5 && sscanf(t, "%4d-%2d-%2d%n", &r, &m, &d, &n) < 3)
        return "";
    int prz = 0;
    const char *q = t + n;
    if (*q == '+' || *q == '-') {
        int a = 0, b = 0;
        sscanf(q + 1, "%2d:%2d", &a, &b);
        prz = (a * 60 + b) * (*q == '-' ? -1 : 1);
    }
    const int y = m <= 2 ? r - 1 : r, e = y / 400, yo = y - e * 400, dn = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long long dni = (long long)e * 146097 + yo * 365 + yo / 4 - yo / 100 + dn - 719468;
    time_t c = dni * 86400 + h * 3600 + mi * 60 + (int)s - prz * 60;
    tm x;
    gmtime_r(&c, &x);
    char b[40];
    strftime(b, 24, "%Y-%m-%dT%H:%M:%S", &x);
    const int us = (int)lroundf((s - (int)s) * 1000) * 1000;
    if (us)
        snprintf(b + 19, 12, ".%06d", us);
    strcat(b, "Z");
    return b;
}
static void wez(O z, O d, const std::vector<Pole> &pola) {
    for (auto &p : pola) {
        W w = z[p.k];
        if (!z[p.k].is<W>() && w.isNull()) {
            bool ma = false;
            for (JsonPair x : z)
                ma |= x.key() == p.k;
            if (!ma)
                continue;
        }
        if (w.isNull()) {
            d[p.k] = nullptr;
            continue;
        }
        if (p.typ == 't') {
            if (!w.is<const char *>())
                zlePole(p.k, "Input should be a valid string");
            size_t n = 0;
            for (const char *c = w.as<const char *>(); *c; c++)
                n += (*c & 0xC0) != 0x80;
            if (n > p.max)
                zlePole(p.k, "String should have at most " + std::to_string((int)p.max) + " characters");
            if (n < p.min)
                zlePole(p.k, "String should have at least " + std::to_string((int)p.min) + " character");
            d[p.k] = w;
        } else if (p.typ == 'b') {
            if (!w.is<bool>())
                zlePole(p.k, "Input should be a valid boolean");
            d[p.k] = w;
        } else if (p.typ == 'd') {
            const string t = w.is<const char *>() ? data(w.as<const char *>()) : "";
            if (t.empty())
                zlePole(p.k, "Input should be a valid datetime");
            d[p.k] = t;
        } else {
            double x;
            if (w.is<double>())
                x = w.as<double>();
            else {
                char *e = nullptr;
                const char *c = w.is<const char *>() ? w.as<const char *>() : "";
                x = strtod(c, &e);
                if (!*c || *e)
                    zlePole(p.k, "Input should be a valid number");
            }
            if (p.typ == 'c' && x != std::floor(x))
                zlePole(p.k, "Input should be a valid integer");
            if (p.ostro ? x <= p.min : x < p.min)
                zlePole(p.k, p.ostro ? "Input should be greater than 0" : "Input should be greater than or equal to 0");
            if (p.typ == 'c')
                d[p.k] = (long long)x;
            else
                d[p.k] = x;
        }
    }
}
static void polaDod(const char *t, JsonDocument &d) {
    deserializeJson(d, B["setting"][string("extra_fields_") + t] | "[]");
    if (!d.is<JsonArray>())
        d.to<JsonArray>();
}
static bool calk(WC x) { return x.is<long long>() && !x.is<bool>(); }
static bool licz(WC x) { return x.is<double>() && !x.is<bool>(); }
static string zlaWartosc(WC f, const string &v) {
    if (v.size() > 65535)
        return "Value is too big, max size is 65535 characters.";
    JsonDocument d(AL);
    if (deserializeJson(d, v))
        return "Value is not valid JSON.";
    const string t = f["field_type"] | "";
    WC x = d.as<WC>();
    JsonArrayConst a = x;
    if (t == "text" || t == "datetime")
        return x.is<const char *>() ? "" : "Value is not a string.";
    if (t == "integer")
        return calk(x) ? "" : "Value is not an integer.";
    if (t == "float")
        return licz(x) ? "" : "Value is not a float.";
    if (t == "boolean")
        return x.is<bool>() ? "" : "Value is not a boolean.";
    if (t == "integer_range" || t == "float_range") {
        if (!x.is<JsonArrayConst>())
            return "Value is not a list.";
        if (a.size() != 2)
            return "Value list must have exactly two values.";
        for (WC y : a)
            if (!y.isNull() && !(t[0] == 'i' ? calk(y) : licz(y)))
                return t[0] == 'i' ? "Value list must contain only integers or null." : "Value list must contain only floats or null.";
        return "";
    }
    const auto ma = [&](WC y) {
        for (WC c : f["choices"].as<JsonArrayConst>())
            if (c == y)
                return true;
        return false;
    };
    if (f["multi_choice"] | false) {
        if (!x.is<JsonArrayConst>())
            return "Value is not a list.";
        for (WC y : a) {
            if (!y.is<const char *>())
                return "Value list must contain only strings.";
            if (!ma(y))
                return "Value list contains invalid choices.";
        }
        return "";
    }
    if (!x.is<const char *>())
        return "Value is not a string.";
    return ma(x) ? "" : "Value is not a valid choice.";
}
static void dodatkowe(const char *t, O z, O w) {
    if (z["extra"].isNull()) {
        if (w["extra"].isNull())
            w["extra"].to<O>();
        return;
    }
    if (!z["extra"].is<O>())
        zlePole("extra", "Input should be a valid dictionary");
    JsonDocument p(AL);
    polaDod(t, p);
    if (w["extra"].isNull())
        w["extra"].to<O>();
    for (JsonPair x : z["extra"].as<O>()) {
        WC f;
        for (WC q : p.as<JsonArrayConst>())
            if (x.key() == (q["key"] | ""))
                f = q;
        const string k = x.key().c_str();
        if (f.isNull())
            throw Zle{400, "Unknown extra field " + k + "."};
        if (x.value().isNull())
            continue;
        if (!x.value().is<const char *>())
            zlePole("extra", "Input should be a valid string");
        const string e = zlaWartosc(f, x.value().as<const char *>());
        if (!e.empty())
            throw Zle{400, "Invalid extra field for key " + k + ": " + e};
    }
    for (JsonPair x : z["extra"].as<O>())
        if (x.value().isNull())
            w["extra"].remove(x.key());
        else
            w["extra"][x.key()] = x.value();
}

// ---- list queries ----
using Q = std::map<string, string>;
static string odkoduj(const string &t) {
    string o;
    for (size_t i = 0; i < t.size(); i++)
        if (t[i] == '+')
            o += ' ';
        else if (t[i] == '%' && i + 2 < t.size() && isxdigit((uint8_t)t[i + 1]) && isxdigit((uint8_t)t[i + 2])) {
            o += (char)strtol(t.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else
            o += t[i];
    return o;
}
static Q pytanie(const string &t) {
    Q q;
    if (t.empty())
        return q;
    for (auto &x : podziel(t, '&')) {
        const size_t i = x.find('=');
        if (!x.empty())
            q[odkoduj(x.substr(0, i))] = i == x.npos ? "" : odkoduj(x.substr(i + 1));
    }
    return q;
}
static const string *ma(const Q &q, const char *a, const char *b = nullptr) {
    auto i = q.find(a);
    if (i == q.end() && b)
        i = q.find(b);
    return i == q.end() ? nullptr : &i->second;
}
static bool tak(const Q &q, const char *k) {
    const string *s = ma(q, k);
    return s && (male(*s) == "true" || *s == "1");
}
static WC idz(WC d, const string &sc) {
    WC x = d;
    for (auto &k : podziel(sc, '.'))
        x = x[k];
    return x;
}
static std::vector<string> wyrazy(const string &v) {
    std::vector<string> o;
    size_t p = 0;
    while (true) {
        if (v[p] == '"' && p < v.size()) {
            const size_t e = v.find("\",", p + 1);
            if (e != v.npos) {
                o.push_back(v.substr(p, e + 1 - p));
                p = e + 2;
                continue;
            }
            if (p + 1 < v.size() && v.back() == '"') {
                o.push_back(v.substr(p));
                return o;
            }
        }
        const size_t c = v.find(',', p);
        if (c == v.npos) {
            o.push_back(v.substr(p));
            return o;
        }
        o.push_back(v.substr(p, c - p));
        p = c + 1;
    }
}
static bool jakTekst(WC x, const string &f) {
    const string w = x | "";
    for (auto &t : wyrazy(f)) {
        if (t.empty()) {
            if (w.empty())
                return true;
        } else if (t.size() > 1 && t[0] == '"' && t.back() == '"') {
            if (!x.isNull() && w == t.substr(1, t.size() - 2))
                return true;
        } else if (!x.isNull() && male(w).find(male(t)) != string::npos)
            return true;
    }
    return false;
}
static bool jakId(WC x, const string &f) {
    for (auto &t : podziel(f)) {
        if (t.empty() || !tylko(t, "-0123456789"))
            zlePole("id", "String should match pattern '^-?\\d+(,-?\\d+)*$'");
        const int n = atoi(t.c_str());
        if (n == -1 ? x.isNull() : (x | 0) == n && !x.isNull())
            return true;
    }
    return false;
}
static bool jakData(WC x, const string &f) {
    const string w = x | "";
    const auto g = [](const string &t) {
        const string o = data(t.c_str());
        if (o.empty())
            throw Zle{400, "Invalid datetime '" + t + "'. Expected an ISO 8601 datetime, e.g. 2024-05-01T00:00:00Z."};
        return o;
    };
    for (auto t : podziel(f)) {
        if (t.empty()) {
            if (w.empty())
                return true;
            continue;
        }
        if (t.size() > 1 && t[0] == '"' && t.back() == '"')
            t = t.substr(1, t.size() - 2);
        const size_t i = t.find('|');
        if (i == t.npos) {
            if (g(t) == w)
                return true;
            continue;
        }
        const string a = t.substr(0, i), b = t.substr(i + 1);
        if (a.empty() && b.empty())
            throw Zle{400, "Invalid datetime range filter: '" + t + "'. Expected '<start>|<end>' with at least one end given."};
        if (!w.empty() && (a.empty() || w >= g(a)) && (b.empty() || w <= g(b)))
            return true;
    }
    return false;
}
static double liczbaZ(const string &t, bool c, const string &zly) {
    char *e;
    const double x = strtod(t.c_str(), &e);
    if (t.empty() || *e || (c && x != std::floor(x)))
        throw Zle{400, zly};
    return x;
}
static bool jakDodatek(WC x, const string &f, WC pole) { // extra.*: the value is JSON inside a string, comparison depends on the field type
    const string t = pole["field_type"] | "", k = pole["key"] | "", sur = x | "";
    JsonDocument d(AL);
    const bool jestW = !x.isNull() && !deserializeJson(d, sur);
    const string w = d.is<const char *>() ? d.as<const char *>() : "";
    bool wynik = false;
    for (auto &cz : wyrazy(f)) {
        if (cz.empty()) {
            wynik |= !jestW || d.isNull() || (d.is<const char *>() && w.empty()) || (t == "boolean" && sur == "false");
            continue;
        }
        const bool dokl = cz[0] == '"' && cz.back() == '"';
        const string v = dokl ? cz.substr(1, cz.size() > 1 ? cz.size() - 2 : 0) : cz;
        const size_t i = v.find(':');
        const bool zakr = i != v.npos;
        const string a = zakr ? v.substr(0, i) : "", b = zakr ? v.substr(i + 1) : "";
        const bool cal = t[0] == 'i';
        if (t == "text")
            wynik |= jestW && (dokl ? w == v : male(w).find(male(v)) != string::npos);
        else if (t == "integer" || t == "float") {
            const string zly = "Invalid " + t + (zakr ? " range" : "") + " filter value for '" + k + "': " + v;
            const double y = d.as<double>();
            if (zakr) {
                if (a.empty() && b.empty())
                    throw Zle{400, zly};
                const bool p = a.empty() || y >= liczbaZ(a, cal, zly), r = b.empty() || y <= liczbaZ(b, cal, zly);
                wynik |= jestW && p && r;
            } else {
                const double z = liczbaZ(v, cal, zly);
                wynik |= jestW && y == z;
            }
        } else if (t == "boolean") {
            const string m = male(v);
            const bool p = m == "true" || m == "1" || m == "yes", n = m == "false" || m == "0" || m == "no";
            if (!p && !n)
                throw Zle{400, "Invalid boolean filter value: '" + v + "'"};
            wynik |= jestW && d.is<bool>() && d.as<bool>() == p;
        } else if (t == "choice") {
            if (pole["multi_choice"] | false) {
                for (WC y : d.as<JsonArrayConst>())
                    wynik |= v == (y | "");
            } else
                wynik |= jestW && w == v;
        } else if (t == "datetime") {
            const size_t j = v.find('|');
            if (j == v.npos)
                wynik |= jestW && w == v;
            else {
                const string p = v.substr(0, j), r = v.substr(j + 1);
                if (p.empty() && r.empty())
                    throw Zle{400, "Invalid datetime range filter: '" + v + "'. Expected '<start>|<end>' with at least one end given."};
                wynik |= jestW && (p.empty() || w >= p) && (r.empty() || w <= r);
            }
        } else {
            if (!zakr || (a.empty() && b.empty()))
                throw Zle{400, "Invalid range filter value for '" + k + "': " + v + ". Expected '<min>:<max>'."};
            const string zly = "Invalid " + string(cal ? "integer" : "float") + " range filter value for '" + k + "': " + v;
            const bool p = a.empty() || (d[0] | -1e300) >= liczbaZ(a, cal, zly), r = b.empty() || (d[1] | 1e300) <= liczbaZ(b, cal, zly);
            wynik |= jestW && p && r;
        }
    }
    return wynik;
}
static bool dodatkiPasuja(const Q &q, const char *pre, WC e, const char *typ) {
    const size_t n = strlen(pre);
    for (auto &p : q)
        if (!p.first.compare(0, n, pre)) {
            JsonDocument d(AL);
            polaDod(typ, d);
            const string k = p.first.substr(n);
            WC f;
            for (WC x : d.as<JsonArrayConst>())
                if (k == (x["key"] | ""))
                    f = x;
            if (!f.isNull() && !jakDodatek(e[k], p.second, f))
                return false;
        }
    return true;
}
struct Sort {
    string k;
    bool mal;
};
static std::vector<Sort> sorty(const Q &q) {
    std::vector<Sort> o;
    const string *s = ma(q, "sort");
    if (!s)
        return o;
    for (auto t : podziel(*s)) {
        while (!t.empty() && t[0] == ' ')
            t.erase(0, 1);
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        if (t.empty())
            continue;
        const size_t i = t.find(':');
        if (i == t.npos)
            throw Zle{400, "Invalid sort '" + t + "', expected the form 'field:asc' or 'field:desc'."};
        if (!i)
            throw Zle{400, "Invalid sort '" + t + "', no field name was given."};
        const string k = male(t.substr(i + 1));
        if (k != "asc" && k != "desc")
            throw Zle{400,
                      "Invalid sort direction '" + t.substr(i + 1) + "' for field '" + t.substr(0, i) + "', expected 'asc' or 'desc'."};
        o.push_back({t.substr(0, i), k == "desc"});
    }
    return o;
}
struct Klucz {
    bool brak = true, tekst = false;
    double l = 0;
    string t;
};
static Klucz klucz(WC x) {
    Klucz k;
    if (x.isNull())
        return k;
    k.brak = false;
    if (x.is<const char *>()) {
        k.tekst = true;
        k.t = x.as<const char *>();
    } else
        k.l = x.as<double>();
    return k;
}
static int porownaj(const Klucz &a, const Klucz &b, bool mal) {
    if (a.brak != b.brak)
        return a.brak ? 1 : -1;
    if (a.brak)
        return 0;
    const int r = a.tekst || b.tekst ? a.t.compare(b.t) : a.l < b.l ? -1 : a.l > b.l;
    return mal ? -r : r;
}
static Klucz kluczDod(WC x) {
    JsonDocument d(AL);
    if (x.isNull() || deserializeJson(d, x.as<const char *>()))
        return Klucz();
    if (d.is<JsonArray>())
        return klucz(d[0]);
    return klucz(d.as<WC>());
}
static std::vector<Klucz> kluczeSortu(WC d, const string &k, char t) {
    if (const size_t i = k.find("extra."); i != k.npos)
        return {kluczDod(idz(d, k))};
    if (k == "filament.combined_name")
        return {klucz(d["filament"]["vendor"]["name"]), klucz(d["filament"]["name"])};
    if (k == "price" && t == 's')
        return {klucz(d["price"].isNull() ? d["filament"]["price"] : d["price"])};
    return {klucz(idz(d, k))};
}
template <class T>
static void sortuj(std::vector<T> &l, const std::vector<Sort> &so, std::function<std::vector<Klucz>(const T &, const string &)> f) {
    std::vector<std::pair<std::vector<std::vector<Klucz>>, T>> z;
    for (auto &x : l) {
        std::vector<std::vector<Klucz>> k;
        for (auto &s : so)
            k.push_back(f(x, s.k));
        z.push_back({k, x});
    }
    std::stable_sort(z.begin(), z.end(), [&](const auto &a, const auto &b) {
        for (size_t i = 0; i < so.size(); i++)
            for (size_t j = 0; j < a.first[i].size(); j++)
                if (const int r = porownaj(a.first[i][j], b.first[i][j], so[i].mal))
                    return r < 0;
        return false;
    });
    for (size_t i = 0; i < l.size(); i++)
        l[i] = z[i].second;
}
static string normUid(const string &t) {
    string o;
    for (char c : t)
        if (!strchr(":_.- \t\r\n", c))
            o += toupper((uint8_t)c);
    if (!o.compare(0, 2, "0X"))
        o.erase(0, 2);
    if (o.empty())
        throw Zle{400, "A tag UID must not be empty."};
    if (o.find_first_not_of("0123456789ABCDEF") != o.npos)
        throw Zle{400, "\"" + t + "\" is not a valid tag UID. A UID must be hexadecimal."};
    if (o.size() > 64)
        throw Zle{400, "A tag UID can be at most 64 hex characters."};
    if (o.size() % 2)
        throw Zle{400, "A tag UID must contain a whole number of bytes (an even number of hex characters)."};
    return o;
}
static bool maTag(WC d, const string &u) {
    for (WC t : d["tags"].as<JsonArrayConst>())
        if (u == (t["uid"] | ""))
            return true;
    return false;
}
static bool filPasuje(const Q &q, WC f, const string &p) { // p: "filament." for spools
    const auto a = [&](const char *k, const char *stare, const char *sc, bool id) {
        const string *v = ma(q, (p + k).c_str(), stare);
        return !v || (id ? jakId(idz(f, sc), *v) : jakTekst(idz(f, sc), *v));
    };
    return a("name", p.empty() ? nullptr : "filament_name", "name", false) &&
           a("material", p.empty() ? nullptr : "filament_material", "material", false) &&
           (!f["vendor"].isNull() || !ma(q, (p + "vendor.name").c_str(), "vendor_name")) &&
           a("vendor.name", "vendor_name", "vendor.name", false) && a("vendor.id", "vendor_id", "vendor.id", true) &&
           a("multi_color_direction", nullptr, "multi_color_direction", false) &&
           dodatkiPasuja(q, (p + "extra.").c_str(), f["extra"], "filament") &&
           dodatkiPasuja(q, (p + "vendor.extra.").c_str(), f["vendor"]["extra"], "vendor");
}
static bool szpPasuje(const Q &q, WC s) {
    if (!tak(q, "allow_archived") && (s["archived"] | false))
        return false;
    if (const string *v = ma(q, "filament.id", "filament_id"); v && !jakId(s["filament"]["id"], *v))
        return false;
    for (const char *k : {"location", "lot_nr"})
        if (const string *v = ma(q, k); v && !jakTekst(s[k], *v))
            return false;
    for (const char *k : {"first_used", "last_used", "registered"})
        if (const string *v = ma(q, k); v && !jakData(s[k], *v))
            return false;
    if (const string *v = ma(q, "tag"); v && !maTag(s, normUid(*v)))
        return false;
    return filPasuje(q, s["filament"], "filament.") && dodatkiPasuja(q, "extra.", s["extra"], "spool");
}
static void strona(const Q &q, size_t n, size_t &od, size_t &doo) {
    const string *l = ma(q, "limit"), *o = ma(q, "offset");
    for (const string *x : {l, o})
        if (x && (x->empty() || !tylko(*x, "0123456789")))
            zlePole(x == l ? "limit" : "offset", "Input should be a valid integer, unable to parse string as an integer");
    od = l && o ? std::min(n, (size_t)std::max(0, atoi(o->c_str()))) : 0;
    doo = l ? std::min(n, od + (size_t)std::max(0, atoi(l->c_str()))) : n;
}

// ---- colours ----
static void lab(const string &h, double *o) {
    double c[3];
    for (int i = 0; i < 3; i++) {
        c[i] = strtol(h.substr(i * 2, 2).c_str(), nullptr, 16) / 255.0;
        c[i] = c[i] <= .04045 ? c[i] / 12.92 : pow((c[i] + .055) / 1.055, 2.4);
    }
    double x = (c[0] * .4124 + c[1] * .3576 + c[2] * .1805) / .95047, y = c[0] * .2126 + c[1] * .7152 + c[2] * .0722,
           z = (c[0] * .0193 + c[1] * .1192 + c[2] * .9505) / 1.08883;
    const auto f = [](double v) { return v > .008856 ? cbrt(v) : 7.787 * v + 16 / 116.0; };
    x = f(x);
    y = f(y);
    z = f(z);
    o[0] = 116 * y - 16;
    o[1] = 500 * (x - y);
    o[2] = 200 * (y - z);
}
static double odleglosc(const string &a, const string &b) {
    double p[3], r[3];
    lab(a, p);
    lab(b, r);
    const double l = p[0] - r[0], da = p[1] - r[1], db = p[2] - r[2], c1 = hypot(p[1], p[2]), c = c1 - hypot(r[1], r[2]),
                 h = std::max(0.0, da * da + db * db - c * c), sc = c / (1 + .045 * c1), sh = sqrt(h) / (1 + .015 * c1);
    return sqrt(l * l + sc * sc + sh * sh);
}
static double doKoloru(WC f, const string &k) {
    double m = 1e9;
    const string c = f["color_hex"] | (f["multi_color_hexes"] | "");
    if (c.empty())
        return m;
    for (auto &x : podziel(c))
        if (x.size() >= 6)
            m = std::min(m, odleglosc(k, x));
    return m;
}
static string kolorZTekstu(string t) {
    t = male(t);
    if (!t.empty() && t[0] == '#')
        t.erase(0, 1);
    if (t.size() == 6 && tylko(t, "0123456789abcdef"))
        return t;
    if (t.size() == 3 && tylko(t, "0123456789abcdef"))
        return {t[0], t[0], t[1], t[1], t[2], t[2]};
    static const char *const N[][2] = {{"black", "000000"},  {"white", "ffffff"},  {"red", "ff0000"},    {"green", "008000"},
                                       {"blue", "0000ff"},   {"yellow", "ffff00"}, {"orange", "ffa500"}, {"purple", "800080"},
                                       {"pink", "ffc0cb"},   {"brown", "a52a2a"},  {"grey", "808080"},   {"gray", "808080"},
                                       {"silver", "c0c0c0"}, {"gold", "ffd700"},   {"beige", "f5f5dc"},  {"cyan", "00ffff"}};
    for (auto &x : N)
        if (t == x[0])
            return x[1];
    return "";
}

static SpOdp js(JsonDocument &d, int kod = 200) {
    SpOdp o;
    o.kod = kod;
    serializeJson(d, o.tresc);
    return o;
}
static SpOdp lista(const char *t, const Q &q) {
    JsonDocument d(AL);
    std::vector<O> l;
    const string *k = ma(q, "color_hex"), *pr = ma(q, "color_similarity_threshold");
    const string hex = k ? kolor(k->c_str()) : "";
    for (O x : wiersze(t)) {
        bool ok;
        if (*t == 's')
            ok = szpPasuje(q, x);
        else {
            ok = true;
            for (const char *p : {"name", "external_id"})
                if (const string *v = ma(q, p); v && !jakTekst(x[p], *v))
                    ok = false;
            if (*t == 'f') {
                ok = ok && filPasuje(q, x, "");
                if (const string *v = ma(q, "article_number"); v && !jakTekst(x["article_number"], *v))
                    ok = false;
                if (const string *v = ma(q, "tag"); v && !maTag(x, normUid(*v)))
                    ok = false;
                if (k && (hex.empty() || doKoloru(x, hex) > (pr ? atof(pr->c_str()) : 20)))
                    ok = false;
            } else
                ok = ok && dodatkiPasuja(q, "extra.", x["extra"], "vendor");
        }
        if (ok)
            l.push_back(x);
    }
    const auto so = sorty(q);
    for (auto &s : so)
        if (s.k.compare(0, 6, "extra.") && s.k != "filament.combined_name") { // only fields that exist
            static const char F[] =
                " id registered name vendor_id material price density diameter weight spool_weight article_number comment "
                "settings_extruder_temp settings_bed_temp color_hex multi_color_hexes multi_color_direction external_id ",
                              V[] = " id registered name empty_spool_weight comment external_id ",
                              Sz[] = " id registered first_used last_used filament_id price initial_weight spool_weight used_weight "
                                     "remaining_weight used_length remaining_length location lot_nr comment archived ";
            string r = s.k;
            const char *gdzie = *t == 's' ? Sz : *t == 'f' ? F : V;
            const char *co = *t == 's' ? "Spool" : *t == 'f' ? "Filament" : "Vendor";
            if (*t == 's' && !r.compare(0, 9, "filament.")) {
                r.erase(0, 9);
                gdzie = F;
                co = "Filament";
            }
            if (*t != 'v' && gdzie == F && !r.compare(0, 7, "vendor.")) {
                r.erase(0, 7);
                gdzie = V;
                co = "Vendor";
            }
            const string p = r.substr(0, r.find('.'));
            if (!strstr(gdzie, (" " + p + " ").c_str()))
                throw Zle{400, "Invalid field name '" + r + "', '" + p + "' is not a valid field on '" + co + "'."};
        }
    sortuj<O>(l, so, [&](const O &x, const string &s) { return kluczeSortu(x, s, *t); });
    size_t od, doo;
    strona(q, l.size(), od, doo);
    auto w = d.to<JsonArray>();
    for (size_t i = od; i < doo; i++)
        w.add(l[i]);
    SpOdp o = js(d);
    o.nagl.push_back({"x-total-count", std::to_string(l.size())});
    return o;
}
static SpOdp grupy(const Q &q) {
    const string *gb = ma(q, "group_by");
    if (!gb)
        zlePole("group_by", "Field required");
    const string g = *gb;
    const bool enc = g == "filament" || g == "vendor", pusteTez = tak(q, "include_empty"), dod = !g.compare(0, 6, "extra.");
    if (!enc && g != "material" && g != "location" && !dod)
        throw Zle{400, "Invalid group_by field '" + g +
                           "'. Must be one of ['filament', 'location', 'material', 'vendor'] or 'extra.<spool extra field key>'."};
    if (pusteTez && !enc)
        throw Zle{400, "include_empty is only supported when grouping by filament or vendor, not by '" + g + "'."};
    if (pusteTez) {
        string n;
        for (const char *k : {"location", "lot_nr", "first_used", "last_used", "registered"})
            if (ma(q, k))
                n += (n.empty() ? "" : ", ") + string(k);
        for (auto &p : q)
            if (!p.first.compare(0, 6, "extra.")) {
                n += n.empty() ? "spool extra fields" : ", spool extra fields";
                break;
            }
        if (!n.empty())
            throw Zle{400, "include_empty cannot be combined with filters on the spools themselves (" + n +
                               "); a filament with no spools has no value for them."};
    }
    struct Gr {
        Klucz k;
        string tekst;
        int id = 0, n = 0, uz = 0;
        double razem = 0;
        string ost;
        std::set<int> fil;
        O e, f;
        std::vector<O> sz;
    };
    std::map<string, Gr> m;
    JsonDocument fr(AL), d(AL);
    auto fa = fr.to<JsonArray>();
    std::vector<O> fl;
    for (O x : wiersze("filament")) {
        if (filPasuje(q, x, "filament.")) {
            const string *v = ma(q, "filament.id", "filament_id");
            if (!v || jakId(x["id"], *v))
                fl.push_back(x);
        }
    }
    const auto do_ = [&](O f, WC s) -> Gr & {
        WC k = g == "filament"   ? (WC)f["id"]
               : g == "vendor"   ? (WC)f["vendor"]["id"]
               : g == "material" ? (WC)f["material"]
               : dod             ? s["extra"][g.substr(6)]
                                 : s[g];
        string t;
        if (dod) {
            const Klucz z = kluczDod(k);
            t = z.t;
        } else if (k.is<const char *>())
            t = k.as<const char *>();
        else if (!k.isNull())
            t = std::to_string(k.as<int>());
        Gr &x = m[t];
        x.tekst = t;
        x.k.brak = t.empty();
        x.k.tekst = !enc;
        x.k.t = t;
        x.k.l = atoi(t.c_str());
        x.id = atoi(t.c_str());
        if (x.f.isNull())
            x.f = f;
        return x;
    };
    if (pusteTez) {
        if (g == "vendor")
            for (O v : tab("vendor")) {
                const string *a1 = ma(q, "filament.vendor.id", "vendor_id"), *a2 = ma(q, "filament.vendor.name", "vendor_name");
                if ((a1 && !jakId(v["id"], *a1)) || (a2 && !jakTekst(v["name"], *a2)) || ma(q, "filament.name") ||
                    ma(q, "filament.material") || ma(q, "filament.id"))
                    continue;
                Gr &x = m[std::to_string(v["id"] | 0)];
                x.tekst = std::to_string(v["id"] | 0);
                x.id = v["id"];
                x.k = klucz(v["id"]);
                O q2 = fa.add<O>();
                oVendor(v, q2["vendor"].to<O>());
                x.f = q2;
            }
        for (O f : fl)
            if (g == "filament" || !f["vendor"].isNull()) {
                Gr &x = do_(f, WC());
                if (g == "vendor")
                    x.fil.insert(f["id"] | 0);
            }
    }
    for (O x : wiersze("spool")) {
        if (!szpPasuje(q, x) || (pusteTez && g == "vendor" && x["filament"]["vendor"].isNull()))
            continue;
        Gr &z = do_(x["filament"], x);
        z.n++;
        z.uz += (x["used_weight"] | 0.0) > 0;
        z.razem += x["remaining_weight"] | 0.0;
        const string u = x["last_used"] | "";
        if (u > z.ost)
            z.ost = u;
        z.fil.insert(x["filament"]["id"] | 0);
        z.sz.push_back(x);
    }
    std::vector<Gr *> l;
    int szt = 0;
    double waga = 0;
    for (auto &x : m) {
        l.push_back(&x.second);
        szt += x.second.n;
        waga += x.second.razem;
    }
    std::stable_sort(l.begin(), l.end(),
                     [&](Gr *p, Gr *r2) { return p->k.brak != r2->k.brak ? p->k.brak : porownaj(p->k, r2->k, false) < 0; });
    const auto tyt = [&](Gr *x) { return g == "filament" ? klucz(x->f["name"]) : g == "vendor" ? klucz(x->f["vendor"]["name"]) : x->k; };
    std::vector<Sort> so;
    for (auto &s : sorty(q))
        if (!s.k.compare(0, 6, "group.")
                ? strstr("spool_count in_use_count total_remaining last_used title vendor_name filament_count", s.k.c_str() + 6) != nullptr
                : !s.k.compare(0, 9, "filament."))
            so.push_back(s);
    if (so.empty())
        so.push_back({"group.title", false});
    sortuj<Gr *>(l, so, [&](Gr *const &x, const string &s) -> std::vector<Klucz> {
        const auto li = [](double v) {
            Klucz k;
            k.brak = false;
            k.l = v;
            return k;
        };
        if (s == "group.spool_count")
            return {li(x->n)};
        if (s == "group.in_use_count")
            return {li(x->uz)};
        if (s == "group.total_remaining")
            return {li(x->razem)};
        if (s == "group.last_used") {
            Klucz k;
            k.brak = x->ost.empty();
            k.tekst = true;
            k.t = x->ost;
            return {k};
        }
        if (s == "group.title")
            return {tyt(x)};
        if (s == "group.vendor_name")
            return {klucz(x->f["vendor"]["name"]), klucz(x->f["vendor"]["id"])};
        if (s == "group.filament_count")
            return {li(x->fil.size())};
        return kluczeSortu(x->f, s.substr(9), 'f');
    });
    size_t od, doo;
    strona(q, l.size(), od, doo);
    auto w = d.to<JsonArray>();
    for (size_t i = od; i < doo; i++) {
        Gr &x = *l[i];
        O o = w.add<O>();
        o["group_by"] = g;
        if (!x.k.brak)
            o["key"] = x.tekst;
        o["spool_count"] = x.n;
        o["in_use_count"] = x.uz;
        o["total_remaining_weight"] = x.razem;
        if (!x.ost.empty())
            o["last_used"] = x.ost;
        if (g == "filament")
            o["filament"] = x.f;
        if (g == "vendor") {
            if (!x.k.brak)
                o["vendor"] = x.f["vendor"];
            o["filament_count"] = x.fil.size();
        }
        if (tak(q, "preview") && enc && !x.k.brak) {
            if (g == "filament") {
                auto p = o["spools"].to<JsonArray>();
                for (size_t j = 0; j < x.sz.size() && j < 5; j++) {
                    O s = p.add<O>();
                    s["id"] = x.sz[j]["id"];
                    WC iw = x.sz[j]["initial_weight"].isNull() ? x.f["weight"] : x.sz[j]["initial_weight"];
                    if (!iw.isNull()) {
                        s["initial_weight"] = iw;
                        s["remaining_weight"] = x.sz[j]["remaining_weight"];
                    }
                }
            } else {
                std::vector<O> y;
                for (O f : fl)
                    if ((f["vendor"]["id"] | 0) == x.id)
                        y.push_back(f);
                std::stable_sort(y.begin(), y.end(), [](O p, O r2) { return porownaj(klucz(p["name"]), klucz(r2["name"]), false) < 0; });
                auto p = o["filaments"].to<JsonArray>();
                for (size_t j = 0; j < y.size() && j < 4; j++) {
                    O s = p.add<O>();
                    for (const char *k : {"id", "color_hex", "multi_color_hexes", "multi_color_direction"})
                        if (!y[j][k].isNull())
                            s[k] = y[j][k];
                }
            }
        }
    }
    SpOdp o = js(d);
    char b[32];
    snprintf(b, sizeof b, "%.10g", waga);
    o.nagl = {{"x-total-count", std::to_string(l.size())}, {"x-total-spools", std::to_string(szt)}, {"x-total-remaining-weight", b}};
    return o;
}
static SpOdp szukaj(const Q &q) {
    const string *t = ma(q, "q");
    if (!t || t->empty())
        zlePole("q", "Field required");
    const int lim = ma(q, "limit") ? atoi(ma(q, "limit")->c_str()) : 20,
              ile = ma(q, "spools_per_filament") ? atoi(ma(q, "spools_per_filament")->c_str()) : 0;
    const double pr = ma(q, "color_similarity_threshold") ? atof(ma(q, "color_similarity_threshold")->c_str()) : 20;
    const bool arch = tak(q, "allow_archived");
    std::vector<string> sl;
    {
        string x;
        for (char c : male(*t) + " ")
            if (isspace((uint8_t)c)) {
                if (!x.empty() && std::find(sl.begin(), sl.end(), x) == sl.end() && sl.size() < 8)
                    sl.push_back(x);
                x.clear();
            } else
                x += c;
    }
    JsonDocument d(AL), r(AL);
    auto a = r.to<JsonArray>();
    auto os = d["spools"].to<JsonArray>(), of = d["filaments"].to<JsonArray>(), ov = d["vendors"].to<JsonArray>();
    string caly = *t;
    while (!caly.empty() && isspace((uint8_t)caly.back()))
        caly.pop_back();
    while (!caly.empty() && isspace((uint8_t)caly[0]))
        caly.erase(0, 1);
    const string hex = kolorZTekstu(caly);
    d["is_color_query"] = !hex.empty();
    if (sl.empty())
        return js(d);
    struct Tr {
        O x;
        string pole;
        int ranga;
        double kol;
    };
    const auto oc = [&](const std::vector<std::pair<const char *, int>> &pola, O x, const char *typ, Tr &w) {
        int zla = -1;
        bool maN = false;
        int naj = 0;
        std::vector<std::tuple<string, string, int>> p;
        for (auto &f : pola)
            p.push_back({f.first, idz(x, f.first) | "", f.second});
        JsonDocument dd(AL);
        polaDod(typ, dd);
        for (O f : dd.as<JsonArray>())
            if (const string ft = f["field_type"] | ""; ft == "text" || ft == "choice")
                p.push_back({string("extra.") + (f["key"] | ""), x["extra"][f["key"] | ""] | "", 4});
        for (auto &s : sl) {
            int b = 99;
            string l;
            for (auto &f : p) {
                const string v = male(std::get<1>(f));
                const size_t i = v.find(s);
                if (i == v.npos)
                    continue;
                const int rr = std::get<2>(f) + (i ? 1 : 0);
                if (rr < b) {
                    b = rr;
                    l = std::get<0>(f);
                }
            }
            if (b == 99)
                return false;
            zla = std::max(zla, b);
            if (!maN || b < naj) {
                maN = true;
                naj = b;
                w.pole = l;
            }
        }
        w.ranga = zla;
        return true;
    };
    const auto pok = [&](std::vector<Tr> &v, JsonArray o, const char *k) {
        std::stable_sort(v.begin(), v.end(), [](const Tr &p, const Tr &z) {
            return p.ranga != z.ranga ? p.ranga < z.ranga : p.kol != z.kol ? p.kol < z.kol : (p.x["id"] | 0) < (z.x["id"] | 0);
        });
        for (size_t i = 0; i < v.size() && (int)i < lim; i++) {
            O y = o.add<O>();
            y[k] = v[i].x;
            y["match_field"] = v[i].pole;
        }
    };
    std::vector<Tr> vs, vf, vv;
    std::vector<O> sz;
    for (O x : wiersze("spool")) {
        if (!arch && (x["archived"] | false))
            continue;
        sz.push_back(x);
        Tr z{x, "", 0, 0};
        if (tylko(caly, "0123456789") && (x["id"] | 0) == atoi(caly.c_str())) {
            z.pole = "id";
            z.ranga = -2;
            vs.push_back(z);
        } else if (oc({{"comment", 0}, {"location", 0}, {"lot_nr", 0}}, x, "spool", z))
            vs.push_back(z);
    }
    for (O x : wiersze("filament")) {
        Tr z{x, "", 0, 0};
        const double k = hex.empty() ? 1e9 : doKoloru(x, hex);
        if (k <= pr) {
            z.pole = "color";
            z.ranga = -1;
            z.kol = k;
            vf.push_back(z);
        } else if (oc({{"name", 0}, {"material", 0}, {"article_number", 0}, {"comment", 0}, {"vendor.name", 2}}, x, "filament", z))
            vf.push_back(z);
    }
    for (O w : tab("vendor")) {
        O x = a.add<O>();
        oVendor(w, x);
        Tr z{x, "", 0, 0};
        if (oc({{"name", 0}, {"comment", 0}}, x, "vendor", z))
            vv.push_back(z);
    }
    pok(vs, os, "spool");
    pok(vf, of, "filament");
    pok(vv, ov, "vendor");
    if (ile > 0)
        for (O y : of) {
            auto l = y["spools"].to<JsonArray>();
            int n = 0;
            for (O s : sz)
                if (s["filament"]["id"] == y["filament"]["id"]) {
                    if (n++ < ile) {
                        O o = l.add<O>();
                        for (const char *k : {"id", "remaining_weight", "location", "archived"})
                            if (!s[k].isNull())
                                o[k] = s[k];
                    }
                }
            y["spool_count"] = n;
        }
    return js(d);
}

// ---- filament catalogue (SpoolmanDB), packed into the firmware ----
extern bool spRozpakuj(const std::function<void(char *)> &linia);
static SpOdp katalog(const Q &q) {
    const string *t = ma(q, "query");
    if (!t)
        zlePole("query", "Field required");
    const size_t lim = ma(q, "limit") ? atoi(ma(q, "limit")->c_str()) : 20, od = ma(q, "offset") ? atoi(ma(q, "offset")->c_str()) : 0;
    std::vector<string> sl;
    {
        string x;
        for (char c : male(*t) + " ")
            if (c == ' ') {
                if (!x.empty())
                    sl.push_back(x);
                x.clear();
            } else
                x += c;
    }
    JsonDocument d(AL);
    auto a = d.to<JsonArray>();
    size_t n = 0;
    if (!sl.empty())
        spRozpakuj([&](char *l) {
            const auto p = podziel(l, '\t');
            if (p.size() < 17)
                return;
            const string g = male(p[1] + " " + p[2] + " " + p[3]);
            for (auto &s : sl)
                if (g.find(s) == g.npos)
                    return;
            if (n >= od && n < od + lim) {
                O x = a.add<O>();
                static const char *const K[] = {"id",          "manufacturer",  "name",       "material", "density",
                                                "weight",      "spool_weight",  "spool_type", "diameter", "color_hex",
                                                "color_hexes", "extruder_temp", "bed_temp",   "finish",   "multi_color_direction",
                                                "pattern",     "translucent",   "glow"};
                for (size_t i = 0; i < 18 && i < p.size(); i++)
                    if (i > 15)
                        x[K[i]] = p[i] == "1";
                    else if (p[i].empty())
                        continue;
                    else if (i == 10) {
                        for (auto &c : podziel(p[i]))
                            x[K[i]].add(c);
                    } else if (i == 4 || i == 5 || i == 6 || i == 8 || i == 11 || i == 12)
                        x[K[i]] = atof(p[i].c_str());
                    else
                        x[K[i]] = p[i];
            }
            n++;
        });
    SpOdp o = js(d);
    o.nagl.push_back({"x-total-count", std::to_string(n)});
    return o;
}

// ---- writing ----
static const std::vector<Pole>
    P_V = {{"name", 't', 0, 64}, {"comment", 't', 0, 1024}, {"empty_spool_weight", 'l', 0, 0}, {"external_id", 't', 0, 256}},
    P_F = {{"name", 't', 0, 64},        {"vendor_id", 'c', -1e9, 0},           {"material", 't', 0, 64},
           {"price", 'l', 0, 0},        {"density", 'l', 0, 0, true},          {"diameter", 'l', 0, 0, true},
           {"weight", 'l', 0, 0, true}, {"spool_weight", 'l', 0, 0},           {"article_number", 't', 0, 64},
           {"comment", 't', 0, 1024},   {"settings_extruder_temp", 'c', 0, 0}, {"settings_bed_temp", 'c', 0, 0},
           {"color_hex", 't', 0, 9},    {"multi_color_hexes", 't', 0, 400},    {"multi_color_direction", 't', 0, 20},
           {"external_id", 't', 0, 256}},
    P_S = {{"first_used", 'd', 0, 0},     {"last_used", 'd', 0, 0},    {"filament_id", 'c', -1e9, 0},   {"price", 'l', 0, 0},
           {"initial_weight", 'l', 0, 0}, {"spool_weight", 'l', 0, 0}, {"remaining_weight", 'l', 0, 0}, {"used_weight", 'l', 0, 0},
           {"location", 't', 0, 64},      {"lot_nr", 't', 0, 64},      {"comment", 't', 0, 1024},       {"archived", 'b', 0, 0}};
static void barwy(O n) {
    if (!n["color_hex"].isNull()) {
        string c = n["color_hex"].as<const char *>();
        if (!c.empty() && c[0] == '#')
            c.erase(0, 1);
        if (c.empty())
            n["color_hex"] = nullptr;
        else if (kolor(c.c_str()).empty())
            zlePole("color_hex", tylko(duze(c), "0123456789ABCDEF") ? "Value error, Color code must be 6 or 8 characters long."
                                                                    : "Value error, Invalid character in color code.");
        else
            n["color_hex"] = c;
    }
    if (!n["multi_color_hexes"].isNull()) {
        string o;
        const string c = n["multi_color_hexes"].as<const char *>();
        if (c.empty())
            n["multi_color_hexes"] = nullptr;
        else {
            int i = 0;
            for (auto x : podziel(c)) {
                if (!x.empty() && x[0] == '#')
                    x.erase(0, 1);
                if (kolor(x.c_str()).empty())
                    zlePole("multi_color_hexes", "Value error, Invalid character in color code.");
                o += (i++ ? "," : "") + x;
            }
            if (i < 2)
                zlePole("body", "Value error, Must specify at least two colors in multi_color_hexes.");
            n["multi_color_hexes"] = o;
        }
    }
    const bool k = !n["color_hex"].isNull(), w = !n["multi_color_hexes"].isNull(), s = !n["multi_color_direction"].isNull();
    if (k && w)
        zlePole("body", "Value error, Cannot specify both color_hex and multi_color_hexes.");
    if (w && !s)
        zlePole("body", "Value error, Multi-color filament must have multi_color_direction set.");
    if (!w && s)
        zlePole("body", "Value error, Single-color filament must not have multi_color_direction set.");
    if (s && strcmp(n["multi_color_direction"], "coaxial") && strcmp(n["multi_color_direction"], "longitudinal"))
        zlePole("multi_color_direction", "Input should be 'coaxial' or 'longitudinal'");
}
static void uzyj(O s, double g) {
    s["used_weight"] = std::max(0.0, (s["used_weight"] | 0.0) + g);
    if (s["first_used"].isNull())
        s["first_used"] = teraz();
    s["last_used"] = teraz();
}
static SpOdp jeden(const char *t, O w, const char *co) {
    if (co)
        zdarzenie(co, t, w);
    zapisz();
    JsonDocument d(AL);
    ksztalt(t, w, d.to<O>());
    return js(d);
}
static SpOdp wiad(int kod, const string &t) {
    JsonDocument d(AL);
    d["message"] = t;
    return js(d, kod);
}
static SpOdp encja(const char *t, const string &met, const std::vector<string> &c, const Q &q, O b) {
    const auto &P = *t == 's' ? P_S : *t == 'f' ? P_F : P_V;
    const char *n = t;
    if (c.size() == 1) {
        if (met == "GET")
            return lista(t, q);
        if (met != "POST")
            return wiad(405, "Method Not Allowed");
        if (b.isNull())
            zlePole("body", "Field required");
        JsonDocument z(AL);
        O x = z.to<O>();
        wez(b, x, P);
        if (*t == 'v' && x["name"].isNull())
            zlePole("name", "Field required");
        if (*t == 'f') {
            if (x["density"].isNull())
                zlePole("density", "Field required");
            if (x["diameter"].isNull())
                zlePole("diameter", "Field required");
            barwy(x);
        }
        if (*t == 's') {
            if (x["filament_id"].isNull())
                zlePole("filament_id", "Field required");
            if (!x["remaining_weight"].isNull() && !x["used_weight"].isNull())
                return wiad(400, "Only specify either remaining_weight or used_weight.");
        }
        dodatkowe(t, b, x);
        if (*t == 'f' && !x["vendor_id"].isNull()) {
            O v = jest("vendor", "vendor", x["vendor_id"]);
            if (x["spool_weight"].isNull())
                x["spool_weight"] = v["empty_spool_weight"];
        }
        if (*t == 's') {
            O f = jest("filament", "filament", x["filament_id"]);
            if (x["spool_weight"].isNull())
                x["spool_weight"] = f["spool_weight"];
            if (x["initial_weight"].isNull())
                x["initial_weight"] = f["weight"];
            if (x["used_weight"].isNull()) {
                if (!x["remaining_weight"].isNull()) {
                    const double i = x["initial_weight"] | 0.0;
                    if (i == 0)
                        return wiad(400, "Failed to create spool, see server logs for more information.");
                    x["used_weight"] = std::max(0.0, i - x["remaining_weight"].as<double>());
                } else
                    x["used_weight"] = 0;
            }
            x.remove("remaining_weight");
            if (x["archived"].isNull())
                x["archived"] = false;
        }
        O w = nowy(t);
        w["registered"] = teraz();
        for (JsonPair p : x)
            if (!p.value().isNull())
                w[p.key()] = p.value();
        return jeden(t, w, "added");
    }
    if (c[1].empty() || !tylko(c[1], "0123456789"))
        zlePole((string(t) + "_id").c_str(), "Input should be a valid integer, unable to parse string as an integer");
    O w = jest(t, n, atoi(c[1].c_str()));
    const int id = w["id"];
    if (c.size() == 2) {
        if (met == "GET") {
            JsonDocument d(AL);
            ksztalt(t, w, d.to<O>());
            return js(d);
        }
        if (met == "DELETE") {
            if (*t == 'f') {
                for (O s : tab("spool"))
                    if ((s["filament_id"] | 0) == id)
                        return wiad(403, "Failed to delete filament, see server logs for more information.");
            }
            if (*t == 'v')
                for (O f : tab("filament"))
                    if ((f["vendor_id"] | 0) == id) {
                        f["vendor_id"] = nullptr;
                    }
            zdarzenie("deleted", t, w);
            wyrzuc(t, id);
            zapisz();
            return wiad(200, "Success!");
        }
        if (met != "PATCH")
            return wiad(405, "Method Not Allowed");
        if (b.isNull())
            zlePole("body", "Field required");
        JsonDocument z(AL);
        O x = z.to<O>();
        wez(b, x, P);
        for (const char *k : *t == 's'   ? std::vector<const char *>{"filament_id"}
                             : *t == 'f' ? std::vector<const char *>{"density", "diameter"}
                                         : std::vector<const char *>{"name"})
            for (JsonPair p : x)
                if (p.key() == k && p.value().isNull())
                    zlePole(k, "Value error, Value must not be None.");
        if (*t == 'f')
            barwy(x);
        if (*t == 's' && !x["remaining_weight"].isNull() && !x["used_weight"].isNull())
            return wiad(400, "Only specify either remaining_weight or used_weight.");
        if (*t == 'f' && !x["vendor_id"].isNull())
            jest("vendor", "vendor", x["vendor_id"]);
        O f;
        if (!x["filament_id"].isNull())
            f = jest("filament", "filament", x["filament_id"]);
        dodatkowe(t, b, w);
        for (JsonPair p : x)
            if (p.key() == "remaining_weight")
                continue;
            else if (p.value().isNull() && p.key() == "used_weight")
                continue;
            else
                w[p.key()] = p.value();
        if (!f.isNull() && w["initial_weight"].isNull())
            w["initial_weight"] = f["weight"];
        if (!x["remaining_weight"].isNull()) {
            if (w["initial_weight"].isNull())
                return wiad(400, "Failed to update spool, see server logs for more information.");
            w["used_weight"] = std::max(0.0, w["initial_weight"].as<double>() - x["remaining_weight"].as<double>());
        }
        return jeden(t, w, "updated");
    }
    if (*t != 'v' && c[2] == "tag") {
        if (c.size() == 3 && met == "POST") {
            if (!b["uid"].is<const char *>())
                zlePole("uid", "Field required");
            const string u = normUid(b["uid"].as<const char *>());
            for (const char *k : {"spool", "filament"})
                for (O x : tab(k))
                    if (maTag(x, u) && !(*k == *t && x["id"] == id)) {
                        JsonDocument d(AL);
                        d["message"] = "Tag " + u + " is already linked to " + k + " " + std::to_string(x["id"] | 0) + ".";
                        d["spool_id"] = nullptr;
                        d["filament_id"] = nullptr;
                        d[string(k) + "_id"] = x["id"];
                        return js(d, 409);
                    }
            if (!w["tags"].is<JsonArray>())
                w["tags"].to<JsonArray>();
            if (!maTag(w, u)) {
                O x = w["tags"].add<O>();
                x["uid"] = u;
                if (!b["format"].isNull())
                    x["format"] = b["format"];
                x["added"] = teraz();
            }
            jeden(t, w, "updated");
            JsonDocument d(AL);
            for (O x : w["tags"].as<JsonArray>())
                if (u == (x["uid"] | ""))
                    d.set(x);
            return js(d, 201);
        }
        if (c.size() == 4 && met == "DELETE") {
            const string u = normUid(c[3]);
            JsonArray l = w["tags"];
            for (size_t i = 0; i < l.size(); i++)
                if (u == (l[i]["uid"] | "")) {
                    l.remove(i);
                    jeden(t, w, "updated");
                    SpOdp o;
                    o.kod = 204;
                    return o;
                }
            return wiad(404, string(*t == 's' ? "Spool " : "Filament ") + std::to_string(id) + " has no tag with UID " + u + ".");
        }
    }
    if (*t == 's' && c.size() == 3 && met == "PUT") {
        JsonDocument z(AL);
        O x = z.to<O>();
        if (b.isNull())
            zlePole("body", "Field required");
        O f = wiersz("filament", w["filament_id"] | 0);
        if (c[2] == "use") {
            wez(b, x, {{"use_length", 'l', -1e12, 0}, {"use_weight", 'l', -1e12, 0}});
            const bool a = !x["use_weight"].isNull(), l = !x["use_length"].isNull();
            if (a && l)
                return wiad(400, "Only specify either use_weight or use_length.");
            if (!a && !l)
                return wiad(400, "Either use_weight or use_length must be specified.");
            const double sr = f["diameter"] | 1.75;
            uzyj(w, a ? x["use_weight"].as<double>() : x["use_length"].as<double>() * M_PI * sr * sr / 4 / 1000 * (f["density"] | 1.24));
            return jeden(t, w, "updated");
        }
        if (c[2] == "measure") {
            wez(b, x, {{"weight", 'l', -1e12, 0}});
            if (x["weight"].isNull())
                zlePole("weight", "Field required");
            const double g = x["weight"];
            double i = w["initial_weight"] | 0.0;
            if (i == 0)
                i = f["weight"] | 0.0;
            if (i == 0)
                return wiad(400, "Initial weight is not set.");
            WC p = w["spool_weight"];
            if (p.isNull())
                p = f["spool_weight"];
            if (p.isNull())
                p = wiersz("vendor", f["vendor_id"] | 0)["empty_spool_weight"];
            const double sz = p | 0.0;
            if (g > i + sz) {
                w["initial_weight"] = g - sz;
                w["used_weight"] = 0;
            } else {
                const double te = i + sz - (w["used_weight"] | 0.0);
                double ub = te - g;
                if (i + sz - ub < sz)
                    ub = te - sz;
                uzyj(w, ub);
            }
            return jeden(t, w, "updated");
        }
    }
    return wiad(404, "Not Found");
}
static const char *const UST[][3] = {
    {"currency", "string", "\"EUR\""},         {"round_prices", "boolean", "false"},   {"print_presets", "array", "[]"},
    {"label_designs", "array", "[]"},          {"extra_fields_vendor", "array", "[]"}, {"extra_fields_filament", "array", "[]"},
    {"extra_fields_spool", "array", "[]"},     {"base_url", "string", "\"\""},         {"locations", "array", "[]"},
    {"locations_spoolorders", "object", "{}"}, {"dashboard_groups", "object", "{}"},   {"dashboard_spoolorders", "object", "{}"}};
static void oUst(int i, O d) {
    WC v = B["setting"][UST[i][0]];
    d["value"] = v.isNull() ? UST[i][2] : v.as<const char *>();
    d["is_set"] = !v.isNull();
    d["type"] = UST[i][1];
}
static SpOdp ustawienia(const string &met, const std::vector<string> &c, const string &cialo) {
    JsonDocument d(AL);
    if (c.size() == 1 || c[1].empty()) {
        O o = d.to<O>();
        for (int i = 0; i < 12; i++)
            oUst(i, o[UST[i][0]].to<O>());
        return js(d);
    }
    int i = 0;
    while (i < 12 && c[1] != UST[i][0])
        i++;
    if (i == 12)
        return wiad(404, "Setting " + c[1] + " does not exist.");
    if (met == "POST") {
        JsonDocument b(AL);
        if (deserializeJson(b, cialo))
            zlePole("body", "JSON decode error");
        string v;
        if (b.is<const char *>())
            v = b.as<const char *>();
        else if (!b.isNull())
            zlePole("body", "Input should be a valid string");
        if (v.empty() || v == "null")
            B["setting"].remove(UST[i][0]);
        else {
            JsonDocument x(AL);
            if (deserializeJson(x, v))
                return wiad(400, "Expecting value: line 1 column 1 (char 0)");
            const string t = UST[i][1];
            if (!(t == "string" ? x.is<const char *>() : t == "boolean" ? x.is<bool>() : t == "array" ? x.is<JsonArray>() : x.is<O>()))
                return wiad(400, "Setting " + c[1] + " must be " + (t == "array" || t == "object" ? "an " : "a ") + t + ".");
            if (v.size() > 65535)
                return wiad(400, "Setting value is too big, max size is 65535 characters.");
            B["setting"][UST[i][0]] = v;
        }
        zapisz();
        if (sluchaja) {
            JsonDocument e(AL);
            e["type"] = "updated";
            e["resource"] = "setting";
            e["date"] = teraz();
            e["payload"]["key"] = UST[i][0];
            oUst(i, e["payload"]["setting"].to<O>());
            SpZdarzenie z{"setting", "", 0, ""};
            serializeJson(e, z.tresc);
            zdarz.push_back(z);
        }
    }
    oUst(i, d.to<O>());
    return js(d);
}
static SpOdp polaApi(const string &met, const std::vector<string> &c, O b) {
    if (c.size() < 2 || (c[1] != "spool" && c[1] != "filament" && c[1] != "vendor"))
        zlePole("entity_type", "Input should be 'vendor', 'filament' or 'spool'");
    JsonDocument p(AL);
    polaDod(c[1].c_str(), p);
    JsonArray a = p.as<JsonArray>();
    const string kl = "extra_fields_" + c[1];
    const auto pok = [&] {
        JsonDocument d(AL);
        std::vector<O> l;
        for (O x : a)
            l.push_back(x);
        auto o = d.to<JsonArray>();
        for (O x : l) {
            O y = o.add<O>();
            for (JsonPair q : x)
                if (!q.value().isNull())
                    y[q.key()] = q.value();
        }
        return js(d);
    };
    if (c.size() == 2)
        return pok();
    int i = 0, gd = -1;
    for (O x : a) {
        if (c[2] == (x["key"] | ""))
            gd = i;
        i++;
    }
    if (c.size() == 4 && c[3] == "values") {
        if (gd < 0)
            return wiad(404, "No extra field with key '" + c[2] + "'.");
        std::set<string> s;
        for (O w : tab(c[1].c_str()))
            if (WC v = w["extra"][c[2]]; !v.isNull()) {
                JsonDocument x(AL);
                deserializeJson(x, v.as<const char *>());
                if (x.is<const char *>())
                    s.insert(x.as<const char *>());
                else if (x.is<JsonArray>())
                    for (WC y : x.as<JsonArray>())
                        if (y.is<const char *>())
                            s.insert(y.as<const char *>());
            }
        JsonDocument d(AL);
        auto o = d.to<JsonArray>();
        for (auto &x : s)
            if (!x.empty())
                o.add(x);
        return js(d);
    }
    if (met == "DELETE") {
        if (gd < 0)
            return wiad(404, "Extra field with key " + c[2] + " does not exist for entity type " + c[1]);
        a.remove(gd);
        for (O w : tab(c[1].c_str()))
            w["extra"].as<O>().remove(c[2]);
    } else if (met == "POST") {
        JsonDocument z(AL);
        O x = z.to<O>();
        if (c[2].empty() || c[2].size() > 64 || !tylko(c[2], "abcdefghijklmnopqrstuvwxyz0123456789_"))
            zlePole("key", "String should match pattern '^[a-z0-9_]+$'");
        wez(b, x,
            {{"name", 't', 1, 128},
             {"order", 'c', -1e9, 0},
             {"unit", 't', 1, 16},
             {"field_type", 't', 1, 20},
             {"default_value", 't', 0, 65535},
             {"multi_choice", 'b', 0, 0}});
        if (!b["choices"].isNull())
            x["choices"] = b["choices"];
        const string t = x["field_type"] | "";
        if (x["name"].isNull())
            zlePole("name", "Field required");
        static const char T[] = " text integer integer_range float float_range datetime boolean choice ";
        if (t.empty() || !strstr(T, (" " + t + " ").c_str()))
            zlePole("field_type",
                    "Input should be 'text', 'integer', 'integer_range', 'float', 'float_range', 'datetime', 'boolean' or 'choice'");
        const bool ch = !x["choices"].isNull(), mc = !x["multi_choice"].isNull();
        if (t == "choice" ? !ch : ch)
            return wiad(400, t == "choice" ? "Choices must be set for field type choice."
                                           : "Choices must not be set for field type other than choice.");
        if (t == "choice" ? !mc : mc)
            return wiad(400, t == "choice" ? "Multi choice must be set for field type choice."
                                           : "Multi choice must not be set for field type other than choice.");
        if (!x["default_value"].isNull()) {
            const string e = zlaWartosc(x, x["default_value"].as<const char *>());
            if (!e.empty())
                return wiad(400, "Default value is not valid: " + e);
        }
        if (gd >= 0) {
            O s = a[gd];
            if (t != (s["field_type"] | ""))
                return wiad(400, "Field type cannot be changed.");
            if (t == "choice") {
                if (s["multi_choice"] != x["multi_choice"])
                    return wiad(400, "Multi choice cannot be changed.");
                for (WC y : s["choices"].as<JsonArrayConst>()) {
                    bool m = false;
                    for (WC v : x["choices"].as<JsonArrayConst>())
                        m |= v == y;
                    if (!m)
                        return wiad(400, "Cannot remove existing choices.");
                }
            }
            a.remove(gd);
        }
        if (a.size() >= 128)
            return wiad(400, "Cannot add another extra field for " + c[1] + ", the maximum is 128.");
        O n = a.add<O>();
        n["name"] = x["name"];
        n["order"] = x["order"] | 0;
        for (const char *k : {"unit", "field_type", "default_value", "choices", "multi_choice"})
            if (x[k].isNull())
                n[k] = nullptr;
            else
                n[k] = x[k];
        n["key"] = c[2];
        n["entity_type"] = c[1];
    } else
        return wiad(405, "Method Not Allowed");
    string v;
    serializeJson(a, v);
    B["setting"][kl] = v;
    zapisz();
    return pok();
}
static SpOdp rozne(const char *t, const char *pole) {
    std::vector<string> l;
    for (O x : tab(t))
        if (!x[pole].isNull())
            if (const string v = x[pole] | ""; std::find(l.begin(), l.end(), v) == l.end())
                l.push_back(v);
    JsonDocument d(AL);
    auto a = d.to<JsonArray>();
    for (auto &x : l)
        a.add(x);
    return js(d);
}
static int przemianuj(const char *pole, const string &z, const string &na) {
    int n = 0;
    for (O s : tab("spool"))
        if (!s["location"].isNull() && z == (s["location"] | "")) {
            s["location"] = na;
            n++;
        }
    zapisz();
    return n;
}
// ---- tag readers: remembered only until a restart, scans are never stored ----
std::string spoolmanClient;
struct Reader {
    string id, name, seen, uid;
    uint32_t ms;
};
static std::vector<Reader> readerList; // the most recent one is last
struct Sent {
    string key;
    uint32_t ms;
};
static std::vector<Sent> sentScans;
static SpOdp readers() {
    JsonDocument d(AL);
    auto l = d.to<JsonArray>();
    for (size_t i = readerList.size(); i--;) {
        const Reader &r = readerList[i];
        if (sys::ms() - r.ms > 24u * 3600 * 1000)
            continue;
        O x = l.add<O>();
        x["reader_id"] = r.id;
        if (!r.name.empty())
            x["name"] = r.name;
        x["last_seen"] = r.seen;
        x["last_uid"] = r.uid;
    }
    return js(d);
}
static SpOdp tagScan(O b) {
    const auto text = [&](const char *k, size_t max) {
        if (b[k].isNull())
            return string();
        if (!b[k].is<const char *>())
            zlePole(k, "Input should be a valid string");
        const string t = b[k].as<const char *>();
        if (t.size() > max)
            zlePole(k, "String should have at most " + std::to_string(max) + " characters");
        return t;
    };
    if (b["uid"].isNull())
        zlePole("uid", "Field required");
    const string raw = text("uid", 128), name = text("name", 64), format = text("format", 32), payload = text("payload_b64", 8192);
    string id = text("reader_id", 1000);
    if (raw.empty())
        zlePole("uid", "String should have at least 1 character");
    if (!b["reader_id"].isNull()) {
        bool good = !id.empty() && id.size() <= 64;
        for (char c : id)
            good = good && (isalnum((uint8_t)c) || strchr("._:-", c));
        if (!good)
            zlePole("reader_id", "String should match pattern '^[A-Za-z0-9._:-]{1,64}$'");
    } else {
        for (char c : spoolmanClient)
            if (isalnum((uint8_t)c))
                id += c;
            else if (!id.empty() && id.back() != '-')
                id += '-';
        while (!id.empty() && id.back() == '-')
            id.pop_back();
        id = id.empty() ? "unknown" : ("ip-" + id).substr(0, 64);
    }
    const string uid = normUid(raw);
    Reader r{id, name, teraz(), uid, sys::ms()};
    for (size_t i = 0; i < readerList.size(); i++)
        if (readerList[i].id == id) {
            if (r.name.empty())
                r.name = readerList[i].name;
            readerList.erase(readerList.begin() + i);
            break;
        }
    if (readerList.size() >= 32)
        readerList.erase(readerList.begin());
    readerList.push_back(r);

    JsonDocument d(AL);
    O o = d.to<O>();
    o["uid"] = uid;
    o["reader_id"] = id;
    if (!b["name"].isNull())
        o["name"] = name;
    if (!b["format"].isNull())
        o["format"] = format;
    if (!b["payload_b64"].isNull())
        o["payload_b64"] = payload;
    o["matched_spool_id"] = nullptr;
    o["matched_filament_id"] = nullptr;
    string match;
    for (const char *k : {"spool", "filament"})
        for (O x : tab(k))
            if (match.empty() && maTag(x, uid)) {
                o[string("matched_") + k + "_id"] = x["id"];
                ksztalt(k, x, o[k].to<O>());
                match = k + std::to_string(x["id"] | 0);
            }
    o["created"] = false;
    const uint32_t now = sys::ms();
    const string key = uid + "|" + id + "|" + match;
    for (size_t i = 0; i < sentScans.size();)
        now - sentScans[i].ms >= 3000 ? (void)sentScans.erase(sentScans.begin() + i) : (void)i++;
    bool repeated = false;
    for (auto &x : sentScans)
        repeated = repeated || x.key == key;
    if (!repeated && sluchaja) { // a tag lying on a reader is announced once
        if (sentScans.size() < 64)
            sentScans.push_back({key, now});
        JsonDocument e(AL);
        e["type"] = "scanned";
        e["resource"] = "tag_scan";
        e["date"] = teraz();
        e["payload"] = d;
        SpZdarzenie z{"tag", "", 0, id};
        serializeJson(e, z.tresc);
        if (zdarz.size() > 60)
            zdarz.erase(zdarz.begin());
        zdarz.push_back(std::move(z));
    }
    return js(d);
}
// ---- export and metrics (spoolman/export.py, spoolman/prometheus/metrics.py) ----
static string pyFloat(double x) { // like repr() in Python; a number kept as float has only float precision
    char b[40];
    const bool f = x == (double)(float)x;
    for (int p = 1; p <= 17; p++) {
        snprintf(b, sizeof b, "%.*g", p, x);
        if (f ? (float)strtod(b, nullptr) == (float)x : strtod(b, nullptr) == x)
            break;
    }
    const double v = strtod(b, nullptr);
    if (v == 0)
        return "0.0";
    if (fabs(v) >= 1e16 || fabs(v) < 1e-4)
        return b;
    if (strchr(b, 'e')) {
        snprintf(b, sizeof b, "%.0f", v);
    }
    string o = b;
    return o.find('.') == o.npos ? o + ".0" : o;
}
static const char *const E_V[] = {"dregistered", "tname", "lempty_spool_weight", "tcomment", "texternal_id"},
                  *const E_F[] = {"dregistered", "tname", "cvendor_id", "tmaterial", "lprice", "ldensity", "ldiameter", "lweight", "lspool_weight",
                                  "tarticle_number", "tcomment", "csettings_extruder_temp", "csettings_bed_temp", "tcolor_hex",
                                  "tmulti_color_hexes", "tmulti_color_direction", "texternal_id"},
                  *const E_S[] = {"dregistered", "dfirst_used", "dlast_used", "lprice", "cfilament_id", "linitial_weight", "lspool_weight",
                                  "lused_weight", "tlocation", "tlot_nr", "tcomment", "barchived"};
struct Kolumny {
    const char *const *k;
    int n;
};
static Kolumny kolumny(const char *t) {
    if (*t == 's')
        return {E_S, (int)(sizeof E_S / sizeof *E_S)};
    if (*t == 'f')
        return {E_F, (int)(sizeof E_F / sizeof *E_F)};
    return {E_V, (int)(sizeof E_V / sizeof *E_V)};
}
struct Kom {
    char typ; // '0' empty, 't' text, 'l' number written as is, 'b' boolean
    string v;
};
static void splaszcz(const char *t, O w, const string &pre, std::map<string, Kom> &o) { // one row, nested objects get names with dots
    o[pre + "id"] = {'l', std::to_string(w["id"] | 0)};
    const Kolumny K = kolumny(t);
    for (int i = 0; i < K.n; i++) {
        const char typ = K.k[i][0], *k = K.k[i] + 1;
        WC x = w[k];
        Kom &c = o[pre + k];
        c = {'0', ""};
        if (x.isNull())
            continue;
        if (typ == 'c')
            c = {'l', std::to_string(x.as<long long>())};
        else if (typ == 'l')
            c = {'l', pyFloat(x.as<double>())};
        else if (typ == 'b')
            c = {'b', x.as<bool>() ? "True" : "False"};
        else {
            c = {'t', x.as<const char *>() ? x.as<const char *>() : ""};
            if (typ == 'd') {
                if (c.v.size() > 10)
                    c.v[10] = ' ';
                if (!c.v.empty() && c.v.back() == 'Z')
                    c.v.pop_back();
            }
        }
    }
    for (JsonPair p : w["extra"].as<O>())
        o[pre + "extra." + p.key().c_str()] = {'t', p.value().as<const char *>() ? p.value().as<const char *>() : ""};
    if (*t == 'v')
        return;
    string u;
    for (O x : w["tags"].as<JsonArray>())
        u += (u.empty() ? "" : ",") + string(x["uid"] | "");
    o[pre + "tags"] = {'t', u};
    const char *r = *t == 's' ? "filament" : "vendor";
    if (O x = wiersz(r, w[*t == 's' ? "filament_id" : "vendor_id"] | 0); !x.isNull())
        splaszcz(r, x, pre + r + ".", o);
    else
        o[pre + r] = {'0', ""};
}
static SpOdp eksport(const std::vector<string> &c, const Q &q) {
    const string n = c.size() == 2 ? c[1] : "";
    if (n != "spools" && n != "filaments" && n != "vendors")
        return wiad(404, "Not Found");
    const string *f = ma(q, "fmt");
    if (!f || (*f != "csv" && *f != "json"))
        zlePole("fmt", f ? "Input should be 'csv' or 'json'" : "Field required");
    const bool csv = *f == "csv", arch = tak(q, "allow_archived");
    const string t = n.substr(0, n.size() - 1);
    const auto kazdy = [&](const std::function<void(const std::map<string, Kom> &)> &co) {
        for (O w : tab(t.c_str()))
            if (arch || t != "spool" || !(w["archived"] | false)) {
                std::map<string, Kom> m;
                splaszcz(t.c_str(), w, "", m);
                co(m);
            }
    };
    SpOdp o;
    o.typ = csv ? "text/csv; charset=utf-8" : "application/json";
    o.nagl.push_back({"Content-Disposition", "attachment; filename=\"" + n + "." + *f + "\""});
    if (!csv) {
        o.tresc = "[";
        kazdy([&](const std::map<string, Kom> &m) {
            o.tresc += o.tresc.size() > 1 ? ", {" : "{";
            bool dalej = false;
            for (auto &x : m) {
                o.tresc += (dalej ? ", \"" : "\"") + x.first + "\": ";
                dalej = true;
                if (x.second.typ == 't') {
                    JsonDocument d(AL);
                    d.set(x.second.v);
                    string z;
                    serializeJson(d, z);
                    o.tresc += z;
                } else
                    o.tresc += x.second.typ == '0' ? "null" : x.second.typ == 'b' ? (x.second.v == "True" ? "true" : "false") : x.second.v;
            }
            o.tresc += "}";
        });
        o.tresc += "]";
        return o;
    }
    std::set<string> h;
    kazdy([&](const std::map<string, Kom> &m) {
        for (auto &x : m)
            h.insert(x.first);
    });
    for (auto &k : h)
        o.tresc += (o.tresc.empty() ? "" : ",") + k;
    o.tresc += "\r\n";
    kazdy([&](const std::map<string, Kom> &m) {
        bool dalej = false;
        for (auto &k : h) {
            if (dalej)
                o.tresc += ',';
            dalej = true;
            const auto i = m.find(k);
            if (i == m.end())
                continue;
            string v = i->second.v;
            if (i->second.typ == 't' && !v.empty() && strchr("=+-@\t\r", v[0]))
                v = "'" + v; // a spreadsheet must not run it as a formula
            if (v.find_first_of(",\"\r\n") == v.npos) {
                o.tresc += v;
                continue;
            }
            o.tresc += '"';
            for (char z : v)
                o.tresc += z == '"' ? string("\"\"") : string(1, z);
            o.tresc += '"';
        }
        o.tresc += "\r\n";
    });
    return o;
}
static string goFloat(double x) { // floatToGoString() from prometheus_client
    const string s = pyFloat(x);
    const size_t k = s.find('.');
    if (x <= 0 || k == s.npos || k <= 6 || s.find('e') != s.npos)
        return s;
    string m = s.substr(0, 1) + "." + s.substr(1, k - 1) + s.substr(k + 1);
    while (!m.empty() && (m.back() == '0' || m.back() == '.'))
        m.pop_back();
    return m + "e+0" + std::to_string(k - 1);
}
string spoolmanMetrics() {
    std::lock_guard<std::recursive_mutex> z(mB);
    wczytajBaze();
    string o;
    const auto glowa = [&](const char *n, const char *opis) {
        o += string("# HELP spoolman_") + n + " " + opis + "\n# TYPE spoolman_" + n + " gauge\n";
    };
    const auto et = [](WC x, const char *brak = "None") {
        string e;
        for (const char *c = x.isNull() ? brak : x.as<const char *>(); *c; c++)
            e += *c == '\\' ? "\\\\" : *c == '"' ? "\\\"" : *c == '\n' ? "\\n" : string(1, *c);
        return e;
    };
    const auto szpule = [&](const char *n, const char *opis, const char *k) {
        glowa(n, opis);
        for (O s : tab("spool"))
            if (!(s["archived"] | false) && !s[k].isNull())
                o += string("spoolman_") + n + "{filament_id=\"" + std::to_string(s["filament_id"] | 0) + "\",spool_id=\"" +
                     std::to_string(s["id"] | 0) + "\"} " + goFloat(s[k]) + "\n";
    };
    const auto filamenty = [&](const char *n, const char *opis, const char *k) {
        glowa(n, opis);
        for (O f : tab("filament"))
            if (!f[k].isNull())
                o += string("spoolman_") + n + "{filament_id=\"" + std::to_string(f["id"] | 0) + "\"} " + goFloat(f[k]) + "\n";
    };
    szpule("spool_price", "Total Spool price", "price");
    szpule("spool_weight_used", "Spool Used Weight in grams", "used_weight");
    szpule("spool_initial_weight", "Spool Net weight in grams", "initial_weight");
    glowa("filament_info", "Filament information");
    for (O f : tab("filament")) {
        O v = wiersz("vendor", f["vendor_id"] | 0);
        o += "spoolman_filament_info{color=\"" + et(f["color_hex"]) + "\",filament_id=\"" + std::to_string(f["id"] | 0) + "\",material=\"" +
             et(f["material"]) + "\",name=\"" + et(f["name"]) + "\",vendor=\"" + (v.isNull() ? "-" : et(v["name"])) + "\"} 1.0\n";
    }
    filamenty("filament_density", "Density of filament gram/cm3", "density");
    filamenty("filament_diameter", "Diameter of filament", "diameter");
    filamenty("filament_weight", "Net weight of filament", "weight");
    return o;
}

// ---- import from another Spoolman, through its API; numbers of spools stay the same ----
string spoolmanImport(const std::function<int(const string &, string &)> &pobierz, int ile[3]) {
    JsonDocument n(AL);
    std::map<string, std::set<int>> ids;
    string t;
    int nr = 0;
    n["setting"].to<O>();
    for (const char *co : {"vendor", "filament", "spool"}) {
        JsonArray cel = n[co].to<JsonArray>();
        const Kolumny K = kolumny(co);
        for (int od = 0;;) {
            const int kod = pobierz(string("/") + co + "?limit=50&offset=" + std::to_string(od) + "&sort=id:asc" +
                                        (*co == 's' ? "&allow_archived=true" : ""),
                                    t);
            if (kod != 200)
                return kod ? "answer" : "connect";
            JsonDocument d(AL);
            if (deserializeJson(d, t) || !d.is<JsonArray>())
                return "answer";
            size_t nowe = 0;
            for (O z : d.as<JsonArray>()) {
                const int id = z["id"] | 0;
                if (id < 1)
                    return "answer";
                if (!ids[co].insert(id).second)
                    continue; // very old versions ignore the limit and send everything each time
                nowe++;
                O w = cel.add<O>();
                w["id"] = id;
                for (int i = 0; i < K.n; i++) {
                    const char typ = K.k[i][0], *k = K.k[i] + 1;
                    WC x = z[k];
                    if (x.isNull())
                        continue;
                    if (typ == 'b' ? !x.is<bool>() : typ == 'l' || typ == 'c' ? !licz(x) : !x.is<const char *>())
                        return "answer";
                    if (typ == 'd') {
                        const string v = data(x.as<const char *>());
                        if (v.empty())
                            return "answer";
                        w[k] = v;
                    } else
                        w[k] = x;
                }
                if (*co != 'v') {
                    const char *r = *co == 's' ? "filament" : "vendor";
                    const int do_ = z[r]["id"] | 0;
                    if (do_ ? !ids[r].count(do_) : *co == 's')
                        return "answer";
                    if (do_)
                        w[string(r) + "_id"] = do_;
                    auto l = w["tags"].to<JsonArray>();
                    for (O x : z["tags"].as<JsonArray>())
                        if (x["uid"].is<const char *>())
                            l.add(x);
                }
                if (*co == 's') {
                    if (w["used_weight"].isNull())
                        w["used_weight"] = 0;
                    w["archived"] = z["archived"] | false;
                }
                auto e = w["extra"].to<O>();
                for (JsonPair p : z["extra"].as<O>())
                    if (p.value().is<const char *>())
                        e[p.key()] = p.value();
            }
            od += d.size();
            if (d.size() < 50 || !nowe || n.overflowed())
                break;
        }
        ile[nr++] = cel.size();
        const int kod = pobierz(string("/field/") + co, t);
        if (!kod)
            return "connect";
        if (kod == 200) { // versions before 0.15 have no extra fields
            JsonDocument d(AL);
            if (deserializeJson(d, t) || !d.is<JsonArray>())
                return "answer";
            for (O f : d.as<JsonArray>())
                for (const char *k : {"unit", "default_value", "choices", "multi_choice"})
                    if (f[k].isNull())
                        f[k] = nullptr; // stored with the empty ones, like the original does
            string v;
            serializeJson(d, v);
            if (d.size())
                n["setting"][string("extra_fields_") + co] = v;
        }
    }
    const int kod = pobierz("/setting/", t);
    if (!kod)
        return "connect";
    if (kod == 200) {
        JsonDocument d(AL);
        if (deserializeJson(d, t) || !d.is<O>())
            return "answer";
        for (auto &u : UST) {
            const string k = u[0];
            if (k.compare(0, 13, "extra_fields_") && k != "base_url" && (d[k]["is_set"] | false) && d[k]["value"].is<const char *>())
                n["setting"][k] = d[k]["value"];
        } // base_url is the address of the old server
    }
    if (n.overflowed())
        return "space";
    std::lock_guard<std::recursive_mutex> z(mB);
    wczytajBaze();
    if (WC b = B["setting"]["base_url"]; !b.isNull())
        n["setting"]["base_url"] = b;
    string o;
    serializeJson(n, o);
    if (!sys::zapisz("spoolman", o))
        return "space";
    zapomnij();
    B = std::move(n);
    return "";
}
static SpOdp rusz(const string &met, const string &sc, const string &pyt, const string &cialo) {
    std::vector<string> c;
    for (auto &x : podziel(sc.substr(sc.empty() || sc[0] != '/' ? 0 : 1), '/'))
        c.push_back(odkoduj(x));
    const Q q = pytanie(pyt);
    JsonDocument bd(AL);
    O b;
    const string &g = c[0];
    if (met != "GET" && !cialo.empty() && g != "setting") {
        if (deserializeJson(bd, cialo))
            zlePole("body", "JSON decode error");
        b = bd.as<O>();
    }
    if (g == "spool" && c.size() == 2 && c[1] == "group" && met == "GET")
        return grupy(q);
    if (g == "spool" && c.size() == 3 && c[1] == "field" && met == "PATCH") {
        const string a = b["value"] | "", n = b["new_value"] | "";
        if (a.empty() || n.empty())
            zlePole("value", "String should have at least 1 character");
        int ile = 0;
        if (c[2] == "location")
            ile = przemianuj("location", a, n);
        else if (!c[2].compare(0, 6, "extra.")) {
            for (O s : tab("spool"))
                if (WC v = s["extra"][c[2].substr(6)]; !v.isNull()) {
                    JsonDocument x(AL);
                    deserializeJson(x, v.as<const char *>());
                    if (a == (x | "")) {
                        JsonDocument y(AL);
                        y.set(n);
                        string o;
                        serializeJson(y, o);
                        s["extra"][c[2].substr(6)] = o;
                        ile++;
                    }
                }
            zapisz();
        } else
            return wiad(400, "Cannot rename values of '" + c[2] +
                                 "'. Only fields the spool itself owns can be renamed: location, or 'extra.<spool extra field key>'.");
        JsonDocument d(AL);
        d["spools_updated"] = ile;
        return js(d);
    }
    for (const char *t : {"spool", "filament", "vendor"})
        if (g == t)
            return encja(t, met, c, q, b);
    if (g == "setting")
        return ustawienia(met, c, cialo);
    if (g == "field")
        return polaApi(met, c, b);
    if (g == "search")
        return szukaj(q);
    if (g == "material")
        return rozne("filament", "material");
    if (g == "article-number")
        return rozne("filament", "article_number");
    if (g == "lot-number")
        return rozne("spool", "lot_nr");
    if (g == "location") {
        if (c.size() > 1 && met == "PATCH") {
            string z = c[1];
            for (size_t i = 2; i < c.size(); i++)
                z += "/" + c[i];
            const string n = b["name"] | "";
            if (n.empty())
                zlePole("name", "Field required");
            przemianuj("location", z, n);
            JsonDocument d(AL);
            d.set(n);
            return js(d);
        }
        return rozne("spool", "location");
    }
    if (g == "external") {
        if (c.size() == 2 && c[1] == "material") {
            SpOdp o;
            o.tresc = SP_MATERIALY;
            return o;
        }
        if (c.size() == 3 && c[1] == "filament" && c[2] == "search")
            return katalog(q);
    }
    if (g == "export" && met == "GET")
        return eksport(c, q);
    if (g == "tag" && c.size() == 2 && c[1] == "reader" && met == "GET")
        return readers();
    if (g == "tag" && c.size() == 2 && c[1] == "scan" && met == "POST")
        return tagScan(b);
    if (g == "health") {
        SpOdp o;
        o.tresc = "{\"status\":\"healthy\"}";
        return o;
    }
    if (g == "info") {
        JsonDocument d(AL);
        d["version"] = "0.27.1";
        d["debug_mode"] = false;
        d["automatic_backups"] = false;
        d["data_dir"] = "ESP32";
        d["logs_dir"] = "ESP32";
        d["backups_dir"] = "ESP32";
        d["db_type"] = "sqlite";
        d["external_db_name"] = "SpoolmanDB";
        d["latest_version"] = "0.27.1";
        d["update_available"] = false;
        return js(d);
    }
    if (g == "backup")
        return wiad(500, "Backup failed. See server logs for more information.");
    return wiad(404, "Not Found");
}
SpOdp spoolman(const string &met, const string &sc, const string &pyt, const string &cialo) {
    std::lock_guard<std::recursive_mutex> z(mB);
    struct Po {
        bool zmiana;
        Po(bool x) : zmiana(x) {
            if (x)
                zapomnij();
        }
        ~Po() {
            if (zmiana)
                zapomnij();
        }
    } po(met != "GET");
    try {
        zacznij();
        SpOdp o = rusz(met, sc, pyt, cialo);
        return o;
    } catch (const Zle &e) {
        if (e.kod != 422)
            return wiad(e.kod, e.t);
        const size_t i = e.t.find('\n');
        JsonDocument d(AL);
        O x = d["detail"].add<O>();
        x["type"] = "value_error";
        x["loc"].add("body");
        if (e.t.substr(0, i) != "body")
            x["loc"].add(e.t.substr(0, i));
        x["msg"] = e.t.substr(i + 1);
        return js(d, 422);
    }
}
std::vector<SpZdarzenie> spoolmanZdarzenia() {
    std::lock_guard<std::recursive_mutex> z(mB);
    sluchaja = true;
    std::vector<SpZdarzenie> o;
    o.swap(zdarz);
    return o;
}

std::string spoolmanBackup() {
    std::lock_guard<std::recursive_mutex> z(mB);
    wczytajBaze();
    string o;
    serializeJson(B, o);
    return o;
}
bool spoolmanRestore(const std::string &t) {
    std::lock_guard<std::recursive_mutex> z(mB);
    JsonDocument d(AL);
    if (deserializeJson(d, t) || !d["setting"].is<O>())
        return false;
    for (const char *k : {"vendor", "filament", "spool"}) {
        if (!d[k].is<JsonArray>())
            return false;
        std::set<int> ids;
        for (WC x : d[k].as<JsonArray>())
            if ((x["id"] | 0) < 1 || !ids.insert(x["id"] | 0).second)
                return false;
    }
    string o;
    serializeJson(d, o);
    if (!sys::zapisz("spoolman", o))
        return false;
    zapomnij();
    B = std::move(d);
    wczytane = true;
    return true;
}
