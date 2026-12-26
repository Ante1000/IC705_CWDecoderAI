#include "cwfix.h"
#define FRESH (Str){0, 0, 0}
static int alpha(char c) { return c >= 'A' && c <= 'Z'; }
static int digit(char c) { return c >= '0' && c <= '9'; }
static int alnum(char c) { return alpha(c) || digit(c); }
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static Str str(const char *s) { return (Str){s, length(s), 0}; }
static Str sub(Str s, unsigned b, unsigned n) { return (Str){s.s + b, n, s.at}; }
static Str from(Str s, unsigned b) { return sub(s, b, s.n - b); }
static int is(Str a, const char *b) {
    unsigned i = 0;
    for (; i < a.n; i++) if (!b[i] || a.s[i] != b[i]) return 0;
    return !b[i];
}
static int starts(Str a, const char *b) { unsigned n = length(b); return a.n >= n && is(sub(a, 0, n), b); }
static int letters(Str a) { for (unsigned i = 0; i < a.n; i++) if (!alpha(a.s[i])) return 0; return a.n != 0; }


/* ---- dictionary: records of class (2 bytes), word, 0 in the pool; their offsets in alphabetical order ---- */
static unsigned place_of(const Fix *f, Str w, int *found) {
    unsigned a = 0, b = f->words;
    *found = 0;
    while (a < b) {
        unsigned q = (a + b) / 2, i = 0;
        const char *t = f->pool + f->index[q] + 1;
        while (i < w.n && w.s[i] == t[i]) i++;
        if (i == w.n && !t[i]) { *found = 1; return q; }
        if (i < w.n && (uint8_t)t[i] < (uint8_t)w.s[i]) a = q + 1; else b = q;
    }
    return a;
}
static unsigned classes(const Fix *f, Str w) {
    int found;
    unsigned at = place_of(f, w, &found);
    if (!found) return 0;
    at = f->index[at];
    return (uint8_t)f->pool[at-1] | (uint8_t)f->pool[at] << 8;
}
unsigned fix_word(const Fix *f, const char *w) { return classes(f, str(w)); }

static void insert(Fix *f, Str w, unsigned section) {
    int found;
    if (!section || !w.n || w.n > 15) return;
    unsigned k = place_of(f, w, &found), at;
    if (!found) {
        if (f->used + w.n + 3 > FIX_POOL || f->words == FIX_WORDS) { f->lost++; return; }
        at = f->used + 1;
        for (unsigned i = f->words++; i > k; i--) f->index[i] = f->index[i-1];
        f->index[k] = at;
        f->pool[at-1] = f->pool[at] = 0;
        for (unsigned i = 0; i < w.n; i++) f->pool[at+1+i] = w.s[i];
        f->pool[at+1+w.n] = 0;
        f->used += w.n + 3;
    }
    at = f->index[k];
    f->pool[at-1] |= section;
    f->pool[at] |= section >> 8;
}
void fix_add(Fix *f, const char *w, unsigned section) { insert(f, str(w), section); }
static void add_word(Fix *f) {
    Str w = {f->word, f->len, 0};
    f->len = 0;
    insert(f, w, f->section);
}

static const struct { char name[8]; uint16_t bit; } sections[] = {
    {"STRONG", W_STRONG}, {"HAM", W_HAM}, {"ENGLISH", W_ENGLISH}, {"NAMES", W_NAME}, {"STOP", W_STOP}, {"JARGON", W_JARGON},
    {"WX", W_WX}, {"RIG", W_RIG}, {"ANT", W_ANT}, {"NEVER", P_NEVER}, {"RARE", P_RARE}, {"OK", P_OK}, {"PLACES", W_PLACE}};
/* "# note", "[SECTION]", words separated by blanks, commas or new lines */
void fix_feed(Fix *f, const char *p, unsigned n) {
    for (; n--; p++) {
        char c = *p >= 'a' && *p <= 'z' ? *p - 32 : *p;
        if (c == '\n' || c == '\r') f->comment = 0;
        if (f->comment) continue;
        if (f->header) {
            if (c != ']' && c != '\n') { if (f->len < 18) f->word[f->len++] = c; continue; }
            f->section = f->header = 0;
            for (unsigned i = 0; i < sizeof sections / sizeof *sections; i++)
                if (is((Str){f->word, f->len, 0}, sections[i].name)) f->section = sections[i].bit;
            f->len = 0;
        } else if (alnum(c)) {
            if (f->len < 18) f->word[f->len++] = c;
        } else {
            add_word(f);
            f->comment = c == '#';
            f->header = c == '[';
        }
    }
}

void fix_init(Fix *f) {
    f->used = f->words = f->lost = f->section = 0;
    f->len = f->comment = f->header = 0;
}

/* ---- call signs ---- */
static int split_base(Str s) {
    unsigned k = 0;
    if (s.n < 3 || s.n > 7) return 0;
    if (starts(s, "3DA0")) k = 3;
    else if (alpha(s.s[0]) && digit(s.s[1]) && alpha(s.s[2])) k = 1;
    else if (alnum(s.s[1]) && (alpha(s.s[0]) || (digit(s.s[0]) && alpha(s.s[1]))) && digit(s.s[2])) k = 2;
    if (!k || !digit(s.s[k])) return 0;
    k++;
    return s.n > k && s.n - k <= 4 && letters(from(s, k));
}
static int split_prefix(Str s) {
    unsigned k;
    if (!s.n || s.n > 5) return 0;
    if (is(s, "3DA0")) return 1;
    if (alpha(s.s[0])) {
        k = s.n > 1 && alpha(s.s[1]) ? 2 : 1;
        if (k == 1 && s.n > 2 && digit(s.s[1]) && digit(s.s[2])) k = 2;      /* E77, S57 */
    } else if (digit(s.s[0]) && s.n > 1 && alpha(s.s[1])) k = 2;
    else return 0;
    if (k == s.n) return 1;
    if (!digit(s.s[k++])) return 0;
    return k == s.n || (k + 1 == s.n && alpha(s.s[k]));
}
typedef struct { Str prefix, base, suffix; } Call;          /* EA8/DL8E/P */
static int split_call(Str w, Call *c) {
    Str v[4];
    unsigned n = 0, b = 0, i;
    c->prefix = c->base = c->suffix = FRESH;
    if (w.n < 3) return 0;
    for (i = 0; i <= w.n; i++)
        if (i == w.n || w.s[i] == '/') {
            if (n == 4 || i == b) return 0;
            v[n++] = sub(w, b, i - b);
            b = i + 1;
        }
    if (n == 1) { c->base = w; return split_base(w); }
    if (split_base(v[0])) { c->base = v[0]; b = 1; }
    else if (split_base(v[1])) {
        if (!split_prefix(v[0])) return 0;
        c->prefix = v[0]; c->base = v[1]; b = 2;
    } else return 0;
    if (n - b > 2) return 0;
    for (i = b; i < n; i++) {
        if (v[i].n > 4) return 0;
        for (unsigned k = 0; k < v[i].n; k++) if (!alnum(v[i].s[k])) return 0;
    }
    if (b < n) c->suffix = (Str){v[b].s, w.s + w.n - v[b].s, 0};
    return 1;
}
/* 0 normal, 1 never on the air, 2 rare: the longest matching entry of the prefix lists decides */
static int prefix_class(const Fix *f, Str c) {
    if (!c.n) return 0;
    if (c.s[0] == 'Q' || (c.n > 1 && digit(c.s[0]) && digit(c.s[1]))) return 1;
    for (unsigned n = c.n < 3 ? c.n : 3; n; n--) {
        unsigned k = classes(f, sub(c, 0, n));
        if (k & P_OK) return 0;
        if (k & P_RARE) return 2;
        if (k & P_NEVER) return 1;
    }
    return 0;
}
static int call_class(const Fix *f, const Call *c) {
    int a = prefix_class(f, c->base), b = prefix_class(f, c->prefix);
    return a == 1 || b == 1 ? 1 : a | b;
}
static int is_call(const Fix *f, Str s) { Call c; return split_call(s, &c) && call_class(f, &c) != 1; }
static const char builtin[] =
    "[STRONG] "
    "CQ DE TEST TU PSE PLS TNX TKS QSL QTH QRZ QRM QRN QRP QSB QSO QSY RST UR OP NAME AGN HW HPE CUAGN "
    "CUL GL GM GA GE GN KN BK SK ES FB VY 73 88 CPY HR RIG ANT PWR WX TEMP 5NN OM YL XYL DX QRL QRS QRQ "
    "QRT QRX QRV QRU QSX RPT FM FER WID WKD WKG SRI HI HVY DSW 599 589 579 569 BT QRG QRK QRO QSA QSK QSP "
    "QST QTC QTR "
    "[STOP] "
    "A I AN AS AT BE BY DO HE IF IN IS IT ME MY NO OF ON OR SO TO UP US WE ALL AND ANY ARE BUT CAN DAY "
    "DID DUE FOR GET HAD HAS HER HIM HIS HOW HRS ITS LET MAY NEW NOT NOW OLD ONE OUR OUT OWN SAY SEE SHE "
    "THE TOO TWO USE WAS WAY WHO WHY YES YET YOU AREA FROM HAVE THAT THIS WITH WILL YOUR WHEN WHAT ";
void fix_builtin(Fix *f) { fix_feed(f, builtin, sizeof builtin); }

int fix_is_call(const Fix *f, const char *w) { return is_call(f, str(w)); }
int fix_prefix(const Fix *f, const char *w) {               /* 0 normal, 1 never on the air, 2 rare */
    Call c;
    return split_call(str(w), &c) ? call_class(f, &c) : 0;
}
