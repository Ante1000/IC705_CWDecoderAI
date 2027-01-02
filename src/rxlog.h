// What was received, on the card: IC-705\RX_HHMMSS.txt, one file for each time the radio is switched on. Pairs of lines:
// A: the letters as the first reading gave them; B: the same stretch of time as the RX window finally showed it.
// A word goes into B when it can no longer be corrected; a value put into a field follows it in brackets.
// With NO AI there is only A. The line ends when either is PAIR_WIDE long, and at a pause, a new station or TX.
// SD LOG of the Settings switches it; it lies in the room that Log and Pair share before CONTACT_AT.
enum { LOG_LAST = 2, LOG_WRITTEN = 1, LOG_FAILED, LOG_BUF = 1100, LOG_FIELDS = 5, LOG_IDLE = 6000, LOG_PAUSE = 1500, LOG_SAME = 2000,
       RAW = 192, RAW_MANY = 160, PAIR_WIDE = 60, PAIR_A = PAIR_WIDE+RAW+4, PAIR_B = PAIR_WIDE+LINE_OUT+80 };
typedef struct {
    uint32_t retry_at, sum, same_at;        // sum: of the words that have been read; same_at: when it last changed
    uint16_t n, done;                       // done: words of the window that are in the file already
    volatile uint16_t ask;                  // characters handed to the thread that writes the file; 0: none
    volatile uint8_t wrote;                 // its answer
    uint8_t failed, whole;                  // whole: the letters after the read words are in the file too
    char path[32], said[LOG_FIELDS][CWQ_QTH+1];
    Cwq q;
    char buf[LOG_BUF];
} Log;
#include "rtccal.h"
#define rxlog ((Log *)(STATE_BASE+LOG_AT))
typedef struct {
    uint16_t n, a, b;                       // letters in raw[], line_a[] and line_b[]
    uint8_t fixed;                          // the pair has corrected text
    uint32_t at[RAW];                       // when the letter began, 5 ms
    char raw[RAW], line_a[PAIR_A], line_b[PAIR_B];
} Pair;
#define rxpair ((Pair *)(STATE_BASE+LOG_AT+sizeof(Log)))
_Static_assert(LOG_AT+sizeof(Log)+sizeof(Pair) <= CONTACT_AT, "log");
_Static_assert(RTC_AT+sizeof(RtcCal) <= FILTER_AT && FILTER_AT+sizeof(FixedFilter) <= STATE_SIZE, "allocation of STATE_SIZE in bridge.s");

static void log_put(const char *s, unsigned n) {
    Log *g = rxlog;
    while (n-- && g->n < LOG_BUF) g->buf[g->n++] = *s++;    // Full: no card for a long time.
}
// From the decoder.
static void log_raw(char c, uint32_t at) {
    Pair *p = rxpair;
    if (!ext->sd_log) return;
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
static void log_char(char c) { pair_char(rxpair->line_b, &rxpair->b, PAIR_B, c); }
static void log_text(const char *s) { while (*s) log_char(*s++); }
static void log_line(void) {
    Pair *p = rxpair;
    if (!p->a && !p->b) return;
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
    if (!ext->sd_log) return;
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
    if (!ext->sd_log) return;
    rxlog->whole = n == window->shown_n && window->tail;
    log_final(window, n, 0, window->sec.now+1);
    log_line();
}
// Our own transmission, as far as it was sent.
static void log_sent(void) {
    Ext *e = ext;
    log_all(window->shown_n);
    log_put("TX: ", 4); log_put(e->tx, e->tx_log); log_put("\r\n", 2);
    e->tx_log = 0;
}
// The card may be slow. A thread of its own writes the file (job NET_LOG of netui.c), behind everything else: sound, live
// letters and display never wait for it. It gets the first ask characters of buf[]; the worker only adds behind them.
static void log_store(void) {
    Log *g = rxlog;
    if (!g->n || g->ask || U8(0x20380172)-3u >= 2 || (g->failed && U32(0x20381e08)-g->retry_at < 5000)) return;
    g->ask = g->n;
}
// Worker: what the thread has written goes out of buf[].
static void log_written(void) {
    Log *g = rxlog;
    if (!g->wrote) return;
    g->failed = g->wrote == LOG_FAILED;
    if (g->failed) g->retry_at = U32(0x20381e08);
    else {
        g->n -= g->ask;
        for (unsigned i = 0; i < g->n; ++i) g->buf[i] = g->buf[i+g->ask];
    }
    g->wrote = g->ask = 0;
}
// The thread.
void cw_log_write(void) {
    Log *g = rxlog;
    unsigned got = 0, bad = 1;
    int fd;
    if (!g->path[0]) {                      // The radio's clock, in BCD.
        char *p = put(g->path, "C:\\IC-705\\RX_");
        for (unsigned i = 4; i < 7; ++i) {
            unsigned b = U8(0x2038079a+i);
            *p++ = '0'+(b>>4 & 15); *p++ = '0'+(b & 15);
        }
        put(p, ".txt");
    }
    if (!((int (*)(const char *, unsigned, int *))0x2023ffac)(g->path, 0x202, &fd)) {    // existing or new, nothing erased
        bad = ((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, 0, 2, &got)
            || ((int (*)(int, void *, unsigned, unsigned *))0x2023fffc)(fd, g->buf, g->ask, &got);
        ((int (*)(int))0x2023ffc8)(fd);
    }
    g->wrote = bad ? LOG_FAILED : LOG_WRITTEN;
}

// Worker. closing: the panel has been left.
static void log_poll(void) {
    Ext *e = ext;
    Line *l = window;
    uint32_t quiet = U32(0x20381e08)-l->at;
    int closing = e->log_close | (e->sd_log == LOG_LAST);
    e->log_close = 0;       // once for each time the panel is left
    log_written();
    if (!e->sd_log) {                       // switched off: what is ready still goes to the card
        rxpair->n = rxpair->a = rxpair->b = e->tx_log = 0;
        log_store();
        return;
    }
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
    if (e->sd_log == LOG_LAST) e->sd_log = 0;
}
