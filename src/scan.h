// SCAN: the radio's own scan (SCAN, held) stops where the squelch opens, on anything. While it runs and the decoder
// reads, it is told apart here whether that is a CW station. CHECK: letters have to come out of it. KEEP: the squelch
// stays open until no keyed tone has been heard for SCAN WAIT. DROP: the squelch is closed, so that the scan goes on.
#ifndef SCAN_H
#define SCAN_H
#include <stdint.h>

enum { SCAN_IDLE, SCAN_CHECK, SCAN_KEEP, SCAN_DROP };
enum { SCAN_VERIFY = 15000, SCAN_EARLY = 3000, SCAN_SLICE = 3000, SCAN_PASS = 8000, SCAN_WAIT = 30,   // ms; s
       SCAN_ABOVE = 40, SCAN_MIN = 60,      // levels, 12 to a doubling of power: a tone stands 10 dB above the others
       SCAN_EDGES = 3, SCAN_LETTERS = 6, SCAN_BINS = 20,
       SCAN_WIDE = 7,           // more tones than this at once: a crash of static, not a station
       SCAN_AUDIT = 10, SCAN_ENOUGH = 20 };     // KEEP: every 30 s, is it still mostly letters and not junk?
typedef struct {
    volatile uint8_t state, again;          // again: the counts below start anew with the next row
    uint8_t rows, good, bad, slices, shown;     // letters read since the last count; shown: the sign as last asked for
    uint8_t edges[SCAN_BINS], on[SCAN_BINS], peak[SCAN_BINS];    // of every tone: starts, rows heard, highest level
    uint32_t was;                           // tones heard in the last row
    uint32_t dial, since, heard;            // the dial judged; when the state (or its slice) began; last keyed tone
    uint32_t open_at, open_hz;              // the squelch of Icom was last open then and there
} Scan;
// Apart from Scan: SCAN WAIT in seconds (0: SCAN_WAIT), kept with the settings.
typedef struct { uint8_t wait; } ScanSet;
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
    if (ch == ' ' || c->state == SCAN_IDLE) return;
    uint8_t *n = ch == 'E' || ch == 'T' || ch == 'I' || ch == '~' ? &c->bad : &c->good;
    if (*n < 255) ++*n;
}

// Keyed: some tone started a few times, it was on for an eighth of the time or more (static is not) and not all the
// time (a carrier is).
static int scan_keyed(const Scan *c, unsigned edges) {
    for (unsigned i = 0; i < SCAN_BINS; ++i)
        if (c->edges[i] >= edges && 8u*c->on[i] >= c->rows && 8u*c->on[i] <= 7u*c->rows) return 1;
    return 0;
}

static void scan_to(Scan *c, unsigned state, uint32_t now) {
    c->state = state;
    c->since = c->heard = now;
    c->again = 1;
    c->good = c->bad = c->slices = 0;
}

// From the main task, often. running: the radio scans and the decoder reads. open: the squelch.
static void scan_judge(Scan *c, int running, int open, uint32_t dial, uint32_t now, unsigned wait) {
    if (!running || dial != c->dial) {
        c->dial = dial;
        scan_to(c, SCAN_IDLE, now);
        return;
    }
    uint32_t in = now-c->since;
    if (c->state == SCAN_IDLE) {
        if (open) scan_to(c, SCAN_CHECK, now);
    } else if (c->state == SCAN_CHECK) {
        if (c->good >= SCAN_LETTERS && c->good >= 2u*c->bad) scan_to(c, SCAN_KEEP, now);
        else if (!open) scan_to(c, SCAN_IDLE, now);             // gone: the scan goes on by itself
        else if (in > SCAN_VERIFY || (in > SCAN_EARLY && !c->good && !scan_keyed(c, SCAN_EDGES))) scan_to(c, SCAN_DROP, now);
    } else if (c->state == SCAN_DROP) {
        if (in > SCAN_PASS) scan_to(c, SCAN_IDLE, now);         // the scan did not leave (its timer HOLD): look again
    } else {
        if (in >= SCAN_SLICE) {
            if (scan_keyed(c, 2)) c->heard = now;
            c->since = now;
            c->again = 1;
            if (++c->slices >= SCAN_AUDIT) {        // RTTY and the like read as junk: leave it
                if (c->good+c->bad >= SCAN_ENOUGH && c->good < c->bad) scan_to(c, SCAN_DROP, now);
                else c->slices = c->good = c->bad = 0;
            }
        }
        if (now-c->heard > 1000u*wait) scan_to(c, SCAN_DROP, now);
    }
}

// Icom's squelch, as just decided for the receiver (open) and as it stands (was). In every mode it closes only after
// 1000 ms without a signal, so that it does not click; a turned dial ends that at once. While transmitting: Icom's.
static unsigned scan_squelch(Scan *c, unsigned open, unsigned was, uint32_t dial, uint32_t now) {
    if (c->state == SCAN_DROP) return 0;
    if (c->state == SCAN_KEEP) return 1;
    if (open) {
        c->open_at = now;
        c->open_hz = dial;
        return open;
    }
    return was && dial == c->open_hz && now-c->open_at < 1000;
}
#endif
