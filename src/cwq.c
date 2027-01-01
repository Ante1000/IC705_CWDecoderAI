#include "cwq.h"
#include "prosign.h"
enum { X_NONE, X_NAME, X_NAME2, X_QTH, X_QTH2, X_RST, X_QTHL };
int is_locator(const char *w);

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void copy(char *d, const char *s, int max) { while (max-- && *s) *d++ = *s++; *d = 0; }
static int alpha(char c) { return c >= 'A' && c <= 'Z'; }
static int digit(char c) { return c >= '0' && c <= '9'; }

/* words that are never a name, a place or a piece of a call; first group has a meaning of its own */
static const char vocab[] =
    "DE CQ NAME OP OPR OPERATOR QTH RST UR URS RPT "
    "IS HR HERE MY ES NR NEAR IN AT = "
    "DX TEST QRZ TU TNX TKS TKU DR OM GM GA GE GN HI K KN BK AR SK CL FER FB GL HW CPY PSE PLS AGN "
    "ANT RIG WX PWR TEMP QSL QSO QRM QRN QSB QRP QRO QSY QRT QRX AGE VY CUL CUAGN BCNU SRI AND THE WITH CALL SOLID RUNNING "
    "SUNNY CLOUDY RAIN DIPOLE VERT YAGI WATTS LOC LOCATOR GRID QRA EE TT R B C NW INFO NOW ";
static int vocab_at(const char *w) { /* 1-based word number, 0 = not in the list */
    int n = 1;
    for (const char *p = vocab; *p; n++) {
        const char *a = w;
        while (*a && *a == *p) a++, p++;
        if (!*a && *p == ' ') return n;
        while (*p++ != ' ') {}
    }
    return 0;
}
enum { V_DE = 1, V_CQ, V_NAME, V_OP, V_OPR, V_OPERATOR, V_QTH, V_RST, V_UR, V_URS, V_RPT, V_IS, V_FILL_END = V_IS + 10, V_DX = V_FILL_END, V_TEST, V_QRZ, V_NR = V_IS + 5, V_RIG = 51, V_PWR = 53 };

static int one_of(char c, const char *set) { while (*set && *set != c) set++; return *set != 0; }
static int base_call(const char *s, int n) { /* PFX digit(s) SUFFIX */
    int i, d;
    if (n < 4 || n > 8) return 0;
    if (digit(s[0])) {                      /* 9A1AA, 3Z9AB, 4X1AA */
        if (s[0] < '2' || !alpha(s[1])) return 0;
        i = 2;
    } else {
        i = 1;
        if (alpha(s[1])) i = s[0] == 'Q' ? 9 : 2;
        else if (digit(s[1]) && digit(s[2]) && n > 4) i = 2; /* E77AB, S57AB; also R100A below */
        else if (n == 4 && digit(s[1]) && digit(s[2]) && s[1] > '1' && one_of(s[0], "ACDEHJLPSTVYZ")
                 && !(s[1] == '7' && s[2] == '3') && !(s[1] == '8' && s[2] == '8')) i = 2;  /* E70N, S50A; not 73 and 88 with something stuck to them */
        else if (!one_of(s[0], "BFGIKMNRW")) return 0;       /* one letter prefixes that exist */
    }
    for (d = 0; i < n && digit(s[i]); i++) d++;
    if (d < 1 || d > 3) return 0;
    if (n - i < 1 || n - i > (d > 1 ? 5 : 4)) return 0;
    for (; i < n; i++) if (!alpha(s[i])) return 0;
    /* GD58N is GD and the report 589, not a call */
    return !(d == 2 && s[n-1] == 'N' && digit(s[n-2]) && s[n-3] >= '3' && s[n-3] <= '5' && s[n-2] != '0');
}
int cwq_is_call(const char *s) {
    int n = len(s), k = 0, m;
    while (k < n && s[k] != '/') k++;
    if (k == n) return base_call(s, n);
    m = n - k - 1;
    if (base_call(s, k) && m <= 3) {         /* SP9ABC/P /M /MM /QRP /3; but VP2M/G3ABC */
        if (m < 1) return 0;
        for (int i = k + 1; i < n; i++) if (!alpha(s[i]) && !digit(s[i])) return 0;
        return 1;
    }
    if (k < 1 || k > 4) return 0;            /* DL/SP9ABC, DL/SP9ABC/P; four letters are no country */
    int figures = 0;
    for (int i = 0; i < k; i++) { if (!alpha(s[i]) && !digit(s[i])) return 0; figures += digit(s[i]); }
    if (k == 4 && !figures) return 0;
    s += k + 1;
    for (k = 0; k < m && s[k] != '/'; k++) {}
    return base_call(s, k) && (k == m || (n <= CWQ_CALL && m - k >= 2 && m - k <= 4));
}

/* edit distance, small and bounded: 0, 1 or 2+ */
static int close_to(const char *a, const char *b) {
    int n = len(a), m = len(b), i = 0, j = 0;
    while (a[i] && a[i] == b[i]) i++;
    while (j < n - i && j < m - i && a[n-1-j] == b[m-1-j]) j++;
    n -= i + j; m -= i + j;
    return (n > m ? n : m) <= 1;
}

/* b is a with a country or /P /M /QRP added: SP9ABC, EA/SP9ABC, SP9ABC/P */
static int extends(const char *a, const char *b) {
    int n = len(a), m = len(b);
    if (!n || n >= m) return 0;
    for (int i = 0; i + n <= m; i++) {
        int k = 0;
        while (k < n && a[k] == b[i+k]) k++;
        if (k == n && (!i || b[i-1] == '/') && (!b[i+n] || b[i+n] == '/')) return 1;
    }
    return 0;
}
/* ends in /P /M /MM /AM /A /QRP: what stands before it is a call */
static int marked(const char *w) {
    const char *t = 0;
    for (; *w; w++) if (*w == '/') t = w + 1;
    return t && (same(t, "P") || same(t, "M") || same(t, "MM") || same(t, "AM") || same(t, "A") || same(t, "QRP"));
}

/* one letter wrong, lost or added, or one letter read as two */
static int slip(const char *w, const char *call) {
    int k = len(w), n = len(call), a = 0, b = 0;
    if (k+1 < n || k > n+1) return 0;
    while (a < k && a < n && w[a] == call[a]) a++;
    if (a == n && k == n) return 0;
    while (b < k-a && b < n-a && w[k-1-b] == call[n-1-b]) b++;
    for (int i = 0; i < k; i++) if (w[i] == '/') return 0;
    return a + b + 1 >= n;
}
static void add_call(Cwq *q, const char *c, int pts, int strong) {
    int i, at = -1, low = 0, cur = -1, n = len(c);
    if (q->fixed & CWQ_FIXED_CALL) return;
    /* read first as DF40ABFK, now as DF40ABF: it was a K stuck to it, for hardly any call has four letters behind the figure */
    if (n > 4 && alpha(c[n-3])) for (i = 0; i <= n; i++) if (i == n ? q->call[i] == 'K' && !q->call[i+1] : c[i] != q->call[i]) { if (i == n) q->call[n] = 0, q->changed = 1; break; }
    if (same(c, q->mycall) || extends(q->mycall, c) || extends(c, q->mycall)) return;
    if (extends(c, q->call)) c = q->call;                    /* the same station, this time without its /P */
    int more = extends(q->call, c) && marked(c);
    for (i = 0; i < CWQ_CANDS; i++) {
        if (same(q->cand[i].c, c)) at = i;
        if (q->cand[i].score < q->cand[low].score) low = i;
    }
    if (at < 0) {
        at = low; copy(q->cand[at].c, c, CWQ_CALL); q->cand[at].score = q->cand[at].heard = 0;
        /* A slip in a call known well counts for nothing the first time; heard again, it may be another station. */
        for (i = 0; i < CWQ_CANDS; i++)
            if (i != at && q->cand[i].heard >= 3 && slip(c, q->cand[i].c)) { q->cand[at].heard = 1; q->joined = 0; return; }
    }
    if (q->cand[at].heard < 99) q->cand[at].heard++;
    for (i = 0; i < CWQ_CANDS; i++) {
        if (same(q->cand[i].c, q->call) && q->call[0]) cur = i;
        if (strong && i != at && q->cand[i].score && !close_to(q->cand[i].c, c) && !extends(q->cand[i].c, c)) q->cand[i].score--;
    }
    q->cand[at].score += pts;
    if (q->cand[at].score > 12) q->cand[at].score = 12;
    q->joined = at + 1; q->join_add = pts;
    if (at == cur || q->cand[at].score < 3) return;
    int other = cur >= 0 && !close_to(q->call, c) && !extends(q->call, c);
    if (cur < 0 || more || q->cand[at].score > q->cand[cur].score || (other && strong && q->cand[at].score >= 5)) {
        if (other) { q->name[0] = q->qth[0] = q->rst[0] = q->loc[0] = 0; q->name_hits = q->name_known = q->fixed = 0; }
        copy(q->call, c, CWQ_CALL);
        q->changed = 1;
    }
}

/* SP9ABC/PK, SP9ABC/QRPK: the next word ran into the mark */
static void unglue(char *w) {
    int n = len(w), k = n - 1, m;
    while (k > 0 && w[k] != '/') k--;
    if (k < 4 || w[k] != '/') return;
    const char *t = w + k + 1;
    m = t[0] == 'Q' && t[1] == 'R' && t[2] == 'P' ? 3 : (t[0] == 'P' || (t[0] == 'M' && t[1] != 'M')) && alpha(t[1]) ? 1 : 0;
    if (!m || !t[m]) return;
    char c = w[k];
    w[k] = 0;
    int ok = cwq_is_call(w);
    w[k] = c;
    if (ok) w[k + 1 + m] = 0;
}
/* A call with a slash sent in pieces: SP9ABC /P, SP9 ABC / QRP, EA/ F6ABC. Puts the whole call in t. */
static int slashed(Cwq *q, const char *w, char *t) {
    int n = len(w), l, end = len(q->prev[0]), open = end && q->prev[0][end-1] == '/';
    if (!open && !marked(w)) return 0;
    if (!open && cwq_is_call(w)) return 0;
    for (int k = 1; k <= 3; k++) {
        l = 0;
        for (int i = k - 1; i >= 0; i--) {
            const char *p = q->prev[i];
            if (!*p || vocab_at(p) || l + len(p) > CWQ_CALL) return 0;
            copy(t + l, p, CWQ_WORD); l += len(p);
        }
        if (l + n > CWQ_CALL) return 0;
        copy(t + l, w, CWQ_WORD);
        if (cwq_is_call(t)) {
            int m = k < 3 ? len(q->prev[k]) : 0;               /* EA/ SP9ABC /P */
            if (m && q->prev[k][m-1] == '/' && m + l + n <= CWQ_CALL) {
                char u[CWQ_CALL+1];
                copy(u, q->prev[k], m); copy(u + m, t, CWQ_CALL - m);
                if (cwq_is_call(u)) copy(t, u, CWQ_CALL);
            }
            return 1;
        }
    }
    return 0;
}

/* DF40ABFK: the K of the over stuck to the call, if that call has been read without it as well. 1: n without the K */
static int stuck(const Cwq *q, const char *w, char *t) {
    int n = len(w);
    if (n < 6 || n > CWQ_CALL || w[n-1] != 'K' || !alpha(w[n-2]) || !alpha(w[n-3])) return 0;
    copy(t, w, n - 1);
    if (!cwq_is_call(t)) return 0;
    if (same(q->call, t) || same(q->prev[0], t)) return 1;
    for (int i = 0; i < CWQ_CANDS; i++) if (q->cand[i].score && same(q->cand[i].c, t)) return 1;
    return 0;
}
/* Not a known name: noise, or a piece of something else? A second time makes it one. */
static int odd_name(const Cwq *q, const char *w) {
    int n = len(w), vowels = 0, common = 1;
    if ((q->known_name && q->known_name(w) > 0) || same(w, q->prev[0])) return 0;
    for (int i = 0; i < n; i++) { vowels += one_of(w[i], "AEIOUY"); if (!one_of(w[i], "EITSANMH")) common = 0; }
    return n < 3 || !vowels || common || (w[0] == 'B' && w[1] == 'K');
}

// Shapes the word lists refuse (D4C, K1A, T2AA, 3DA0AA): letter or digit, digits, letters. Noise and numbers look like
// that too, so such a word is a call only right behind DE, CQ or TEST.
static int rare_call(const char *s) {
    int n = len(s), i = digit(s[0]) ? 2 : 1, d = 0;
    if (n < 3 || n > 8) return 0;
    if (n > 4 && s[0] == '3' && s[1] == 'D' && s[2] == 'A' && s[3] == '0') i = 3;
    while (i < n && digit(s[i])) i++, d = 1;
    if (!d || i == n) return 0;
    while (i < n) if (!alpha(s[i++])) return 0;
    return 1;
}
static int calling(const char *w) { int v = vocab_at(w); return v == V_DE || v == V_CQ || v == V_TEST; }
static void look_for_call(Cwq *q, const char *w, int v) {
    char t[3*CWQ_WORD+1], u[CWQ_CALL+1];
    int was = q->joined, add = q->join_add;
    q->joined = 0;
    if (v == V_TEST && !q->call[0] && cwq_is_call(q->prev[0])) add_call(q, q->prev[0], 2, 0);      /* TU F5IN TEST */
    if (v) return;
    const char *p1 = q->prev[0];
    if (stuck(q, w, u)) w = u;
    if (cwq_is_call(w) || (rare_call(w) && (calling(p1) || (same(w, p1) && calling(q->prev[1]))))) {
        int p = vocab_at(p1), s = q->pieced || marked(w) || p == V_DE || p == V_CQ || p == V_DX || p == V_TEST || p == V_QRZ ||
                               (same(w, p1) && vocab_at(q->prev[1]) == V_DE);          /* DE G4ABC G4ABC */
        add_call(q, w, q->pieced || marked(w) || p == V_DE ? 4 : same(w, p1) ? 3 : 2, s);
        q->joined = 0;
        return;
    }
    int n = len(w);
    if (n > 5 && ((w[0] == 'D' && w[1] == 'E') || (w[0] == 'C' && w[1] == 'Q')) && cwq_is_call(w + 2)) {
        add_call(q, w + 2, w[0] == 'D' ? 4 : 2, 1); q->joined = 0; return;       /* DESP9ABC */
    }
    if (n >= 8 && !(n & 1)) {                                  /* SP9ABCSP9ABC */
        copy(t, w, n / 2);
        if (same(t, w + n/2) && cwq_is_call(t)) { add_call(q, t, 4, 0); q->joined = 0; return; }
    }
    /* no gap before the repetition: E70NE70NK, DEON6FTON6FTPSE */
    const char *g = w;
    while ((g[0] == 'D' && g[1] == 'E') || (g[0] == 'C' && g[1] == 'Q')) g += 2;
    if (g == w) for (int i = 1; i+10 <= n; i++) if (w[i] == 'D' && w[i+1] == 'E') { g = w+i+2; break; }   /* FQCQDER1BLR1BLK */
    for (int k = 4, m = len(g); k <= CWQ_CALL && 2*k <= m; k++) {
        int i = 0;
        while (i < k && g[i] == g[k+i]) i++;
        if (i < k) continue;
        copy(t, g, k);
        if (cwq_is_call(t)) { add_call(q, t, 4, g != w); q->joined = 0; return; }
    }
    /* no gap behind it: S58MUPSEK; only a call that has been read before, or one behind DE or CQ */
    for (int k = 4; k <= CWQ_CALL && k+3 <= n; k++) {
        if (w[k] != 'P' || w[k+1] != 'S' || w[k+2] != 'E') continue;
        copy(t, w, k);
        int p = vocab_at(p1), s = p == V_DE || p == V_CQ;
        if (cwq_is_call(t) && (s || same(t, p1) || same(t, q->call))) { add_call(q, t, s ? 4 : 3, s); q->joined = 0; return; }
    }
    /* call sent with gaps: SP9 ABC, SP 9 ABC */
    for (int k = 1; k <= 2; k++) {
        int l = 0, i;
        for (i = k - 1; i >= 0; i--) {
            const char *p = q->prev[i];
            if (!*p || vocab_at(p) || cwq_is_call(p)) return;
            copy(t + l, p, CWQ_WORD); l += len(p);
        }
        copy(t + l, w, CWQ_WORD); l += n;
        if (l > CWQ_CALL) return;
        if (!cwq_is_call(t)) continue;
        int s = k < 3 && (vocab_at(q->prev[k]) == V_DE || vocab_at(q->prev[k]) == V_CQ);
        if (!s) return;                                        /* only trust pieces right after DE / CQ */
        if (was) q->cand[was-1].score -= add < q->cand[was-1].score ? add : q->cand[was-1].score;
        add_call(q, t, 3, 1);
        return;
    }
}

static int plain(const char *w, int lo, int hi) {
    int n = len(w);
    if (n < lo || n > hi) return 0;
    while (*w) if (!alpha(*w++)) return 0;
    return 1;
}
static void put_name(Cwq *q, const char *w) {
    int c = q->known_name ? q->known_name(w) : 0, k = c > 0;
    if (q->fixed & CWQ_FIXED_NAME) return;
    if (odd_name(q, w) || (c < 0 && !same(w, q->prev[0]))) return;           /* OP AT WORK */
    if (same(w, q->name)) { if (q->name_hits < 9) q->name_hits++; return; }
    if (q->name[0] && (q->name_known > k || (q->name_known == k && q->name_hits > 1))) return;
    copy(q->name, w, CWQ_NAME); q->name_hits = 1; q->name_known = k; q->changed = 1;
}

/* 599, 5NN, 5N9 ... at the start of w; asked: after RST, UR ..., where E is 5 and A is 1 as well */
static int report(const char *w, int asked, char r[4]) {
    int digits = w[0] == 'E' && w[1] == 'N' && w[2] == 'N';    /* EEE, EAN are noise */
    for (int i = 0; i < 3; i++) {
        char c = w[i];
        if (!c) return 0;
        digits += digit(c);
        r[i] = c == 'N' ? '9' : asked && c == 'E' ? '5' : asked && c == 'A' ? '1' : c;
        if (r[i] < '1' || r[i] > '9') return 0;
    }
    r[3] = 0;
    if (!digits) return 0;
    return asked ? r[0] >= '3' && r[0] <= '5' : r[0] == '5' && r[2] == '9';
}
/* The report received. Without RST or UR before it only 5x9 counts, and it never replaces one that had them. */
static void look_for_report(Cwq *q, const char *w, int asked) {
    char t[2*CWQ_WORD+1], r[4];
    const char *p = q->prev[0];
    int n = len(w), ok = 0, pv = vocab_at(p);
    const char *a = same(p, "IS") ? q->prev[1] : p;                             /* RPRT IS 559 */
    if (same(a, "RPRT") || same(a, "REPORT")) asked = 1;
    if (n > 5 && w[0] == 'R' && w[1] == 'S' && w[2] == 'T') w += 3, n -= 3, asked = 1;      /* RST599 */
    else if (n > 4 && w[0] == 'U' && w[1] == 'R') w += 2, n -= 2, asked = 1;                /* UR5NN */
    if (!asked && ((pv == V_NR && !q->asked) || pv == V_PWR || pv == V_RIG)) return;                         /* a number of something else */
    if (asked && same(w, "5C")) ok = report("5NN", 1, r);      /* the two N ran together */
    else if (n == 3) ok = report(w, asked, r);
    else if (n == 1 || n == 2) {                               /* 5 NN, 5 N N */
        int l = len(p);
        if (n + l < 3 && l) { copy(t, q->prev[1], CWQ_WORD); copy(t + len(t), p, CWQ_WORD); }
        else copy(t, p, CWQ_WORD);
        copy(t + len(t), w, CWQ_WORD);
        ok = len(t) == 3 && report(t, q->asked, r);
        asked = q->asked;
    } else if (n <= 8 && report(w, asked, r)) {                /* 5NN5NN, 599/599, 5NNTU, 5NNK */
        const char *e = w + 3;
        char again[4];
        if (*e == '/') e++;
        ok = (report(e, asked, again) && !e[3]) || same(e, "TU") || same(e, "K") || same(e, "BK") || same(e, "NAME");
    }
    if (!ok || (!asked && (q->rst[0] || (r[1] != '9' && !same(p, w)))) || same(r, q->rst)) return;   /* 55N alone is noise */
    copy(q->rst, r, 3); q->changed = 1;
}

static void word(Cwq *q) {
    char *w = q->word, whole[CWQ_CALL+1+CWQ_WORD];
    int n = q->len, bt = 0, tail = 0, head;
    /* '=' (BT) separates thoughts; other punctuation is dropped at the ends */
    while (n && !alpha(w[n-1]) && !digit(w[n-1])) { bt |= w[n-1] == '='; tail |= w[n-1] == '/'; n--; }
    w[n] = 0;
    head = *w == '/' && n;
    while (*w && !alpha(*w) && !digit(*w)) { if (*w == '=') { q->expect = X_NONE; q->prev[0][0] = 0; } w++; }
    n = len(w);
    if (!n && tail && !bt && q->prev[0][0]) {                  /* SP9ABC / P */
        int l = len(q->prev[0]);
        if (l < CWQ_WORD && q->prev[0][l-1] != '/') { q->prev[0][l] = '/'; q->prev[0][l+1] = 0; }
        q->len = 0;
        return;
    }
    if (head) *--w = '/';
    unglue(w);
    n = len(w);
    if (n > CWQ_CALL && marked(w) && w[n-4] == '/') w[n-4] = 0; /* DL/SP9ABC/QRP does not fit */
    q->pieced = slashed(q, w, whole);
    if (q->pieced) w = whole;
    else if (head) w++;
    n = len(w);
    if (!n) { if (bt && q->expect != X_NAME && q->expect != X_QTH) { q->expect = X_NONE; } if (bt) q->prev[0][0] = 0; q->len = 0; return; }
    int v = vocab_at(w), x = q->expect;
    if (x && n >= 6 && !(n & 1)) {                             /* SANOKSANOK */
        int i = 0;
        while (i < n/2 && alpha(w[i]) && w[i] == w[i + n/2]) i++;
        if (i == n/2) w[n = i] = 0;
    }
    if (is_locator(w) && (x == X_QTH || x == X_QTH2 || same(q->prev[0], "LOC") || same(q->prev[0], "LOCATOR") || same(q->prev[0], "GRID") ||
                          same(q->prev[0], "QRA") || same(q->prev[1], "LOC") || same(q->prev[1], "LOCATOR") || same(q->prev[0], w))) {
        if (!same(w, q->loc)) { copy(q->loc, w, 6); q->changed = 1; }
        q->expect = x == X_QTH2 ? X_NONE : x;
        goto done;
    }
    if (!v) look_for_report(q, w, x == X_RST);
    q->asked = v ? v >= V_RST && v <= V_RPT ? 3 : v >= V_IS && v < V_FILL_END ? q->asked : 0 : q->asked ? q->asked - 1 : 0;
    look_for_call(q, w, v);
    if (v >= V_NAME && v <= V_OPERATOR) q->expect = X_NAME;
    else if (v == V_QTH) q->expect = X_QTH;
    else if (v >= V_RST && v <= V_RPT) q->expect = X_RST;
    else if (v >= V_IS && v < V_FILL_END) { if (x == X_NAME2 || x == X_QTH2) q->expect = X_NONE; }
    else if (v) q->expect = X_NONE;
    else if (x == X_NAME || x == X_NAME2) {
        q->expect = X_NONE;
        if (x == X_NAME2 && !q->name_known && q->known_name && !same(w, q->prev[0])) { /* PET ER */
            char t[2*CWQ_WORD+1]; copy(t, q->prev[0], CWQ_WORD); copy(t + len(t), w, CWQ_WORD);
            if (len(t) <= CWQ_NAME && q->known_name(t) > 0) { put_name(q, t); goto done; }
        }
        if (x == X_NAME && q->known_name && q->known_name(w) <= 0 && q->prev[0][0]) {     /* MY KOLA */
            char t[2*CWQ_WORD+1]; copy(t, q->prev[0], CWQ_WORD); copy(t + len(t), w, CWQ_WORD);
            if (len(t) <= CWQ_NAME && q->known_name(t) > 0) { put_name(q, t); goto done; }
        }
        if (plain(w, 2, CWQ_NAME) && (x == X_NAME || close_to(w, q->prev[0]))) { put_name(q, w); q->expect = X_NAME2; }
    } else if (x == X_QTHL) {
        q->expect = X_NONE;
        int l = len(q->prev[0]);
        if (!(q->fixed & CWQ_FIXED_QTH) && plain(w, 3, 15) && l + 1 + n <= CWQ_QTH) {
            copy(q->qth, q->prev[0], 2); q->qth[l] = ' '; copy(q->qth + l + 1, w, 15); q->changed = 1;
            q->expect = X_QTH2;
        }
    } else if (x == X_QTH) {
        q->expect = plain(w, 2, 2) && !(w[0] == 'B' && w[1] == 'K') ? X_QTHL : X_NONE;
        if (!(q->fixed & CWQ_FIXED_QTH) && plain(w, 3, 15) && !(w[0] == 'B' && w[1] == 'K')) {
            int l = len(w), i = 0;
            while (i < l && q->qth[i] == w[i]) i++;
            if (i < l || (q->qth[l] && q->qth[l] != ' ')) { copy(q->qth, w, 15); q->changed = 1; }
            q->expect = X_QTH2;
        }
    } else if (x == X_QTH2) {
        q->expect = X_NONE;
        int l = len(q->qth);
        if (!(q->fixed & CWQ_FIXED_QTH) && plain(w, 3, 15) && !close_to(w, q->prev[0]) && same(q->qth, q->prev[0]) && l + 1 + len(w) <= CWQ_QTH) {
            q->qth[l] = ' '; copy(q->qth + l + 1, w, 15); q->changed = 1;
        }
    } else if (x == X_RST) q->expect = X_NONE;
done:
    copy(q->prev[2], q->prev[1], CWQ_WORD);
    copy(q->prev[1], q->prev[0], CWQ_WORD);
    copy(q->prev[0], w, CWQ_WORD - 1);
    if (tail) { n = len(q->prev[0]); q->prev[0][n] = '/'; q->prev[0][n+1] = 0; }
    if (bt) { q->prev[0][0] = 0; q->expect = X_NONE; }
    q->len = 0;
}

void cwq_char(Cwq *q, char c) {
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c == ' ') { if (q->len) word(q); return; }
    const char *sign = prosign(c);
    if (sign) {                                                /* its own word; AS, SN and KA divide like BT */
        if (q->len) word(q);
        if (c == '&' || c == '!' || c == '<') c = '=';
        else { q->word[0] = sign[0]; q->word[1] = sign[1]; q->len = 2; word(q); return; }
    }
    if (c == '=' && q->len) { q->word[q->len++] = c; word(q); return; }
    if (q->len < CWQ_WORD - 1) q->word[q->len++] = c;
    if (c == '=') word(q);
}
void cwq_pick(Cwq *q, const char *c) {
    if (!close_to(q->call, c) && !extends(q->call, c) && !extends(c, q->call)) {
        q->name[0] = q->qth[0] = q->rst[0] = q->loc[0] = 0;
        q->name_hits = q->name_known = q->fixed = 0;
    }
    copy(q->call, c, CWQ_CALL);
    q->fixed |= CWQ_FIXED_CALL; q->changed = 1;
    q->joined = 0;
}
void cwq_set(Cwq *q, int which, const char *s) {
    if (which == CWQ_FIXED_NAME) { copy(q->name, s, CWQ_NAME); q->name_hits = s[0] ? 9 : 0; q->name_known = s[0] != 0; }
    else copy(q->qth, s, CWQ_QTH);
    q->fixed = s[0] ? q->fixed | which : q->fixed & ~which;
    q->changed = 1;
}
void cwq_reset(Cwq *q) {
    char *p = (char *)q;
    char my[CWQ_CALL+1]; int (*d)(const char *) = q->known_name;
    copy(my, q->mycall, CWQ_CALL);
    for (unsigned i = 0; i < sizeof *q; i++) p[i] = 0;
    copy(q->mycall, my, CWQ_CALL); q->known_name = d; q->changed = 1;
}
