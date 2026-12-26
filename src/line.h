// The received text since the last tuning, clearing or transmission: shown at once, corrected backwards afterwards.
// Always read again from the recorded lengths of marks and gaps, so a hasty reading heals when more arrives.
#include "cwq.h"
#include "cwfix.h"
#include "cwlm.h"
enum { LINE_OUT = 420, LINE_FULL = 150, LINE_GLUED = 12 };
typedef struct {
    Cwq base, view;                         // fields up to the window, and including it
    uint16_t shown_n, next_n;
    uint8_t first, word, letters;           // first: mark that begins the unfinished letter; word: ... word; letters in it
    uint8_t level, fresh, partial, overrun, blind, over;  // fresh: something new to correct; blind: no word list
    uint32_t revision, at;
    char shown[LINE_OUT], next[LINE_OUT];
    Fix fix;
    Lm lm;
} Line;

#ifdef LINE_LOG
static void log_final(Line *l, unsigned n, int gone);  // the first n characters shown are final
#else
#define log_final(l, n, gone) ((void)0)
#endif

static void line_drop(Line *l) {
    l->shown_n = l->next_n = l->first = l->word = l->letters = l->fresh = l->partial = l->overrun = l->lm.n = 0;
    l->lm.ctx0 = 0;
}

// From the decoder: a finished mark or gap, 10 ms ticks.
static void line_beat(Line *l, unsigned mark, unsigned ticks, unsigned dot) {
    Lm *m = &l->lm;
    if (ticks > 255) ticks = 255;
    if (mark) {
        if (m->n == LM_MARKS) { m->n = l->first = l->word = 0; l->overrun = 1; }  // endless noise
        m->beat[m->n].mark = ticks; m->beat[m->n].gap = 0; m->beat[m->n].dot = dot > 255 ? 255 : dot; m->beat[m->n].ch = 0;
        ++m->n;
    } else if (m->n) {
        ticks += m->beat[m->n-1].gap;
        m->beat[m->n-1].gap = ticks > 255 ? 255 : ticks;
    }
}
// From the decoder: a character it has just decided on, or the blank before it.
static void line_letter(Line *l, char ch) {
    if (ch == ' ') { l->word = l->first; l->letters = 0; l->fresh = 1; return; }
    if (l->first < l->lm.n) { l->lm.beat[l->first].ch = ch; l->first = l->lm.n; }
    if (++l->letters >= LINE_GLUED && !(l->letters & 3)) l->fresh = 1;
    if (l->lm.n >= LINE_FULL) l->fresh = 1;
}

static void line_feed(Cwq *q, const char *s, unsigned n) {
    while (n--) cwq_char(q, *s++);
    cwq_char(q, ' ');
}

// Noise reads as E, T, I ...: such a run is not text.
static int line_noise(const char *s, unsigned n) {
    for (; n; --n, ++s) if (*s != 'E' && *s != 'T' && *s != 'I' && *s != '~') return 0;
    return 1;
}
static void line_quiet(Line *l) {
    unsigned at = 0, to = 0, n = l->next_n;
    char *t = l->next;
    while (at < n) {
        unsigned end = at, count = 0, next, words = 0;
        for (next = at; next < n; ) {       // consecutive pieces of nothing but these letters
            unsigned e = next;
            while (e < n && t[e] != ' ') ++e;
            if (e == next || !line_noise(t+next, e-next)) break;
            count += e-next; ++words;
            end = e;
            next = e < n ? e+1 : e;
        }
        if (count >= 3 && (words >= 2 || count > 4)) { at = next; continue; }
        if (end == at) while (end < n && t[end] != ' ') ++end;
        while (at < end) t[to++] = t[at++];
        if (at < n) t[to++] = t[at++];
    }
    l->next_n = to;
}

// Read the window into next[]; all: also the last word (the station paused).
static void line_fix(Line *l, int all) {
    Lm *m = &l->lm;
    unsigned n = m->n, end = all || l->letters >= LINE_GLUED || n >= LINE_FULL ? l->first : l->word, k;
    l->next_n = 0;
    l->fresh = 0;
    if (l->level) {
        m->n = end;
        l->next_n = lm_read(m, l->blind ? 2 : l->level == FIX_SPACES, all);
        m->n = n;
        for (k = 0; k < l->next_n; ++k) l->next[k] = m->out[k];
        line_quiet(l);
        l->view = l->base;
        line_feed(&l->view, l->next, l->next_n);
    } else {
        end = 0;                            // As the decoder gave it.
        for (k = 0; k < l->shown_n; ++k) l->next[k] = l->shown[k];
        l->next_n = l->shown_n;
        return;
    }
    if (end < l->first) {
        if (l->next_n && l->next[l->next_n-1] != ' ') l->next[l->next_n++] = ' ';
        for (k = end; k < l->first && l->next_n < LINE_OUT; ++k) if (m->beat[k].ch) l->next[l->next_n++] = m->beat[k].ch;
    }
}

// Forget the older half of a long window; its fields stay in base. shown[] is up to date.
static void line_trim(Line *l) {
    unsigned at, k, cut, skip = 0;
    if (l->lm.n < LINE_FULL) return;
    if (!l->level) { log_final(l, l->shown_n, 1); line_drop(l); return; }
    cut = lm_trim(&l->lm, &at);
    // Blanks and noise may have been taken out of the text: count the words from the end.
    unsigned words = 0;
    for (k = cut; k < l->lm.outs; ++k) if (l->lm.out[k] != ' ' && (k == cut || l->lm.out[k-1] == ' ')) ++words;
    for (skip = l->shown_n; words && skip; --words) {
        while (skip && l->shown[skip-1] == ' ') --skip;
        while (skip && l->shown[skip-1] != ' ') --skip;
    }
    log_final(l, skip, 1);
    line_feed(&l->base, l->shown, skip);
    for (k = skip; k < l->shown_n; ++k) l->shown[k-skip] = l->shown[k];
    l->shown_n -= skip;
    l->first = l->first > at ? l->first-at : 0;
    l->word = l->word > at ? l->word-at : 0;
}

// Another transmission begins with the last count characters of the decoder.
static void line_restart(Line *l, unsigned count) {
    Lm *m = &l->lm;
    unsigned at = l->first, n = 0;
    while (at && n < count) if (m->beat[--at].ch) ++n;
    lm_keep(m, m->tokens);
    for (unsigned i = at; i < m->n; ++i) m->beat[i-at] = m->beat[i];
    m->n -= at;
    l->first -= at;
    l->word = l->word > at ? l->word-at : 0;
    l->shown_n = l->next_n = l->partial = l->overrun = m->ctx0 = 0;
    l->letters = n;
    l->base = l->view;
}
// Another station: its hand is not known yet. The marks received since stay.
static void line_other(Line *l) {
    unsigned n = l->lm.n;
    lm_reset(&l->lm);
    l->lm.n = n;
    cwq_reset(&l->base);
    l->view = l->base;
}
// The text ends with a closing: SK, 73, EE.
static int line_closed(const Line *l) {
    unsigned n = l->shown_n, b;
    while (n && (l->shown[n-1] == ' ' || l->shown[n-1] == '=')) --n;
    for (b = n; b && l->shown[b-1] != ' '; --b) {}
    return n-b == 2 && ((l->shown[b] == 'S' && l->shown[b+1] == 'K') || (l->shown[b] == '7' && l->shown[b+1] == '3') ||
                        (l->shown[b] == 'E' && l->shown[b+1] == 'E'));
}

// Characters that have just been shown; 1: time to correct
static int line_add(Line *l, const char *s, unsigned n) {
    if (l->overrun) { log_final(l, l->shown_n, 1); l->overrun = 0; l->shown_n = 0; l->base = l->view; }
    for (; n--; ++s) {
        if (!l->shown_n && *s == ' ') continue;
        if (l->shown_n < LINE_OUT) l->shown[l->shown_n++] = *s;
        l->partial = 1;
    }
    return l->fresh;
}
