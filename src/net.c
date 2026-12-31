// Meant for a thread of its own: DNS blocks, everything after it is polled with a deadline.
// Nothing is kept in RAM between calls but the results: hosts, paths, names and passwords are read from the
// card each time they are needed.
#include "net.h"

enum {
    FAMILY = 2, STREAM = 1, TLS = 100, SOCKET_LEVEL = 1,
    NONBLOCKING = 24, SECMETHOD = 25, CA_FILE = 32, DOMAIN = 42, TLS1_2 = 3,
    UNVERIFIED = -453,                  // connected, but the certificate was not checked
    WAIT = 12000, POLL = 20, PIECE = 96, TAGS = 4,
};

typedef struct { const char *tag; char *to; unsigned most, len, at; } Tag;       // at: how much of "<tag>" matched
typedef struct { const NetPort *p; int fd; } Link;

// The digits of v, under 10000: the firmware has no division. Returns the place after them.
char *net_number(char *to, unsigned v) {
    char *at = to;
    for (unsigned step = 1000; step; step = step == 1000 ? 100 : step == 100 ? 10 : step == 10) {
        unsigned digit = 0;
        while (v >= step) v -= step, ++digit;
        if (digit || at != to || step == 1) *at++ = '0'+digit;
    }
    return at;
}
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) ++n; return n; }
static int same(const char *a, const char *b) { while (*a && *a == *b) ++a, ++b; return *a == *b; }

// KEY=VALUE lines; # starts a comment line. Read in pieces: the file may be of any size.
int net_cfg(const NetPort *p, const char *key, char *to, unsigned most) {
    char piece[PIECE];
    unsigned got, at = 0, n = 0, state = 0;          // 0: in the key, 1: skip the line, 2: in the value
    int fd, found = 0;
    to[0] = 0;
    if (p->open(NET_FILE, 0, &fd)) return 0;
    while (!found && !p->read(fd, piece, sizeof piece, &got) && got) {
        for (unsigned i = 0; i < got && !found; ++i) {
            char c = piece[i];
            if (c == '\r') continue;
            if (c == '\n') { found = state == 2; at = 0; state = found ? 2 : 0; continue; }
            if (state == 0) {
                if (c == '=' && !key[at]) state = 2, n = 0;
                else if (c == key[at] && key[at]) ++at;
                else state = 1;
            } else if (state == 2 && n+1 < most) to[n++] = c;
        }
    }
    p->done(fd);
    found |= state == 2;                             // the last line needs no line end
    to[found ? n : 0] = 0;
    return found && n;
}

// Takes the text after <tag> up to the next '<', over any piece borders. The first one counts.
static void scan(Tag *t, unsigned count, const char *data, unsigned n) {
    for (unsigned k = 0; k < count; ++k, ++t) {
        for (unsigned i = 0; i < n && t->at != ~0u; ++i) {
            char c = data[i];
            unsigned end = length(t->tag)+1;                 // '<' and the name
            if (t->at > end) {                               // inside the value
                if (c == '<') t->at = ~0u;                   // done
                else if (t->len+1 < t->most) t->to[t->len++] = c, t->to[t->len] = 0;
            } else if (t->at == end) t->at = c == '>' ? end+1 : c == '<';
            else if (c == (t->at ? t->tag[t->at-1] : '<')) ++t->at;
            else t->at = c == '<';
        }
    }
}

// "27.043": 2704. Anything that is not a number ("---", "-1"): ~0.
unsigned net_hundredths(const char *s, unsigned n) {
    unsigned v = 0, places = 0, point = 0;
    for (; n; --n, ++s) {
        unsigned d = *s-'0';
        if (*s == '.') point = 1;
        else if (d >= 10 || v >= 100000) return ~0u;
        else if (!point) v = v*10+d;
        else if (places < 2) v = v*10+d, ++places;
    }
    for (; places < 2; ++places) v *= 10;
    return v;
}

// GIRO's table. The header line "# Time CS MUF(D) QD foE QD ..." says which column is what; in the data lines (they
// start with the year) a value and its QD mark follow the time and the confidence score CS. Lines with CS under 70
// are left out. Of each column the last figure stays.
typedef struct { uint16_t *to; uint8_t kind, word, n, good, order[4]; char text[8]; } Table;
static void table_word(Table *t) {
    static const char names[4][7] = {"MUF(D)", "foE", "fmin", "foF2"};           // as in Iono
    unsigned w = t->word++, n = t->n;
    t->text[n < 7 ? n : 7] = 0;
    if (t->kind == 2) {                             // a comment: only the header counts
        if (w == 1 && !same(t->text, "Time")) t->kind = 0;
        if (w >= 3 && w < 11 && w & 1) {
            unsigned k = 0;
            while (k < 4 && !same(t->text, names[k])) ++k;
            t->order[(w-3) >> 1] = k < 4 ? k+1 : 0;
        }
    } else if (t->kind == 1 && w) {
        unsigned v = n < 8 ? net_hundredths(t->text, n) : ~0u;
        if (w == 1) t->good = v != ~0u && v >= 7000;
        else if (t->good && w < 10 && !(w & 1) && v-1 < 9999) {
            unsigned k = t->order[(w-2) >> 1];
            if (k) t->to[k-1] = v;
        }
    }
}
static void table(Table *t, const char *data, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        char ch = data[i];
        if (ch == ' ' || ch == '\n' || ch == '\r') {
            if (t->n) table_word(t);
            t->n = 0;
            if (ch == '\n') t->word = t->kind = 0;
        } else {
            if (!t->word && !t->n) t->kind = ch == '2' ? 1 : ch == '#' ? 2 : 0;
            if (t->n < 7) t->text[t->n++] = ch;
            else t->n = 8;                          // too long to be of use
        }
    }
}

static int pending(int rc) { return rc == -11 || rc == -114 || rc == -2000; }

static int late(const NetPort *p, uint32_t since) { return p->now()-since >= WAIT; }

// Opens a TLS connection. ca: the name of the root certificate in the Wi-Fi unit's own memory; "" means the
// server is not checked, which is only for public data.
static int dial(Link *l, const char *host, const char *ca) {
    const NetPort *p = l->p;
    uint32_t ip = 0, since;
    uint8_t method = TLS1_2;
    int yes = 1, rc;
    if (p->dns(host, length(host), &ip, FAMILY) || !ip) return NET_NO_HOST;
    if ((l->fd = p->socket(FAMILY, STREAM, TLS)) < 0) return NET_NO_SOCKET;
    NetAddr to = {FAMILY, 0xbb01 /* 443 */, ip >> 24 | (ip >> 8 & 0xff00) | (ip << 8 & 0xff0000) | ip << 24};
    if (p->setopt(l->fd, SOCKET_LEVEL, NONBLOCKING, &yes, sizeof yes) ||
        p->setopt(l->fd, SOCKET_LEVEL, SECMETHOD, &method, sizeof method) ||
        (ca[0] && p->setopt(l->fd, SOCKET_LEVEL, CA_FILE, ca, length(ca))))
        return NET_NO_SOCKET;
    // The server's name goes with the handshake (SNI) also without a certificate: many servers hang up without it.
    if (p->setopt(l->fd, SOCKET_LEVEL, DOMAIN, host, length(host)) && ca[0])
        return NET_NO_SOCKET;
    for (since = p->now(); pending(rc = p->connect(l->fd, &to, sizeof to));) {
        if (late(p, since)) return NET_TIMEOUT;
        p->sleep(POLL);
    }
    if (rc == UNVERIFIED && !ca[0]) return NET_OK;
    // The unit's own code goes along, times 16: netui.c shows it.
    if (rc < 0) return (ca[0] ? NET_CERT : NET_NO_CONNECT) + 16*(rc > -2000 ? rc : -2000);
    return NET_OK;
}

static int put(Link *l, const char *data, unsigned n) {
    for (uint32_t since = l->p->now(); n;) {
        int sent = l->p->send(l->fd, data, n, 0);
        if (sent > 0 && (unsigned)sent <= n) data += sent, n -= sent;
        else if (!pending(sent)) return NET_BROKEN;
        else if (late(l->p, since)) return NET_TIMEOUT;
        else l->p->sleep(POLL);
    }
    return NET_OK;
}

static int text(Link *l, const char *s) { return put(l, s, length(s)); }

// For a form: all but letters and digits as %XX.
static int form(Link *l, const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    for (int rc; *s; ++s) {
        uint8_t c = *s;
        char out[3] = {'%', hex[c >> 4], hex[c & 15]};
        int plain = (c|32)-'a' < 26u || c-'0' < 10u;
        if ((rc = put(l, plain ? s : out, plain ? 1 : 3))) return rc;
    }
    return NET_OK;
}

// HTTP/1.0: the server closes after the answer, and no chunked coding. count 0: tags is a Table.
static int answer(Link *l, Tag *tags, unsigned count) {
    char piece[PIECE], status[12];
    unsigned seen = 0;
    for (uint32_t since = l->p->now();;) {
        int got = l->p->recv(l->fd, piece, sizeof piece, 0);
        if (got > 0 && got <= (int)sizeof piece) {
            for (int i = 0; i < got && seen < sizeof status; ++i) status[seen++] = piece[i];
            if (seen == sizeof status && (status[9] != '2' || status[10] != '0'))       // the server's status goes along
                return NET_HTTP-16*((status[9]-'0')*100+(status[10]-'0')*10+(status[11]-'0'));
            if (count) scan(tags, count, piece, got);
            else table((Table *)tags, piece, got);
            since = l->p->now();
        } else if (got == 0) return seen == sizeof status ? NET_OK : NET_BROKEN;
        else if (!pending(got)) return NET_BROKEN;
        else if (late(l->p, since)) return NET_TIMEOUT;
        else l->p->sleep(POLL);
    }
}

// One request on one connection. body: 0 for GET, else pairs name, value, ..., 0 sent as a POSTed form.
static int ask(const NetPort *p, const char *host, const char *path, const char *ca, const char *const *body,
               Tag *tags, unsigned count) {
    Link l = {p, -1};
    char number[8];
    unsigned n = 0;
    int rc = dial(&l, host, ca);
    if (!rc) rc = text(&l, body ? "POST " : "GET ");
    if (!rc) rc = text(&l, path);
    if (!rc) rc = text(&l, " HTTP/1.0\r\nHost: ");
    if (!rc) rc = text(&l, host);
    if (!rc) rc = text(&l, "\r\nUser-Agent: ic705\r\n");
    if (!rc && body) {
        for (unsigned i = 0; body[i]; i += 2) {
            n += length(body[i])+2;                  // '=' and '&'
            for (const char *s = body[i+1]; *s; ++s) n += (((uint8_t)*s|32)-'a' < 26u || *s-'0' < 10u) ? 1 : 3;
        }
        *net_number(number, n ? n-1 : 0) = 0;
        rc = text(&l, "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: ");
        if (!rc) rc = text(&l, number);
        if (!rc) rc = text(&l, "\r\n\r\n");
        for (unsigned i = 0; !rc && body[i]; i += 2) {
            if (i) rc = text(&l, "&");
            if (!rc) rc = text(&l, body[i]);
            if (!rc) rc = text(&l, "=");
            if (!rc) rc = form(&l, body[i+1]);
        }
    } else if (!rc) rc = text(&l, "\r\n");
    if (!rc) rc = answer(&l, tags, count);
    if (l.fd >= 0) p->close(l.fd);
    return rc;
}

static void tag(Tag *t, const char *name, char *to, unsigned most) {
    t->tag = name; t->to = to; t->most = most; t->len = t->at = 0;
    to[0] = 0;
}

int solar_fetch(const NetPort *p, Solar *out) {
    char host[40], path[48], ca[24];
    Tag t[2];
    if (!net_cfg(p, "SOLAR_HOST", host, sizeof host) || !net_cfg(p, "SOLAR_PATH", path, sizeof path))
        return NET_NO_CONFIG;
    net_cfg(p, "SOLAR_CA", ca, sizeof ca);
    tag(t+0, "solarflux", out->sfi, sizeof out->sfi);
    tag(t+1, "kindex", out->k, sizeof out->k);
    int rc = ask(p, host, path, ca, 0, t, 2);
    return rc ? rc : out->sfi[0] || out->k[0] ? NET_OK : NET_NO_DATA;
}

// The table of the last hour or so: from one hour back to the end of the day. clock: the radio's, BCD, UTC.
int muf_fetch(const NetPort *p, const uint8_t *clock, Iono *out) {
    static const char span[] = "&fromDate=20yy/mm/dd%20hh:00:00&toDate=20yy/mm/dd%2023:59:59";
    char host[40], path[64+sizeof span], ca[24];
    if (!net_cfg(p, "GIRO_HOST", host, sizeof host) || !net_cfg(p, "GIRO_PATH", path, 64))
        return NET_NO_CONFIG;
    net_cfg(p, "GIRO_CA", ca, sizeof ca);
    char *at = path+length(path);
    for (unsigned i = 0; i < sizeof span; ++i) at[i] = span[i];
    unsigned hour = clock[4] & 0x3f;
    if (hour) hour -= hour & 15 ? 1 : 7;             // one less, in BCD
    const unsigned part[] = {clock[0], clock[1] & 0x1f, clock[2] & 0x3f, hour};
    for (unsigned i = 0; i < 4; ++i) {               // year, month, day, hour: every third place from 12, the hour at 23
        char *to = at + (i < 3 ? 12+3*i : 23);
        to[0] = '0'+(part[i] >> 4);
        to[1] = '0'+(part[i] & 15);
    }
    for (unsigned i = 12; i < 20; ++i) at[i+29] = at[i];             // the same day as the end
    Table t;
    for (unsigned i = 0; i < sizeof t; ++i) ((volatile char *)&t)[i] = 0;
    t.to = &out->muf;
    out->muf = out->foe = out->fmin = out->fof2 = 0;
    int rc = ask(p, host, path, ca, 0, (Tag *)&t, 0);
    return rc ? rc : out->muf || out->foe || out->fof2 ? NET_OK : NET_NO_DATA;
}

// The session key is asked for when there is none, and once more when the server no longer takes it.
int qrz_lookup(const NetPort *p, const char *call, Station *out) {
    char host[40], path[48], ca[24], user[20], pass[48], first[13], last[2], error[24];
    Tag t[5];
    int rc;
    if (!net_cfg(p, "QRZ_HOST", host, sizeof host) || !net_cfg(p, "QRZ_PATH", path, sizeof path))
        return NET_NO_CONFIG;
    net_cfg(p, "QRZ_CA", ca, sizeof ca);      // empty: the server is not checked, for trusted networks only
    for (unsigned turn = 0; turn < 2; ++turn) {
        if (!out->key[0]) {
            if (!net_cfg(p, "QRZ_USER", user, sizeof user) || !net_cfg(p, "QRZ_PASS", pass, sizeof pass))
                return NET_NO_CONFIG;
            // One agent name for every radio: the server must not learn who built what.
            const char *const login[] = {"username", user, "password", pass, "agent", "ic705", 0};
            tag(t, "Key", out->key, sizeof out->key);
            rc = ask(p, host, path, ca, login, t, 1);
            for (unsigned i = 0; i < sizeof pass; ++i) ((volatile char *)pass)[i] = 0;
            if (rc) return rc;
            if (!out->key[0]) return NET_NO_DATA;
        }
        const char *const look[] = {"s", out->key, "callsign", call, 0};
        tag(t+0, "fname", first, sizeof first);
        tag(t+1, "addr2", out->qth, sizeof out->qth);
        tag(t+2, "Error", error, sizeof error);
        tag(t+3, "name", last, sizeof last);
        rc = ask(p, host, path, ca, look, t, 4);
        if (rc) return rc;
        unsigned i = 0;
        for (; first[i] && first[i] != ' ' && i+1 < sizeof out->name; ++i) out->name[i] = first[i];
        out->name[i] = 0;
        if (out->name[0] || out->qth[0]) return NET_OK;
        if (!error[0] || !(same(error, "Session Timeout") || same(error, "Invalid session key"))) break;
        out->key[0] = 0;
    }
    return NET_NO_DATA;
}
