// What the RX window finally showed, on the card: IC-705\RX_HHMMSS.txt, one file for each time the radio is switched on.
// A word goes in when it can no longer be corrected; a value put into a field follows it in brackets.
enum { LOG_BUF = 3600, LOG_FIELDS = 5, LOG_IDLE = 6000, LOG_PAUSE = 1500 };
typedef struct {
    uint32_t retry_at;
    uint16_t n, done;                       // done: words of the window that are in the file already
    uint8_t open, failed, blank;            // open: a line has been begun; blank: it ends with a blank
    char path[32], said[LOG_FIELDS][CWQ_QTH+1];
    Cwq q;
    char buf[LOG_BUF];
} Log;
#define rxlog ((Log *)(STATE_BASE+LOG_AT))
_Static_assert(LOG_AT+sizeof(Log) <= STATE_SIZE, "log");

static void log_char(char c) {
    Log *g = rxlog;
    if (c == ' ' && (!g->open || g->blank)) return;
    if (g->n == LOG_BUF) return;            // No card for a long time.
    g->buf[g->n++] = c;
    g->open = 1;
    g->blank = c == ' ';
}
static void log_text(const char *s) { while (*s) log_char(*s++); }
static void log_line(void) {
    Log *g = rxlog;
    if (!g->open || g->n+2 > LOG_BUF) return;
    g->buf[g->n++] = '\r'; g->buf[g->n++] = '\n';
    g->open = g->blank = 0;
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

// The first n characters of the window are final. gone: they leave it now.
static void log_final(Line *l, unsigned n, int gone) {
    Log *g = rxlog;
    unsigned word = 0, i = 0;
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
    g->done = !gone ? word : g->done > word ? g->done-word : 0;
}

static void log_forget(void) { for (unsigned i = 0; i < LOG_FIELDS; ++i) rxlog->said[i][0] = 0; }

// Our own transmission, as far as it was sent.
static void log_sent(void) {
    Ext *e = ext;
    if (window->shown_n) log_final(window, window->shown_n, 0);
    log_line();
    log_text("TX: ");
    for (unsigned i = 0; i < e->tx_log; ++i) log_char(e->tx[i]);
    log_line();
    e->tx_log = 0;
}

static void log_store(void) {
    Log *g = rxlog;
    uint32_t now = U32(0x20381e08);
    unsigned got = 0;
    int fd, ok;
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

// Worker. closing: the panel has been left.
static void log_poll(void) {
    Ext *e = ext;
    Line *l = window;
    uint32_t quiet = U32(0x20381e08)-l->at;
    int closing = e->log_close;
    e->log_close = 0;
    if (e->tx_log) log_sent();
    if (l->shown_n && (closing || (quiet > LOG_IDLE && !(l->partial && l->level && session->active && l->revision == rx_text->revision))))
        log_final(l, l->shown_n, 0);
    if (closing || quiet > LOG_PAUSE || rxlog->n > LOG_BUF*3/4) log_store();
}
