// Finished contacts on the card: IC-705\CWLOG.ADI, a header and one ADIF line each. Saved after 73 or with the SAVE key.
enum { QSO_RECORD = 340, QSO_LINE = 308, QSO_PAUSE = 5000 };  // QSO_LINE: with blanks, so that a longer name fits in later
typedef struct {
    volatile uint8_t ask, noted, saved;     // ask: the worker shall save; noted: in buf[]; saved: on the card
    uint8_t worked, failed;                 // worked: we have answered this station
    uint16_t n;
    uint32_t retry_at;
    uint8_t start[7];                       // clock of our first answer, BCD
    char call[CWQ_CALL+1], sent[4];
    char buf[2*QSO_RECORD];                 // written as soon as there is a card
} Contact;
#define contact ((Contact *)(STATE_BASE+CONTACT_AT))
_Static_assert(CONTACT_AT+sizeof(Contact) <= LOG_END, "contact");

static void clock_now(uint8_t to[7]) {
    do for (unsigned i = 0; i < 7; ++i) to[i] = U8(0x2038079a+i);
    while (to[6] != U8(0x2038079a+6));
}
static void contact_forget(void) {
    contact->call[0] = contact->sent[0] = contact->worked = contact->noted = contact->saved = contact->ask = 0;
}
// The same station, perhaps with one character corrected?
static int same_station(const char *a, const char *b) {
    unsigned wrong = 0;
    for (; *a || *b; a += *a != 0, b += *b != 0) wrong += *a != *b;
    return wrong < 2;
}
// We answer the station in the call field.
static void contact_begin(void) {
    Contact *c = contact;
    if (!ext->call[0]) return;
    if (!c->call[0] || !same_station(c->call, ext->call)) { contact_forget(); clock_now(c->start); }
    if (!c->noted) put(c->call, ext->call);
    c->worked = 1;
}
static void contact_ask(void) {
    if (!ext->call[0] || (contact->noted && same_station(contact->call, ext->call))) return;
    contact->ask = 1;
    wake_worker();
}

static char *two(char *p, unsigned v) {
    unsigned tens = 0;
    while (v >= 10) { v -= 10; ++tens; }
    *p++ = '0'+tens; *p++ = '0'+v; *p = 0;
    return p;
}
static char *tag(char *p, const char *name, const char *value) {
    unsigned n = size_of(value);
    if (!n) return p;
    *p++ = '<';
    p = put(put(p, name), ":");
    p = n > 9 ? two(p, n) : put(p, (char[]){'0'+n, 0});
    return put(put(put(p, ">"), value), " ");
}
// The clock runs in UTC: the log says what the screen shows.
static void stamp(const uint8_t bcd[7], char date[9], char time[7]) {
    static const uint8_t mask[] = {0xff, 0x1f, 0x3f, 0, 0x3f, 0x7f, 0x7f};
    char *p = put(date, "20");
    for (unsigned i = 0; i < 7; ++i) {
        unsigned b = bcd[i] & mask[i];
        if (i == 3) { p = time; continue; }     // day of the week
        *p++ = '0'+(b>>4); *p++ = '0'+(b&15); *p = 0;
    }
}

static const struct { uint8_t from, to; char name[5]; } bands[] = {
        {1, 2, "160m"}, {3, 4, "80m"}, {5, 5, "60m"}, {7, 7, "40m"}, {10, 10, "30m"}, {14, 14, "20m"}, {18, 18, "17m"}, {21, 21, "15m"},
        {24, 24, "12m"}, {28, 29, "10m"}, {50, 53, "6m"}, {144, 147, "2m"}, {220, 255, "70cm"}};
_Static_assert(sizeof bands/sizeof *bands == RFG_BANDS, "one RF GAIN for every band");
static int band_index(unsigned mhz) {          // -1: not an amateur band
    unsigned band = mhz > 429 ? 220 : mhz > 219 ? 0 : mhz;
    for (unsigned i = 0; i < RFG_BANDS; ++i) if (band >= bands[i].from && band <= bands[i].to) return i;
    return -1;
}
static const char *band_name(unsigned mhz) { int i = band_index(mhz); return i < 0 ? "" : bands[i].name; }

// Worker: the fields as they are now become a record.
static void contact_format(void) {
    Contact *c = contact;
    Ext *e = ext;
    char call[CWQ_CALL+1], name[CWQ_NAME+1], qth[CWQ_QTH+1], rst[4], loc[7], sent[4], mine[12], date[9], time[7], off[9], end[7], freq[12];
    uint8_t now[7];
    if (c->n+QSO_RECORD > sizeof c->buf) return;    // no card, and two contacts are waiting for it
    uint32_t status = lock();
    put(call, e->call); put(name, e->name); put(qth, e->qth); put(rst, e->rst); put(loc, e->loc);
    unlock(status);
    if (!call[0]) return;
    sent_report(sent);
    clock_now(now);
    if (!c->call[0] || !same_station(c->call, call)) {  // saved without an answer from here
        contact_forget();
        for (unsigned i = 0; i < 7; ++i) c->start[i] = now[i];
    }
    put(c->call, call);
    stamp(c->start, date, time);
    stamp(now, off, end);
    unsigned hz = U32(0x20380714), mhz = 0, khz = 0, ten = 0;
    while (hz >= 1000000) { hz -= 1000000; ++mhz; }
    while (hz >= 10000) { hz -= 10000; ++khz; }
    while (hz >= 100) { hz -= 100; ++ten; }
    char *p = freq;
    unsigned hundreds = 0;
    for (hundreds = 0; mhz-100*hundreds >= 100; ++hundreds) {}
    if (hundreds) *p++ = '0'+hundreds;
    p = two(p, mhz-100*hundreds);
    two(two(put(p, "."), khz), ten);
    char *begin = c->buf+c->n;
    // The names, their order and the signs are those of fldigi's own log.
    p = tag(begin, "FREQ", freq[0] == '0' ? freq+1 : freq);
    p = tag(p, "CALL", call);
    p = tag(p, "MODE", "CW");
    p = tag(p, "NAME", name);
    p = tag(p, "QSO_DATE", date);
    p = tag(p, "QSO_DATE_OFF", off);
    p = tag(p, "TIME_OFF", end);
    p = tag(p, "TIME_ON", time);
    p = tag(p, "QTH", qth);
    p = tag(p, "RST_RCVD", rst);
    p = tag(p, "RST_SENT", c->sent[0] ? c->sent : sent);
    p = tag(p, "GRIDSQUARE", loc);
    p = tag(p, "BAND", band_name(mhz));
    if (my_call(mine)) p = tag(p, "STATION_CALLSIGN", mine);
    while (p < begin+QSO_LINE-7) *p++ = ' ';
    c->n = put(p, "<EOR>\r\n")-c->buf;
    c->failed = 0;
    c->noted = 1;
    request_refresh();
}
static void browse_new(void);
static int log_header(int fd, int go);
static int log_copy(void);
// Worker.
static void contact_poll(void) {
    Contact *c = contact;
    uint32_t now = U32(0x20381e08);
    unsigned got = 0;
    int fd, ok;
    if (c->ask) { c->ask = 0; contact_format(); }
    if (!c->n || U8(0x20380172)-3u >= 2 || (c->failed && now-c->retry_at < QSO_PAUSE)) return;
    if (!log_copy()) return;                // without a copy the contact is still saved
    c->failed = 1;
    c->retry_at = now;
    if (((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\CWLOG.ADI", 0x202, &fd)) return;
    ok = log_header(fd, 1) && !((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, 0, 2, &got)
         && !((int (*)(int, void *, unsigned, unsigned *))0x2023fffc)(fd, c->buf, c->n, &got) && got == c->n;
    ((int (*)(int))0x2023ffc8)(fd);
    if (!ok) return;
    c->n = c->failed = 0;
    c->saved = c->noted;
    browse_new();
    request_refresh();
}
// The station has said goodbye: 73 or SK among its last five words, as in "73 TU E E".
static int contact_over(const Line *l) {
    unsigned n = l->shown_n;
    for (unsigned words = 0; n && words < 5; ++words) {
        while (n && (l->shown[n-1] == ' ' || l->shown[n-1] == '=')) --n;
        unsigned end = n;
        while (n && l->shown[n-1] != ' ') --n;
        if (n < end && l->shown[end-1] == '>') return 1;     // the prosign SK
        if (end-n == 2 && ((l->shown[n] == '7' && l->shown[n+1] == '3') || (l->shown[n] == 'S' && l->shown[n+1] == 'K'))) return 1;
    }
    return 0;
}
static void contact_heard(const Line *l) { if (contact->worked && same_station(contact->call, ext->call) && contact_over(l)) contact_ask(); }
