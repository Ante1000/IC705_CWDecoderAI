// Finished contacts on the card: IC-705\CWLOG.ADI, one ADIF line each. Saved after 73 or with the SAVE key.
enum { QSO_RECORD = 340, QSO_PAUSE = 5000 };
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
// The radio's clock is local time; its UTC Offset setting makes it UTC.
static void utc(const uint8_t bcd[7], char date[9], char time[7]) {
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned v[7];
    for (unsigned i = 0; i < 7; ++i) {
        unsigned b = bcd[i] & (i == 1 ? 0x1f : i == 2 || i == 4 ? 0x3f : i > 4 ? 0x7f : 0xff);
        v[i] = (b>>4)*10+(b&15);
    }
    unsigned year = v[0], month = v[1]-1u < 12 ? v[1] : 1, day = v[2];
    int minute = (int)(v[4]*60+v[5])-*(volatile int16_t *)0x203eae88;
    unsigned last = days[month-1]+(month == 2 && !(year&3));
    if (minute < 0) {
        minute += 1440;
        if (!--day) {
            if (!--month) { month = 12; --year; }
            day = days[month-1]+(month == 2 && !(year&3));
        }
    } else if (minute >= 1440) {
        minute -= 1440;
        if (++day > last) {
            day = 1;
            if (++month > 12) { month = 1; ++year; }
        }
    }
    unsigned hour = 0;
    while (minute >= 60) { minute -= 60; ++hour; }
    two(two(two(put(date, "20"), year), month), day);
    two(two(two(time, hour), minute), v[6]);
}

// Worker: the fields as they are now become a record.
static void contact_format(void) {
    static const struct { uint8_t from, to; char name[5]; } bands[] = {
        {1, 2, "160M"}, {3, 4, "80M"}, {5, 5, "60M"}, {7, 7, "40M"}, {10, 10, "30M"}, {14, 14, "20M"}, {18, 18, "17M"}, {21, 21, "15M"},
        {24, 24, "12M"}, {28, 29, "10M"}, {50, 53, "6M"}, {144, 147, "2M"}, {220, 255, "70CM"}};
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
    utc(c->start, date, time);
    utc(now, off, end);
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
    unsigned band = mhz > 429 ? 220 : mhz > 219 ? 0 : mhz;
    p = tag(c->buf+c->n, "CALL", call);
    p = tag(p, "QSO_DATE", date);
    p = tag(p, "TIME_ON", time);
    if (differs(date, off)) p = tag(p, "QSO_DATE_OFF", off);
    p = tag(p, "TIME_OFF", end);
    p = tag(p, "FREQ", freq[0] == '0' ? freq+1 : freq);
    for (unsigned i = 0; i < sizeof bands/sizeof *bands; ++i) if (band >= bands[i].from && band <= bands[i].to) p = tag(p, "BAND", bands[i].name);
    p = tag(p, "MODE", "CW");
    p = tag(p, "RST_SENT", c->sent[0] ? c->sent : sent);
    p = tag(p, "RST_RCVD", rst);
    p = tag(p, "NAME", name);
    p = tag(p, "QTH", qth);
    p = tag(p, "GRIDSQUARE", loc);
    if (my_call(mine)) p = tag(p, "STATION_CALLSIGN", mine);
    c->n = put(p, "<EOR>\r\n")-c->buf;
    c->failed = 0;
    c->noted = 1;
    request_refresh();
}
// Worker.
static void contact_poll(void) {
    Contact *c = contact;
    uint32_t now = U32(0x20381e08);
    unsigned got = 0;
    int fd, ok;
    if (c->ask) { c->ask = 0; contact_format(); }
    if (!c->n || U8(0x20380172)-3u >= 2 || (c->failed && now-c->retry_at < QSO_PAUSE)) return;
    c->failed = 1;
    c->retry_at = now;
    if (((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\CWLOG.ADI", 0x202, &fd)) return;
    ok = !((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, 0, 2, &got)
         && !((int (*)(int, void *, unsigned, unsigned *))0x2023fffc)(fd, c->buf, c->n, &got) && got == c->n;
    ((int (*)(int))0x2023ffc8)(fd);
    if (!ok) return;
    c->n = c->failed = 0;
    c->saved = c->noted;
    request_refresh();
}
// The station has said goodbye: 73 or SK among its last five words, as in "73 TU E E".
static int contact_over(const Line *l) {
    unsigned n = l->shown_n;
    for (unsigned words = 0; n && words < 5; ++words) {
        while (n && (l->shown[n-1] == ' ' || l->shown[n-1] == '=')) --n;
        unsigned end = n;
        while (n && l->shown[n-1] != ' ') --n;
        if (end-n == 2 && ((l->shown[n] == '7' && l->shown[n+1] == '3') || (l->shown[n] == 'S' && l->shown[n+1] == 'K'))) return 1;
    }
    return 0;
}
static void contact_heard(const Line *l) { if (contact->worked && same_station(contact->call, ext->call) && contact_over(l)) contact_ask(); }
