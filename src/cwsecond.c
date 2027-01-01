#include "cwsecond.h"
#ifndef SEC_TUNABLE
enum { RISE = 115, SHARE = 108, NOISE = 900, FLOOR = 1100, SPECK = 90, ALONE = 11, WIDTH = 10 };  /* 1/256; FLOOR, NOISE: of the noise level */
enum { HEAVY = 320, RISE_HEAVY = 145, FALL = 209 };    /* FALL: 1/256 per 100 ms, a time of 0.5 s */
#endif
static const uint8_t quarter[65] = {   /* 255 sin */
    0,6,13,19,25,31,37,44,50,56,62,68,74,80,86,92,98,103,109,115,120,126,131,136,142,147,152,157,162,167,171,176,
    180,185,189,193,197,201,205,208,212,215,219,222,225,228,231,233,236,238,240,242,244,246,247,249,250,251,252,253,254,254,255,255,255 };
static unsigned over(unsigned a, unsigned b) {
    unsigned q = 0;
    if (!b || !a) return 0;
    for (int k = __builtin_clz(b)-__builtin_clz(a); k >= 0; k--) if (a >> k >= b) a -= b << k, q |= 1u << k;
    return q;
}
static int wave(unsigned a) {               /* 255 sin, a: 1/256 turn */
    unsigned b = a & 127, v = quarter[b > 64 ? 128-b : b];
    return a & 128 ? -(int)v : (int)v;
}
static unsigned root(uint32_t v) {
    uint32_t r = 0, b = 1u << 30;
    if (!v) return 0;
    b >>= __builtin_clz(v) & ~1u;
    for (; b; b >>= 2) if (v >= r+b) v -= r+b, r = (r >> 1)+b; else r >>= 1;
    return r;
}
int16_t *sec_at(Second *s, uint32_t t) {
    unsigned back = s->now-t;               /* 1..SEC_RING */
    return s->iq[s->at >= back ? s->at-back : s->at+SEC_RING-back];
}
void sec_reset(Second *s) { s->start = s->now; s->mix.phase = 0; s->tone = 0; }
void sec_turn(Second *s, uint32_t from, uint32_t to, int d) {
    uint32_t turn = (uint32_t)(d*21474836), p = 0;           /* 2^32/200 per Hz and sample */
    while (to-- != from) {
        int16_t *z = sec_at(s, to);
        p += turn;
        int c = wave((p >> 24)+64), n = wave(p >> 24), x = z[0], y = z[1];
        z[0] = (x*c-y*n) >> 8; z[1] = (x*n+y*c) >> 8;
    }
}
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
void sec_tune(Second *s, unsigned hz) {
    if (hz == s->mix.hz) return;
    int d = (int)hz-s->mix.hz;
    if (s->mix.hz && d < SEC_JUMP && d > -SEC_JUMP) {       /* the same station: turn what is kept to the new pitch */
        if (d < 25 && d > -25) return;      /* sec_read finds the rest */
        sec_turn(s, s->start, s->now, d);
        s->tone = 0;
    } else sec_reset(s);
    s->mix.hz = hz;
    s->mix.step = hz*536871u;               /* 2^32/8000 */
}
void sec_mix(Mixer *m, const int16_t *pcm, int16_t (*out)[2]) {
    for (unsigned half = 0; half < 2; half++) {
        int32_t a = 0, b = 0;
        for (unsigned i = 0; i < 40; i++) {
            int v = *pcm++;
            a += v*wave((m->phase >> 24)+64); b -= v*wave(m->phase >> 24);
            m->phase += m->step;
        }
        a >>= 13; b >>= 13;                 /* 40*255/8192: a full tone, half of it here, just fits */
        int16_t *z = out[half];
        z[0] = a > 32767 ? 32767 : a < -32767 ? -32767 : a; z[1] = b > 32767 ? 32767 : b < -32767 ? -32767 : b;
    }
}
void sec_feed(Second *s, const int16_t *pcm) {
    sec_mix(&s->mix, pcm, s->iq+s->at);        /* at is even */
    s->now += 2;
    if ((s->at += 2) == SEC_RING) s->at = 0;
    if (s->now-s->start > SEC_RING) s->start = s->now-SEC_RING;
}
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void window_of(uint16_t *w, unsigned n) {            /* Hann, sum 1024 */
    unsigned sum = 0;
    for (unsigned i = 0; i < n; i++) { int v = wave(over(128*(i+1)*2+n+1, 2*(n+1))); w[i] = (v*v+128) >> 8; sum += w[i]; }
    for (unsigned i = 0; i < n; i++) w[i] = over(w[i]*1024+sum/2, sum);
}
static void limit(SecWork *t, unsigned n);
/* the samples of the piece, as large as they fit, turned to the exact pitch: within 35 Hz, where 80 ms windows hold most energy */
static unsigned load(Second *s, SecWork *t, uint32_t from, uint32_t to, unsigned *tone) {
    unsigned n = to-from, top = 1, best = 0;
    uint16_t w[16];
    uint64_t most = 0;
    if (n > SEC_SPAN) n = SEC_SPAN;
    for (unsigned i = 0; i < n; i++) for (unsigned k = 0; k < 2; k++) { int v = sec_at(s, from+i)[k]; top |= v < 0 ? -v : v; }
    int up = __builtin_clz(top)-19;                          /* largest below 8192 */
    for (unsigned i = 0; i < n; i++) for (unsigned k = 0; k < 2; k++) { int v = sec_at(s, from+i)[k]; t->work[i][k] = up >= 0 ? v*(1 << up) : v >> -up; }
    limit(t, n);
    window_of(w, 16);
    /* The tone rarely moves: the two steps on each side of the last one first, the rest only if the best is not within. */
    int last = s->tone ? s->tone-1 : -9;
    for (int near = s->tone != 0; near >= 0; near--) {
    for (unsigned f = 0; f < 15; f++) {
        if (((unsigned)((int)f-last+2) <= 4) != near) continue;
        uint32_t turn = (uint32_t)(((int)f-7)*-107374182);   /* 5 Hz */
        uint64_t sum = 0;
        int c[16], d[16];
        for (unsigned j = 0; j < 16; j++) { c[j] = wave((turn*j >> 24)+64)*w[j]; d[j] = wave(turn*j >> 24)*w[j]; }
        for (unsigned i = 0; i+16 <= n; i += 8) {
            int64_t a = 0, b = 0;
            for (unsigned j = 0; j < 16; j++) { int x = t->work[i+j][0], y = t->work[i+j][1]; a += (int64_t)x*c[j]-(int64_t)y*d[j]; b += (int64_t)x*d[j]+(int64_t)y*c[j]; }
            int32_t x = a >> 18, y = b >> 18;
            uint64_t p = (uint32_t)(x*x)+(uint32_t)(y*y);
            sum += p*p >> 8;                /* squares again: a tone that comes and goes */
        }
        if (sum > most) most = sum, best = f;
    }
        if (near && (unsigned)((int)best-last+1) <= 2) break;
    }
    *tone = best+1;
    if (best != 7) {
        uint32_t turn = (uint32_t)(((int)best-7)*-107374182), p = 0;
        for (unsigned i = 0; i < n; i++, p += turn) {
            int c = wave((p >> 24)+64), d = wave(p >> 24), x = t->work[i][0], y = t->work[i][1];
            t->work[i][0] = (x*c-y*d) >> 8; t->work[i][1] = (x*d+y*c) >> 8;
        }
    }
    return n;
}
static unsigned code(unsigned v) { unsigned e = v < 64 ? 0 : 26-__builtin_clz(v); return e*32+(v >> e); }
static unsigned value(unsigned c) { unsigned e = c < 64 ? 0 : (c >> 5)-1; return ((c-e*32) << e)+(e ? 1u << (e-1) : 0); }
static unsigned nth(const uint16_t *bin, unsigned rank) {
    unsigned c = 0, sum = 0;
    while (c < SEC_BINS-1 && (sum += bin[c]) <= rank) c++;
    return value(c);
}
/* Static: no 5 ms sample stays stronger than nine of ten in the piece are. */
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void limit(SecWork *t, unsigned n) {
    for (unsigned i = 0; i < SEC_BINS; i++) t->bin[0][i] = 0;
    for (unsigned i = 0; i < n; i++) {
        int x = t->work[i][0], y = t->work[i][1];
        t->level[i] = root((uint32_t)(x*x)+(uint32_t)(y*y));
        t->bin[0][code(t->level[i])]++;
    }
    unsigned top = nth(t->bin[0], n*230 >> 8);
    for (unsigned i = 0; i < n; i++) if (t->level[i] > top) for (unsigned k = 0; k < 2; k++) {
        int v = t->work[i][k], a = over((v < 0 ? -v : v)*top, t->level[i]);
        t->work[i][k] = v < 0 ? -a : a;
    }
}
/* level below which share/256 of the samples within reach lie, every 20 samples */
static void slide(const SecWork *t, uint16_t *out, unsigned n, unsigned reach, unsigned share, uint16_t *bin) {
    unsigned a = 0, b = 0, c = 0, below = 0;   /* c: where the wanted sample lies; below: the samples under bin c */
    for (unsigned i = 0; i < SEC_BINS; i++) bin[i] = 0;
    for (unsigned g = 0; g*20 < n+20; g++) {
        unsigned k = g*20, to = k+reach < n ? k+reach : n, from = k > reach ? k-reach : 0;
        while (b < to) { unsigned x = code(t->level[b++]); bin[x]++; below += x < c; }
        while (a < from && a < b) { unsigned x = code(t->level[a++]); bin[x]--; below -= x < c; }
        unsigned rank = (b-a-1)*share >> 8;    /* as nth(), but from where it was */
        while (below > rank) below -= bin[--c];
        while (c < SEC_BINS-1 && below+bin[c] <= rank) below += bin[c++];
        out[g] = value(c);
    }
}
/* The tone's level on the grid of hi[] (a step: 100 ms): its peak, falling with a time of 0.5 s, from both sides. */
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void peaks(SecWork *t, unsigned n) {
    unsigned steps = n/20+2, f = 0;
    for (unsigned g = 0; g < steps; g++) {
        unsigned from = g ? g*20-10 : 0, to = g*20+10 < n ? g*20+10 : n, top = from < n ? 0 : t->level[n-1];
        for (unsigned i = from; i < to; i++) if (t->level[i] > top) top = t->level[i];
        t->bin[1][g] = top;
        f = f*FALL >> 8;
        if (top > f) f = top;
        t->hi[g] = f;
    }
    f = 0;
    for (unsigned g = steps; g--; ) {
        f = f*FALL >> 8;
        if (t->bin[1][g] > f) f = t->bin[1][g];
        t->hi[g] = (t->hi[g]+f) >> 1;
    }
}
/* marks for a dot length (1/16 sample) into edge[] */
static void marks(Second *s, SecWork *t, unsigned n, unsigned dot) {
    unsigned taps = over(dot*WIDTH+80, 160), left, noise, most, up = 0, m = 0;     /* 0.9 dot */
    uint16_t w[18], *e = t->edge;
    if (taps < 4) taps = 4;
    if (taps > 18) taps = 18;
    window_of(w, taps);
    left = (taps-1)/2;
    for (unsigned i = 0; i < n; i++) {
        int a = 0, b = 0;
        unsigned at = i+left, j = at >= n ? at-n+1 : 0, end = at+1 < taps ? at+1 : taps;
        const int16_t *z = t->work[at-j];
        for (; j < end; j++, z -= 2) { a += z[0]*w[j]; b += z[1]*w[j]; }
        a >>= 8; b >>= 8;
        t->level[i] = root((uint32_t)(a*a)+(uint32_t)(b*b));
    }
    unsigned reach = dot*9 >> 4;            /* nine dots to both sides */
    if (reach < 120) reach = 120;
    slide(t, t->lo, n, 4*reach, 51, t->bin[1]);
    peaks(t, n);
    for (unsigned i = 0; i < SEC_BINS; i++) t->bin[0][i] = 0;
    for (unsigned i = 0; i < n; i++) t->bin[0][code(t->level[i])]++;
    noise = nth(t->bin[0], n*38 >> 8);
    if (!noise) noise = 1;
    for (unsigned g = 0; g*20 < n+20; g++) if (t->hi[g] < noise*16/5) t->hi[g] = noise*16/5 > 65535 ? 65535 : noise*16/5;
    most = noise*NOISE >> 8;
    unsigned rise = RISE;
again:
    m = 0, up = 0;
    for (unsigned i = 0, g = 0, r = 0; i <= n; i++) {
        unsigned on = 0;
        if (i < n) {
            unsigned hi = (t->hi[g]*(20-r)+t->hi[g+1]*r)*13 >> 8, lo = (t->lo[g]*(20-r)+t->lo[g+1]*r)*13 >> 8, lim;    /* 20*13 = 260: both alike */
            lim = lo+(hi > lo ? (hi-lo)*rise >> 8 : 0);
            if (hi*SHARE >> 8 > lim) lim = hi*SHARE >> 8;
            on = t->level[i] > (lim*252 >> 8) && t->level[i] > most;
            if (++r == 20) r = 0, g++;
        }
        if (on != up) { if (m < SEC_EDGES) e[m++] = i; up = on; }
    }
    m &= ~1u;
    /* specks and holes join their neighbours, shortest first */
    for (unsigned len = 1; m > 2 && len*4096 < dot*SPECK; len++) {
        unsigned to = 1;
        for (unsigned i = 1; i < m; i++) if (to && (unsigned)(e[i]-e[to-1]) == len && !(m-i == 1 && to == 1)) to--; else e[to++] = e[i];
        m = to;
    }
    /* Short marks clearly longer than short gaps: a heavy hand, or the limit too low. Once more, higher. */
    if (rise == RISE && m >= 16) {
        unsigned sum[2] = {0, 0}, count[2] = {0, 0};
        for (unsigned i = 0; i+1 < m; i++) {
            unsigned len = e[i+1]-e[i];
            if (len*16 < 2*dot) sum[i & 1] += len, count[i & 1]++;
        }
        if (count[0] && count[1] && sum[0]*count[1]*256 > sum[1]*count[0]*HEAVY) { rise = RISE_HEAVY; goto again; }
    }
    /* a mark stands out of the noise by itself, and not alone */
    unsigned k = 0;
    for (unsigned i = 0; i < m; i += 2) {
        unsigned top = 0;
        for (unsigned j = e[i]; j < e[i+1]; j++) if (t->level[j] > top) top = t->level[j];
        if (top*256u > noise*FLOOR) e[k] = e[i], e[k+1] = e[i+1], k += 2;
    }
    m = k; k = 0;
    unsigned lim = dot*ALONE >> 4, before = 0;
    for (unsigned i = 0; i < m; i += 2) {
        unsigned a = e[i], b = e[i+1];
        if ((i && a-before < lim) || (i+2 < m && (unsigned)(e[i+2]-b) < lim)) e[k] = a, e[k+1] = b, k += 2;
        before = b;
    }
    s->edges = k;
}
static int lg(unsigned v) {                 /* 256 log2 */
    int k = 31-__builtin_clz(v), m = k > 8 ? (v >> (k-8)) & 255 : (v << (8-k)) & 255;
    return k*256+m+(m*(256-m)*89 >> 16);
}
/* mean squared distance of marks and gaps from one and three dots, in octaves, limited */
static unsigned misfit(const uint16_t *e, unsigned n, unsigned dot) {
    unsigned sum = 0;
    int d = lg(dot);
    for (unsigned i = 0; i+1 < n; i++) {
        unsigned v = e[i+1]-e[i];
        int a = lg(v*16)-d, b = a-406, q = a*a < b*b ? a*a : b*b;
        if (q > 39322) q = 39322;
        if ((i & 1) && v*16 > 5*dot && q > 6554) q = 6554;
        sum += q;
    }
    return over(sum, n-1);
}
/* Word by word: those whose marks fit the speed within limit stay; shorts: what a word too short to judge gets. */
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static unsigned by_word(Second *s, SecWork *t, unsigned dot, unsigned limit, int shorts) {
    uint16_t *e = t->edge;
    unsigned out = 0;
    for (unsigned i = 0, j, k; i < s->edges; i = j+1) {
        for (j = i+1; j+1 < s->edges && (unsigned)(e[j+1]-e[j])*16 <= 5*dot; j += 2) {}
        k = j-i+1;
        if (k >= SEC_WORD ? misfit(e+i, k, dot) <= limit : shorts) { for (unsigned u = 0; u < k; ++u) e[out+u] = e[i+u]; out += k; }
    }
    return s->edges = out;
}
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
unsigned sec_read(Second *s, SecWork *t, uint32_t from, uint32_t to, unsigned fixed, unsigned hint, unsigned low, unsigned high, unsigned fit, unsigned drop, unsigned rescue) {
    static const uint8_t start[] = { 51, 64, 80, 101, 128, 160, 202 };     /* 1/16 of 10 ms */
    unsigned tone, n = load(s, t, from, to, &tone), best = 65535, dot = 0;
    s->edges = 0; s->fit = 65535;
    if (n < 40) return 0;
    if (hint < low || hint > high) hint = 0;
    /* The speed of the text before first; the others only if that does not fit. */
    if (!fixed) for (int near = hint != 0; near >= 0; near--) {
        for (unsigned i = 0; i < sizeof start; i++) {
            if (start[i]*5 < low*2 || start[i]*8 > high*5) continue;     /* no speed of this step is allowed */
            if (near != (hint && start[i]*16 <= hint*10 && hint*10 < start[i]*26)) continue;
            marks(s, t, n, start[i]*2);
            if (s->edges < 16) continue;
            for (unsigned k = 16; k < 26; k++) {
                unsigned d = over(start[i]*k, 10), v;
                if (d < low || d > high) continue;
                v = misfit(t->edge, s->edges, d);
                if (v < best) best = v, dot = d;
            }
        }
        if (best <= SEC_FIT_NORMAL) break;
    }
    if (!dot) {                             /* too short to find the speed: that of the text before */
        dot = fixed ? fixed : hint;
        if (!dot) return 0;
        marks(s, t, n, dot);
        if (s->edges < 4) return s->edges = 0;
        best = misfit(t->edge, s->edges, dot);
    }
    s->fit = best;
    s->dot = dot;
    if (best > (fixed ? 2*SEC_FIT : fit)) {
        /* The piece as a whole has no rhythm: noise beside it, or another hand. A word of it may still have one. */
        if (fixed || best > rescue) return s->edges = 0;
        marks(s, t, n, dot);
        unsigned kept = by_word(s, t, dot, fit, 0);
        if (kept) s->tone = tone;
        return kept;
    }
    marks(s, t, n, dot);
    s->tone = tone;
    return drop && !fixed ? by_word(s, t, dot, drop, 1) : s->edges;
}
