// LUF, the lowest usable frequency, worked out after each GIRO answer. The method and the night table are those of
// SpaceClock (github.com/Ante1000/SpaceClock), without its daytime model for a missing foE. Integers only: all
// frequencies in 0.01 MHz, and the firmware has no division.
#include "net.h"

#define LUF_FILE "C:\\IC-705\\LUF.TXT"
#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))

static unsigned dec(unsigned bcd) { return (bcd >> 4)*10+(bcd & 15); }

// The night table: 96 numbers (winter, spring, summer, autumn; 24 hours UT each), '#' lines are comments.
// Takes those at the four places asked for. 0: the file is not there or too short.
static __attribute__((noinline)) int night_read(const NetPort *p, const uint8_t at[4], uint16_t out[4]) {
    char piece[64], text[8];
    unsigned got, n = 0, count = 0, comment = 0, fresh = 1;
    int fd;
    if (p->open(LUF_FILE, 0, &fd)) return 0;
    int end = 0;
    while (!end) {
        if (p->read(fd, piece, sizeof piece, &got) || !got || got > sizeof piece) got = 1, piece[0] = '\n', end = 1;
        for (unsigned i = 0; i < got; ++i) {
            char c = piece[i];
            if (fresh && c == '#') comment = 1;
            fresh = c == '\n';
            if (c == ' ' || c == ',' || c == '\n' || c == '\r') {
                if (n) {
                    unsigned v = net_hundredths(text, n);
                    if (v != ~0u) {
                        for (unsigned k = 0; k < 4; ++k)
                            if (at[k] == count) out[k] = v;
                        ++count;
                    }
                    n = 0;
                }
                if (c == '\n') comment = 0;
            } else if (!comment && n < sizeof text) text[n++] = c;
        }
    }
    p->done(fd);
    return count >= 96;
}

// The night value: between the full hours, seasons blended over 15 days around 1 March, June, September, December.
static unsigned night(const NetPort *p, const uint8_t *clock) {
    static const uint16_t before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    static const uint16_t first[4] = {60, 152, 244, 335};             // day of year
    unsigned month = dec(clock[1] & 0x1f), hour = dec(clock[4] & 0x3f), min = dec(clock[5] & 0x7f);
    if (month-1 >= 12 || hour >= 24 || min >= 60) return 0;
    int doy = before[month-1]+dec(clock[2] & 0x3f);
    unsigned s0 = 0, s1 = 0, w = 0;                                   // w: of s1, in 1/256
    for (unsigned i = 0; i < 4; ++i)
        if (doy >= first[i]) s0 = s1 = i == 3 ? 0 : i+1;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned t = doy-first[i]+15;                                 // 1..29 within the change
        if (t-1 >= 29) continue;
        s0 = i; s1 = i == 3 ? 0 : i+1;
        w = (t*t*(90-2*t)*2485) >> 18;                                // smoothstep
    }
    unsigned next = hour == 23 ? 0 : hour+1;
    const uint8_t at[4] = {s0*24+hour, s0*24+next, s1*24+hour, s1*24+next};
    uint16_t v[4];
    if (!night_read(p, at, v)) return 0;
    unsigned a = ((v[0]*(60-min)+v[1]*min)*1093) >> 16, b = ((v[2]*(60-min)+v[3]*min)*1093) >> 16;
    return (a*(256-w)+b*w+128) >> 8;
}

// The multiplier of foE in 1/1000: 920 + season (50 in mid January ... 150 in mid July) + 110 ln(SFI/80).
static unsigned multiplier(unsigned month, unsigned day, unsigned sfi) {
    static const uint8_t season[12] = {50, 58, 75, 100, 125, 143, 150, 143, 124, 100, 74, 56};   // on the 15th
    static const uint8_t flux[17] = {0, 20, 37, 52, 65, 76, 87, 96, 105, 113, 121, 128, 135, 141, 147, 152, 158};
    int d = (int)day-15;                                            // from the 15th before
    unsigned a = month-1;
    if (d < 0) d += 30, a = a ? a-1 : 11;
    if (d > 30) d = 30;
    unsigned b = a == 11 ? 0 : a+1;
    unsigned m = 920+(((season[a]*(30-d)+season[b]*d)*2185) >> 16);
    if (sfi > 80) {                                                 // the table: every 16 from 80
        unsigned x = (sfi < 335 ? sfi : 335)-80, i = x >> 4;
        m += flux[i]+(((flux[i+1]-flux[i])*(x & 15)) >> 4);
    }
    return m;
}

// With foE: the multiplier x foE, and not under the measured fmin.
// Without: the night table, +0.25 for each K above 2, +0.15 above SFI 120. Never above the MUF (else 2.8 foF2).
static unsigned luf(const NetPort *p, const uint8_t *clock, const Iono *io, unsigned sfi, unsigned k) {
    unsigned month = dec(clock[1] & 0x1f), v;
    if (month-1 >= 12) return 0;
    if (io->foe) {
        unsigned m = multiplier(month, dec(clock[2] & 0x3f), sfi ? sfi : 100);
        v = ((io->foe < 2500 ? io->foe : 2500)*m*1049+524288) >> 20;          // /1000
        if (io->fmin > v) v = io->fmin;
    } else {
        v = night(p, clock);
        if (!v) return 0;
        if (k > 2) v += 25*(k-2);
        if (sfi > 120) v += 15;
    }
    unsigned top = io->muf ? io->muf : (io->fof2*2867u) >> 10;
    if (top && v > top) v = top;
    return v < 2500 ? v : 2500;
}

void luf_text(const NetPort *p, const uint8_t *clock, const Iono *io, unsigned sfi, unsigned k, char *out) {
    unsigned v = luf(p, clock, io, sfi, k);
    if (!v) { out[0] = out[1] = '-'; out[2] = 0; return; }
    unsigned t = ((v+5)*6554) >> 16, whole = (t*205) >> 11;              // tenths, and whole MHz
    if (!io->foe) *out++ = '*';
    out = net_number(out, whole);
    *out++ = '.';
    *out++ = '0'+t-whole*10;
    *out = 0;
}
