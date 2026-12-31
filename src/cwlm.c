#include "cwlm.h"
#include "cwlm_par.h"
#include "prosign.h"
enum { NAT = 16, NONE = 60000 };
#define X(nats) ((int)((nats)*NAT+.5))
static const char *entry(const Fix *f, unsigned at) { return f->pool + at + 1; }
static unsigned bits(const Fix *f, unsigned at) { return (uint8_t)f->pool[at-1] | (uint8_t)f->pool[at] << 8; }
static int equal(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
void lm_reset(Lm *m) {
    m->bias = 0; m->dash = 48;
    m->letter = 48; m->blank = 112; m->hand = 6; m->rest = 9; m->n = m->ctx0 = 0;
    for (unsigned i = 0; i < LM_CALLS; i++) m->extra[i][0] = 0;
}
void lm_words(Lm *m, const Fix *f) { m->f = f; lm_reset(m); }

static unsigned dv(unsigned a, unsigned b) {                 /* a / b without a library */
    unsigned q = 0;
    if (!b) return 0;
    for (int k = __builtin_clz(b); k >= 0; k--) if (a >> k >= b) a -= b << k, q |= 1u << k;
    return q;
}
/* 32 * log2(x), x >= 1 */
static int lg(unsigned x) {
    static const uint8_t t[17] = {0,3,5,8,10,13,15,17,19,21,22,24,26,28,29,31,32};
    int e = 0;
    while (x >= 512) x >>= 1, e += 32;
    unsigned v = x << 4;
    while (v >= 32*1) { if (v < 32) break; v >>= 1; e += 32; }
    /* v in 16..31: recompute with the bits that were lost */
    unsigned s = e/32;
    unsigned full = x << 4 >> (s > 9 ? 9 : 0);
    (void)full;
    return e + t[v - 16];
}
typedef struct { int16_t mid; uint8_t slope, base; } Shape;  /* cost = (lg-mid)^2 * slope / 256 + base */
static unsigned shaped(int x, Shape s, unsigned cap) {
    int d = x - s.mid;
    unsigned c = ((unsigned)(d*d) * s.slope >> 8) + s.base;
    return c > cap ? cap : c;
}
/* spread: sigma^2 in (1/32 octave)^2 of the hand, plus the 10 ms ticks */
static Shape shape(unsigned ticks16, unsigned hand) {
    Shape s;
    unsigned v = hand*hand, q = 0;
    /* tick error .55 -> .55/t *46 in 1/32 octaves: (25*16/t16)^2 */
    for (unsigned r = 400; r >= ticks16 && ticks16; r -= ticks16) q++;
    v += q*q + q;
    s.mid = lg(ticks16);
    unsigned k = 0;                                         /* slope = 256*16/(2 v) */
    for (unsigned r = 2048; r >= v; r -= v) k++;
    s.slope = k > 255 ? 255 : k ? k : 1;
    s.base = 0;
    for (unsigned r = v; r > 64; r = r*10/16) s.base += 4;    /* ln sigma */
    return s;
}

static const char tree[128] = {
    [63]='0',[47]='1',[39]='2',[35]='3',[33]='4',[32]='5',[48]='6',[56]='7',[60]='8',[62]='9',[5]='A',[24]='B',[26]='C',[12]='D',
    [2]='E',[18]='F',[14]='G',[16]='H',[4]='I',[23]='J',[13]='K',[20]='L',[7]='M',[6]='N',[15]='O',[22]='P',[29]='Q',[10]='R',
    [8]='S',[3]='T',[9]='U',[17]='V',[11]='W',[25]='X',[27]='Y',[28]='Z',[85]='.',[115]=',',[76]='?',[50]='/',[49]='=', PROSIGN_TABLE};

typedef struct { Shape dot, dash, in, letter, blank; } Fist;


/* where the sender may continue after mark e, and the length of that pause: a speck inside a pause can be ignored */
static unsigned pauses(const Lm *m, unsigned e, uint8_t next[2], uint16_t len[2], uint8_t cost[2]) {
    next[0] = e + 1; len[0] = m->beat[e].gap; cost[0] = 0;
    if (e + 2 <= m->n && e + 1 < m->n && m->beat[e+1].mark*32u <= m->unit[e+1]) {
        next[1] = e + 2; len[1] = m->beat[e].gap + m->beat[e+1].mark + m->beat[e+1].gap; cost[1] = SKIP;
        return 2;
    }
    return 1;
}
static void add_hyp(Lm *m, unsigned i, char ch, unsigned end, unsigned cost) {
    unsigned own = OWN + (m->hand + m->rest < STEADYSUM ? (STEADYSUM - m->hand - m->rest) * STEADY : 0);
    if (m->beat[i].ch != ch || (end + 1 < m->n && !m->beat[end+1].ch)) cost += own;
    else for (unsigned k = i + 1; k <= end; k++) if (m->beat[k].ch) { cost += own; break; }
    Hyp *h = m->hyp[i];
    unsigned n = m->hyps[i], k;
    for (k = 0; k < n; k++) if (h[k].ch == ch && h[k].end == end) { if (cost < h[k].cost) h[k].cost = cost; return; }
    if (n == LM_HYPS) {
        for (n = 0, k = 1; k < LM_HYPS; k++) if (h[k].cost > h[n].cost) n = k;
        if (h[n].cost <= cost) return;
    } else m->hyps[i]++;
    h[n].cost = cost; h[n].ch = ch; h[n].end = end;
}
static int rel(const Lm *m, unsigned i, unsigned ticks, int gap) {  /* lg of a length in 1/16 dots */
    int t = ticks*16 + (gap ? m->bias : -m->bias);
    return lg(t < 8 ? 8 : t) + 128 - lg(m->unit[i]);
}
static void letters_from(Lm *m, const Fist *f, unsigned first) {
    unsigned todo = 1;                                       /* lo: decoder's pattern so far, depth: broken marks joined */
    m->todo[0].lo = 1; m->todo[0].cost = 0; m->todo[0].pos = first; m->todo[0].depth = 0;
    while (todo) {
        unsigned i = m->todo[--todo].pos, node = m->todo[todo].lo, cost = m->todo[todo].cost, joins = m->todo[todo].depth;
        for (unsigned span = 1; span <= 2; span++) {
            unsigned e = i, len = m->beat[i].mark, c = cost;
            if (span == 2) {                                 /* one mark broken by a dropout */
                if (joins || i + 1 >= m->n || m->beat[i].gap*20u > m->unit[i]) break;
                len += m->beat[i].gap + m->beat[i+1].mark; e = i + 1; c += JOIN; joins = 1;
            }
            int x = rel(m, i, len, 0);
            for (unsigned dash = 0; dash < 2; dash++) {
                unsigned c2 = c + shaped(x, dash ? f->dash : f->dot, CAP), nd = node*2 + dash;
                if ((nd >= 128 && nd != BITS_BK) || c2 > X(14)) continue;
                char ch = nd >= 128 ? '#' : tree[nd];
                if (ch) add_hyp(m, first, ch, e, c2);
                if (nd >= 64 && nd != BITS_BK/2) continue;
                uint8_t nx[2], pc[2]; uint16_t pl[2];
                unsigned k = pauses(m, e, nx, pl, pc);
                for (unsigned q = 0; q < k; q++)
                    if (nx[q] < m->n) {
                        unsigned c3 = c2 + pc[q] + shaped(rel(m, e, pl[q], 1), f->in, CAP);
                        if (c3 > X(14) || todo == LM_TODO) continue;
                        m->todo[todo].lo = nd; m->todo[todo].cost = c3; m->todo[todo].pos = nx[q]; m->todo[todo++].depth = joins;
                    }
            }
        }
    }
}
static unsigned gap_cost(const Lm *m, const Fist *f, unsigned e, unsigned len, int word) {
    int x = rel(m, e, len, 1);
    if (word) return x >= f->blank.mid ? f->blank.base : shaped(x, f->blank, GLUECAP);
    return shaped(x, f->letter, x > f->letter.mid ? HESCAP : LONGCAP);
}

/* ---- what is likely: costs in 1/16 nat ---- */
static unsigned word_cost(unsigned c, unsigned ctx, unsigned len, unsigned *next) {
    unsigned b = NONE, t;
    *next = C_NONE;
#define TRY(bit, v, nx) if (c & (bit) && (t = (v)) < b) b = t, *next = nx
    if (!(c & ~(P_NEVER|P_RARE|P_OK))) return NONE;
    TRY(W_STRONG, STRONG, C_NONE);
    TRY(W_STOP, STOP, ctx == C_NAME || ctx == C_QTH || ctx == C_RST || ctx == C_WX || ctx == C_RIG || ctx == C_ANT || ctx == C_NUM ? ctx : C_NONE);
    TRY(W_HAM, HAM, C_NONE);
    TRY(W_ENGLISH, ENGLISH, ctx == C_WX ? C_WX : C_NONE);
    TRY(W_NAME, ctx == C_NAME ? NAME1 : NAME0, C_NAME);
    TRY(W_PLACE, ctx == C_QTH ? PLACE1 : PLACE0, C_QTH);
    TRY(W_JARGON, HAM, C_NONE);
    TRY(W_CALL, ctx == C_CALL ? X(3.5) : X(7), C_CALL);
    TRY(W_WX, ctx == C_WX ? WX1 : WX0, C_WX);
    TRY(W_RIG, ctx == C_RIG ? WX1 : WX0, C_RIG);
    TRY(W_ANT, ctx == C_ANT ? WX1 : WX0, C_ANT);
#undef TRY
    if (len == 1) b += ONE;
    if (len == 2) b += TWO;
    return b;
}
static unsigned keyword(const char *w, unsigned ctx, unsigned next) {  /* what follows this word */
    static const struct { char w[8]; uint8_t c; } k[] = {{"DE", C_CALL}, {"CQ", C_CALL}, {"DX", C_CALL}, {"TEST", C_CALL}, {"POTA", C_CALL}, {"QRZ", C_CALL},
        {"NAME", C_NAME}, {"OP", C_NAME}, {"DR", C_NAME}, {"OM", C_NAME}, {"QTH", C_QTH}, {"LOC", C_QTH}, {"LOCATOR", C_QTH}, {"GRID", C_QTH}, {"QRA", C_QTH}, {"RST", C_RST}, {"UR", C_RST}, {"RIG", C_RIG}, {"TRX", C_RIG},
        {"ANT", C_ANT}, {"WX", C_WX}, {"TEMP", C_NUM}, {"MINUS", C_NUM}, {"PWR", C_NUM}, {"AGE", C_NUM}, {"UP", C_NUM}, {"SINCE", C_NUM}, {"FROM", C_NUM}, {"IS", 100}, {"HR", 100}, {"HERE", 100}, {"NR", 100}, {"NEAR", 100}, {"IN", 100}};
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) if (equal(w, k[i].w)) return k[i].c == 100 ? ctx : k[i].c;
    return next;
}

static void relax(Lm *m, unsigned at, unsigned state, unsigned cost, unsigned from, unsigned fs, char ch, unsigned end) {
    Cell *c = &m->cell[at][state];
    if (cost >= c->cost) return;
    c->cost = cost; c->from = from; c->state = fs; c->ch = ch; c->end = end;
    if (state < CTX) m->word[at][state] = 0;
}
typedef struct { Lm *m; const Fist *f; unsigned start; } Look;
/* WORK + ING; NAME + , */
enum { ENDINGS = 6, TAILS = 9 };
static const char tails[TAILS][4] = {"S", "ED", "ING", "ER", "LY", "D", ",", "?", "."};
#ifndef COMMA
#define COMMA X(2.5)
#endif
#ifndef PUNCT
#define PUNCT X(4)
#endif
static void ending(Look *l, unsigned id, unsigned depth, unsigned pos, unsigned cost, unsigned at) {
    const char *w = tails[id] + depth;
    Lm *m = l->m;
    if (pos >= m->n) return;
    for (unsigned h = 0; h < m->hyps[pos]; h++) {
        const Hyp *y = &m->hyp[pos][h];
        if (y->ch != *w) continue;
        uint8_t nx[2], pc[2]; uint16_t pl[2];
        unsigned k = pauses(m, y->end, nx, pl, pc);
        for (unsigned q = 0; q < k; q++)
            if (w[1]) { if (nx[q] < m->n) ending(l, id, depth + 1, nx[q], cost + y->cost + pc[q] + gap_cost(m, l->f, y->end, pl[q], 0), at); }
            else {
                unsigned g = nx[q] >= m->n ? 0 : gap_cost(m, l->f, y->end, pl[q], 1);
                for (unsigned x = 0; x < CTX; x++) {
                    unsigned d = m->cell[l->start][x].cost, nxt = x == C_WX ? C_WX : C_NONE;
                    if (d >= NONE) continue;
                    d += cost + y->cost + pc[q] + g + (id < ENDINGS ? TAIL : PUNCT);
                    if (d < m->cell[nx[q]][nxt].cost) { relax(m, nx[q], nxt, d, l->start, x, 2 + id, y->end); m->word[nx[q]][nxt] = at; }
                }
            }
    }
}
static int char_at(const Lm *m, unsigned k, unsigned d) { return (uint8_t)entry(m->f, m->f->index[k])[d]; }
static void look(Look *l) {
    Lm *m = l->m;
    unsigned todo = 1;
    m->todo[0].lo = 0; m->todo[0].hi = m->f->words; m->todo[0].cost = 0; m->todo[0].pos = l->start; m->todo[0].depth = 0;
    while (todo) {
        unsigned lo = m->todo[--todo].lo, hi = m->todo[todo].hi, depth = m->todo[todo].depth, pos = m->todo[todo].pos, cost = m->todo[todo].cost;
        unsigned spare = m->free[pos] - m->free[l->start] + X(6) + X(2.6)*(depth + 1);
        if (cost > spare) continue;
        for (unsigned h = 0; h < m->hyps[pos]; h++) {
            const Hyp *y = &m->hyp[pos][h];
            unsigned c = cost + y->cost, a = lo, b = hi, ch = (uint8_t)y->ch;
            if (c > spare + X(3)) continue;
            while (a < b) { unsigned q = (a + b) / 2; if (char_at(m, q, depth) < (int)ch) a = q + 1; else b = q; }
            unsigned first = a;
            for (b = hi; a < b; ) { unsigned q = (a + b) / 2; if (char_at(m, q, depth) <= (int)ch) a = q + 1; else b = q; }
            if (first == a) continue;
            uint8_t nx[2], pc[2]; uint16_t pl[2];
            unsigned k = pauses(m, y->end, nx, pl, pc);
            for (unsigned q = 0; q < k; q++) {
                int whole = !char_at(m, first, depth + 1);
                if (whole) {
                    unsigned at = m->f->index[first], cl = bits(m->f, at), g = nx[q] >= m->n ? 0 : gap_cost(m, l->f, y->end, pl[q], 1);
                    for (unsigned x = 0; x < CTX; x++) {
                        unsigned d = m->cell[l->start][x].cost, nxt;
                        if (d >= NONE) continue;
                        d += word_cost(cl, x, depth + 1, &nxt) + c + pc[q] + g;
                        nxt = keyword(entry(m->f, at), x, nxt);
                        if (d < m->cell[nx[q]][nxt].cost) { relax(m, nx[q], nxt, d, l->start, x, 1, y->end); m->word[nx[q]][nxt] = at; }
                    }
                }
                if (nx[q] >= m->n || depth >= 15) continue;
                unsigned c2 = c + pc[q] + gap_cost(m, l->f, y->end, pl[q], 0);
                if (whole && depth >= 2 && bits(m->f, m->f->index[first]) & (W_ENGLISH|W_HAM|W_STOP))
                    for (unsigned t = 0; t < ENDINGS; t++) ending(l, t, 0, nx[q], c2, m->f->index[first]);
                if (whole) for (unsigned t = ENDINGS; t < TAILS; t++) ending(l, t, 0, nx[q], c2 + word_cost(bits(m->f, m->f->index[first]), C_NONE, depth + 1, &(unsigned){0}), m->f->index[first]);
                if (todo < LM_TODO) {
                    m->todo[todo].lo = first; m->todo[todo].hi = a; m->todo[todo].cost = c2; m->todo[todo].pos = nx[q];
                    m->todo[todo++].depth = depth + 1;
                }
            }
        }
    }
}
/* a call sign or name already known here */
static void known(Look *l, unsigned id) {
    Lm *m = l->m;
    const char *w = m->extra[id];
    unsigned todo = 1, cx = m->extra_ctx[id];
    m->todo[0].cost = 0; m->todo[0].pos = l->start; m->todo[0].depth = 0;
    while (todo) {
        unsigned depth = m->todo[--todo].depth, pos = m->todo[todo].pos, cost = m->todo[todo].cost;
        for (unsigned h = 0; h < m->hyps[pos]; h++) {
            const Hyp *y = &m->hyp[pos][h];
            if (y->ch != w[depth]) continue;
            uint8_t nx[2], pc[2]; uint16_t pl[2];
            unsigned k = pauses(m, y->end, nx, pl, pc);
            for (unsigned q = 0; q < k; q++) {
                unsigned c = cost + y->cost + pc[q];
                if (w[depth+1]) {
                    if (nx[q] >= m->n || todo == LM_TODO) continue;
                    c += gap_cost(m, l->f, y->end, pl[q], 0);
                    if (c > X(40)) continue;
                    m->todo[todo].cost = c; m->todo[todo].pos = nx[q]; m->todo[todo++].depth = depth + 1;
                    continue;
                }
                c += (nx[q] >= m->n ? 0 : gap_cost(m, l->f, y->end, pl[q], 1)) + m->extra_cost[id];
                for (unsigned x = 0; x < CTX; x++) {
                    unsigned d = m->cell[l->start][x].cost + c + (x == cx ? 0 : X(1.5));
                    if (m->cell[l->start][x].cost < NONE && d < m->cell[nx[q]][cx].cost) {
                        relax(m, nx[q], cx, d, l->start, x, 1, y->end);
                        m->word[nx[q]][cx] = 60000 + id;
                    }
                }
            }
        }
    }
}

/* ---- spelled words: letters, call signs, numbers, locators ---- */
static int isa(char c) { return c >= 'A' && c <= 'Z'; }
static int isd(char c) { return c >= '0' && c <= '9'; }
static unsigned enter(unsigned s, unsigned x, char ch) {     /* cost of beginning such a word with this character */
    if (prosign(ch)) return s == S_WORD ? PROSIGN : NONE;
    if (s == S_WORD) return !isa(ch) && ch != '=' && ch != '?' && ch != '/' ? NONE : ch == '=' ? X(3) : ch == '?' ? X(6) :
        x == C_NAME || x == C_QTH || x == C_RIG ? FREE1 : FREE0;
    if (s == S_K1 || s == S_K3) return (x == C_CALL ? CALL1 : CALL0) + (s == S_K1 ? 0 : X(2));
    if (s == S_N1) return x == C_RST || x == C_NUM ? NUM1 : NUM0;
    if (s == S_L1) return ch < 'A' || ch > 'R' ? NONE : x == C_QTH ? X(4.5) : X(8.5);
    return NONE;
}
static unsigned go(unsigned s, char ch, unsigned *cost) {    /* next state, 0: impossible */
    static const uint8_t lw[26] = {42,66,60,52,34,64,63,54,42,90,72,50,59,43,41,63,96,45,44,38,57,76,62,85,62,90};  /* English letters */
    int a = isa(ch), d = isd(ch);
    *cost = a ? CLET : X(2.3);
    switch (s) {
    case S_WORD: *cost = a ? lw[ch-'A'] + LET : d ? X(3) : ch == ',' ? COMMA : X(5); return ch == '=' || prosign(ch) ? 0 : S_WORD;
    case S_K1: return a ? S_K2 : d ? S_K4 : 0;
    case S_K2: return d ? S_K4 : 0;
    case S_K3: return a ? S_K2 : 0;
    case S_K4: *cost = a ? CLET : X(4.5); return a ? S_S1 : d ? S_K4 : 0;
    case S_S1: *cost += a ? 0 : X(2.5); return a ? S_S2 : ch == '/' ? S_SL : 0;
    case S_S2: *cost += a ? 0 : X(2.5); return a ? S_S3 : ch == '/' ? S_SL : 0;
    case S_S3: *cost = X(6); return a ? S_S4 : ch == '/' ? S_SL : 0;
    case S_SL: *cost = ch == 'P' ? X(.7) : ch == 'M' || ch == 'Q' ? X(1.5) : X(4); return a || d ? S_SX : 0;
    case S_SX: *cost = X(3); return a || d ? S_SX : 0;
    case S_N1: case S_N2: *cost = ch == 'N' ? X(2) : d ? DIG : X(2.6);
        return d || ch == 'N' ? S_N2 : ch == 'W' || ch == 'M' || ch == 'C' || ch == 'F' || ch == '/' ? S_NU : 0;
    case S_L1: *cost = X(2.8); return a && ch <= 'R' ? S_L2 : 0;
    case S_L2: return d ? S_L3 : 0;
    case S_L3: return d ? S_L4 : 0;
    case S_L4: return a && ch <= 'X' ? S_L5 : 0;
    case S_L5: return a && ch <= 'X' ? S_L6 : 0;
    }
    return 0;
}
static int final(unsigned s) { return s == S_WORD || (s >= S_S1 && s <= S_S4) || s == S_SX || s == S_N1 || s == S_N2 || s == S_NU || s == S_L4 || s == S_L6; }
/* Words run together can be as long as the window: the letters stand in todo[], which is not in use then. */
static char *spelled(Lm *m, unsigned at, unsigned s, unsigned *start, unsigned *ctx, unsigned *len, unsigned *half) {
    _Static_assert(sizeof m->todo >= 2*(LM_MARKS+3), "room for the letters and their places");
    unsigned n = LM_MARKS + 1, i;
    char *r = (char *)m->todo;
    uint8_t *p = (uint8_t *)r + LM_MARKS + 3;
    r[n] = 0;
    for (;;) {
        const Cell *c = &m->cell[at][s];
        r[--n] = c->ch; p[n] = c->from;
        at = c->from; s = c->state;
        if (s < CTX) break;
    }
    *start = at; *ctx = s;
    i = LM_MARKS + 1 - n;
    *len = i;
    *half = p[n + i/2];
    return r + n;
}
static unsigned spelled_ctx(const Lm *m, unsigned at, unsigned s) {
    while (s >= CTX) { const Cell *c = &m->cell[at][s]; at = c->from; s = c->state; }
    return s == C_NAME || s == C_QTH || s == C_RIG || s == C_ANT ? s : C_NONE;
}
static void spell(Lm *m, const Fist *f, unsigned i) {
    static const uint8_t begin[] = {S_WORD, S_K1, S_K3, S_N1, S_L1};
    for (unsigned h = 0; h < m->hyps[i]; h++) {
        const Hyp *y = &m->hyp[i][h];
        uint8_t nx[2], pc[2]; uint16_t pl[2];
        unsigned k = pauses(m, y->end, nx, pl, pc);
        for (unsigned s = 0; s < STATES; s++) {
            unsigned c0 = m->cell[i][s].cost;
            if (c0 >= NONE) continue;
            for (unsigned b = 0; b < (s < CTX ? 5 : 1); b++) {
                unsigned to, c;
                if (s < CTX) {
                    to = begin[b];
                    if ((to == S_K1 && !isa(y->ch)) || ((to == S_K3 || to == S_N1) && !isd(y->ch))) continue;
                    c = enter(to, s, y->ch);
                    if (c >= NONE) continue;
                    if (to == S_WORD && isa(y->ch)) c += X(2.2);
                } else {
                    if (s == S_WORD && (m->cell[i][s].ch == '=' || m->cell[i][s].ch == ',' || m->cell[i][s].ch == '?' || prosign(m->cell[i][s].ch))) continue;
                    to = go(s, y->ch, &c);
                    if (!to) continue;
                }
                for (unsigned q = 0; q < k; q++) {
                    unsigned d = c0 + c + y->cost + pc[q];
                    if (final(to)) {
                        /* the cell of the last letter is kept at its end mark's next position; the word end shares it */
                        unsigned g = nx[q] >= m->n ? 0 : gap_cost(m, f, y->end, pl[q], 1), e = d + g;
                        unsigned nc = to == S_WORD ? (y->ch == '=' || y->ch == '?' || prosign(y->ch) ? C_NONE : spelled_ctx(m, i, s)) : to >= S_S1 && to <= S_SX ? C_CALL : to >= S_L1 ? C_QTH :
                                      s == C_RST || to == S_N2 ? C_RST : C_NONE;
                        if (to >= S_S1 && to <= S_SX) {      /* does this prefix exist? */
                            unsigned st, cx, n, half;        /* s is a state inside a call: letters stand before y */
                            char *w = spelled(m, i, s, &st, &cx, &n, &half);
                            w[n] = y->ch; w[n+1] = 0;
                            e += fix_prefix(m->f, w) == 1 ? X(7) : fix_prefix(m->f, w) == 2 ? X(2.5) : 0;
                        }
                        if (e < m->cell[nx[q]][nc].cost) { relax(m, nx[q], nc, e, i, s, y->ch, y->end); m->word[nx[q]][nc] = 0; }
                    }
                    if (nx[q] < m->n) {
                        unsigned e = d + gap_cost(m, f, y->end, pl[q], 0);
                        if (e < m->cell[nx[q]][to].cost) relax(m, nx[q], to, e, i, s, y->ch, y->end);
                    }
                }
            }
        }
    }
}

/* the decoder's own idea of a dot a few marks later, when it has settled */
static unsigned dot_at(const Lm *m, unsigned i) { return m->beat[i + 6 < m->n ? i + 6 : m->n - 1].dot; }
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void units(Lm *m) {                                   /* speed around each mark */
    unsigned ds = 0, dn = 0, gs = 0, gn = 0, hs = 0, hn = 0;
    for (unsigned i = 0; i < m->n; i++) {
        unsigned t = m->beat[i].mark, d = dot_at(m, i), g = m->beat[i].gap;
        if (t*2 >= d && t < 2*d) ds += t, dn++;
        if (t > 2*d && t <= 5*d) hs += t, hn++;
        if (i + 1 < m->n && g*2 + 2 >= d && g*8 < d*13) gs += g, gn++;
    }
    int dot = dv(ds*16, dn), gap = dv(gs*16, gn), lim = dot/3;
    if (dn >= 4 && gn >= 4) {
        int b = (dot - gap) / 2;
        m->bias = b > lim ? lim : b < -lim ? -lim : b;
        if (hn >= 3) {
            unsigned q = dv((dv(hs*16, hn) - m->bias) * 16, dot - m->bias);
            m->dash = q < 36 ? 36 : q > 72 ? 72 : q;
        }
    }
    for (unsigned i = 0; i < m->n; i++) {
        unsigned sum = 0, n = 0, k0 = i > 6 ? i - 6 : 0, k1 = i + 7 < m->n ? i + 7 : m->n;
        for (unsigned k = k0; k < k1; k++) {
            unsigned t = m->beat[k].mark, d = dot_at(m, k);
            if (t*2 < d || t > 5*d) continue;
            sum += t*16 - m->bias; n += t > 2*d ? m->dash : 16;
        }
        unsigned u = n >= 80 ? dv(sum*16, n) : dot_at(m, i) * 16u - m->bias;
        m->unit[i] = u < 16 ? 16 : u;
    }
    m->unit[m->n] = m->n ? m->unit[m->n-1] : 16;
}

static void token_out(Lm *m, const char *w, unsigned mark, unsigned ctx, unsigned word) {
    unsigned n = 0;
    while (w[n]) n++;
    if (m->tokens == LM_TOKENS || m->outs + n + 2 > 256) return;     /* at is a byte; line_trim() comes long before */
    if (m->outs) m->out[m->outs++] = ' ';
    m->token[m->tokens].at = m->outs; m->token[m->tokens].mark = mark; m->token[m->tokens].ctx = ctx; m->token[m->tokens].word = word;
    for (unsigned i = 0; i < n; i++) m->out[m->outs++] = w[i];
    m->token[m->tokens++].len = n;
}

// Noise: of the seven letters around this mark hardly one has more than a mark or two (E, T, I, and their like).
static int junk_at(const Lm *m, unsigned i) {
    unsigned a = i, b = i, back = 0, letters = 0;
    while (a && back < 3) back += m->beat[--a].ch != 0;
    while (b < m->n && letters < 7) { letters += m->beat[b].ch != 0; ++b; }
    while (b < m->n && !m->beat[b].ch) ++b;
    for (letters = 0, i = a; i < b; ++i) letters += m->beat[i].ch != 0;
    return letters >= 5 && 10*(b-a) <= 12*letters;
}

static void pass(Lm *m, int spaces_only) {
    Fist f;
    unsigned u = m->unit[m->n/2];
    f.dot = shape(u, m->hand + 2); f.dash = shape(u*m->dash/16, m->hand); f.in = shape(u, m->rest);
    f.letter = shape(u*m->letter/16, m->rest); f.blank = shape(u*m->blank/16, m->rest + BLANKADD);
    /* the shapes are compared in 1/16 dots */
    f.dot.mid = 128; f.dash.mid = lg(m->dash); f.in.mid = 128;
    f.letter.mid = lg(m->letter); f.blank.mid = lg(m->blank);
    for (unsigned i = 0; i <= m->n; i++) {
        m->free[i] = NONE;
        for (unsigned s = 0; s < STATES; s++) m->cell[i][s].cost = NONE;
    }
    m->free[0] = 0;
    m->cell[0][m->ctx0].cost = 0;
    for (unsigned i = 0; i < m->n; i++) {
        m->hyps[i] = 0;
        if (!spaces_only) letters_from(m, &f, i);
        else if (m->beat[i].ch) {
            unsigned e = i + 1;
            while (e < m->n && !m->beat[e].ch) e++;
            add_hyp(m, i, m->beat[i].ch, e - 1, 0);
        }
        for (unsigned h = 0; h < m->hyps[i] && m->free[i] < NONE; h++) {
            uint8_t nx[2], pc[2]; uint16_t pl[2];
            unsigned e = m->hyp[i][h].end, k = pauses(m, e, nx, pl, pc);
            for (unsigned q = 0; q < k; q++) {
                unsigned a = nx[q] >= m->n ? 0 : gap_cost(m, &f, e, pl[q], 0), b = nx[q] >= m->n ? 0 : gap_cost(m, &f, e, pl[q], 1);
                a = m->free[i] + m->hyp[i][h].cost + pc[q] + (a < b ? a : b);
                if (a < m->free[nx[q]]) m->free[nx[q]] = a;
            }
        }
    }
    for (unsigned i = 0; i < m->n; i++) {
        unsigned low = NONE;
        for (unsigned x = 0; x < CTX; x++) if (m->cell[i][x].cost < low) low = m->cell[i][x].cost;
        for (unsigned x = 0; x < STATES; x++) if (m->cell[i][x].cost > low + (x < CTX ? X(12) : X(30))) if (low < NONE) m->cell[i][x].cost = NONE;
        if (low < NONE && m->free[i] < NONE) {
            Look l = {m, &f, i};
            if (!junk_at(m, i))
            look(&l);
            for (unsigned k = 0; k < LM_CALLS; k++) if (m->extra[k][0]) known(&l, k);
        }
        spell(m, &f, i);
    }
}
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void trace(Lm *m) {
    unsigned at = m->n, s = 0, k = 0;
    struct { uint8_t at, s; } way[LM_TOKENS];
    for (unsigned x = 1; x < CTX; x++) if (m->cell[at][x].cost < m->cell[at][s].cost) s = x;
    m->outs = m->tokens = 0;
    if (m->cell[at][s].cost >= NONE) return;
    while (at && k < LM_TOKENS) {
        unsigned st, cx, n, half;
        way[k].at = at; way[k++].s = s;
        if (m->word[at][s]) { unsigned a = m->cell[at][s].from; s = m->cell[at][s].state; at = a; }
        else { spelled(m, at, s, &st, &cx, &n, &half); at = st; s = cx; }
    }
    while (k--) {
        unsigned st, cx, id = m->word[way[k].at][way[k].s];
        const Cell *c = &m->cell[way[k].at][way[k].s];
        if (id >= 60000) token_out(m, m->extra[id-60000], c->from, c->state, id);
        else if (id) {
            const char *a = entry(m->f, id), *b = c->ch > 1 ? tails[c->ch-2] : "";
            char whole[24];
            unsigned n = 0;
            while (*a) whole[n++] = *a++;
            while (*b) whole[n++] = *b++;
            whole[n] = 0;
            token_out(m, whole, c->from, c->state, id);
        }
        else {
            unsigned n, half, i = 0;
            char *w = spelled(m, way[k].at, way[k].s, &st, &cx, &n, &half);
            while (i < n/2 && w[i] == w[i+n/2]) i++;
            if (n >= 6 && !(n & 1) && i == n/2) {            /* a name sent twice: PEKKAPEKKA */
                w[n/2] = 0;
                token_out(m, w, st, cx, 0);
                token_out(m, w, half, cx, 0);
            } else token_out(m, w, st, cx, 0);
        }
    }
}
static unsigned root(unsigned v) { unsigned q = 0; while ((q+1)*(q+1) <= v) q++; return q; }
static unsigned off(int x, int mid) { int d = x - mid; d = d < 0 ? -d : d; return d > 40 ? 1600 : d*d; }
/* how far the marks and gaps are from the ideal ones */
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void steadiness(Lm *m) {
    unsigned a = 36*4, an = 4, b = 81*4, bn = 4, u = m->unit[m->n/2], q, t;
    int L = lg(m->letter), W = lg(m->blank);
    for (unsigned i = 0; i < m->n; i++) {
        int x = rel(m, i, m->beat[i].mark, 0), D = lg(m->dash);
        q = off(x, 128); t = off(x, D); a += q < t ? q : t; an++;
        if (i + 1 == m->n) break;
        x = rel(m, i, m->beat[i].gap, 1);
        q = off(x, 128); t = off(x, L); q = q < t ? q : t; t = x > W ? 0 : off(x, W); b += q < t ? q : t; bn++;
    }
    for (q = 0; a >= an; q++) a -= an;
    for (t = 0; b >= bn; t++) b -= bn;
    /* the ticks are counted separately by shape() */
    unsigned k = 0, r = 400;
    while (u && r >= u) r -= u, k++;
    k = k*k/2;
    q = root(q > k ? q - k : 0) + HANDADD; t = root(t > k ? t - k : 0) * RESTMUL/8 + RESTADD;
    m->hand = q < HANDMIN ? HANDMIN : q > 14 ? 14 : q;
    m->rest = t < 5 ? 5 : t > RESTMAX ? RESTMAX : t;
}
/* the operator's own spacing, from the reading just made */
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
static void spacing(Lm *m) {
    unsigned ls = 0, ln = 0, ws = 0, wn = 0;
    for (unsigned t = 0; t < m->tokens; t++) {
        unsigned a = m->token[t].mark, b = t + 1 < m->tokens ? m->token[t+1].mark : m->n, k = 0;
        while (k < m->token[t].len && (m->out[m->token[t].at+k] == 'E' || m->out[m->token[t].at+k] == 'T' || m->out[m->token[t].at+k] == 'I')) k++;
        if (k == m->token[t].len) continue;                  /* noise looks like this, it has no rhythm */
        for (unsigned i = a; i < b; i++) {
            unsigned y = dv((m->beat[i].gap*16 + m->bias) * 16, m->unit[i]);
            if (i + 1 == m->n) break;
            if (i + 1 == b) { if (y < 200) ws += y, wn++; }
            else if (y >= 28 && y < 130) ls += y, ln++;
        }
    }
    unsigned v = m->letter*4; ln += 4; v += ls;
    unsigned q = 0; while (v >= ln) v -= ln, q++;
    m->letter = q < 32 ? 32 : q > 100 ? 100 : q;
    v = m->blank*3; wn += 3; v += ws;
    for (q = 0; v >= wn; q++) v -= wn;
    unsigned lo = m->letter*13/8;
    m->blank = q < lo ? lo : q > 160 ? 160 : q;
}
__attribute__((optimize("Os", "no-tree-loop-distribute-patterns")))    /* once a pass: size counts, not speed */
unsigned lm_read(Lm *m, int spaces_only, int ended) {
    (void)ended;
    if (!m->n) return m->outs = m->tokens = 0;
    unsigned kept = 1;
    for (unsigned i = 1; i < LM_CALLS; i++)                  /* a half-read call must not confirm itself */
        if (m->extra[i][0] && m->extra_kept[i]) {
            if (i != kept) {
                for (unsigned j = 0; j < sizeof m->extra[0]; j++) m->extra[kept][j] = m->extra[i][j];
                m->extra_cost[kept] = m->extra_cost[i]; m->extra_ctx[kept] = m->extra_ctx[i]; m->extra_kept[kept] = 1;
            }
            kept++;
        }
    for (; kept < LM_CALLS; kept++) m->extra[kept][0] = m->extra_kept[kept] = 0;
    units(m);
    steadiness(m);
    for (int k = 0; k < 2; k++) {
        pass(m, spaces_only == 2);
        trace(m);
        spacing(m);
        steadiness(m);
        for (unsigned t = 0; t < m->tokens; t++)             /* a call sign read clearly helps to read the damaged ones */
            if (!m->token[t].word) {
                char w[16]; unsigned n = m->token[t].len, twice = 0, low = 1;
                if (n < 3 || n > 12) continue;
                for (unsigned i = 0; i < n; i++) w[i] = m->out[m->token[t].at+i];
                w[n] = 0;
                int iscall = fix_is_call(m->f, w), plain = 1;
                for (unsigned i = 0; i < n; i++) plain &= isa(w[i]);
                if (!iscall && !plain) continue;
                for (unsigned e = 0; e < m->tokens; e++)
                    if (e != t && m->token[e].len == n) { unsigned i = 0; while (i < n && w[i] == m->out[m->token[e].at+i]) i++; twice |= i == n; }
                for (unsigned i = 1; i < LM_CALLS; i++) {
                    if (equal(m->extra[i], w)) { low = i; goto have; }
                    if (!m->extra[i][0]) { low = i; break; }
                    if (m->extra_cost[i] > m->extra_cost[low]) low = i;
                }
                for (unsigned i = 0; i <= n; i++) m->extra[low][i] = w[i];
                m->extra_kept[low] = 0;
                m->extra_cost[low] = iscall ? X(9) : X(8);
                m->extra_ctx[low] = iscall ? C_CALL : m->token[t].ctx == C_QTH ? C_QTH : C_NAME;
            have:
                if (twice) m->extra_cost[low] = X(4);
            }
    }
    if (spaces_only == 3) {                                  /* a word of the lists as read, anything else as heard */
        char *old = (char *)m->cell;                         /* free once the passes are done */
        unsigned o = 0;
        for (unsigned i = 0; i < m->outs; i++) old[i] = m->out[i];
        for (unsigned t = 0; t < m->tokens; t++) {
            unsigned to = t+1 < m->tokens ? m->token[t+1].mark : m->n, at = m->token[t].at, space = o != 0;
            if (space && o < 255) m->out[o++] = ' ';
            unsigned start = o;
            if (m->token[t].word) for (unsigned i = 0; i < m->token[t].len && o < 256; i++) m->out[o++] = old[at+i];
            else for (unsigned i = m->token[t].mark; i < to && o < 256; i++) { if (m->beat[i].ch) m->out[o++] = m->beat[i].ch; }
            if (space && o == start) --o, --start;           /* nothing heard here: no second space */
            m->token[t].at = start; m->token[t].len = o-start;
        }
        m->outs = o;
    }
    if (spaces_only == 1) {                                  /* these word limits, but the decoder's own letters */
        unsigned t = 0, k = 0, open = 0;
        m->outs = 0;
        for (unsigned i = 0; i < m->n; i++) {
            if (!m->beat[i].ch) continue;
            unsigned fresh = 0, e = i + 1;
            while (e < m->n && !m->beat[e].ch) e++;
            while (t < m->tokens && m->token[t].mark*2 <= i + e - 1) t++, fresh = 1;   /* a limit inside a letter goes to its nearer end */
            if (m->outs + 3 > LM_OUT) break;
            if (fresh || !open) {
                if (m->outs) m->out[m->outs++] = ' ';
                unsigned ctx = m->token[t ? t-1 : 0].ctx;
                m->token[k].at = m->outs; m->token[k].len = 0; m->token[k].mark = i; m->token[k].ctx = ctx; m->token[k++].word = 0;
                open = 1;
            }
            m->out[m->outs++] = m->beat[i].ch;
            m->token[k-1].len++;
        }
        m->tokens = k;
    }
    return m->outs;
}
void lm_mine(Lm *m, const char *call) {                      /* the call sign of this radio: often sent, never a surprise */
    unsigned n = 0;
    for (; call[n] && n < 12; n++) m->extra[0][n] = call[n];
    m->extra[0][n] = 0;
    m->extra_cost[0] = X(5); m->extra_ctx[0] = C_CALL;
}
/* the first tokens of the text are finished: remember their calls and names */
void lm_keep(Lm *m, unsigned tokens) {
    for (unsigned i = 1; i < LM_CALLS; i++)
        for (unsigned t = 0; m->extra[i][0] && t < tokens && t < m->tokens; t++) {
            unsigned n = 0, at = m->token[t].at;
            while (n < m->token[t].len && m->extra[i][n] == m->out[at+n]) n++;
            if (n == m->token[t].len && !m->extra[i][n]) m->extra_kept[i] = 1;
        }
}
/* forget the first t words; returns how many characters of out[] belong to them, *beats: marks dropped */
unsigned lm_trim(Lm *m, unsigned t, unsigned *beats) {
    if (t >= m->tokens) t = m->tokens ? m->tokens - 1 : 0;
    unsigned at = m->tokens ? m->token[t].mark : 0, cut = m->tokens ? m->token[t].at : 0;
    lm_keep(m, at ? t : m->tokens);
    if (!at) { at = m->n; cut = m->outs; m->ctx0 = C_NONE; } else m->ctx0 = m->token[t].ctx;
    for (unsigned i = at; i < m->n; i++) m->beat[i-at] = m->beat[i];
    m->n -= at;
    *beats = at;
    return cut;
}
