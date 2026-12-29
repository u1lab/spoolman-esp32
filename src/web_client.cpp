// Serves the packed web client and unpacks the filament catalogue piece by piece.
#include "spoolman.h"
#include <string.h>
#ifdef ARDUINO
#include <rom/miniz.h>
#else
#include <zlib.h>
#endif
extern "C" {
extern const struct {
    const char *path;
    const char *type;
    const unsigned char *data;
    unsigned int size;
} SP_PLIKI[];
extern const unsigned int SP_PLIKOW;
extern const unsigned char SP_KATALOG[];
extern const unsigned int SP_KATALOG_N;
}
bool spoolmanPlik(std::string s, const uint8_t *&d, size_t &n, const char *&type, bool &immutable) {
    if (s.empty())
        s = "index.html";
    const auto find = [&](const std::string &x) {
        for (unsigned i = 0; i < SP_PLIKOW; i++)
            if (x == SP_PLIKI[i].path) {
                d = SP_PLIKI[i].data;
                n = SP_PLIKI[i].size;
                type = SP_PLIKI[i].type;
                return true;
            }
        return false;
    };
    immutable = !s.compare(0, 15, "_app/immutable/");
    if (find(s))
        return true;
    const size_t k = s.rfind('.');
    if (k != s.npos && s.find('/', k) == s.npos)
        return false; // a missing file, not a page
    return find(s + ".html") || find("200.html");
}
static void lines(std::string &l, const uint8_t *p, size_t n, const std::function<void(char *)> &f) {
    for (const uint8_t *k = p + n; p < k;) {
        const uint8_t *e = (const uint8_t *)memchr(p, '\n', k - p);
        l.append((const char *)p, (e ? e : k) - p);
        if (!e)
            break;
        f(&l[0]);
        l.clear();
        p = e + 1;
    }
}
bool spRozpakuj(const std::function<void(char *)> &f) { // 1.2 MB unpacked, passed on line by line through a 32 KB window
    std::string l;
    bool ok = false;
#ifdef ARDUINO
    auto *t = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
    auto *o = (uint8_t *)malloc(TINFL_LZ_DICT_SIZE);
    if (t && o) {
        tinfl_init(t);
        size_t in = 0, out = 0;
        while (true) {
            size_t a = SP_KATALOG_N - in, b = TINFL_LZ_DICT_SIZE - out;
            const tinfl_status st = tinfl_decompress(t, SP_KATALOG + in, &a, o, o + out, &b, TINFL_FLAG_PARSE_ZLIB_HEADER);
            in += a;
            lines(l, o + out, b, f);
            out = (out + b) & (TINFL_LZ_DICT_SIZE - 1);
            if (st <= TINFL_STATUS_DONE) {
                ok = st == TINFL_STATUS_DONE;
                break;
            }
        }
    }
    free(t);
    free(o);
#else
    z_stream z{};
    inflateInit(&z);
    z.next_in = (Bytef *)SP_KATALOG;
    z.avail_in = SP_KATALOG_N;
    static uint8_t o[32768];
    int st;
    do {
        z.next_out = o;
        z.avail_out = sizeof o;
        st = inflate(&z, Z_NO_FLUSH);
        lines(l, o, sizeof o - z.avail_out, f);
    } while (st == Z_OK);
    ok = st == Z_STREAM_END;
    inflateEnd(&z);
#endif
    return ok;
}
