// NIGHT SCAN: the radio looks for CW stations in 3500-3570 kHz by itself and reads what it finds.
// LOOK: a step of the dial, a short listen for a keyed tone; longer only where something sounds. CHECK: tune to it, stay only if letters come out of it.
// STAY: until no keyed tone has been heard for 20 s. Nothing here touches the radio: scan_step() names the dial.
#ifndef SCAN_H
#define SCAN_H
#include <stdint.h>

enum { SCAN_OFF, SCAN_LOOK, SCAN_CHECK, SCAN_STAY };
enum { SCAN_STEP = 800,
       SCAN_SETTLE = 350, SCAN_GLANCE = 800, SCAN_LISTEN = 2000, SCAN_VERIFY = 15000, SCAN_SLICE = 3000, SCAN_WAIT = 30,   // ms
       SCAN_ABOVE = 40, SCAN_MIN = 60,      // levels, 12 to a doubling of power: a tone stands 10 dB above the others
       SCAN_EDGES = 3, SCAN_LETTERS = 6, SCAN_BINS = 20,
       SCAN_WIDE = 7,           // more tones than this at once: a crash of static, not a station
       SCAN_EARLY = 3000, SCAN_NEAR = 3,        // CHECK ends early with no keyed tone near the pitch
       SCAN_AUDIT = 10, SCAN_ENOUGH = 20,       // STAY: every 30 s, is it still mostly letters and not junk?
       SCAN_SHUN = 3, SCAN_SHUN_MS = 600000, SCAN_SAME = 400 };  // what read as junk is passed by for 10 min
typedef struct {
    volatile uint8_t state, again;          // again: the counts below start anew with the next row
    uint8_t rows, logged, good, bad;        // logged: the state the log has seen; letters read since the last count
    uint8_t slices;
    volatile uint8_t fresh;                 // a new place: the decoder starts anew
    uint16_t mark;                          // of the log: where the station tried now begins in it
    uint8_t oldest;
    uint8_t edges[SCAN_BINS], on[SCAN_BINS], peak[SCAN_BINS];    // of every tone: starts, rows heard, highest level
    uint32_t was;                           // tones heard in the last row
    uint32_t dial, since, heard, found;     // the dial as set; when the state (or its slice) began; last keyed tone
    uint32_t junk[SCAN_SHUN], junk_at[SCAN_SHUN];                // frequencies left as junk, and when; 0: none
} Scan;
// Apart from Scan, which has no room left: the Edge of the band in Hz, and the seconds without a signal before the
// scan goes on (0: SCAN_WAIT).
typedef struct { uint32_t low, high; uint8_t wait, blink; } ScanSet;       // blink: the half of SCAN shown last
#ifdef __arm__
extern const uintptr_t cw_state_anchor;
#define scanset ((ScanSet *)(cw_state_anchor+0x2dd20))
#else
static ScanSet scanset_sim;
#define scanset (&scanset_sim)
#endif

// One row of the audio spectrum, 40 ms. Runs on the worker.
static void scan_row(Scan *c, const uint8_t *levels) {
    uint8_t order[SCAN_BINS];
    uint32_t on = 0;
    if (c->again) {
        for (unsigned i = 0; i < SCAN_BINS; ++i) c->edges[i] = c->on[i] = c->peak[i] = 0;
        c->rows = c->again = 0;
        c->was = 0;
    }
    for (unsigned i = 0; i < SCAN_BINS; ++i) {          // sorted: the level of the noise is among the lower ones
        unsigned k = i;
        for (; k && order[k-1] > levels[i]; --k) order[k] = order[k-1];
        order[k] = levels[i];
    }
    unsigned over = order[7]+SCAN_ABOVE;
    if (over < SCAN_MIN) over = SCAN_MIN;
    unsigned many = 0;
    for (unsigned i = 0; i < SCAN_BINS; ++i) many += levels[i] >= over;
    if (many > SCAN_WIDE) over = 256;
    if (c->rows == 255) return;
    ++c->rows;
    for (unsigned i = 0; i < SCAN_BINS; ++i) {
        if (levels[i] < over) continue;
        on |= 1u << i;
        ++c->on[i];
        if (!(c->was >> i & 1)) ++c->edges[i];
        if (levels[i] > c->peak[i]) c->peak[i] = levels[i];
    }
    c->was = on;
}

// A letter of the first reading. Noise reads as E, T, I; a mark that is no letter as '~'.
static void scan_letter(Scan *c, char ch) {
    if (ch == ' ' || c->state < SCAN_CHECK) return;
    uint8_t *n = ch == 'E' || ch == 'T' || ch == 'I' || ch == '~' ? &c->bad : &c->good;
    if (*n < 255) ++*n;
}

// Keyed: it started a few times, it was on for an eighth of the time or more (static is not) and not all the
// time (a carrier is). The loudest such tone from first to last, or -1.
static int scan_keyed(const Scan *c, unsigned edges, int first, int last) {
    int best = -1;
    for (int i = first < 0 ? 0 : first; i <= last && i < SCAN_BINS; ++i)
        if (c->edges[i] >= edges && 8u*c->on[i] >= c->rows && 8u*c->on[i] <= 7u*c->rows && (best < 0 || c->peak[i] > c->peak[best]))
            best = i;
    return best;
}

static uint32_t scan_to(Scan *c, uint32_t dial, unsigned state, uint32_t now) {
    c->dial = dial;
    c->since = now;
    c->again = c->fresh = 1;
    c->good = c->bad = 0;
    c->state = state;
    return dial;
}
static uint32_t scan_next(Scan *c, uint32_t from, uint32_t now) {
    uint32_t dial = from+SCAN_STEP;
    if (dial > scanset->high || dial < scanset->low) dial = scanset->low;
    return scan_to(c, dial, SCAN_LOOK, now);
}
static void scan_shun(Scan *c, uint32_t now) {
    c->junk[c->oldest] = c->found;
    c->junk_at[c->oldest] = now;
    c->oldest = c->oldest+1 < SCAN_SHUN ? c->oldest+1 : 0;
}
static int scan_shunned(const Scan *c, uint32_t hz, uint32_t now) {
    for (unsigned i = 0; i < SCAN_SHUN; ++i)
        if (c->junk[i] && now-c->junk_at[i] < SCAN_SHUN_MS && hz+SCAN_SAME > c->junk[i] && c->junk[i]+SCAN_SAME > hz) return 1;
    return 0;
}
static uint32_t scan_start(Scan *c, uint32_t dial, uint32_t now) {
    for (unsigned i = 0; i < SCAN_SHUN; ++i) c->junk[i] = 0;
    c->oldest = 0;
    return scan_to(c, dial >= scanset->low && dial <= scanset->high ? dial : scanset->low, SCAN_LOOK, now);
}

// From the main task, often. higher: a higher dial gives a higher tone. Returns the new dial, or 0.
static uint32_t scan_step(Scan *c, uint32_t now, unsigned pitch, int higher) {
    uint32_t in = now-c->since;
    int at = ((pitch-275u)*1311u) >> 16;                // the bin of the pitch: (pitch-275)/50
    if (c->state == SCAN_LOOK) {
        if (in < SCAN_SETTLE) c->again = 1;             // the filter and the AGC after a step
        if (in < SCAN_SETTLE+SCAN_GLANCE) return 0;
        int bin = scan_keyed(c, SCAN_EDGES, 0, SCAN_BINS-1);
        if (bin < 0) {                                  // silence: on at once; a tone not yet told apart: wait for it
            unsigned i = 0;
            while (i < SCAN_BINS && c->on[i] < 2) ++i;  // one row alone is static
            return i < SCAN_BINS && in < SCAN_SETTLE+SCAN_LISTEN ? 0 : scan_next(c, c->dial, now);
        }
        int off = 300+50*bin - (int)pitch;              // to the pitch with it
        c->found = c->dial + (higher ? -off : off);
        if (scan_shunned(c, c->found, now)) return scan_next(c, c->dial, now);
        c->heard = now;
        return scan_to(c, c->found, SCAN_CHECK, now);
    }
    if (c->state == SCAN_CHECK) {
        if (c->good >= SCAN_LETTERS && c->good >= 2u*c->bad) {
            c->state = SCAN_STAY;
            c->good = c->bad = c->slices = 0;
            c->since = c->heard = now;
            c->again = 1;
            return 0;
        }
        // nothing read and nothing keyed near the pitch: a false start
        if (in > SCAN_EARLY && !c->good && scan_keyed(c, SCAN_EDGES, at-SCAN_NEAR, at+SCAN_NEAR) < 0) return scan_next(c, c->dial, now);
        return in > SCAN_VERIFY ? scan_next(c, c->dial, now) : 0;
    }
    if (c->state != SCAN_STAY) return 0;
    if (in >= SCAN_SLICE) {
        if (scan_keyed(c, 2, at-SCAN_NEAR, at+SCAN_NEAR) >= 0) c->heard = now;
        c->since = now;
        c->again = 1;
        if (++c->slices >= SCAN_AUDIT) {        // RTTY and the like read as junk: leave it
            if (c->good+c->bad >= SCAN_ENOUGH && c->good < c->bad) {
                scan_shun(c, now);
                return scan_next(c, c->dial, now);
            }
            c->slices = c->good = c->bad = 0;
        }
    }
    return now-c->heard > 1000u*(scanset->wait ? scanset->wait : SCAN_WAIT) ? scan_next(c, c->dial, now) : 0;
}
#endif
