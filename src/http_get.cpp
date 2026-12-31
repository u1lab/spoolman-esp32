// Small HTTP client, only for reading another Spoolman in the home network
#include "http_get.h"
#include "platform.h"
#include <fcntl.h>
#include <netdb.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#ifdef ARDUINO
#include <sys/poll.h>
#else
#include <poll.h>
#endif
using std::string;
HttpAddress httpAddress(string t) {
    HttpAddress a;
    while (!t.empty() && isspace((uint8_t)t.back()))
        t.pop_back();
    while (!t.empty() && isspace((uint8_t)t[0]))
        t.erase(0, 1);
    a.port = 80;
    if (!strncasecmp(t.c_str(), "http://", 7))
        t.erase(0, 7);
    else if (t.find("://") != t.npos)
        return {};
    else
        a.port = 7912; // only a name or a number: the usual port of Spoolman
    t.resize(std::min(t.size(), t.find_first_of("?#")));
    if (const size_t i = t.find('/'); i != t.npos) {
        a.base = t.substr(i);
        t.resize(i);
    }
    while (!a.base.empty() && a.base.back() == '/')
        a.base.pop_back();
    if (const size_t i = t.find(':'); i != t.npos) {
        const string p = t.substr(i + 1);
        a.port = !p.empty() && p.size() < 6 && p.find_first_not_of("0123456789") == p.npos ? atoi(p.c_str()) : 0;
        t.resize(i);
    }
    a.host = t;
    for (char c : t + a.base)
        if ((uint8_t)c <= ' ' || (uint8_t)c > 126 || c == '@')
            a.port = 0;
    if (t.empty() || t.size() > 200 || a.base.size() > 200 || a.port > 65535)
        a.port = 0;
    return a;
}
static bool unchunk(string &b) {
    string o;
    for (size_t i = 0;;) {
        const size_t e = b.find("\r\n", i);
        if (e == b.npos)
            return false;
        const size_t n = strtoul(b.c_str() + i, nullptr, 16);
        if (!n) {
            b.swap(o);
            return true;
        }
        if (n > b.size() || e + 2 + n > b.size())
            return false;
        o.append(b, e + 2, n);
        i = e + 2 + n + 2;
    }
}
int httpGet(const HttpAddress &a, const string &path, string &body) {
    body.clear();
    addrinfo hint{}, *r = nullptr;
    hint.ai_family = AF_INET;
    hint.ai_socktype = SOCK_STREAM;
    if (!a.port || getaddrinfo(a.host.c_str(), std::to_string(a.port).c_str(), &hint, &r) || !r)
        return 0;
    const int s = socket(r->ai_family, r->ai_socktype, 0);
    bool ok = s >= 0;
    if (ok) {
        const int fl = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, fl | O_NONBLOCK); // do not wait a minute for a computer that is off
        if (connect(s, r->ai_addr, r->ai_addrlen)) {
            pollfd p{s, POLLOUT, 0};
            int e = 0;
            socklen_t l = sizeof e;
            ok = poll(&p, 1, 5000) == 1 && !getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &l) && !e;
        }
        fcntl(s, F_SETFL, fl);
    }
    freeaddrinfo(r);
    int code = 0;
    if (ok) {
        const timeval tv{10, 0};
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        const string q = "GET " + a.base + "/api/v1" + path + " HTTP/1.0\r\nHost: " + a.host + ":" + std::to_string(a.port) +
                         "\r\nAccept: application/json\r\nConnection: close\r\n\r\n";
        ok = ::send(s, q.data(), q.size(), 0) == (int)q.size();
        char b[1460];
        int n = 0;
        size_t head = string::npos, len = string::npos;
        bool chunked = false;
        const uint32_t since = sys::ms();
        while (ok && (len == string::npos || body.size() < len) && (n = recv(s, b, sizeof b, 0)) > 0) {
            body.append(b, n);
            if (body.size() > 3000000 || sys::ms() - since > 40000)
                ok = false;
            if (head == string::npos && (head = body.find("\r\n\r\n")) != string::npos) {
                const string h = body.substr(0, head + 2);
                body.erase(0, head + 4);
                code = h.compare(0, 5, "HTTP/") ? 0 : atoi(h.c_str() + std::min(h.size(), h.find(' ') + 1));
                for (size_t i = 0; (i = h.find('\n', i)) != h.npos;) {
                    i++;
                    if (!strncasecmp(h.c_str() + i, "content-length:", 15))
                        len = strtoul(h.c_str() + i + 15, nullptr, 10);
                    if (!strncasecmp(h.c_str() + i, "transfer-encoding: chunked", 26))
                        chunked = true;
                }
            }
        }
        ok = ok && head != string::npos && n >= 0 && (len == string::npos || body.size() >= len) && (!chunked || unchunk(body));
    }
    if (s >= 0)
        ::close(s);
    return ok ? code : 0;
}
