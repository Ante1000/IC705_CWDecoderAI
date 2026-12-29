// What was received, on the card: IC-705\RX_HHMMSS.txt, one file for each time the radio is switched on. Pairs of lines:
// A: the letters as the first reading gave them; B: the same stretch of time as the RX window finally showed it.
// A word goes into B when it can no longer be corrected; a value put into a field follows it in brackets.
// With NO AI there is only A. The line ends when either is PAIR_WIDE long, and at a pause, a new station or TX.
// Switched off to save memory: 1 brings the file back.
enum { CW_RXLOG = 0 };
enum { LOG_BUF = 2800, LOG_FIELDS = 5, LOG_IDLE = 6000, LOG_PAUSE = 1500, LOG_SAME = 2000,
       PAIR_AT = 0x2de00, RAW = 256, RAW_MANY = 160, PAIR_WIDE = 60, PAIR_A = PAIR_WIDE+RAW+4, PAIR_B = PAIR_WIDE+LINE_OUT+80 };
typedef struct {
    uint32_t retry_at, sum, same_at;        // sum: of the words that have been read; same_at: when it last changed
    uint16_t n, done;                       // done: words of the window that are in the file already
    uint8_t failed, whole;                  // whole: the letters after the read words are in the file too
    char path[32], said[LOG_FIELDS][CWQ_QTH+1];
    Cwq q;
    char buf[LOG_BUF];
} Log;
#include "rtccal.h"
#define rxlog ((Log *)(STATE_BASE+LOG_AT))
_Static_assert(LOG_AT+sizeof(Log) <= CONTACT_AT, "log");
typedef struct {
    uint16_t n, a, b;                       // letters in raw[], line_a[] and line_b[]
    uint8_t fixed;                          // the pair has corrected text
    uint32_t at[RAW];                       // when the letter began, 5 ms
    char raw[RAW], line_a[PAIR_A], line_b[PAIR_B];
} Pair;
#define rxpair ((Pair *)(STATE_BASE+PAIR_AT))
_Static_assert(PAIR_AT+sizeof(Pair) <= RTC_AT && RTC_AT+sizeof(RtcCal) <= FILTER_AT && FILTER_AT+sizeof(FixedFilter) <= STATE_SIZE, "allocation of STATE_SIZE in bridge.s");

static void log_put(const char *s, unsigned n) {
    Log *g = rxlog;
    while (n-- && g->n < LOG_BUF) g->buf[g->n++] = *s++;    // Full: no card for a long time.
}
// From the decoder.
static void log_raw(char c, uint32_t at) {
    Pair *p = rxpair;
    if (!CW_RXLOG || night->logged == SCAN_LOOK) return;      // the noise between stations is not written
    if (p->n < RAW) { p->at[p->n] = at; p->raw[p->n++] = c; }
}
static void pair_char(char *line, uint16_t *n, unsigned size, char c) {
    const char *sign = prosign(c);
    if (sign) {
        if (*n+4u <= size) { line[(*n)++] = '<'; line[(*n)++] = sign[0]; line[(*n)++] = sign[1]; line[(*n)++] = '>'; }
        return;
    }
    if (*n < size && (c != ' ' || (*n && line[*n-1] != ' '))) line[(*n)++] = c;
}
static void log_char(char c) { if (night->logged != SCAN_LOOK) pair_char(rxpair->line_b, &rxpair->b, PAIR_B, c); }
static void log_text(const char *s) { while (*s) log_char(*s++); }
static void log_line(void) {
    Pair *p = rxpair;
    if (!CW_RXLOG || (!p->a && !p->b)) return;     // off: its memory is the IF demodulator's
    if (p->a && p->line_a[p->a-1] == ' ') --p->a;
    if (p->b && p->line_b[p->b-1] == ' ') --p->b;
    if (rxlog->n+p->a+p->b+10u <= LOG_BUF) {
        log_put("A: ", 3); log_put(p->line_a, p->a); log_put("\r\n", 2);
        if (p->fixed) { log_put("B: ", 3); log_put(p->line_b, p->b); log_put("\r\n", 2); }
    }
    p->a = p->b = p->fixed = 0;
}

// A word has ended: which fields did it fill?
static void log_fields(void) {
    Log *g = rxlog;
    const char *value[LOG_FIELDS], *name, *qth;
    fields_of(&g->q, &name, &qth);
    value[0] = g->q.call; value[1] = name; value[2] = qth; value[3] = g->q.rst; value[4] = g->q.loc;
    for (unsigned i = 0; i < LOG_FIELDS; ++i) {
        if (!differs(g->said[i], value[i])) continue;
        put(g->said[i], value[i]);
        if (!*value[i]) continue;
        log_text(" ("); log_text(value[i]); log_text(") ");
    }
}

// The first n characters of the window are final: what was received before the time to. gone: they leave it now.
static void log_final(Line *l, unsigned n, int gone, uint32_t to) {
    Pair *p = rxpair;
    Log *g = rxlog;
    unsigned word = 0, i = 0;
    if (!CW_RXLOG) return;
    g->q = l->base;
    while (i < n) {
        if (l->shown[i] == ' ') { ++i; continue; }
        for (; i < n && l->shown[i] != ' '; ++i) {
            if (l->level) cwq_char(&g->q, l->shown[i]);
            if (word >= g->done) log_char(l->shown[i]);
        }
        if (l->level) cwq_char(&g->q, ' ');
        if (word++ < g->done) continue;
        log_char(' ');
        if (l->level) log_fields();
    }
    if (gone) g->whole = 0;
    g->done = !gone ? word : g->done > word ? g->done-word : 0;
    if (l->level) p->fixed = 1;
    for (i = 0; i < p->n && before(p->at[i], to); ++i) pair_char(p->line_a, &p->a, PAIR_A, p->raw[i]);
    p->n -= i;
    for (word = 0; word < p->n; ++word) { p->raw[word] = p->raw[word+i]; p->at[word] = p->at[word+i]; }
    if (p->a >= PAIR_WIDE || p->b >= PAIR_WIDE) log_line();
}

static void log_forget(void) { for (unsigned i = 0; i < LOG_FIELDS; ++i) rxlog->said[i][0] = 0; }

static void log_all(unsigned n) {
    if (!CW_RXLOG) return;
    rxlog->whole = n == window->shown_n && window->tail;
    log_final(window, n, 0, window->sec.now+1);
    log_line();
}
// Our own transmission, as far as it was sent.
static void log_sent(void) {
    Ext *e = ext;
    if (!CW_RXLOG) { e->tx_log = 0; return; }
    log_all(window->shown_n);
    log_put("TX: ", 4); log_put(e->tx, e->tx_log); log_put("\r\n", 2);
    e->tx_log = 0;
}
static void log_store(void) {
    Log *g = rxlog;
    uint32_t now = U32(0x20381e08);
    unsigned got = 0;
    int fd, ok;
    if (!CW_RXLOG || night->logged == SCAN_CHECK) return;     // off, or not yet known whether this is a station
    if (!g->n || U8(0x20380172)-3u >= 2 || (g->failed && now-g->retry_at < 5000)) return;
    if (!g->path[0]) {                      // The radio's clock, in BCD.
        char *p = put(g->path, "C:\\IC-705\\RX_");
        for (unsigned i = 4; i < 7; ++i) {
            unsigned b = U8(0x2038079a+i);
            *p++ = '0'+(b>>4 & 15); *p++ = '0'+(b & 15);
        }
        put(p, ".txt");
    }
    g->failed = 1;
    g->retry_at = now;
    if (((int (*)(const char *, unsigned, int *))0x2023ffac)(g->path, 0x202, &fd)) return;  // existing or new, nothing erased
    ok = !((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, 0, 2, &got)
         && !((int (*)(int, void *, unsigned, unsigned *))0x2023fffc)(fd, g->buf, g->n, &got);
    ((int (*)(int))0x2023ffc8)(fd);
    if (ok) g->n = g->failed = 0;
}

// SCAN 80m: what is tried is kept only if it turns out to be a station, under a line with time and frequency.
static void scan_log(void) {
    Scan *c = night;
    Log *g = rxlog;
    Pair *p = rxpair;
    unsigned now = c->state;
    if (now == c->logged) return;
    if (now == SCAN_CHECK) {
        const Line *l = window;
        unsigned words = 0;
        for (unsigned i = 0; i < l->shown_n; ++i) words += l->shown[i] != ' ' && (!i || l->shown[i-1] == ' ');
        p->a = p->b = p->n = p->fixed = 0;
        g->done = words;                            // what the window still shows was heard elsewhere
        c->mark = g->n;
        char line[40], *to = put(line, "--- ");
        for (unsigned i = 4; i < 7; ++i) {          // the radio's clock, UTC, in BCD
            unsigned b = U8(0x2038079a+i);
            *to++ = '0'+(b>>4 & 15); *to++ = '0'+(b & 15);
            *to++ = i < 6 ? ':' : ' ';
        }
        static const uint32_t tens[] = {1000000, 100000, 10000, 1000, 100, 10};
        uint32_t hz = c->found;
        for (unsigned i = 0; i < 6; ++i) {
            char d = '0';
            while (hz >= tens[i]) { hz -= tens[i]; ++d; }
            if (i == 4) *to++ = '.';
            *to++ = d;
        }
        to = put(to, " kHz ---\r\n");
        log_put(line, to-line);
    } else if (c->logged == SCAN_CHECK && now == SCAN_LOOK) {
        p->a = p->b = p->n = p->fixed = 0;
        g->n = c->mark;
    } else if (c->logged == SCAN_STAY) {
        log_all(window->shown_n);
        log_put("--- end ---\r\n", 13);
    } else if (c->logged == SCAN_OFF) log_all(window->shown_n);
    c->logged = now;
}

// Worker. closing: the panel has been left.
static void log_poll(void) {
    Ext *e = ext;
    Line *l = window;
    uint32_t quiet = U32(0x20381e08)-l->at;
    int closing = e->log_close;
    e->log_close = 0;       // once for each time the panel is left
    if (!CW_RXLOG) { e->tx_log = 0; return; }
    scan_log();
    // The letters after the read words are those of the first reading: they may still change.
    unsigned read = l->pair && !closing ? l->shown_n > l->tail ? l->shown_n-l->tail : 0 : l->shown_n, words = 0;
    uint32_t sum = 0;
    for (unsigned i = 0; i < read; ++i) {
        sum = sum*31+(unsigned char)l->shown[i];
        words += l->shown[i] != ' ' && (!i || l->shown[i-1] == ' ');
    }
    if (sum != rxlog->sum) { rxlog->sum = sum; rxlog->same_at = U32(0x20381e08); }
    if (rxlog->done <= words) rxlog->whole = 0;
    else if (!rxlog->whole) rxlog->done = words;       // a word already in the file has turned out to be noise
    if (e->tx_log) log_sent();
    // RAW_MANY: noise that is not shown.
    if (closing || rxpair->n >= RAW_MANY ||
        (quiet > LOG_IDLE && U32(0x20381e08)-rxlog->same_at > LOG_SAME && (rxpair->b || rxlog->done < words) &&
         !(l->partial && l->level && session->active && l->revision == rx_text->revision)))
        log_all(read);
    if (closing || quiet > LOG_PAUSE || rxlog->n > LOG_BUF*3/4) log_store();
}
