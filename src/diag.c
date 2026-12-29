// TEST VERSION 6.8.8t only: what the IF-DSP sends besides the audio the decoder takes (that one is after noise
// reduction). Two serial inputs, two samples in each frame: REC1 is the decoder's, WL2 should be the 12 kHz IF.
// One of the four is measured at a time: 1024 samples at 48 kHz, level, strongest tone and how far it stands out.
// Integers only, and no library division.
#include <stdint.h>
extern const uintptr_t cw_state_anchor;
enum { DIAG_AT = 0x2de00, N = 1024, BINS = 512 };      // the place of the card file of received text, switched off
typedef struct {
    volatile uint32_t blocks[2];                        // blocks of 36 frames that have arrived at each input
    volatile uint16_t n;
    volatile uint8_t stream, armed;
    uint32_t began, second, seen[2];
    uint16_t rate[2];                                   // blocks in the last second (1333 at 48 kHz)
    struct { int16_t db, out; uint16_t hz; uint16_t ok; } got[4];
    int16_t cap[N];
} Diag;
_Static_assert(DIAG_AT+sizeof(Diag) <= 0x2e700, "before the clock correction");
#define diag ((Diag *)(cw_state_anchor+DIAG_AT))

void cw_diag_feed(const int32_t *block, unsigned input) {          // interrupt: copy only
    Diag *d = diag;
    ++d->blocks[input];
    if (!d->armed || d->stream >> 1 != input) return;
    block += d->stream & 1;
    unsigned n = d->n;
    for (unsigned i = 0; i < 36 && n < N; ++i) d->cap[n++] = block[2*i] >> 16;
    d->n = n;
    if (n == N) d->armed = 0;
}

typedef struct { int32_t c, s; } Turn;                              // cos and sin, 1 << 30
static Turn turn(Turn a, Turn b) {
    Turn r = { (int32_t)(((int64_t)a.c*b.c-(int64_t)a.s*b.s) >> 30), (int32_t)(((int64_t)a.c*b.s+(int64_t)a.s*b.c) >> 30) };
    return r;
}
static int log2q8(uint64_t v) {                                     // log2 * 256, the fraction taken as linear
    int e = 8;
    if (!v) return 0;
    while (v >= 512) v >>= 1, ++e;
    while (v < 256) v <<= 1, --e;
    return e*256+(int)v-256;
}
static int decibel(uint64_t power) { return log2q8(power)*771 >> 16; }

static void measure(unsigned stream) {
    static const Turn one = { 1073721611, 6588356 };                // 2 pi / 1024
    Diag *d = diag;
    int32_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += d->cap[i];
    const int mean = sum >> 10;
    uint64_t power = 0;
    Turn w = { 1 << 30, 0 };
    for (unsigned i = 0; i < N; ++i) {
        int x = d->cap[i]-mean;
        power += (uint32_t)(x > 32767 || x < -32767 ? 32767*32767 : x*x);
        x = (int)((int64_t)x*(((1 << 30)-w.c) >> 16) >> 15);        // Hann window
        d->cap[i] = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
        w = turn(w, one);
    }
    uint64_t all = 0, best = 0, left = 0, right = 0, before = 0;
    unsigned at = 0;
    Turn step = { 1 << 30, 0 };
    for (unsigned k = 0; k < BINS; ++k, step = turn(step, one)) {
        int64_t re = 0, im = 0;
        Turn p = { 1 << 30, 0 };
        for (unsigned i = 0; i < N; ++i) {
            re += (int32_t)d->cap[i]*(p.c >> 15);
            im += (int32_t)d->cap[i]*(p.s >> 15);
            p = turn(p, step);
        }
        const int32_t a = re >> 15, b = im >> 15;
        const uint64_t here = (uint64_t)((int64_t)a*a)+(uint64_t)((int64_t)b*b);
        if (at && k == at+1) right = here;
        if (k >= 2) {                                               // not the DC leftover
            all += here;
            if (here > best) best = here, at = k, left = before, right = 0;
        }
        before = here;
    }
    // Between the bins: a parabola through the three logarithms.
    const int a = log2q8(left), b = log2q8(best), c = log2q8(right);
    int den = 2*b-a-c, num = c-a, part = 0;
    if (den > 0) {
        for (int v = 4*(num < 0 ? -num : num)+(den >> 1); v >= den && part < 4; v -= den) ++part;
        if (num < 0) part = -part;
    }
    d->got[stream].db = decibel(power >> 10);
    d->got[stream].out = best ? decibel(best)-decibel(all >> 9) : 0;
    d->got[stream].hz = best ? (at*8+part)*375 >> 6 : 0;           // 48000/1024/8 = 375/64
    d->got[stream].ok = 1;
}

// Decoder thread: the four streams in turn, half a second from the end of one calculation to the next.
void cw_diag_run(void) {
    Diag *d = diag;
    const uint32_t now = *(volatile uint32_t *)0x20381e08;
    if (now-d->second >= 1000) {
        d->second = now;
        for (unsigned i = 0; i < 2; ++i) {
            const uint32_t have = d->blocks[i], more = have-d->seen[i];
            d->rate[i] = more > 9999 ? 9999 : more;
            d->seen[i] = have;
        }
    }
    if (now-d->began < 500) return;
    if (!d->armed && d->n == N) measure(d->stream & 3);
    else d->got[d->stream & 3].ok = 0;                              // nothing came from this input
    d->armed = 0;
    d->stream = (d->stream+1) & 3;
    d->n = 0;
    d->began = *(volatile uint32_t *)0x20381e08;                  // measure() takes long on the radio
    d->armed = 1;
}

static unsigned number(char *to, int v) {
    unsigned n = 0, out = 0;
    static const uint16_t tens[] = { 10000, 1000, 100, 10, 1 };
    if (v < 0) to[n++] = '-', v = -v;
    for (unsigned i = 0; i < 5; ++i) {
        unsigned digit = 0;
        while (v >= tens[i]) v -= tens[i], ++digit;
        if (digit || out || i == 4) to[n++] = '0'+digit, out = 1;
    }
    return n;
}
static unsigned word(char *to, const char *s) {
    unsigned n = 0;
    while (s[n]) to[n] = s[n], ++n;
    return n;
}
// "REC1 1333  54dB 700Hz +32": name, blocks a second, level, strongest tone, how far above the average.
unsigned cw_diag_line(unsigned row, char *to) {
    static const char names[] = "REC1\0REC2\0WL1 \0WL2 ";
    const Diag *d = diag;
    unsigned n = word(to, names+5*row);
    n += word(to+n, "  ");
    n += number(to+n, d->rate[row >> 1]);
    if (!d->got[row].ok) return n+word(to+n, "   no data");
    n += word(to+n, "  ");
    n += number(to+n, d->got[row].db);
    n += word(to+n, "dB  ");
    n += number(to+n, d->got[row].hz);
    n += word(to+n, "Hz  +");
    n += number(to+n, d->got[row].out);
    return n;
}
