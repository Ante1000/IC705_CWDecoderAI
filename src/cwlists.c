#include "cwlists.h"
static int up(char c) { return c >= 'A' && c <= 'Z'; }
static int num(char c) { return c >= '0' && c <= '9'; }
static unsigned len_of(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
void lists_init(Lists *l) {
    l->names = l->prefixes = l->stations = l->count = l->lost = 0;
    l->len = l->field = l->comment = l->skip = 0;
}
static void prefix_add(Lists *l) {                          /* "SP", "SN-SR", "UA9" in line[] */
    unsigned n = l->len, k = 0;
    l->len = 0;
    if (!n || !l->names) return;
    while (k < n && l->line[k] != '-') k++;
    if (!k || k > 4 || l->prefixes == CTY_PREFIXES) { l->lost++; return; }
    for (unsigned i = 0; i < 4; i++) l->prefix[l->prefixes].p[i] = i < k ? l->line[i] : 0;
    l->prefix[l->prefixes].last = k < n ? l->line[n-1] : l->line[k-1];
    l->prefix[l->prefixes].name = l->count;                 /* where the name of this line begins */
    l->prefixes++;
}
/* "Poland: 3Z HF SN-SR", the name keeps its letters */
void lists_country(Lists *l, const char *t, unsigned n) {
    for (; n--; t++) {
        char c = *t;
        if (c == '\n' || c == '\r') {
            if (l->skip) prefix_add(l);
            l->len = l->comment = l->skip = 0;              /* skip: the name has been read */
            continue;
        }
        if (c == '#') l->comment = 1;
        if (l->comment) continue;
        if (!l->skip) {
            if (c != ':') { if (l->len < sizeof l->line - 1 && (l->len || c != ' ')) l->line[l->len++] = c; continue; }
            l->skip = 1;
            if (l->names + l->len + 1 > CTY_TEXT) { l->lost++; l->comment = 1; l->len = 0; continue; }
            l->count = l->names;
            for (unsigned i = 0; i < l->len; i++) l->cty[l->names++] = l->line[i];
            l->cty[l->names++] = 0;
            l->len = 0;
        } else if (c == ' ' || c == ',' || c == '\t') prefix_add(l);
        else if (l->len < 9) l->line[l->len++] = c >= 'a' && c <= 'z' ? c - 32 : c;
    }
}
const char *lists_country_of(const Lists *l, const char *call) {
    unsigned n = 0, best = 0, at = 0;
    while (call[n] && call[n] != '/') n++;
    if (call[n] && n > 4) n = 4;                            /* SP9ABC/P: its own prefix; DL/SP9ABC: DL */
    for (unsigned i = 0; i < l->prefixes; i++) {
        const char *p = l->prefix[i].p;
        unsigned k = 0, any = 0, j, score;
        for (; k < 4 && p[k]; k++) any |= p[k] == '*';
        score = k > 1 && !any ? k + 8 : k;                  /* the longest wins; UN itself before U*9 */
        if (k > n || score <= best) continue;
        for (j = 0; j + 1 < k && (p[j] == call[j] || (p[j] == '*' && up(call[j]))); j++) {}
        if (j + 1 < k || call[j] < p[j] || call[j] > l->prefix[i].last) continue;
        best = score; at = l->prefix[i].name;
    }
    return best ? l->cty + at : 0;
}
/* "SP9ABC;PETER;SANOK" */
static void station_end(Lists *l, Fix *f, unsigned from) {
    char *s = l->stn + from;
    if (l->field) {
        while (l->field++ < 3) l->stn[l->stations++] = 0;
        if (*s) {
            fix_add(f, s, W_CALL);
            s += len_of(s) + 1;
            int plain = *s != 0;
            for (unsigned i = 0; s[i]; i++) plain &= up(s[i]);
            if (plain) fix_add(f, s, W_NAME);
            s += len_of(s) + 1;
            plain = *s != 0;
            for (unsigned i = 0; s[i]; i++) plain &= up(s[i]);
            if (plain) fix_add(f, s, W_PLACE);
            l->count = l->stations;
        } else l->stations = from;
    } else l->stations = from;
    l->field = l->len = l->comment = 0;
}
/* the country file is complete before this */
void lists_station(Lists *l, Fix *f, const char *t, unsigned n) {
    if (!l->stations) l->count = 0;
    for (; n--; t++) {
        char c = *t >= 'a' && *t <= 'z' ? *t - 32 : *t;
        if (c == '\n' || c == '\r') {
            if (l->len || l->field) station_end(l, f, l->count);
            l->comment = 0;
            continue;
        }
        if (c == '#') l->comment = 1;
        if (l->comment || l->field > 2) continue;
        if (l->count + 80 > STN_TEXT) { l->lost++; l->comment = 1; continue; }
        if (c == ';') { l->stn[l->stations++] = 0; l->field++; l->len = 0; continue; }
        if (l->len >= (l->field == 2 ? 24 : 12) || (!l->len && c == ' ')) continue;
        l->stn[l->stations++] = c; l->len++;
    }
}
const char *lists_find(const Lists *l, const char *call) {
    for (unsigned at = 0; at < l->count; ) {
        const char *s = l->stn + at, *c = call;
        while (*s && *s == *c) s++, c++;
        int hit = !*s && (!*c || *c == '/');                /* SP9ABC/P is SP9ABC too */
        unsigned name = at + len_of(l->stn + at) + 1, qth = name + len_of(l->stn + name) + 1;
        if (hit) return l->stn + name;
        at = qth + len_of(l->stn + qth) + 1;
    }
    return 0;
}
int is_locator(const char *w) {
    unsigned n = len_of(w);
    if (n != 4 && n != 6) return 0;
    if (w[0] < 'A' || w[0] > 'R' || w[1] < 'A' || w[1] > 'R' || !num(w[2]) || !num(w[3])) return 0;
    return n == 4 || (w[4] >= 'A' && w[4] <= 'X' && w[5] >= 'A' && w[5] <= 'X');
}
