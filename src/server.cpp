// Small HTTP and websocket server on plain sockets, one thread. The same code runs in the tests on a computer.
#include "server.h"
#include "http_get.h"
#include "nfc.h"
#include "platform.h"
#include "screen.h"
#include "spoolman.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#ifdef ARDUINO
#include <sys/poll.h>
#else
#include <poll.h>
#endif
using std::string;
static constexpr size_t MAX_BODY = 65536;
static bool sendAll(int s, const char *d, size_t n) {
    while (n) {
        const int k = ::send(s, d, n, 0);
        if (k <= 0)
            return false;
        d += k;
        n -= k;
    }
    return true;
}
static string header(const string &h, const char *name) { // name in lower case, with the colon
    const size_t l = strlen(name);
    for (size_t i = 0; (i = h.find('\n', i)) != h.npos;) {
        ++i;
        if (!strncasecmp(h.c_str() + i, name, l)) {
            size_t a = i + l;
            const size_t b = h.find('\r', a);
            while (h[a] == ' ')
                a++;
            return h.substr(a, b - a);
        }
    }
    return "";
}
static void reply(int s, int code, const string &body, const char *type = "application/json", const string &extra = "") {
    string h = "HTTP/1.1 " + std::to_string(code) + " X\r\nContent-Type: " + type +
                     "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: "
                     "no-referrer\r\nConnection: close\r\n" +
                     extra + (code == 204 ? "" : "Content-Length: " + std::to_string(body.size()) + "\r\n") + "\r\n";
    const bool together = code != 204 && body.size() < 4096; // one packet instead of two
    if (together)
        h += body;
    if (sendAll(s, h.data(), h.size()) && code != 204 && !together)
        sendAll(s, body.data(), body.size());
}
static void message(int s, int code, const char *t) { reply(s, code, string("{\"message\":\"") + t + "\"}"); }
static std::string sha1b64(const std::string &t) { // only for the websocket handshake
    uint32_t H[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::string m = t;
    m += (char)0x80;
    while (m.size() % 64 != 56)
        m += '\0';
    const uint64_t n = t.size() * 8;
    for (int i = 7; i >= 0; i--)
        m += (char)(n >> i * 8);
    const auto r = [](uint32_t x, int k) { return x << k | x >> (32 - k); };
    for (size_t b = 0; b < m.size(); b += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)(uint8_t)m[b + i * 4] << 24 | (uint8_t)m[b + i * 4 + 1] << 16 | (uint8_t)m[b + i * 4 + 2] << 8 |
                   (uint8_t)m[b + i * 4 + 3];
        for (int i = 16; i < 80; i++)
            w[i] = r(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = H[0], c = H[1], d = H[2], e = H[3], f = H[4];
        for (int i = 0; i < 80; i++) {
            const uint32_t g = i < 20   ? ((c & d) | (~c & e)) + 0x5A827999
                               : i < 40 ? (c ^ d ^ e) + 0x6ED9EBA1
                               : i < 60 ? ((c & d) | (c & e) | (d & e)) + 0x8F1BBCDC
                                        : (c ^ d ^ e) + 0xCA62C1D6,
                           x = r(a, 5) + g + f + w[i];
            f = e;
            e = d;
            d = r(c, 30);
            c = a;
            a = x;
        }
        H[0] += a;
        H[1] += c;
        H[2] += d;
        H[3] += e;
        H[4] += f;
    }
    uint8_t o[21] = {};
    for (int i = 0; i < 20; i++)
        o[i] = H[i / 4] >> (24 - i % 4 * 8);
    static const char Z[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string w;
    for (int i = 0; i < 21; i += 3) {
        const uint32_t v = o[i] << 16 | o[i + 1] << 8 | o[i + 2];
        for (int j = 18; j >= 0; j -= 6)
            w += Z[v >> j & 63];
    }
    w.back() = '=';
    return w;
}

// ---- live updates ----
struct Live {
    int s;
    string resource;
    int id;
    string reader;
};
static std::vector<Live> live;
static bool frame(int s, const std::string &t, uint8_t op = 0x81) {
    std::string r(1, (char)op);
    if (t.size() < 126)
        r += (char)t.size();
    else {
        r += (char)126;
        r += (char)(t.size() >> 8);
        r += (char)t.size();
    }
    r += t;
    return sendAll(s, r.data(), r.size());
}
static bool liveRead(Live &z) {
    uint8_t b[512];
    const int n = recv(z.s, b, sizeof b, 0);
    if (n < 6)
        return false;
    const int op = b[0] & 15;
    const size_t l = b[1] & 127;
    if (op == 8)
        return false;
    if (l > 125 || (int)l + 6 > n)
        return true;
    string t;
    for (size_t i = 0; i < l; i++)
        t += (char)(b[6 + i] ^ b[2 + (i & 3)]);
    return op == 9 ? frame(z.s, t, 0x8A) : op == 1 ? frame(z.s, "{\"status\":\"healthy\"}") : true;
}
static void liveSend() {
    for (auto &e : spoolmanZdarzenia())
        if (e.tresc.size() < 65000)
            for (size_t i = 0; i < live.size();) {
                auto &z = live[i];
                const bool wants = e.zasob == "tag" ? z.resource == "tag" && (z.reader.empty() || z.reader == e.reader)
                                                    : z.resource.empty() || (z.resource == e.zasob && (!z.id || z.id == e.id));
                if (wants && !frame(z.s, e.tresc)) {
                    ::close(z.s);
                    live.erase(live.begin() + i);
                } else
                    i++;
            }
}

// ---- first start: choose the Wi-Fi network ----
static const char SETUP[] =
    R"~~(<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Spoolman setup</title><style>*{box-sizing:border-box}body{margin:0;background:#141414;color:#eee;font:17px/1.5 system-ui,sans-serif}main{max-width:420px;margin:auto;padding:36px 20px}h1{font-size:25px;margin:0 0 6px}p{color:#bbb}label{display:block;margin:16px 0 6px}select,input,button{width:100%;font:inherit;padding:13px;border-radius:10px;border:1px solid #444;background:#222;color:#eee}button{margin-top:22px;background:#dc7734;border:0;color:#111;font-weight:700}a{color:#f0a06a}#l{width:auto;float:right;margin:0;padding:6px 12px;background:#222;border:1px solid #444;color:#eee;font-weight:400}</style><main><button id="l" type="button">Polski</button><h1>Spoolman on ESP32</h1><p data-t="0"></p><form id="f"><label for="n" data-t="1"></label><select id="n"></select><input id="o"  maxlength="32" style="margin-top:8px" hidden><label for="p" data-t="2"></label><input id="p" type="password" maxlength="63" autocomplete="off"><button data-t="3"></button></form><p id="m" role="status"></p></main><script>const $=i=>document.getElementById(i),W={en:['Connect the board to your home Wi-Fi (2.4 GHz).','Network','Password','Connect','Network name','Other network…','Connecting…','Connected. Join your home Wi-Fi again and open','or','No connection yet. Check the password and try again.'],pl:['Połącz płytkę z domowym Wi-Fi (2,4 GHz).','Sieć','Hasło','Połącz','Nazwa sieci','Inna sieć…','Łączę…','Połączono. Wróć do domowego Wi-Fi i otwórz','albo','Nadal brak połączenia. Sprawdź hasło i spróbuj ponownie.']};let L=/^pl/i.test(navigator.language)?'pl':'en';const lang=()=>{document.documentElement.lang=L;document.querySelectorAll('[data-t]').forEach(e=>e.textContent=W[L][e.dataset.t]);$('o').placeholder=W[L][4];$('o').setAttribute('aria-label',W[L][4]);const o=$('n').lastElementChild;if(o)o.textContent=W[L][5];$('l').textContent=L=='pl'?'English':'Polski'},show=()=>$('o').hidden=$('n').value!='\n';fetch('/setup/networks').then(r=>r.json()).then(l=>{$('n').replaceChildren(...l.map(x=>new Option(x)),new Option(W[L][5],'\n'));show()});$('n').onchange=show;$('l').onclick=()=>{L=L=='pl'?'en':'pl';lang()};lang();$('f').onsubmit=async e=>{e.preventDefault();const ssid=$('n').value=='\n'?$('o').value:$('n').value;if(!ssid)return;$('m').textContent=W[L][6];await fetch('/setup/connect',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid,password:$('p').value,lang:L})}).catch(()=>{});for(let i=0;i<25;i++){await new Promise(r=>setTimeout(r,1500));try{const a=(await(await fetch('/setup/status')).json()).ip;if(a){$('m').innerHTML=W[L][7]+' <a href="http://'+a+'">http://'+a+'</a> '+W[L][8]+' <a href="http://spoolman.local">http://spoolman.local</a>';return}}catch{}}$('m').textContent=W[L][9]}</script></html>)~~";
static void setup(int s, const string &method, const string &path, const string &body) {
    JsonDocument d;
    string o;
    if (path == "/setup/networks") {
        d.to<JsonArray>();
        for (auto &n : sys::networks())
            d.add(n);
        serializeJson(d, o);
        return reply(s, 200, o);
    }
    if (path == "/setup/status") {
        d["ip"] = sys::ip();
        serializeJson(d, o);
        return reply(s, 200, o);
    }
    if (path == "/setup/connect" && method == "POST") {
        const bool ok = !deserializeJson(d, body);
        const string n = d["ssid"] | "", p = d["password"] | "";
        if (!ok || n.empty() || n.size() > 32 || p.size() > 63 || (n + p).find('\n') != n.npos)
            return message(s, 400, "Invalid network or password");
        reply(s, 200, "{\"ok\":true}");
        setPolish(!strcmp(d["lang"] | "", "pl"));
        sys::sleep(200);
        return sys::connect(n, p);
    }
    if (method == "GET")
        return reply(s, 200, SETUP, "text/html; charset=utf-8"); // any address: the phone opens it by itself
    message(s, 404, "Not Found");
}

static const char BACKUP[] =
    R"~~(<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Spoolman backup</title><style>*{box-sizing:border-box}body{margin:0;background:#141414;color:#eee;font:17px/1.5 system-ui,sans-serif}main{max-width:420px;margin:auto;padding:36px 20px}h1{font-size:25px;margin:0 0 6px}p{color:#bbb}a{color:#f0a06a}.b,button{display:block;width:100%;font:inherit;padding:13px;border-radius:10px;border:0;background:#dc7734;color:#111;font-weight:700;text-align:center;text-decoration:none;margin:14px 0 34px}button{background:#333;color:#eee}input{width:100%;font:inherit}#u{padding:12px;border-radius:10px;border:1px solid #555;background:#1e1e1e;color:#eee}.x{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin:14px 0 34px}.x a{background:#333;color:#eee;border-radius:10px;padding:11px 4px;text-align:center;text-decoration:none}</style><main><h1 data-t="0"></h1><p data-t="1"></p><a class="b" data-t="2" href="/backup.json" download="spoolman-backup.json"></a><p data-t="3"></p><input id="f" type="file" accept=".json,application/json"><button id="r" data-t="4"></button><p id="m" role="status"></p><p><label for="u" data-t="8"></label></p><input id="u" inputmode="url" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder="192.168.1.20:7912"><button id="i" data-t="9"></button><p id="n" role="status"></p><p data-t="10"></p><div class="x"><a data-t="11" href="/api/v1/export/spools?fmt=csv&allow_archived=true"></a><a data-t="12" href="/api/v1/export/filaments?fmt=csv"></a><a data-t="13" href="/api/v1/export/vendors?fmt=csv"></a></div><a href="/">Spoolman</a></main><script>const $=i=>document.getElementById(i),W=/^pl/i.test(navigator.language)?['Kopia szpul','Zapisz wszystkie szpule, filamenty i ustawienia do pliku.','Pobierz kopię','Przywrócenie kopii zastąpi wszystko, co jest teraz na płytce.','Przywróć z pliku','Zastąpić obecne szpule tymi z pliku?','Gotowe. Kopia przywrócona.','Nie udało się. To nie jest plik kopii albo brakuje miejsca. Nic nie zmieniono.','Masz już Spoolmana na komputerze? Wpisz jego adres. Przeniesiemy szpule, filamenty, producentów i ustawienia, z tymi samymi numerami. Stary Spoolman zostaje bez zmian, a to, co jest teraz na płytce, zostanie zastąpione.','Przenieś ze starego Spoolmana','Lista do arkusza kalkulacyjnego (CSV):','Szpule','Filamenty','Producenci','Zastąpić wszystko na płytce danymi z tego Spoolmana?','Przenoszę, to może potrwać minutę…','Gotowe. Przeniesione szpule: ']:['Spool backup','Save all spools, filaments and settings to a file.','Download backup','Restoring a backup replaces everything now on the board.','Restore from file','Replace the current spools with those from the file?','Done. The backup is restored.','That did not work. This is not a backup file or there is no space left. Nothing was changed.','Already have Spoolman on a computer? Enter its address. Spools, filaments, vendors and settings are copied with the same numbers. The old Spoolman stays as it is; everything now on the board is replaced.','Import from Spoolman','List for a spreadsheet (CSV):','Spools','Filaments','Vendors','Replace everything on the board with the data from that Spoolman?','Importing, this can take a minute…','Done. Imported spools: '],E=W[0][0]=='K'?{address:'Ten adres jest nieprawidłowy. Przykład: 192.168.1.20:7912. Adresy https nie działają.',connect:'Pod tym adresem nic nie odpowiada. Nic nie zmieniono.',answer:'Pod tym adresem nie ma Spoolmana albo przysłał niezrozumiałe dane. Nic nie zmieniono.',space:'Brakuje miejsca na płytce. Nic nie zmieniono.'}:{address:'This address is not valid. Example: 192.168.1.20:7912. https addresses do not work.',connect:'Nothing answers at this address. Nothing was changed.',answer:'There is no Spoolman at this address, or it sent unexpected data. Nothing was changed.',space:'There is no space left on the board. Nothing was changed.'};if(W[0][0]=='K')document.documentElement.lang='pl';document.querySelectorAll('[data-t]').forEach(e=>e.textContent=W[e.dataset.t]);$('r').onclick=async()=>{const f=$('f').files[0];if(!f)return $('f').click();if(!confirm(W[5]))return;let ok=false;try{ok=(await fetch('/backup.json',{method:'POST',headers:{'Content-Type':'application/json'},body:await f.text()})).ok}catch{}$('m').textContent=W[ok?6:7]};$('i').onclick=async()=>{const u=$('u').value.trim();if(!u)return $('u').focus();if(!confirm(W[14]))return;$('i').disabled=true;$('n').textContent=W[15];let t=E.connect;try{const r=await fetch('/import',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({url:u})}),j=await r.json();t=r.ok?W[16]+j.spools:E[j.message]||E.answer}catch{}$('n').textContent=t;$('i').disabled=false}</script></html>)~~";

// ---- tags read by a phone ----
static const char NFC[] =
    R"~~(<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Spoolman NFC</title><style>*{box-sizing:border-box}body{margin:0;background:#141414;color:#eee;font:17px/1.5 system-ui,sans-serif}main{max-width:460px;margin:auto;padding:32px 20px}h1{font-size:25px;margin:0 0 6px}p{color:#bbb}a{color:#f0a06a}code{color:#fff;word-break:break-all}button{display:flex;align-items:center;gap:12px;width:100%;font:inherit;text-align:left;padding:12px 14px;border-radius:10px;border:0;background:#262626;color:#eee;margin:8px 0}button b{margin-left:auto;font-weight:400;color:#bbb}i{flex:none;width:26px;height:26px;border-radius:50%;border:1px solid #777}#a{background:#dc7734;color:#111;font-weight:700;justify-content:center}</style><main><h1 id="h"></h1><p id="t"></p><button id="a" hidden></button><p id="w" hidden></p><div id="l"></div><p id="m" role="status"></p><p><span id="u"></span><br><code id="x"></code></p><p><a id="g" target="_blank" rel="noopener" href="https://github.com/u1lab/u1lab-szpula-android/releases/latest"></a></p><a href="/">Spoolman</a></main><script>const $=i=>document.getElementById(i),pl=/^pl/i.test(navigator.language),W=pl?['Przyłóż telefon do szpuli','Czekam na tag.','Nowa szpula','Tego tagu jeszcze nie znam.','Dodaj do Spoolmana','Albo wskaż, która to szpula:','Nie udało się. Odczytaj tag jeszcze raz.','Adres do aplikacji w telefonie (np. Simply NFC):','Zostało']:['Hold your phone to a spool','Waiting for a tag.','New spool','This tag is not known yet.','Add to Spoolman','Or choose which spool it is:','That did not work. Scan the tag again.','Address for the phone app (for example Simply NFC):','Left'];document.documentElement.lang=pl?'pl':'en';$('u').textContent=W[7];$('g').textContent=pl?'Aplikacja U1LAB Szpula na Androida':'U1LAB Szpula app for Android';$('x').textContent=location.origin+'/nfc';let nr=-1;const send=async(p,b)=>{const r=await fetch(p,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)}).catch(()=>0);$('m').textContent=r&&r.ok?'':W[6];tick()};async function tick(){let c;try{c=await(await fetch('/nfc/state?lang='+(pl?'pl':'en'))).json()}catch{return}if(c.nr==nr)return;nr=c.nr;const d=[c.vendor,c.material,c.name].filter(Boolean).join(' · ');$('h').textContent=!c.nr?W[0]:c.id?d||'#'+c.id:W[2];$('t').textContent=!c.nr?W[1]:c.id?W[8]+' '+Math.round(c.left)+' g':d||W[3];$('a').hidden=!c.nr||!!c.id||!c.described;$('a').textContent=W[4];$('a').onclick=()=>send('/nfc/add',{nr});$('w').hidden=!c.nr||!!c.id;$('w').textContent=W[5];$('l').replaceChildren();if(c.nr&&!c.id){const s=await(await fetch('/api/v1/spool')).json();$('l').replaceChildren(...s.map(x=>{const b=document.createElement('button'),i=document.createElement('i'),n=document.createElement('span'),g=document.createElement('b'),f=x.filament;i.style.background='#'+(f.color_hex||'888').slice(0,6);n.textContent='#'+x.id+' '+[f.vendor&&f.vendor.name,f.material,f.name].filter(Boolean).join(' · ');g.textContent=x.remaining_weight==null?'':Math.round(x.remaining_weight)+' g';b.append(i,n,g);b.onclick=()=>send('/nfc/link',{nr,id:x.id});return b}))}}tick();setInterval(tick,1500)</script></html>)~~";
// button "Write to tag" added to the page of a spool
static const char TAG_JS[] =
    R"~~((()=>{const pl=()=>/^pl/i.test(document.documentElement.lang),T=(e,p)=>pl()?p:e,id=()=>+((new URLSearchParams(location.search).get('sel')||'').match(/(?:^|\/)spool:(\d+)$/)||location.pathname.match(/^\/spool\/show\/(\d+)/)||[])[1]||0;
const b=document.createElement('button'),d=document.createElement('div'),s=document.createElement('style');s.textContent='#u1w,#u1d{position:fixed;right:16px;z-index:9999;font:15px/1.45 system-ui,sans-serif}#u1w{bottom:54px;padding:11px 16px;border:0;border-radius:10px;background:#b45c26;color:#fff;font-weight:600;cursor:pointer;box-shadow:0 4px 16px #0008}#u1d{bottom:108px;width:300px;max-width:calc(100vw - 32px);box-sizing:border-box;padding:16px;border-radius:12px;background:#262626;color:#eee;border:1px solid #555;box-shadow:0 6px 24px #000a}#u1d p{margin:0 0 10px}#u1d a{color:#f0a06a;font-weight:600}#u1d button{font:inherit;padding:7px 12px;border-radius:8px;border:1px solid #666;background:none;color:#eee;cursor:pointer}[hidden]{display:none!important}';
b.id='u1w';d.id='u1d';b.hidden=d.hidden=true;d.setAttribute('role','status');let nr=0,sp=0,t=0;
const post=(p,o)=>fetch(p,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(o)}),say=(x,app)=>{d.replaceChildren();const p=document.createElement('p');p.textContent=x;d.append(p);if(app&&/Android/.test(navigator.userAgent)){const q=document.createElement('p'),a=document.createElement('a');a.href='u1lab://tag';a.textContent=T('Open the app','Otwórz aplikację');q.append(a);d.append(q)}if(app){const q=document.createElement('p'),a=document.createElement('a');a.href='https://github.com/u1lab/u1lab-szpula-android/releases/latest';a.target='_blank';a.rel='noopener';a.textContent=T('Get the Android app','Pobierz aplikację na Androida');q.append(a);d.append(q)}const c=document.createElement('button');c.textContent=app?T('Cancel','Anuluj'):T('Close','Zamknij');c.onclick=()=>stop(app);d.append(c);d.hidden=false},stop=x=>{clearInterval(t);t=0;d.hidden=true;if(x&&nr)post('/nfc/write',{id:0});nr=0};
b.onclick=async()=>{stop();sp=id();try{const r=await post('/nfc/write',{id:sp});if(!r.ok)throw 0;nr=(await(await fetch('/nfc/write')).json()).nr}catch{return say(T('That did not work. Try again.','Nie udało się. Spróbuj jeszcze raz.'))}say(T('Spool #','Szpula #')+sp+T(': open U1LAB Szpula on your phone and hold the phone to the tag.',': otwórz U1LAB Szpula w telefonie i przyłóż telefon do tagu.'),true);
t=setInterval(async()=>{let w;try{w=await(await fetch('/nfc/write')).json()}catch{return}if(w.nr!=nr){nr=0;stop();say(T('Nothing was written.','Nic nie zapisano.'))}else if(w.done){nr=0;stop();say('✓ '+T('Written. The tag now belongs to spool #','Zapisane. Tag należy teraz do szpuli #')+sp)}},1000)};
const go=()=>{b.hidden=!id();b.textContent=T('Write to tag','Zapisz na tag')};document.head.append(s);document.body.append(b,d);go();setInterval(go,400)})();)~~";
static void nfc(int s, const string &method, const string &path, const string &query, const string &body) {
    JsonDocument d;
    string o;
    if (method == "GET" && path == "/nfc")
        return reply(s, 200, NFC, "text/html; charset=utf-8");
    if (method == "GET" && path == "/nfc/tag.js")
        return reply(s, 200, TAG_JS, "text/javascript; charset=utf-8");
    if (method == "GET" && path == "/nfc/write") {
        const NfcWrite w = nfcWrite();
        d["nr"] = w.nr;
        d["id"] = w.id;
        d["done"] = w.done;
        serializeJson(d, o);
        return reply(s, 200, o);
    }
    if (method == "GET" && path == "/nfc/state") {
        if (!query.compare(0, 5, "lang="))
            setPolish(query == "lang=pl");
        const NfcCard c = nfcCard();
        d["nr"] = c.nr;
        d["id"] = c.id;
        d["described"] = c.described;
        d["similar"] = c.similar;
        d["vendor"] = c.vendor;
        d["material"] = c.material;
        d["name"] = c.name;
        d["color"] = c.color;
        d["left"] = c.left;
        d["uid"] = c.uid;
        serializeJson(d, o);
        return reply(s, 200, o);
    }
    if (method != "POST")
        return message(s, 404, "Not Found");
    if (path == "/nfc" || path == "/spool")
        o = nfcScan(body);
    else {
        if (deserializeJson(d, body))
            return message(s, 400, "Bad Request");
        const uint32_t nr = d["nr"] | 0u;
        o = path == "/nfc/link"      ? nfcLink(nr, d["id"] | 0)
            : path == "/nfc/add"     ? nfcAdd(nr)
            : path == "/nfc/write"   ? nfcWriteStart(d["id"] | 0)
            : path == "/nfc/written" ? nfcWritten(nr, d["uid"] | "")
                                     : "Not Found";
    }
    o.empty() ? message(s, 200, "ok") : message(s, 400, o.c_str());
}

// ---- requests; true = the socket stays open ----
static bool handle(int s) {
    const timeval tv{5, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
    const int on = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    string h;
    char b[1460];
    int n;
    size_t k = h.npos;
    while (k == h.npos && h.size() < 9000 && (n = recv(s, b, sizeof b, 0)) > 0) {
        h.append(b, n);
        k = h.find("\r\n\r\n");
    }
    if (k == h.npos)
        return false;
    string body = h.substr(k + 4);
    h.resize(k + 2);
    const size_t a = h.find(' '), e = h.find(' ', a + 1);
    if (a == h.npos || e == h.npos)
        return false;
    const string method = h.substr(0, a);
    string path = h.substr(a + 1, e - a - 1), query;
    if (path.empty() || path[0] != '/') {
        message(s, 400, "Bad Request");
        return false;
    }
    const size_t len = strtoul(header(h, "content-length:").c_str(), nullptr, 10);
    if (len > (path == "/backup.json" ? 2000000u : MAX_BODY)) {
        message(s, 413, "Request too large");
        return false;
    }
    while (body.size() < len && (n = recv(s, b, std::min(sizeof b, len - body.size()), 0)) > 0)
        body.append(b, n);
    if (body.size() < len)
        return false;
    if (const size_t i = path.find('?'); i != path.npos) {
        query = path.substr(i + 1);
        path.resize(i);
    }
    const bool ws = !strcasecmp(header(h, "upgrade:").c_str(), "websocket");
    if (const string o = header(h, "origin:"); !o.empty() && (method != "GET" || ws))
        if (const size_t i = o.find("://"); i == o.npos || strcasecmp(o.c_str() + i + 3, header(h, "host:").c_str())) {
            message(s, 403, "Cross-site request refused");
            return false;
        } // another website open in the same browser must not change your spools
    if (sys::setupMode() && (sys::ip().empty() || !path.compare(0, 7, "/setup/"))) {
        setup(s, method, path, body);
        return false;
    }
    if (method == "GET" && !path.compare(0, 7, "/spool/") && path.size() > 7 && path.size() < 16 &&
        path.find_first_not_of("0123456789", 7) == path.npos) {
        reply(s, 302, "", "text/plain",
              ("Location: /spool/show/" + path.substr(7) + "\r\n").c_str()); // short address, already written to some tags
        return false;
    }
    if (path == "/nfc" || !path.compare(0, 5, "/nfc/") || (path == "/spool" && method == "POST")) {
        nfc(s, method, path, query, body);
        return false;
    }
#ifdef SCREEN
    if (path == "/screen.png" && method == "GET") {
        const string p = screenPng();
        p.empty() ? message(s, 500, "Not enough memory") : reply(s, 200, p, "image/png");
        return false;
    }
#endif
    if (path == "/backup" && method == "GET") {
        reply(s, 200, BACKUP, "text/html; charset=utf-8");
        return false;
    }
    if (path == "/backup.json" && method == "GET") {
        reply(s, 200, spoolmanBackup(), "application/json", "Content-Disposition: attachment; filename=\"spoolman-backup.json\"\r\n");
        return false;
    }
    if (path == "/backup.json" && method == "POST") {
        const bool ok = spoolmanRestore(body);
        message(s, ok ? 200 : 400, ok ? "Restored" : "Not a valid backup");
        return false;
    }
    if (path == "/metrics" && method == "GET") {
        reply(s, 200, spoolmanMetrics(), "text/plain; version=0.0.4; charset=utf-8");
        return false;
    }
    if (path == "/import" && method == "POST") {
        JsonDocument d;
        const HttpAddress a = deserializeJson(d, body) ? HttpAddress{} : httpAddress(d["url"] | "");
        int n[3] = {};
        const string e = a.port ? spoolmanImport([&](const string &p, string &o) { return httpGet(a, p, o); }, n) : "address";
        if (e.empty())
            reply(s, 200,
                  "{\"vendors\":" + std::to_string(n[0]) + ",\"filaments\":" + std::to_string(n[1]) + ",\"spools\":" + std::to_string(n[2]) + "}");
        else
            message(s, 400, e.c_str());
        return false;
    }
    if (path == "/api/v1" || !path.compare(0, 8, "/api/v1/")) {
        const string rest = path.substr(7);
        if (ws) {
            const string key = header(h, "sec-websocket-key:");
            if (key.empty()) {
                message(s, 400, "Bad Request");
                return false;
            }
            if (live.size() >= 6) {
                ::close(live[0].s);
                live.erase(live.begin());
            }
            string r = rest.size() > 1 ? rest.substr(1) : "";
            int id = 0;
            string reader;
            if (!r.compare(0, 9, "tag/scan/"))
                reader = r.substr(9);
            if (const size_t i = r.find('/'); i != r.npos) {
                id = atoi(r.c_str() + i + 1);
                r.resize(i);
            }
            const string o = "HTTP/1.1 101 X\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                             sha1b64(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11") + "\r\n\r\n";
            if (!sendAll(s, o.data(), o.size()))
                return false;
            if (live.empty())
                spoolmanZdarzenia();
            live.push_back({s, r, id, reader});
            return true;
        }
        sockaddr_storage who{};
        socklen_t len = sizeof who;
        char ip[INET6_ADDRSTRLEN] = "";
        if (!getpeername(s, (sockaddr *)&who, &len)) {
            const auto *v6 = (const sockaddr_in6 *)&who;
            if (who.ss_family == AF_INET)
                inet_ntop(AF_INET, &((const sockaddr_in *)&who)->sin_addr, ip, sizeof ip);
            else if (who.ss_family == AF_INET6)
                inet_ntop(AF_INET6, &v6->sin6_addr, ip, sizeof ip);
        }
        spoolmanClient = !strncasecmp(ip, "::ffff:", 7) ? ip + 7 : ip;
        const SpOdp o = spoolman(method, rest.empty() ? "/" : rest, query, body);
        string extra;
        for (auto &x : o.nagl)
            extra += x.first + ": " + x.second + "\r\n";
        reply(s, o.kod, o.tresc, o.typ.c_str(), extra);
        return false;
    }
    const uint8_t *d;
    size_t size;
    const char *type;
    bool immutable;
    if (method != "GET" || !spoolmanPlik(path.substr(1), d, size, type, immutable)) {
        message(s, 404, "Not Found");
        return false;
    }
    const string g = string("HTTP/1.1 200 X\r\nContent-Encoding: gzip\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: "
                            "DENY\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nCache-Control: ") +
                     (immutable ? "public, max-age=31536000, immutable" : "no-cache") + "\r\nContent-Type: " + type +
                     "\r\nContent-Length: " + std::to_string(size) + "\r\n\r\n";
    sendAll(s, g.data(), g.size());
    sendAll(s, (const char *)d, size);
    return false;
}
void serve() { // browsers open several connections at once, some of them empty: wait for all, answer those that talk
    const int s = socket(AF_INET6, SOCK_STREAM, 0);
    int on = 1, off = 0;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off); // IPv4 and IPv6 on one socket
    sockaddr_in6 a{};
    a.sin6_family = AF_INET6;
    a.sin6_port = htons(sys::port());
    a.sin6_addr = in6addr_any;
    if (s < 0 || bind(s, (sockaddr *)&a, sizeof a) || listen(s, 8)) {
        printf("port %d is taken\n", sys::port());
        return;
    }
    struct Waiting {
        int s;
        uint32_t since;
    };
    std::vector<Waiting> w;
    uint32_t last = 0;
    while (true) {
        std::vector<pollfd> p;
        p.push_back({s, (short)(w.size() < 8 ? POLLIN : 0), 0});
        for (auto &x : w)
            p.push_back({x.s, POLLIN, 0});
        for (auto &x : live)
            p.push_back({x.s, POLLIN, 0});
        poll(p.data(), p.size(), 250);
        std::vector<int> talk, liveTalk;
        for (size_t i = 0; i < w.size(); i++)
            if (p[1 + i].revents)
                talk.push_back(w[i].s);
        for (size_t i = 0; i < live.size(); i++)
            if (p[1 + w.size() + i].revents)
                liveTalk.push_back(live[i].s);
        if (p[0].revents & POLLIN) {
            const int c = accept(s, nullptr, nullptr);
            if (c >= 0)
                w.push_back({c, sys::ms()});
            else
                sys::sleep(50);
        }
        for (int c : liveTalk)
            for (size_t i = 0; i < live.size(); i++)
                if (live[i].s == c && !liveRead(live[i])) {
                    ::close(c);
                    live.erase(live.begin() + i);
                    break;
                }
        for (int c : talk) {
            w.erase(std::find_if(w.begin(), w.end(), [&](const Waiting &x) { return x.s == c; }));
            if (!handle(c))
                ::close(c);
        }
        for (size_t i = 0; i < w.size();)
            if (sys::ms() - w[i].since > 15000) {
                ::close(w[i].s);
                w.erase(w.begin() + i);
            } else
                i++;
        if (sys::ms() - last > 1000) {
            last = sys::ms();
            liveSend();
        }
    }
}
