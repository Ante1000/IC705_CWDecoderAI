// Looking through the log a piece at a time, from the newest contact back, while the decoder goes on:
// name and QTH of a station worked before, and the contacts of the FIND key. Also the copy CWLOG_old.txt.
enum { FIND_AT = 0x2ca00, FIND_PIECE = 4096, FIND_LAP = 64, LOCK_HZ = 40, LOCK_FADE = 24, LOCK_SETTLE = 40,
       LOCK_SPAN = 120, LOCK_GAP = 10, LOCK_BACK = 4, LOCK_NEW = 6,
       TONE_CLEAR = 14*16, TONE_MORE = 8*16, TONE_NEW = 60, TONE_KEPT = 250, TONE_GAP = 25 };   // see track_pitch
typedef struct {
    char own[CWQ_CALL+1], call[CWQ_CALL+1], name[CWQ_NAME+1], qth[CWQ_QTH+1];   // looked for; found
    char want[CWQ_CALL+1];                  // part of a call: the list shows only these contacts
    uint8_t own_on, own_new, count, more, stale, copied, locked, away_on;
    uint16_t away, home;                    // Lock: spectra without its signal; its tone
    uint8_t loud, calls, due, settle;       // its level; ext->calls then; lock at the next signal, but not yet
    uint8_t wait, heard;                    // after a turn of the VFO: until the call is read once more than so many times
    uint32_t hz;                            // the VFO then
    uint16_t mean[20], before;              // level of each bin over the last 0.6 s, in 1/16; the tone before the last jump
    uint8_t age, kept;                      // spectra since that jump; for how many the tone still counts as a station's
    uint8_t busy[20], ticks, back, level;   // Lock: levels heard while it sends; its return while the partner is read; its level then
    uint32_t own_at, at, copy_at;
    char data[FIND_PIECE];
} Find;
#define finder ((Find *)(STATE_BASE+FIND_AT))
_Static_assert(FIND_AT+sizeof(Find) <= STATE_SIZE && FIND_AT >= BROWSE_AT+sizeof(Browse), "allocation of STATE_SIZE in bridge.s");

// Before the first change since power-on (or since the card was put in): 1 ready, 0 still copying, -1 not possible.
static int log_copy(void) {
    Find *f = finder;
    unsigned size, n = 0;
    int from, to, ok = 0;
    if (f->copied) return 1;
    if (!card_open(0, &from)) return f->copied = 1;     // no log yet
    if (card_seek(from, 0, 1, &size) && !size) { card_close(from); return f->copied = 1; }
    n = size-f->copy_at < sizeof f->data ? size-f->copy_at : sizeof f->data;
    if (card_read(from, f->copy_at, f->data, n) == n &&
        !((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\CWLOG_old.txt", f->copy_at ? 2 : 0x201, &to)) {
        ok = card_write(to, f->copy_at, f->data, n);
        card_close(to);
    }
    card_close(from);
    if (!ok) { f->copy_at = 0; return -1; }
    f->copy_at += n;
    if (f->copy_at < size) { wake_worker(); return 0; }
    f->copy_at = 0;
    return f->copied = 1;
}

// SP9ABC also finds SP9ABC/P, and the other way round.
static unsigned base_size(const char *call) {
    unsigned n = 0;
    while (call[n] && (call[n] != '/' || n < 4)) ++n;
    return n;
}
static int call_fits(const char *r, unsigned n, const char *want, int part) {
    unsigned w = part ? size_of(want) : base_size(want);
    for (unsigned from = 0; w && from+w <= n; ++from) {
        unsigned k = 0;
        while (k < w && upper(r[from+k]) == want[k]) ++k;
        if (k == w && (part || w == n || r[w] == '/')) return 1;
        if (!part) return 0;
    }
    return 0;
}
// One piece that ends at *at. 1: the record is in rec[] and *at before it; 0: go on; -1: all done.
static int find_back(int fd, uint32_t *at, const char *want, int part) {
    static const char tag_[] = "<CALL:";
    Find *f = finder;
    uint32_t from = *at > FIND_PIECE ? *at-FIND_PIECE : 0;
    unsigned n = *at-from, hit = 0, found = 0, one;
    if (!n) return -1;
    if (card_read(fd, from, f->data, n) != n) { browse->bad = 1; return -1; }
    for (unsigned i = 0; i+7 < n; ++i) {
        unsigned k = 0, v = 0, p = i+6;
        while (k < 6 && upper(f->data[i+k]) == tag_[k]) ++k;
        if (k < 6) continue;
        for (; p < n && f->data[p] >= '0' && f->data[p] <= '9' && v < 100; ++p) v = v*10+f->data[p]-'0';
        while (p < n && f->data[p] != '>') ++p;
        if (++p+v <= n && call_fits(f->data+p, v, want, part)) { hit = i; found = 1; }
    }
    if (!found) {
        *at = from ? from+FIND_LAP : 0;
        return from ? 0 : -1;
    }
    uint32_t end = mark_after(fd, from+hit, 1, &one), begin = mark_before(fd, from+hit);
    *at = begin;
    return browse->bad || (one && !record_read(fd, begin, end)) ? -1 : one != 0;
}

// Worker: a call has come into the field.
static void find_station(const char *call) {
    Find *f = finder;
    if (!differs(f->own, call)) return;
    put(f->own, call);
    f->own_new = f->own_on = call[0] != 0;
}
static void row_of_record(LogRow *r) {
    Browse *b = browse;
    r->from = b->from; r->to = b->to; r->locked = b->locked;
    tag_value("QSO_DATE", r->date, 8);
    tag_value("TIME_ON", r->time, 4);
    tag_value("CALL", r->call, CWQ_CALL);
    tag_value("BAND", r->band, 4);
    tag_value("NAME", r->name, CWQ_NAME);
}
static void publish(void);
// Worker, one piece at a time. The log page has rec[] for itself.
static void find_poll(void) {
    Find *f = finder;
    Browse *b = browse;
    unsigned card = U8(0x20380172)-3u < 2;
    int fd, got;
    if (!card) { f->copied = 0; f->copy_at = 0; }
    if (!f->own_on || session->own_page == PAGE_LOG || b->ask) return;
    if (!card || !card_open(0, &fd)) { f->own_on = f->own[0] = 0; return; }
    b->bad = 0;
    if (f->own_new) {
        unsigned size;
        f->own_new = 0;
        f->own_at = card_seek(fd, 0, 1, &size) ? size : 0;
    }
    got = find_back(fd, &f->own_at, f->own, 0);
    card_close(fd);
    if (got > 0) {
        char name[CWQ_NAME+1], qth[CWQ_QTH+1];
        tag_value("NAME", name, CWQ_NAME);
        tag_value("QTH", qth, CWQ_QTH);
        if (name[0] || qth[0]) {            // else an older contact may know more
            put(f->name, name); put(f->qth, qth); put(f->call, f->own);
            f->own_on = 0;
            if (window->level) publish();
        }
    } else if (got < 0) f->own_on = 0;
    if (f->own_on) wake_worker();
}

// The list of FIND: five contacts, the newest ones or those before the list shown.
static void find_begin(int more) {
    Find *f = finder;
    Browse *b = browse;
    f->more = more;
    f->count = f->stale = 0;
    f->at = more ? b->list[b->rows-1].from : ~0u;
    browse_ask(B_FIND);
}
static void find_list(void) {
    Find *f = finder;
    Browse *b = browse;
    int fd, got = -1;
    b->bad = 0;
    if (U8(0x20380172)-3u < 2 && card_open(0, &fd)) {
        unsigned size;
        if (f->at == ~0u) f->at = card_seek(fd, 0, 1, &size) ? size : 0;
        got = find_back(fd, &f->at, f->want, 1);
        card_close(fd);
    } else b->bad = 1;
    if (got > 0) row_of_record(b->next+f->count++);
    if (got >= 0 && f->count < LOG_ROWS) { wake_worker(); return; }
    uint32_t status = lock();
    if (f->count || !f->more || b->bad) {
        for (unsigned i = 0; i < f->count; ++i) b->list[i] = b->next[i];
        b->rows = b->bad ? 0 : f->count;
        b->row = 0;
        b->newest = !f->more;
        b->note = b->bad ? N_FAILED : f->count ? 0 : N_NONE;
        b->view = V_LIST;
    }
    b->ask = 0;
    unlock(status);
    request_refresh();
}
