// Host test of net.c: a pretend card, Wi-Fi unit and server.   gcc -g -fsanitize=address,undefined test.c net.c
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"

static const char *card, *replies[4];
static unsigned card_at, reply_at, turn, sent_n, clock_ms, stall, pend_left, conn_rc, dns_fail, opened, closed;
static char sent[4][600];

static unsigned piece(unsigned most, unsigned left) { unsigned n = 1+rand()%most; return n > left ? left : n; }
static int msock(int f, int t, int p) { assert(f == 2 && t == 1 && p == 100); ++opened; reply_at = sent_n = 0; return 3; }
static int mopt(int fd, int l, int o, const void *v, int n) { return 0; }
static int mconn(int fd, const NetAddr *a, int n) {
    assert(n == 8 && a->family == 2 && a->port == 0xbb01 && a->ip == 0x04030201);
    if (pend_left) { --pend_left; return -114; }
    return (int)conn_rc;
}
static int msend(int fd, const void *d, int n, int f) {
    if (rand()%4 == 0) return -11;
    int k = piece(n, n);
    memcpy(sent[turn]+sent_n, d, k); sent_n += k; sent[turn][sent_n] = 0;
    return k;
}
static int mrecv(int fd, void *d, int n, int f) {
    if (stall || rand()%3 == 0) return -11;
    unsigned left = strlen(replies[turn])-reply_at;
    if (!left) return 0;
    unsigned k = piece(n < 40 ? n : 40, left);
    memcpy(d, replies[turn]+reply_at, k); reply_at += k;
    return k;
}
static int mclose(int fd) { ++closed; ++turn; return 0; }
static int mdns(const char *h, unsigned n, uint32_t *ip, int f) { *ip = 0x01020304; return dns_fail ? -161 : 0; }
static void msleep(unsigned ms) { clock_ms += ms; }
static uint32_t mnow(void) { return clock_ms; }
static int mopen(const char *path, unsigned how, int *fd) { if (!card) return 1; card_at = 0; *fd = 7; return 0; }
static int mread(int fd, void *to, unsigned n, unsigned *got) {
    unsigned left = strlen(card)-card_at;
    *got = left ? piece(n, left) : 0; memcpy(to, card+card_at, *got); card_at += *got;
    return 0;
}
static int mdone(int fd) { return 0; }
static const NetPort port = {msock, mopt, mconn, msend, mrecv, mclose, mdns, msleep, mnow, mopen, mread, mdone};

static void reset(void) { turn = opened = closed = stall = pend_left = conn_rc = dns_fail = 0; memset(sent, 0, sizeof sent); }

int main(void) {
    static const char CARD[] = "# x\r\nSOLAR_HOSTX=no\r\nSOLAR_HOST=www.hamqsl.com\r\nSOLAR_PATH=/solarxml.php\r\nSOLAR_CA=\r\n"
        "QRZ_HOST=xmldata.qrz.com\r\nQRZ_PATH=/xml/current/\r\nQRZ_USER=F4VTS\r\nQRZ_PASS=a b&c=d#\r\nQRZ_CA=qrz.der";
    static const char SOLAR[] = "HTTP/1.1 200 OK\r\nServer: x\r\n\r\n<solar><solardata><source url=\"http://a\">N</source>\n"
        "<updated>now</updated><solarflux>150</solarflux><aindex>5</aindex><kindex> 2</kindex><kindexnt>no</kindexnt></solardata></solar>";
    static const char KEY[] = "HTTP/1.0 200 OK\r\n\r\n<QRZDatabase><Session><Key>0123456789abcdef0123456789abcdef</Key></Session></QRZDatabase>";
    static const char CALL[] = "HTTP/1.0 200 OK\r\n\r\n<QRZDatabase><Callsign><call>SP9SOY</call><fname>Jan Maria</fname><name>Kowalski</name><addr2>Krakow</addr2></Callsign></QRZDatabase>";
    static const char OLD[] = "HTTP/1.0 200 OK\r\n\r\n<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>";
    Solar sun; Station st = {0}; char v[48];
    for (unsigned seed = 0; seed < 3000; ++seed) {
        srand(seed); reset(); card = CARD; pend_left = seed%5;
        assert(net_cfg(&port, "QRZ_CA", v, sizeof v) && !strcmp(v, "qrz.der"));
        assert(!net_cfg(&port, "SOLAR_CA", v, sizeof v) && !v[0]);
        assert(!net_cfg(&port, "SOLAR", v, sizeof v));
        replies[0] = SOLAR; conn_rc = -453;
        assert(solar_fetch(&port, &sun) == NET_OK);
        assert(!strcmp(sun.sfi, "150") && !strcmp(sun.k, " 2") && opened == closed);
        assert(!strncmp(sent[0], "GET /solarxml.php HTTP/1.0\r\nHost: www.hamqsl.com\r\n", 40));
        reset(); memset(&st, 0, sizeof st); replies[0] = KEY; replies[1] = CALL;
        assert(qrz_lookup(&port, "SP9SOY", &st) == NET_OK && !strcmp(st.name, "Jan") && !strcmp(st.qth, "Krakow"));
        char *body = strstr(sent[0], "\r\n\r\n")+4, *cl = strstr(sent[0], "Content-Length: ")+16;
        assert((unsigned)atoi(cl) == strlen(body));
        assert(!strcmp(body, "username=F4VTS&password=a%20b%26c%3Dd%23&agent=ic705"));
        reset(); replies[0] = OLD; replies[1] = KEY; replies[2] = CALL;   // a key that has run out
        assert(qrz_lookup(&port, "SP9SOY", &st) == NET_OK && opened == 3 && closed == 3);
    }
    reset(); replies[0] = SOLAR; stall = 1; assert(solar_fetch(&port, &sun) == NET_TIMEOUT && closed == 1);
    reset(); replies[0] = SOLAR; pend_left = 100000; assert(solar_fetch(&port, &sun) == NET_TIMEOUT && closed == 1);
    reset(); dns_fail = 1; assert(solar_fetch(&port, &sun) == NET_NO_HOST && !opened);
    reset(); replies[0] = "HTTP/1.1 404 No\r\n\r\n"; assert(solar_fetch(&port, &sun) == NET_HTTP);
    reset(); replies[0] = "HTTP/1.1 200 OK\r\n\r\nnothing"; assert(solar_fetch(&port, &sun) == NET_NO_DATA);
    reset(); replies[0] = ""; assert(solar_fetch(&port, &sun) == NET_BROKEN);
    reset(); conn_rc = -453; assert(qrz_lookup(&port, "SP9SOY", &st) == NET_CERT - 16*453 && !sent[0][0]);      // a certificate is set and does not fit
    reset(); card = "QRZ_HOST=a\r\nQRZ_PATH=/\r\n"; memset(&st, 0, sizeof st); assert(qrz_lookup(&port, "X", &st) == NET_NO_CONFIG && !opened);
    reset(); card = "QRZ_HOST=a\r\nQRZ_PATH=/\r\nQRZ_USER=u\r\nQRZ_PASS=p\r\n"; conn_rc = -453; replies[0] = KEY; replies[1] = CALL;
    assert(qrz_lookup(&port, "X", &st) == NET_OK);       // no certificate: the server is not checked
    reset(); card = 0; assert(solar_fetch(&port, &sun) == NET_NO_CONFIG && !opened);
    static const char GIRO[] = "HTTP/1.1 200 OK\r\nDate: x\r\n\r\n# GIRO\n# MUF(D)[MHz] = Maximum usable frequency\n"
        "# foE[MHz] = E layer critical frequency\n# Distance D for MUF calculations: 3000 km\n#\n"
        "# Time                    CS MUF(D) QD   foE QD  fmin QD   foF2 QD\n"
        "2026-12-30T10:00:00.000Z  80 27.043 //  2.35 //  2.05 //  7.625 //\n"
        "2026-12-30T10:05:00.000Z 999 26.423 //   --- __  2.70 //  7.625 //\n"
        "2026-12-30T10:25:00.000Z  60 23.816 //  9.99 //  9.80 //  9.900 //\n"       // CS under 70
        "2026-12-30T10:30:00.000Z  -1 23.816 //  9.99 //  9.80 //  9.900 //\n";      // CS not known
    static const char ONLY[] = "HTTP/1.0 200 OK\r\n\r\n# Time  CS MUF(D) QD\r\n2026-01-01T00:00:00.000Z  80  9.503 //\r\n";
    static const char LOW[] = "HTTP/1.0 200 OK\r\n\r\n# Time  CS MUF(D) QD\n2026-01-01T00:00:00.000Z  69  9.503 //\n";
    static const uint8_t noon[] = {0x26, 0x12, 0x30, 0, 0x20}, early[] = {0x27, 0x01, 0x01, 0, 0x00};
    Iono io;
    for (unsigned seed = 0; seed < 3000; ++seed) {
        srand(seed); reset(); replies[0] = GIRO;
        card = "GIRO_HOST=lgdc.uml.edu\nGIRO_PATH=/fastchar/getbest?ursiCode=PQ052&charName=MUF(D),foE,fmin,foF2\n";
        assert(muf_fetch(&port, noon, &io) == NET_OK);
        assert(io.muf == 2642 && io.foe == 235 && io.fmin == 270 && io.fof2 == 762);
        assert(strstr(sent[0], "charName=MUF(D),foE,fmin,foF2&fromDate=2026/12/30%2019:00:00&toDate=2026/12/30%2023:59:59 HTTP/1.0\r\n"));
    }
    reset(); replies[0] = ONLY; assert(muf_fetch(&port, early, &io) == NET_OK && io.muf == 950 && !io.foe && !io.fof2);
    assert(strstr(sent[0], "fromDate=2027/01/01%2000:00:00"));
    reset(); replies[0] = LOW; assert(muf_fetch(&port, noon, &io) == NET_NO_DATA && !io.muf);
    reset(); replies[0] = "HTTP/1.0 200 OK\r\n\r\n# nothing\n"; assert(muf_fetch(&port, noon, &io) == NET_NO_DATA);
    reset(); card = "QRZ_HOST=a\n"; assert(muf_fetch(&port, noon, &io) == NET_NO_CONFIG && !opened);
    puts("all passed");
}
