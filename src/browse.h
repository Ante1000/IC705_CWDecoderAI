// Page < 2 >: the contacts of IC-705\CWLOG.ADI, newest first. The worker reads only the few records shown,
// and changes a record where it is in the file: nothing else is written.
enum { BROWSE_AT = 0x2b600, LOG_ROWS = 5, REC_MAX = 1000,
       B_NEWEST = 1, B_OLDER, B_NEWER, B_RECORD, B_CHANGE, B_DELETE, B_FIND,
       V_LIST = 0, V_RECORD, V_DELETE, N_EMPTY = 1, N_CARD, N_FAILED, N_NONE, F_CALL = 0, F_FREQ = 5, F_BAND, F_MODE, F_DATE = 10, F_TIME, F_DATE_OFF, F_TIME_OFF, F_COUNT };
typedef struct {
    uint32_t from, to;
    uint8_t locked;                         // longer than can be changed here
    char date[9], time[5], call[CWQ_CALL+1], band[5], name[CWQ_NAME+1];
} LogRow;
typedef struct {
    volatile uint8_t ask;                   // for the worker; until it is 0 again the keys rest
    uint8_t view, row, field, rows, note, newest, header, bad, locked;
    uint16_t fixed, n;                      // fixed: fields that cannot be shown whole, one bit each
    LogRow list[LOG_ROWS], next[LOG_ROWS];
    char value[F_COUNT][CWQ_QTH+1], change[CWQ_QTH+1];
    uint32_t from, to;                      // of rec[]
    char rec[REC_MAX], made[REC_MAX+200], piece[512];
} Browse;
#define browse ((Browse *)(STATE_BASE+BROWSE_AT))
_Static_assert(BROWSE_AT+sizeof(Browse) <= STATE_SIZE, "allocation of STATE_SIZE in bridge.s");
// The whole record in three columns of five. field_tag: on the card, field_name: on the screen.
static const char field_tag[F_COUNT][17] = {"CALL", "NAME", "QTH", "GRIDSQUARE", "STATION_CALLSIGN", "FREQ", "BAND", "MODE", "RST_RCVD", "RST_SENT",
                                            "QSO_DATE", "TIME_ON", "QSO_DATE_OFF", "TIME_OFF"};
static const char field_name[F_COUNT][9] = {"CALL", "NAME", "QTH", "LOCATOR", "MY CALL", "MHz", "BAND", "MODE", "RST RCVD", "RST SENT",
                                            "DATE", "UTC", "DATE OFF", "UTC OFF"};
static const uint8_t field_most[F_COUNT] = {CWQ_CALL, CWQ_QTH, CWQ_QTH, 6, CWQ_CALL, 9, 6, 10, 3, 3, 8, 6, 8, 6};
static const uint16_t column_x[] = {4, 196, 338, 476};
static unsigned field_column(unsigned field) { return (field >= LOG_ROWS)+(field >= 2*LOG_ROWS); }

static int card_open(unsigned how, int *fd) { return !((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\CWLOG.ADI", how, fd); }
static void card_close(int fd) { ((int (*)(int))0x2023ffc8)(fd); }
static int card_seek(int fd, uint32_t at, unsigned from_end, unsigned *now) {
    return !((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, at, from_end ? 2 : 0, now);
}
// Bytes read, 0 also after an error.
static unsigned card_read(int fd, uint32_t at, char *to, unsigned n) {
    unsigned got = 0;
    if (!card_seek(fd, at, 0, &got)) return 0;
    got = 0;
    return ((int (*)(int, void *, unsigned, unsigned *))0x2023ffe4)(fd, to, n, &got) || got > n ? 0 : got;
}
static int card_write(int fd, uint32_t at, const char *from, unsigned n) {
    unsigned got = 0;
    if (!card_seek(fd, at, 0, &got)) return 0;
    got = 0;
    return !((int (*)(int, const void *, unsigned, unsigned *))0x2023fffc)(fd, from, n, &got) && got == n;
}

static char upper(char c) { return c >= 'a' && c <= 'z' ? c-32 : c; }
static void bytes(char *to, const char *from, unsigned n) { while (n--) *to++ = *from++; }

static void put_blank(char *to, unsigned n) { while (n--) *to++ = ' '; }
// fldigi reads nothing without <EOH>. A file without header, by its first character, gets one: header and records go
// to the end, then blanks replace the old records. What stands before <EOH> is not read, so a break does no harm.
// 2: it needs one, but CWLOG_old.txt comes first.
static int log_header(int fd, int go) {
    static const char head[] = "IC-705 CW log\r\n<ADIF_VER:5>2.2.7\r\n<PROGRAMID:9>IC-705 CW\r\n<EOH>\r\n";
    Browse *b = browse;
    unsigned size, n = 0, to;
    if (!card_seek(fd, 0, 1, &size)) return 0;
    if (size && !(n = card_read(fd, 0, b->piece, sizeof b->piece))) return 0;
    if (n && b->piece[0] != '<') return 1;
    for (unsigned i = 0; i+4 < n; ++i) if (b->piece[i] == '<' && upper(b->piece[i+1]) == 'E' && upper(b->piece[i+2]) == 'O' && upper(b->piece[i+3]) == 'H') return 1;
    if (size && !go) return 2;
    to = size;
    if (!card_write(fd, to, head, sizeof head-1)) return 0;
    to += sizeof head-1;
    for (unsigned at = 0; at < size; at += n, to += n) {
        n = card_read(fd, at, b->piece, size-at < sizeof b->piece ? size-at : sizeof b->piece);
        if (!n || !card_write(fd, to, b->piece, n)) return 0;
    }
    put_blank(b->piece, sizeof b->piece);
    b->piece[0] = '\r';
    b->piece[1] = '\n';
    for (unsigned at = 0; at < size; at += n) {
        n = size-at < sizeof b->piece ? size-at : sizeof b->piece;
        if (!card_write(fd, at, b->piece, n)) return 0;
    }
    return 1;
}

// The last <EOR> or <EOH> that ends at or before to: the place behind it, 0 if there is none.
static uint32_t mark_before(int fd, uint32_t to) {
    static const char back[] = ">ROE<";
    Browse *b = browse;
    uint32_t end = 0;
    unsigned k = 0;
    b->header = 0;
    while (to) {
        unsigned n = to < sizeof b->piece ? to : sizeof b->piece;
        to -= n;
        if (card_read(fd, to, b->piece, n) != n) { b->bad = 1; return 0; }
        while (n--) {
            char c = upper(b->piece[n]);
            if (k == 1 && c == 'H') b->header = 1;
            else if (c != back[k]) { k = 0; b->header = 0; if (c != '>') continue; }
            if (!k) end = to+n+1;
            if (++k == 5) return end;
        }
    }
    b->header = 0;
    return 0;
}
// Up to most records that follow at: the end of the last one.
static uint32_t mark_after(int fd, uint32_t at, unsigned most, unsigned *found) {
    static const char want[] = "<EOR>";
    Browse *b = browse;
    uint32_t end = at;
    unsigned n, k = 0;
    *found = 0;
    while ((n = card_read(fd, at, b->piece, sizeof b->piece))) {
        for (unsigned i = 0; i < n; ++i) {
            char c = upper(b->piece[i]);
            k = c == want[k] ? k+1 : c == '<';
            if (k < 5) continue;
            k = 0;
            end = at+i+1;
            if (++*found == most) return end;
        }
        at += n;
    }
    return end;
}

// <NAME:LENGTH:TYPE>value. The tag after the one in t.
typedef struct { unsigned at, name, data, n, next; } Tag;
static int tag_next(const char *r, unsigned size, Tag *t) {
    unsigned i = t->next, v = 0;
    while (i < size && r[i] != '<') ++i;
    if (i == size) return 0;
    t->at = i++;
    for (t->name = 0; i < size && r[i] != ':' && r[i] != '>'; ++i) ++t->name;
    if (i < size && r[i] == ':') for (++i; i < size && r[i] >= '0' && r[i] <= '9' && v < REC_MAX; ++i) v = v*10+r[i]-'0';
    while (i < size && r[i] != '>') ++i;
    if (i < size) ++i;
    t->data = i;
    t->n = v < size-i ? v : size-i;
    t->next = i+t->n;
    return 1;
}
static int tag_is(const char *r, const Tag *t, const char *name) {
    for (unsigned i = 0; i < t->name; ++i) if (!name[i] || upper(r[t->at+1+i]) != name[i]) return 0;
    return !name[t->name];
}
// Returns 0 if the value is longer than most or holds signs that cannot be shown.
static int tag_value(const char *name, char *to, unsigned most) {
    Browse *b = browse;
    Tag t;
    t.next = 0;
    *to = 0;
    while (tag_next(b->rec, b->n, &t)) {
        if (!tag_is(b->rec, &t, name)) continue;
        int whole = t.n <= most;
        if (!whole) t.n = most;
        for (unsigned i = 0; i < t.n; ++i) {
            char c = b->rec[t.data+i];
            if (c < ' ' || c > '~') { c = '?'; whole = 0; }
            to[i] = c;
        }
        to[t.n] = 0;
        return whole;
    }
    return 1;
}

// The record that ends at to, and begins somewhere after from: into rec[].
static int record_read(int fd, uint32_t from, uint32_t to) {
    Browse *b = browse;
    unsigned skip = 0, cut = to-from > REC_MAX;
    uint32_t begin = from;
    b->locked = 0;
    if (cut) from = to-REC_MAX;             // a very long record, or the blanks of removed ones before it
    b->n = card_read(fd, from, b->rec, to-from);
    if (b->n != to-from) { b->bad = 1; return 0; }
    while (skip < b->n && (b->rec[skip] == ' ' || b->rec[skip] == '\r' || b->rec[skip] == '\n')) ++skip;
    if (cut && skip < 64) {                 // its beginning, to be looked at only
        b->locked = 1;
        skip = 0;
        if (card_read(fd, from = begin, b->rec, b->n) != b->n) { b->bad = 1; return 0; }
    }
    while (skip < b->n && b->rec[skip] != '<') ++skip;
    b->n -= skip;
    if (skip) bytes(b->rec, b->rec+skip, b->n);
    b->from = from+skip;
    b->to = to;
    return 1;
}
static unsigned rows_read(int fd, uint32_t to) {
    Browse *b = browse;
    unsigned n = 0;
    while (n < LOG_ROWS && to >= 5) {
        LogRow *r = b->next+n;
        uint32_t from = mark_before(fd, to-5);
        int first = b->header || !from;
        if (b->bad || !record_read(fd, from, to)) return 0;
        r->from = b->from; r->to = to; r->locked = b->locked;
        tag_value("QSO_DATE", r->date, 8);
        tag_value("TIME_ON", r->time, 4);
        tag_value("CALL", r->call, CWQ_CALL);
        tag_value("BAND", r->band, 4);
        tag_value("NAME", r->name, CWQ_NAME);
        ++n;
        if (first) break;
        to = from;
    }
    return n;
}

// rec[] with one value changed, into made[], without its end mark.
static unsigned record_change(const char *name, const char *value) {
    Browse *b = browse;
    Tag t;
    t.next = 0;
    char *p = b->made;
    int done = 0;
    while (tag_next(b->rec, b->n, &t) && !tag_is(b->rec, &t, "EOR")) {
        if (tag_is(b->rec, &t, name)) {
            if (!done) p = tag(p, name, value);
            done = 1;
        } else {
            bytes(p, b->rec+t.at, t.next-t.at);
            p += t.next-t.at;
            *p++ = ' ';
        }
        if (p-b->made > REC_MAX) return 0;
    }
    if (!done) p = tag(p, name, value);
    return p-b->made;
}
static int record_blank(int fd) {
    Browse *b = browse;
    put_blank(b->rec, b->n);
    return card_write(fd, b->from, b->rec, b->n);
}
// The file as we know it? The card may have been in a computer.
static int record_same(int fd) {
    Browse *b = browse;
    for (unsigned at = 0, n; at < b->n; at += n) {
        n = b->n-at < sizeof b->piece ? b->n-at : sizeof b->piece;
        if (card_read(fd, b->from+at, b->piece, n) != n) return 0;
        for (unsigned i = 0; i < n; ++i) if (b->piece[i] != b->rec[at+i]) return 0;
    }
    return b->n != 0;
}
// moved: the end of the record if it had to go to another place
static int record_store(int fd, uint32_t *moved) {
    Browse *b = browse;
    if (b->locked) return 0;
    unsigned n = record_change(field_tag[b->field], b->change), size = b->to-b->from, at;
    if (n && b->field == F_FREQ) {
        unsigned mhz = 0;
        for (const char *p = b->change; *p && *p != '.' && mhz < 1000; ++p) mhz = mhz*10+*p-'0';
        if (n > REC_MAX) return 0;
        bytes(b->rec, b->made, n);
        b->n = n;
        n = record_change("BAND", band_name(mhz));
        if (!record_read(fd, b->from, b->to)) return 0;
    }
    if (!n || !record_same(fd)) return 0;
    if (n+5 <= size) {
        put_blank(b->made+n, size-n-5);
        bytes(b->made+size-5, "<EOR>", 5);
        return card_write(fd, b->from, b->made, size);
    }
    // No room: at the end of the file as a new line, and only then is the old one removed.
    if (n+7 < QSO_LINE) { put_blank(b->made+n, QSO_LINE-7-n); n = QSO_LINE-7; }
    bytes(b->made+n, "<EOR>\r\n", 7);
    if (!card_seek(fd, 0, 1, &at) || !card_write(fd, at, b->made, n+7) || !record_blank(fd)) return 0;
    *moved = at+n+5;
    b->newest = 1;
    return 1;
}

static int record_delete(int fd, const LogRow *r) {
    char call[CWQ_CALL+1];
    if (r->locked || !record_read(fd, r->from, r->to) || browse->from != r->from) return 0;
    tag_value("CALL", call, CWQ_CALL);
    return !differs(call, r->call) && record_blank(fd);
}
static void values_read(void) {
    Browse *b = browse;
    char value[CWQ_QTH+1];
    b->fixed = b->locked ? 0xffff : 0;
    for (unsigned i = 0; i < F_COUNT; ++i) {
        if (!tag_value(field_tag[i], value, CWQ_QTH)) b->fixed |= 1u << i;
        uint32_t status = lock();
        put(b->value[i], value);
        unlock(status);
    }
}

static void browse_ask(unsigned what);
#include "find.h"

// Worker.
static void browse_poll(void) {
    Browse *b = browse;
    unsigned ask = b->ask, n = b->rows, row = b->row, found = 0, size;
    uint32_t to = b->list[0].to, status;
    int fd, ok = 1, copy = 1;
    if (!ask) return;
    if (ask == B_FIND) { find_list(); return; }
    b->bad = 0;
    if (ask >= B_CHANGE && U8(0x20380172)-3u < 2 && !(copy = log_copy())) return;
    if (ask == B_NEWEST && U8(0x20380172)-3u < 2 && card_open(2, &fd)) {
        int head = log_header(fd, finder->copied);
        card_close(fd);
        if (head == 2 && log_copy() >= 0) { wake_worker(); return; }    // copied: once more
    }
    if (copy < 0 || U8(0x20380172)-3u >= 2 || !card_open(ask >= B_CHANGE ? 2 : 0, &fd)) {
        b->note = U8(0x20380172)-3u >= 2 ? N_CARD : ask == B_NEWEST ? N_EMPTY : N_FAILED;
        b->rows = b->view = 0;
        b->ask = 0;
        request_refresh();
        return;
    }
    if (ask == B_NEWEST) {
        ok = card_seek(fd, 0, 1, &size);
        to = ok ? mark_before(fd, size) : 0;
        if (b->header) to = 0;
        row = 0;
        b->newest = 1;
    } else if (ask == B_OLDER) {
        to = b->list[n-1].to;
        row = 1;
    } else if (ask == B_NEWER) {
        to = mark_after(fd, to, LOG_ROWS-1, &found);
        row = found ? found-1 : 0;
        b->newest = found < LOG_ROWS-1;
    } else if (ask == B_CHANGE) {
        uint32_t moved = 0;
        ok = record_store(fd, &moved);
        if (finder->want[0]) { to = b->list[row].to; row = 0; finder->stale = 1; }
        if (moved) { to = moved; row = 0; }
    } else if (ask == B_DELETE) {
        ok = record_delete(fd, b->list+row);
        if (ok && finder->want[0]) {
            card_close(fd);
            find_begin(0);
            return;
        }
        if (ok && !row) {                   // its neighbours: a newer one and the older ones, or the older ones
            uint32_t next = mark_after(fd, to, 1, &row);
            to = row ? next : mark_before(fd, to);
            if (b->header && !row) to = 0;
        }
    }
    if (ok && ask != B_RECORD) {
        n = rows_read(fd, to);
        if (ask == B_OLDER) {
            if (n < 2) { ask = B_RECORD; n = b->rows; row = n-1; }      // that was the first contact: the list stays
            else b->newest = 0;
        }
        if (row >= n) row = n ? n-1 : 0;
        if (ask == B_CHANGE && n) {
            record_read(fd, b->next[row].from, b->next[row].to);
            values_read();
        }
    } else if (ok) {
        record_read(fd, b->list[row].from, b->list[row].to);
        values_read();
    }
    card_close(fd);
    if (ask >= B_CHANGE) finder->own[0] = 0;    // names may have changed
    ok = ok && !b->bad;
    status = lock();
    if (ok && ask != B_RECORD) for (unsigned i = 0; i < n; ++i) b->list[i] = b->next[i];
    b->rows = ok ? n : 0;
    b->row = row;
    b->note = !ok ? N_FAILED : n ? 0 : N_EMPTY;
    if (!ok || !n || ask == B_DELETE) b->view = V_LIST;
    b->ask = 0;
    unlock(status);
    request_refresh();
}

static void browse_ask(unsigned what) {
    browse->ask = what;
    wake_worker();
}
static void browse_open(void) {
    browse->view = browse->row = finder->want[0] = 0;
    browse_ask(B_NEWEST);
}
// A record takes the full width of the panel.
static int browse_wide(void) { return session->own_page == PAGE_LOG && browse->view == V_RECORD; }
// Touch, col 5: one of the five lines, at x. Returns 0 if nothing happens.
static int browse_touch(unsigned col, unsigned line, unsigned x) {
    Browse *b = browse;
    unsigned record = b->view == V_RECORD;
    if (b->ask) return 0;
    if (b->view == V_DELETE) {
        if (col == 4) browse_ask(B_DELETE);
        else if (col == 2) b->view = V_LIST;
        else return 0;
        return 1;
    }
    if (col == 0) {
        b->view = V_LIST;
        if (finder->want[0] && finder->stale) find_begin(0);
        return 1;
    }
    if (col == 6) {                         // FIND; the call found again: all contacts
        if (finder->want[0]) browse_open();
        else { ext->editing = EDIT_FIND; ext->edit[0] = 0; }
        return 1;
    }
    if (b->note) { browse_open(); return 1; }       // try the card again
    if (!b->rows) return 0;
    if (record) {
        unsigned cell = line+(x >= column_x[2] ? 2*LOG_ROWS : x >= column_x[1] ? LOG_ROWS : 0);
        if (col == 5 && cell >= F_COUNT) return 0;
        if (col == 5) b->field = cell;
        else if (col == 3) b->field = b->field ? b->field-1 : F_COUNT-1;
        else if (col == 4) b->field = b->field == F_COUNT-1 ? 0 : b->field+1;
        else if (b->fixed >> b->field & 1) return 0;
        else if (col == 1) { ext->editing = EDIT_LOG; put(ext->edit, b->value[b->field]); }
        else if (!b->list[b->row].locked) b->view = V_DELETE;
        return 1;
    }
    if (col == 5) {
        if (line >= b->rows) return 0;
        b->row = line;
    } else if (col == 3) {
        if (b->row) --b->row;
        else if (b->newest) return 0;
        else if (finder->want[0]) find_begin(0);
        else browse_ask(B_NEWER);
    } else if (col == 4) {
        if (b->row+1u < b->rows) ++b->row;
        else if (b->rows < LOG_ROWS) return 0;
        else if (finder->want[0]) find_begin(1);
        else browse_ask(B_OLDER);
    } else if (col == 1) {
        b->field = 0;
        b->view = V_RECORD;
        browse_ask(B_RECORD);
    } else if (b->list[b->row].locked) return 0;
    else b->view = V_DELETE;
    return 1;
}
// OK in the editor. Returns 0 if this cannot be a value of the field.
static int browse_edited(const char *text) {
    Browse *b = browse;
    if (ext->editing == EDIT_FIND) {
        if (b->ask) return 0;
        put(finder->want, text);
        if (text[0]) find_begin(0);
        return 1;
    }
    unsigned n = size_of(text), digits_only = 1, f = b->field;
    if (b->ask) return 0;
    for (unsigned i = 0; i < n; ++i) if ((text[i] < '0' || text[i] > '9') && (f != F_FREQ || text[i] != '.')) digits_only = 0;
    if (!n && (f == F_CALL || f == F_MODE || f == F_DATE || f == F_TIME)) return 0;
    if (n && (f == F_DATE || f == F_DATE_OFF) && n != 8) return 0;
    if (n && (f == F_TIME || f == F_TIME_OFF) && n != 6 && n != 4) return 0;
    if ((f >= F_DATE || f == F_FREQ) && !digits_only) return 0;
    if (!differs(text, b->value[f])) return 1;
    put(b->change, text);
    if (f == F_BAND) for (char *p = b->change; *p; ++p) if (*p >= 'A' && *p <= 'Z') *p += 32;   // 20m, as fldigi writes it
    browse_ask(B_CHANGE);
    return 1;
}
// Worker: another contact is on the card.
static void browse_new(void) {
    Browse *b = browse;
    uint32_t status = lock();
    if (session->own_page == PAGE_LOG && !b->ask && b->view == V_LIST && b->newest && !finder->want[0]) b->ask = B_NEWEST;
    unlock(status);
}
