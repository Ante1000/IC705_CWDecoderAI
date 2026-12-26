// The received text since the last tuning, clearing or transmission: shown at once, corrected backwards afterwards.
// Always read again from the recorded lengths of marks and gaps, so a hasty reading heals when more arrives.
// Two readings: the first gives the letters shown at once. With FIX_AI the second finds the marks again in the
// tone of the last seconds and replaces them; with FIX_SPACES, or without a pitch (WIDE), the marks are those of the first.
#include "cwq.h"
#include "cwfix.h"
#include "cwlm.h"
#include "cwsecond.h"
#ifndef SEC_HOLD
#define SEC_HOLD 600
#define SEC_AWAY 500
#endif
enum { SEC_IDLE = 300, SEC_OVER = 440, SEC_EVERY = 200, SEC_DOUBT = 800,   // 5 ms
       LINE_OUT = 420, LINE_FULL = 150, LINE_GLUED = 12 };
typedef struct { uint8_t n; Beat b[LM_MARKS]; uint32_t at[LM_MARKS]; } Marks;     // at: start, 5 ms steps of sec.now
typedef struct {
    Cwq base, view;                         // fields up to the window, and including it
    uint16_t shown_n, next_n;
    uint8_t first, word, letters;           // first: mark that begins the unfinished letter; word: ... word; letters in it
    uint8_t level, fresh, partial, overrun, blind, over;  // fresh: something new to correct; blind: no word list
    uint32_t revision, at;
    char shown[LINE_OUT], next[LINE_OUT];
    Fix fix;
    Lm lm;
    Marks one, two;                         // of the first and of the second reading
    uint8_t sure, pair, good;        // sure: marks of two that stay; pair: two is in use; good: there is Morse now
    uint32_t settled, sure_end, end, ran, hash, broke;  // settled: two is final up to here; end: of the last mark
    uint16_t wpm_dot, away;                 // away: samples of another tone, not followed yet
    Mixer other;
    int16_t kept[SEC_AWAY][2];
    Second sec;
} Line;
_Static_assert(sizeof(SecWork) <= sizeof(((Lm *)0)->cell), "the second detection works where lm_read will");

#ifdef LINE_LOG
static void log_final(Line *l, unsigned n, int gone);  // the first n characters shown are final
#else
#define log_final(l, n, gone) ((void)0)
#endif

static void marks_drop(Marks *m, unsigned k) {
    for (unsigned i = k; i < m->n; ++i) { m->b[i-k] = m->b[i]; m->at[i-k] = m->at[i]; }
    m->n -= k;
}
static void first_drop(Line *l, unsigned k) {
    marks_drop(&l->one, k);
    l->first = l->first > k ? l->first-k : 0;
    l->word = l->word > k ? l->word-k : 0;
}
static void second_drop(Line *l, unsigned k) {
    marks_drop(&l->two, k);
    l->sure = l->sure > k ? l->sure-k : 0;
    l->hash = 0;
}
static int before(uint32_t a, uint32_t b) { return (int32_t)(a-b) < 0; }
static void line_drop(Line *l) {
    l->shown_n = l->next_n = l->first = l->word = l->letters = l->fresh = l->partial = l->overrun = l->one.n = l->two.n = l->sure = 0;
    l->lm.ctx0 = l->good = l->hash = 0;
    l->settled = l->sure_end = l->end = l->sec.now;
}

// The first marks of a station come all at once, when its speed is known: each ended before the next began,
// and the last one before the tone or silence of now, which has lasted some ticks.
static void line_times(Line *l, unsigned tone, unsigned ticks) {
    Marks *m = &l->one;
    uint32_t end = l->sec.now-2*ticks;
    for (unsigned i = m->n; i--;) {
        end -= 2*(m->b[i].mark+(tone ? m->b[i].gap : 0));
        tone = 1;
        if (!before(end, m->at[i])) break;
        m->at[i] = end;
    }
}
// From the decoder: a finished mark or gap, 10 ms ticks.
static void line_beat(Line *l, unsigned mark, unsigned ticks, unsigned dot) {
    Marks *m = &l->one;
    if (ticks > 255) ticks = 255;
    if (mark) {
        if (m->n == LM_MARKS) {             // endless noise
            if (l->pair) first_drop(l, LM_MARKS/2);
            else { m->n = l->first = l->word = 0; l->overrun = 1; }
        }
        m->b[m->n].mark = ticks; m->b[m->n].gap = 0; m->b[m->n].dot = dot > 255 ? 255 : dot; m->b[m->n].ch = 0;
        m->at[m->n++] = l->sec.now-2*ticks;
    } else if (m->n) {
        ticks += m->b[m->n-1].gap;
        m->b[m->n-1].gap = ticks > 255 ? 255 : ticks;
    }
}
// The letter being received is lost: tuning, transmitting, another station.
static void line_unfinished(Line *l) { l->one.n = l->first; }
// From the decoder: a character it has just decided on, or the blank before it.
static void line_letter(Line *l, char ch) {
    if (ch == ' ') { l->word = l->first; l->letters = 0; l->fresh = 1; return; }
    if (l->first < l->one.n) { l->one.b[l->first].ch = ch; l->first = l->one.n; }
    if (++l->letters >= LINE_GLUED && !(l->letters & 3)) l->fresh = 1;
    if (l->one.n >= LINE_FULL) l->fresh = 1;
}

static unsigned noise_reject(void);     // 0 low, 1 normal, 2 high
static unsigned sec_fit(void) { return noise_reject() > 1 ? SEC_FIT_HIGH : SEC_FIT; }
// Second reading of a piece; its marks that begin in from..to follow those of two.
static void second_piece(Line *l, uint32_t from, uint32_t to, uint32_t last) {
    Marks *m = &l->two;
    SecWork *w = (SecWork *)l->lm.cell;
    uint32_t a = from-l->sec.start > SEC_SIDE ? from-SEC_SIDE : l->sec.start;
    unsigned n = sec_read(&l->sec, w, a, last, 0, l->wpm_dot, dot_low(), dot_high(), sec_fit());
    l->good = n != 0;
    if (!n) return;
    for (unsigned i = 0; i < n; i += 2) {
        uint32_t p = a+w->edge[i], q = a+w->edge[i+1];
        unsigned len = (q-p+1)/2, gap = (p-l->end+1)/2;
        if (before(p, from) || !before(p, to) || (m->n && before(p, l->end)) || m->n == LM_MARKS) continue;
        if (m->n) m->b[m->n-1].gap = gap > 255 ? 255 : gap;
        m->b[m->n].mark = len > 255 ? 255 : len ? len : 1; m->b[m->n].gap = 0; m->b[m->n].dot = (l->sec.dot+16) >> 5;
        m->at[m->n++] = p;
        l->end = q;
    }
}
// final: no more of this will come
static void second_run(Line *l, int final) {
    Second *s = &l->sec;
    Marks *m = &l->two;
    if (before(l->settled, s->start)) l->settled = s->start;
    uint32_t now = s->now-l->away;           // what came since is on another tone
    if (before(now, l->settled)) now = l->settled;
    m->n = l->sure;
    l->end = l->sure_end;
    l->ran = s->now;
    while (now-l->settled >= SEC_PART+SEC_SIDE || (final && now != l->settled)) {
        uint32_t to = l->settled+SEC_PART, last = to+SEC_SIDE;
        if (now-l->settled <= SEC_PART+SEC_SIDE && final) to = last = now;
        second_piece(l, l->settled, to, last);
        l->settled = to;
        l->sure = m->n;
        l->sure_end = l->end;
    }
    if (now != l->settled) second_piece(l, l->settled, now, now);
    if (l->good) l->wpm_dot = s->dot;
    if (m->n) {
        unsigned gap = (s->now-l->end)/2;
        m->b[m->n-1].gap = gap > 255 || final ? 255 : gap;
    }
    for (unsigned i = 0, k, bits; i < m->n; i = k+1) {     // the letters by simple limits: a hint for lm_read
        for (k = i, bits = 1;; ++k) {
            bits = bits > 127 ? 255 : bits*2+(m->b[k].mark > 2*m->b[k].dot);
            m->b[k].ch = 0;
            if (k+1 == m->n || 5*m->b[k].gap >= 9*m->b[k].dot) break;
        }
        m->b[i].ch = bits < 128 && alphabet[bits] ? alphabet[bits] : '~';
    }
}
// Reception was interrupted.
static void line_break(Line *l) {
    line_unfinished(l);
    if (l->pair && l->sec.now != l->settled) second_run(l, 1);
    sec_reset(&l->sec);
    l->sec.mix.hz = 0;
    l->sure_end = l->end = l->settled = l->broke = l->sec.now;
    if (l->two.n) l->sure_end = l->end -= 510;  // a long gap
}

static void line_feed(Cwq *q, const char *s, unsigned n) {
    while (n--) cwq_char(q, *s++);
    cwq_char(q, ' ');
}

// Noise reads as E, T, I ...: such a run is not text. NOISE REJECT HIGH: neither are long pieces of 1.65 marks
// a letter or less (TENNESSEE has 1.67), nor, by more, three or four and more very short pieces with A, N, M, S too.
static int line_noise(const char *s, unsigned n, unsigned more) {
    static const char marks[] = "24431434243422344331343444";
    unsigned sum = 0, only = 1;
    for (unsigned i = 0; i < n; ++i) {
        unsigned c = (unsigned char)s[i], m = c-'A' < 26 ? marks[c-'A']-'0' : c == '~' ? 1 : 5;
        sum += m;
        if (m > 1 && c != 'I' && !(more && (m == 2 || c == 'S'))) only = 0;
    }
    return only || (noise_reject() > 1 && n >= 8 && 20*sum <= 33*n);
}
static void line_quiet(Line *l) {
    for (unsigned more = 0; more < noise_reject(); ++more) {
        unsigned at = 0, to = 0, n = l->next_n;
        char *t = l->next;
        while (at < n) {
            unsigned end = at, count = 0, next, words = 0;
            for (next = at; next < n; ) {       // consecutive pieces of nothing but these letters
                unsigned e = next;
                while (e < n && t[e] != ' ') ++e;
                if (e == next || !line_noise(t+next, e-next, more)) break;
                count += e-next; ++words;
                end = e;
                next = e < n ? e+1 : e;
            }
            if (more ? (words >= 3 && 2*count <= 3*words) || (words >= 4 && count <= 2*words) : count >= 3 && (words >= 2 || count > 4)) { at = next; continue; }
            if (more) for (end = at; end < n && t[end] != ' '; ) ++end;     // the run may begin at the next piece
            if (end == at) while (end < n && t[end] != ' ') ++end;
            while (at < end) t[to++] = t[at++];
            if (at < n) t[to++] = t[at++];
        }
        l->next_n = to;
    }
}

// Every 10 ms of reception. hz: the pitch the first reading uses, 0: none.
static void line_sound(Line *l, const int16_t *pcm, unsigned hz) {
    Second *s = &l->sec;
    int d = (int)hz-s->mix.hz, o = (int)hz-l->other.hz;
    // The pitch leaves a station that can be read: noise, or somebody louder? Wait before following, but keep the new tone.
    if (hz && s->mix.hz && (d >= 60 || d <= -60) && l->good && s->now-l->end < SEC_HOLD && l->away < SEC_AWAY) {
        if (!l->away || o >= 25 || o <= -25) { l->away = 0; l->other.hz = hz; l->other.step = hz*536871u; }
        sec_mix(&l->other, pcm, l->kept+l->away);
        l->away += 2;
        sec_feed(s, pcm);
        return;
    }
    unsigned kept = hz && o < 25 && o > -25 ? l->away : 0;
    if (s->mix.hz && (!hz || d >= 60 || d <= -60)) {
        line_break(l);
        if (kept) {
            uint32_t from = s->now-kept;
            for (unsigned i = 0; i < kept; ++i) for (unsigned k = 0; k < 2; ++k) sec_at(s, from+i)[k] = l->kept[i][k];
            s->mix = l->other;
            s->start = l->settled = from;
            l->sure_end = l->end = l->two.n ? from-510 : from;
            if (hz != s->mix.hz) sec_tune(s, hz);
        }
    }
    l->away = 0;
    if (hz) { sec_tune(s, hz); sec_feed(s, pcm); }
    else { s->now += 2; s->start = s->now; s->mix.hz = 0; }
}

static void line_put(Line *l, char c) { if (l->next_n < LINE_OUT) l->next[l->next_n++] = c; }

// The marks of the second reading into next[], then what only the first has.
static int second_fix(Line *l, int all) {
    Marks *m = &l->two;
    Lm *lm = &l->lm;
    unsigned end = 0, whole = 0, letters = 0, k;
    uint32_t hash = 2166136261u, from;
    from = l->end;
    second_run(l, 0);
    if (from != l->end) l->over = 0;
    if (l->sec.now-l->end > SEC_IDLE) all = 1;
    for (k = 0; k < m->n; ++k) {
        if (m->b[k].ch) ++letters;
        if (k+1 < m->n ? !m->b[k+1].ch : 5*m->b[k].gap < 9*m->b[k].dot) continue;
        whole = k+1;
        if (m->b[k].gap >= 5*m->b[k].dot) { end = k+1; letters = 0; }
    }
    l->partial = !all;
    if (all) end = whole = m->n;
    else if (letters >= LINE_GLUED || whole >= LINE_FULL) end = whole;
    for (k = 0; k < end; ++k) {
        hash = (hash^(m->b[k].mark | m->b[k].gap << 8 | m->b[k].dot << 16))*16777619u;
        if (k+1 == end) hash |= 1;
    }
    if (hash != l->hash || !end) {
        lm->n = end;
        for (k = 0; k < end; ++k) lm->beat[k] = m->b[k];
        if (end) lm_read(lm, l->blind ? 2 : 0, all); else lm->outs = lm->tokens = 0;
        l->hash = end ? hash : 0;
    }
    for (k = 0; k < lm->outs; ++k) line_put(l, lm->out[k]);
    line_quiet(l);
    l->view = l->base;
    line_feed(&l->view, l->next, l->next_n);
    if (all && l->good) return end;
    if (l->next_n && l->next[l->next_n-1] != ' ') line_put(l, ' ');
    // The unfinished word: letters of the second reading as far as it goes. No Morse there: the first may still be right.
    from = whole < m->n ? m->at[whole]-6 : m->n ? l->end : l->settled;
    if (!l->good) { from = l->sec.now-SEC_DOUBT; if (before(from, l->end) && m->n) from = l->end; }
    for (k = end; k < whole; ++k) if (m->b[k].ch) line_put(l, m->b[k].ch);
    for (k = 0; k < l->first; ++k) if (l->one.b[k].ch && !before(l->one.at[k], from)) line_put(l, l->one.b[k].ch);
    return end;
}

// Read the window into next[]; all: also the last word (the station paused).
static void line_fix(Line *l, int all) {
    Lm *m = &l->lm;
    unsigned n = l->one.n, end = all || l->letters >= LINE_GLUED || n >= LINE_FULL ? l->first : l->word, k;
    l->next_n = 0;
    l->fresh = 0;
    if (l->pair) { second_fix(l, all); return; }
    if (l->level) {
        m->n = end;
        for (k = 0; k < end; ++k) m->beat[k] = l->one.b[k];
        l->next_n = lm_read(m, l->blind ? 2 : l->level == FIX_SPACES, all);
        for (k = 0; k < l->next_n; ++k) l->next[k] = m->out[k];
        line_quiet(l);
        l->view = l->base;
        line_feed(&l->view, l->next, l->next_n);
    } else {
        for (k = 0; k < l->shown_n; ++k) l->next[k] = l->shown[k];  // As the decoder gave it.
        l->next_n = l->shown_n;
        return;
    }
    if (end < l->first) {
        if (l->next_n && l->next[l->next_n-1] != ' ') line_put(l, ' ');
        for (k = end; k < l->first; ++k) if (l->one.b[k].ch) line_put(l, l->one.b[k].ch);
    }
}

// Forget the older half of a long window; its fields stay in base. shown[] is up to date.
static void line_trim(Line *l) {
    unsigned at, k, cut, skip = 0;
    Marks *m = l->pair ? &l->two : &l->one;
    if (m->n < LINE_FULL) return;
    if (!l->level) { log_final(l, l->shown_n, 1); line_drop(l); return; }
    if (!l->pair) {
        l->lm.n = m->n;
        for (k = 0; k < m->n; ++k) l->lm.beat[k] = m->b[k];
    } else if (l->lm.n < m->n/2) return;    // Not read yet: a long word at the end.
    cut = lm_trim(&l->lm, &at);
    // Blanks and noise may have been taken out of the text: count the words from the end.
    unsigned words = 0;
    for (k = cut; k < l->lm.outs; ++k) if (l->lm.out[k] != ' ' && (k == cut || l->lm.out[k-1] == ' ')) ++words;
    skip = l->shown_n;
    if (l->pair) while (skip && l->shown[skip-1] != ' ') --skip;     // the unfinished word: not in out[]
    for (; words && skip; --words) {
        while (skip && l->shown[skip-1] == ' ') --skip;
        while (skip && l->shown[skip-1] != ' ') --skip;
    }
    log_final(l, skip, 1);
    line_feed(&l->base, l->shown, skip);
    for (k = skip; k < l->shown_n; ++k) l->shown[k-skip] = l->shown[k];
    l->shown_n -= skip;
    if (!l->pair) { first_drop(l, at); return; }
    unsigned gap = m->b[at-1].gap;
    uint32_t from = at < m->n ? m->at[at]-(gap > 200 ? 200 : gap) : l->end;
    if (before(l->settled, from)) { l->settled = from; l->sure = at; l->sure_end = from; }
    second_drop(l, at);
    for (k = 0; k < l->one.n && before(l->one.at[k], from); ++k) {}
    first_drop(l, k);
}

// Another transmission begins with the last count characters of the decoder.
static void line_restart(Line *l, unsigned count) {
    Marks *m = &l->one;
    unsigned at = l->first, n = 0;
    uint32_t from;
    while (at && n < count) if (m->b[--at].ch) ++n;
    lm_keep(&l->lm, l->lm.tokens);
    from = at < m->n ? m->at[at]-10 : before(l->sec.now-SEC_EVERY*2, l->broke) ? l->broke : l->sec.now;
    first_drop(l, at);
    l->two.n = l->sure = 0;
    l->hash = 0;
    if (before(l->settled, from)) l->settled = from;
    if (before(l->sec.start, from)) l->sec.start = before(l->sec.now, from) ? l->sec.now : from;
    l->sure_end = l->end = l->settled;
    l->shown_n = l->next_n = l->partial = l->overrun = l->lm.ctx0 = 0;
    l->letters = n;
    l->base = l->view;
}
// Another station: its hand is not known yet. The marks received since stay.
static void line_other(Line *l) {
    lm_reset(&l->lm);
    l->wpm_dot = 0;
    cwq_reset(&l->base);
    l->view = l->base;
}
// The key NO AI / AIF / AIF+AC, and WIDE: which reading counts.
static void line_level(Line *l, unsigned level, int tone) {
    int pair = level == FIX_AI && tone;
    if (pair && !l->pair) {                 // What the first reading has, as far as the sound is gone.
        uint32_t from = l->sec.start;
        unsigned k = 0;
        l->two.n = 0;
        while (k < l->first && (before(l->one.at[k], from) || (k && !l->one.b[k].ch))) ++k;
        if (k < l->one.n && before(from, l->one.at[k])) from = l->one.at[k]-10;
        if (k == l->one.n && k) from = l->sec.now;
        if (!l->one.n && before(from, l->settled)) from = l->settled;   // an empty window: nothing from before it
        for (unsigned i = 0; i < k; ++i) { l->two.b[i] = l->one.b[i]; l->two.at[i] = l->one.at[i]; }
        l->two.n = l->sure = k;
        l->settled = from;
        l->sure_end = l->end = k ? l->two.at[k-1]+2*l->two.b[k-1].mark : from;
        if (before(l->sec.start, from)) l->sec.start = from;
        l->hash = 0;
    } else if (!pair && l->pair) {
        // The text of the second reading is better than what the first has: it stays, and a new window begins.
        log_final(l, l->shown_n, 1);
        line_feed(&l->base, l->shown, l->shown_n);
        l->view = l->base;
        line_drop(l);
    }
    l->pair = pair;
    l->level = level;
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
    return l->fresh && (!l->pair || l->sec.now-l->ran >= SEC_EVERY/2);
}
// Time for the second reading, also if the first finds nothing.
static int line_due(const Line *l) {
    uint32_t since = l->sec.now-l->ran;
    return l->pair && since >= SEC_EVERY && (l->fresh || since >= SEC_EVERY*3/2);
}
