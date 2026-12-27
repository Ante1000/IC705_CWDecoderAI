// The clock from GPS after power-on. Only with Icom's "GPS Time Correct" on Auto; Icom's own code sets the clock.
// 30 s after power-on, if the clock was last set more than 12 h ago, the GPS is turned on (unless it is on already) until
// the clock has been set or found right, for 10 minutes at most, once in each run of the radio. TIME SET then stands over the clock for 15 s.
enum { GPS_AT = 0x2dd40, GPS_START = 30000, GPS_MOST = 10*60000, GPS_SHOWN = 15000, GPS_LATE = 60000, GPS_OLD = 12*60,
       GPS_WAIT = 0, GPS_ON, GPS_DONE,
       GPS_SELECT = 0x1e0 };                    // number of Icom's setting; 0: OFF, 1: ON, 2: Manual
#define GPS_SETTING U8(0x203eb16c)
#define GPS_STORED (*(volatile uint8_t *)0x2039761e)               // Icom's copy of what the EEPROM holds; only differences are written there
#define GPS_CORRECT U8(0x203eae87)              // GPS Time Correct
typedef struct {
    uint32_t begun, at, shown_at, set_at, last; // last: when the clock was set, in minutes; it is kept on the card
    volatile uint8_t set;                       // Icom's code has just set the clock from GPS, or found it right
    uint8_t state, ours, before, known, seen, show, pending, right, read;  // right: set from GPS since power-on, or less than 12 h before it; read: that was looked up
} GpsTime;
_Static_assert(GPS_AT+sizeof(GpsTime) <= PAIR_AT, "allocation of STATE_SIZE in bridge.s");
#define gps ((GpsTime *)(STATE_BASE+GPS_AT))

// Minutes since 2000, from the radio's clock (UTC).
static uint32_t clock_minutes(void) {
    static const uint16_t before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    uint8_t b[7];
    clock_now(b);
#define DEC(v) (((v)>>4)*10u+((v)&15))
    unsigned y = DEC(b[0]), m = DEC(b[1] & 0x1f), d = DEC(b[2] & 0x3f);
    if (m-1 > 11) m = 1;
    unsigned days = y*365+((y+3)>>2)+before[m-1]+d+(m > 2 && !(y & 3));
    return (days*24+DEC(b[4] & 0x3f))*60+DEC(b[5] & 0x7f);
#undef DEC
}
// Not for good: the EEPROM keeps the operator's choice, so switching the radio off in between leaves nothing behind.
static void gps_select(unsigned to) {
    GPS_STORED = to;
    ((void (*)(unsigned, unsigned))0x200a298c)(GPS_SELECT, to);
    ((void (*)(unsigned))0x200a2888)(GPS_SELECT);
    GPS_STORED = to;
}
static void gps_end(GpsTime *g) {
    if (g->ours && GPS_SETTING == 1) gps_select(g->before);     // else the operator has changed it meanwhile
    g->ours = 0;
    g->state = GPS_DONE;
}
static void gps_poll(uint32_t now) {
    GpsTime *g = gps;
    Ext *e = ext;
    if (!g->seen) { g->seen = 1; g->begun = now; }
    if (g->show && now-g->shown_at >= GPS_SHOWN) { g->show = 0; request_refresh(); }
    if (g->set) {
        g->set = 0;
        if (g->state == GPS_ON && g->ours) {                    // no longer needed: off at once
            if (GPS_SETTING == 1) gps_select(g->before);
            g->ours = 0;
        }
        if (!g->pending) { g->pending = 1; g->set_at = now; }   // it comes every second while the clock is right
    }
    if (g->pending && now-g->set_at >= 2000) {                  // the clock shows the new time by now
        g->pending = 0;
        if (!g->right) { g->right = 1; request_refresh(); }
        uint32_t minutes = clock_minutes();
        // Also when a GPS that is always on was quicker than the 30 s.
        if (g->state == GPS_ON || (g->state == GPS_WAIT && e->loaded && (!g->known || minutes-g->last >= GPS_OLD))) {
            g->show = 1;
            g->shown_at = now;
            request_refresh();
            gps_end(g);
            g->known = 0;
        }
        if (!g->known || minutes-g->last >= GPS_OLD/2) {        // a GPS that is always on: not a file for each correction
            g->known = 1;
            g->last = minutes;
            e->unsaved = 1;
        }
    }
    if (g->known && !g->read && !g->pending) {
        g->read = 1;
        if (!g->right && clock_minutes()-g->last < GPS_OLD) { g->right = 1; request_refresh(); }
    }
    if (g->state == GPS_WAIT) {
        int card = U8(0x20380172)-3u < 2, sending = U8(0x203809a1) & 0x30;
        if (GPS_CORRECT != 1 || sending || now-g->begun < GPS_START || (card && (!e->loaded || e->io) && now-g->begun < GPS_LATE)) return;
        if (g->known && clock_minutes()-g->last < GPS_OLD) { g->state = GPS_DONE; return; }
        g->state = GPS_ON;
        g->at = now;
        if (GPS_SETTING != 1) {
            g->before = GPS_SETTING;
            g->ours = 1;
            gps_select(1);
        }
    } else if (g->state == GPS_ON && !g->pending
               && (GPS_CORRECT != 1 || GPS_SETTING != 1 || now-g->at >= GPS_MOST)) {
        gps_end(g);
    }
}
// From Icom's code, right after it has set the clock from GPS, or has compared both and left the clock as it is: less than 1 s off.
void cw_clock_set(void) { if (cw_state_anchor) gps->set = 1; }
// TIME SET in place of the clock (0x80), or a green dot behind it (0x40)?
unsigned cw_clock_state(unsigned icom) { return cw_state_anchor ? icom | gps->show << 7 | gps->right << 6 : icom; }
