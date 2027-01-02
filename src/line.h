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
enum { SEC_DONE = 60, SEC_AFTER = 40, SEC_SEEN = 20, SEC_IDLE = 300, SEC_OVER = 440, SEC_DOUBT = 800,   // 5 ms
       SEC_EVERY = 300, SEC_EVERY_LOW = 600,   // from one second reading to the next; AI CORR LOW: half as often while letters arrive
       SEC_WAIT = 200,                         // the longest the second reading waits for the first
       SEC_BACK = 400,                         // sound from before another transmission that may belong to it
       LINE_OUT = 420, LINE_FULL = 150, LINE_GLUED = 12 };
typedef struct { uint8_t n; Beat b[LM_MARKS]; uint32_t at[LM_MARKS]; } Marks;     // at: start, 5 ms steps of sec.now
typedef struct { uint32_t checked, junk, all; uint8_t up, n; char w[10]; } Auto;  // up: steps above NORMAL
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
    uint16_t gap, lead;                     // gap: the same for the pause before the jump, set by the caller
    uint16_t wpm_dot, away;                 // away: samples of another tone, not followed yet
    Mixer other;
    int16_t kept[SEC_AWAY][2];
    Second sec;
    uint16_t cut, tail;                     // cut: a place in next[] that line_quiet() follows; tail: letters after the read words
    uint8_t hidden, noisy;                  // hidden: cut lies within noise left out; noisy: the window begins within such noise
    uint32_t weighed;                       // words up to here have been compared with the first reading
    Auto au;                                // the noise step
    char last[CWQ_CALL+1];                  // the newest word that is final
    uint16_t gone;                          // how often the call of the field has left the window
    uint8_t gaps[16], gap_n, ends;          // the sender's last pauses, 1/16 dot, and the one that ends a word (line_gap)
    uint32_t gap_at;                        // of the second reading's marks those up to here have been counted
    uint8_t corr;                           // AI CORR of the settings page: 0 HIGH, 1 MID, 2 LOW
    uint8_t blank;                          // the next letter of the first reading begins a word
} Line;
_Static_assert(sizeof(SecWork) <= sizeof(((Lm *)0)->cell), "the second detection works where lm_read will");

enum { BLANK = 0x80 };                      // with a letter in one.b[].ch: it begins a word

#ifdef LINE_LOG
static void log_final(Line *l, unsigned n, int gone, uint32_t to);  // the first n characters shown are final
#else
#define log_final(l, n, gone, to) ((void)0)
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
    l->last[0] = 0;
    l->shown_n = l->next_n = l->first = l->word = l->letters = l->fresh = l->partial = l->overrun = l->one.n = l->two.n = l->sure = l->noisy = 0;
    l->good = l->hash = 0;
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
// The pause that ends a word, in 1/16 dot: 5 dots for the usual hand, more for one that sends its letters far apart.
// Most pauses longer than those within a letter stand between letters, so the middle one of the last 16 tells.
enum { ENDS = 80, ENDS_MOST = 150 };
static void line_gap(Line *l, const Beat *b) {
    unsigned r = lm_div(b->gap*16u, b->dot), n, mid = 0;
    if (r < 24 || r > 255) return;
    l->gaps[l->gap_n++ & 15] = r;
    if (l->gap_n == 32) l->gap_n = 16;
    n = l->gap_n < 16 ? l->gap_n : 16;
    if (n < 8) return;
    for (unsigned i = 0; i < n; ++i) {
        unsigned less = 0;
        for (unsigned k = 0; k < n; ++k) less += l->gaps[k] < l->gaps[i] || (l->gaps[k] == l->gaps[i] && k < i);
        if (less == n/2) mid = l->gaps[i];
    }
    mid = mid*5/3;
    l->ends = mid < 100 ? 0 : mid > ENDS_MOST ? ENDS_MOST : mid;       // 0: as usual
}
static int line_ends(const Line *l, const Beat *b) { return b->gap*16 >= (l->ends ? l->ends : ENDS)*b->dot || b->gap == 255; }
// From the decoder: a finished mark or gap, 10 ms ticks.
static void line_beat(Line *l, unsigned mark, unsigned ticks, unsigned dot) {
    Marks *m = &l->one;
    if (ticks > 255) ticks = 255;
    if (mark) {
        if (m->n && !l->pair) line_gap(l, &m->b[m->n-1]);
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
    l->blank |= ch == ' ';
    if (ch == ' ' && l->ends && l->first && !line_ends(l, &l->one.b[l->first-1])) return;
    if (ch == ' ') { l->word = l->first; l->letters = 0; l->fresh = 1; return; }
    if (l->first < l->one.n) { l->one.b[l->first].ch = ch | (l->blank ? BLANK : 0); l->first = l->one.n; l->blank = 0; }
    if (++l->letters >= LINE_GLUED && !(l->letters & 3)) l->fresh = 1;
    if (l->one.n >= LINE_FULL) l->fresh = 1;
}

// How lm_read treats the letters. HIGH: the lists may change them; MID: only into a word of the lists or a call or
// name the reader has read itself (what it has read just once does not replace a call sign as heard), the rest
// stays as heard; LOW and AIF: they stay as heard. 2: no lists at all. In HIGH and MID a word of the lists with up
// to 3 letters changes none of them: by chance clusters would make such words all the time. Reports and 73 may:
// figures do not come by chance.
// A call sign that was read before, in text that is final by now, and is heard again: certainly right.
static int line_proved(const Line *l, const char *w) {
    const Lm *m = &l->lm;
    if (!cwq_is_call(w)) return 0;
    for (unsigned i = 1; i < LM_CALLS; ++i) {
        unsigned k = 0;
        if (!m->extra_kept[i]) continue;
        while (w[k] && m->extra[i][k] == w[k]) ++k;
        if (!w[k] && !m->extra[i][k]) return 1;
    }
    return 0;
}
// A new call that the first reading has as one word, parted here at pauses no longer than the others in it.
static int line_even(const Line *l, const Lm *m, const char *w, unsigned t, unsigned e) {
    const Marks *o = &l->one;
    unsigned from = m->token[t].mark, to = e < m->tokens ? m->token[e].mark : m->n, in = 0, low = 255, high = 0, next = t+1, x, k;
    if (!l->pair || !cwq_is_call(w)) return 0;
    for (x = from+1; x < to; ++x) if (m->beat[x].ch) {
        unsigned gap = m->beat[x-1].gap;
        if (gap < low) low = gap;
        if (next < e && m->token[next].mark == x) { ++next; if (gap > high) high = gap; }
        else if (gap > in) in = gap;
    }
    if (next != e || (20*high > 23*in && (e-t < 4 || 2*high > 3*low))) return 0;
    for (k = 0; k < l->first && before(o->at[k]+40, l->two.at[from]); ++k) {}
    for (; k < l->first && before(o->at[k], l->two.at[from]+40); ++k) if (!k || (o->b[k].ch & BLANK)) {
        const char *c = w;
        for (x = k; x < l->first && (x == k || !(o->b[x].ch & BLANK)); ++x) if (o->b[x].ch && *c++ != (char)(o->b[x].ch & ~BLANK)) break;
        if ((x == l->first || (x > k && (o->b[x].ch & BLANK))) && !*c && c-w > 2) return 1;
    }
    return 0;
}
// The pieces of a proved call are one word: the lists, or an uneven pause, have parted it.
static unsigned line_join(const Line *l, Lm *m) {
    for (unsigned t = 0; t+1 < m->tokens; ++t) {
        char w[CWQ_CALL+1];
        unsigned n = 0, e, i, at = m->token[t].at, cut;
        for (e = t; e < m->tokens && n+m->token[e].len <= CWQ_CALL; ) {
            for (i = 0; i < m->token[e].len; ++i) w[n++] = m->out[m->token[e].at+i];
            w[n] = 0;
            cut = e++ - t;
            if (!line_proved(l, w) && !(cut && line_even(l, m, w, t, e))) continue;
            if (!cut) break;
            for (i = 0; i < n; ++i) m->out[at+i] = w[i];
            for (i = at+n; i+cut < m->outs; ++i) m->out[i] = m->out[i+cut];
            m->outs -= cut;
            m->token[t].len = n; m->token[t].word = 0;
            for (; e < m->tokens; ++e) { m->token[e-cut] = m->token[e]; m->token[e-cut].at -= cut; }
            m->tokens -= cut;
            break;
        }
    }
    return m->outs;
}
static unsigned line_read(const Line *l, Lm *m) {
    if (l->ends) { m->letter = l->ends*3/5; m->blank = l->ends*7/5; }
    unsigned change = !l->blind && l->level != FIX_SPACES && l->corr != 2;
    lm_read(m, l->blind ? 2 : !change);
    if (!change) return line_join(l, m);
    char *old = (char *)m->cell;                    // free once the reading is done
    unsigned o = 0;
    for (unsigned i = 0; i < m->outs; ++i) old[i] = m->out[i];
    for (unsigned t = 0; t < m->tokens; ++t) {
        unsigned from = m->token[t].mark, to = t+1 < m->tokens ? m->token[t+1].mark : m->n;
        unsigned at = m->token[t].at, len = m->token[t].len, word = m->token[t].word, space = o != 0;
        unsigned read = !l->corr || word;           // MID: anything but a word of the lists as heard
        if (read) {
            char heard[CWQ_CALL+1];
            unsigned n = 0;
            for (unsigned i = from; i < to; ++i)
                if (m->beat[i].ch) {
                    if (n == CWQ_CALL) { n = 0; break; }
                    heard[n++] = m->beat[i].ch;
                }
            heard[n] = 0;
            if (line_proved(l, heard)) read = 0;
            // Its own single guess over a call as heard: never in MID; in HIGH only if the marks carry the guess as well.
            else if (word > 60000 && m->extra_cost[word-60000] > LM_TWICE && cwq_is_call(heard)) read = !l->corr && lm_plain(m, from, to, old+at, len);
        }
        if (word && word < 60000 && len < 4 && (uint8_t)(old[at]-'0') > 9) {     // from 60000: calls known here
            unsigned n = 0;
            for (unsigned i = from; i < to; ++i) if (m->beat[i].ch) { read &= n < len && old[at+n] == m->beat[i].ch; ++n; }
            read &= n == len;
        }
        if (space && o < 255) m->out[o++] = ' ';
        unsigned start = o;
        if (read)
            for (unsigned i = 0; i < len && o < 256; ++i) m->out[o++] = old[at+i];
        else
            for (unsigned i = from; i < to && o < 256; ++i) { if (m->beat[i].ch) m->out[o++] = m->beat[i].ch; }
        if (space && o == start) --o, --start;      // nothing heard here: no second space
        m->token[t].at = start; m->token[t].len = o-start;
    }
    m->outs = o;
    return line_join(l, m);
}

// How hard noise is rejected: three steps, 0 to 2, that move by themselves (au_heard).
static unsigned noise_pos(void);
static unsigned noise_reject(void) { return noise_pos() ? 3 : 2; }     // the ways of line_noise() in use
static int line_noise(const Line *l, const char *s, unsigned n, unsigned more);
// Letters that noise does not make so easily: not E, T, I or unread. CQ, DE, TU, BK, K and 73 count as enough.
static unsigned line_strong(const char *w, unsigned n) {
    static const char *const calls[] = {"CQ", "DE", "TU", "BK", "K", "73"};
    unsigned strong = 0;
    for (unsigned i = 0; i < 6; ++i) {
        unsigned k = 0;
        while (k < n && calls[i][k] == w[k]) ++k;
        if (k == n && !calls[i][k]) return 3;
    }
    for (unsigned i = 0; i < n; ++i) strong += w[i] != 'E' && w[i] != 'T' && w[i] != 'I' && w[i] != '~';
    return strong;
}
// In a pause the second reading makes letters of noise. A word with fewer than two such letters where the first reading
// has not found a single letter is not one. Each word is judged once, when its marks are final.
static void second_weigh(Line *l) {
    Marks *m = &l->two;
    char w[8];
    for (unsigned i = 0, k; i < l->sure; i = k) {
        unsigned n = 0, marks, heard = 0;
        for (k = i; k < l->sure; ++k) {
            if (m->b[k].ch) { if (n < sizeof w) w[n] = m->b[k].ch; ++n; }
            if (line_ends(l, &m->b[k])) { ++k; break; }
        }
        marks = k-i;
        if (before(m->at[i], l->weighed)) continue;
        if (k == l->sure && !line_ends(l, &m->b[k-1])) return;     // not all of it is final
        l->weighed = m->at[k-1]+1;
        for (unsigned j = 0; j < l->one.n; ++j)
            if (l->one.b[j].ch && !before(l->one.at[j]+60, m->at[i]) && before(l->one.at[j], l->weighed+60)) heard = 1;
        if (heard || !n || (n == 4 && w[0] == 'T' && w[1] == 'E' && w[2] == 'S' && w[3] == 'T')) continue;
        if (line_strong(w, n < sizeof w ? n : sizeof w) >= 2 && (n < 4 || 20*marks > 33*n)) continue;
        for (unsigned j = k; j < m->n; ++j) { m->b[j-marks] = m->b[j]; m->at[j-marks] = m->at[j]; }
        m->n -= marks;
        l->sure -= marks;
        if (i) m->b[i-1].gap = 255;
        k = i;
    }
}
// The limit for the rhythm of a piece; the limit for a word of a piece read (percent of it); and up to what misfit
// of the whole piece its words are still looked at one by one.
static const uint16_t noise_fit[3] = {SEC_FIT_NORMAL, 7200, SEC_FIT_HIGH}, noise_drop[3] = {250, 225, 200};
enum { NOISE_RESCUE = 10000 };
// Second reading of a piece; its marks that begin in from..to follow those of two.
static void second_piece(Line *l, uint32_t from, uint32_t to, uint32_t last) {
    Marks *m = &l->two;
    SecWork *w = (SecWork *)l->lm.cell;
    uint32_t a = from-l->sec.start > SEC_SIDE ? from-SEC_SIDE : l->sec.start;
    unsigned p = noise_pos();
    unsigned n = sec_read(&l->sec, w, a, last, 0, l->wpm_dot, dot_low(), dot_high(), noise_fit[p], noise_fit[p]*noise_drop[p]/100, NOISE_RESCUE);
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
static uint32_t mark_end(const Marks *m, unsigned i) { return m->at[i]+2*m->b[i].mark; }
// What lies behind mark i of the second reading begins at `to` - or at a letter of the first before that, which the
// second has not found yet.
static uint32_t line_behind(const Line *l, unsigned i, uint32_t to) {
    const Marks *o = &l->one;
    uint32_t end = mark_end(&l->two, i)+l->two.b[i].dot;
    unsigned k = 0;
    while (k < l->first && (!o->b[k].ch || before(o->at[k], end))) ++k;
    return k < l->first && before(o->at[k]-10, to) ? o->at[k]-10 : to;
}
// Words that have had SEC_AFTER of sound behind them stay as they are read now: neither noise nor another station that
// comes later shall change them. seen: how far the sound went at the reading that the marks come from.
static void line_settle(Line *l, uint32_t now, uint32_t seen) {
    Marks *m = &l->two;
    if (!l->good) return;
    for (unsigned i = m->n; i-- > l->sure+1; ) {
        uint32_t end = m->at[i-1]+2*m->b[i-1].mark;
        if (before(now, end+SEC_AFTER) || before(seen, end+SEC_SEEN) || !line_ends(l, &m->b[i-1])) continue;
        if (before(l->settled, end)) {
            l->sure = i;
            l->sure_end = end;
            l->settled = line_behind(l, i-1, m->at[i]-(m->b[i-1].gap > 60 ? 60 : m->b[i-1].gap));
        }
        break;
    }
}
// A dot that the second detection has lost in a fade: the first reading has it between two marks that both have
// heard. Without it S turns into I, and a call sign that was right on the screen is replaced by a wrong one.
static void second_mend(Line *l, unsigned i) {
    Marks *m = &l->two;
    const Marks *o = &l->one;
    for (unsigned k = 0; i+1 < m->n && m->n < LM_MARKS; ++i) {     // times within half a dot are the same
        unsigned dot = m->b[i].dot, j, e;
        uint32_t a = m->at[i], b = m->at[i+1];
        while (k < o->n && before(o->at[k]+dot, a)) ++k;
        if (k >= o->n || before(a+dot, o->at[k])) continue;         // the first has no mark where this one begins
        j = k+1;
        if (j >= o->n || !before(o->at[j]+dot, b)) continue;        // nothing of the first's between the two
        for (e = j; e < o->n && before(o->at[e]+dot, b); ++e) {}
        if (e >= o->n || before(b+dot, o->at[e])) continue;         // nor a mark where the next one begins
        uint32_t p = o->at[j], end = a+2*m->b[i].mark;
        unsigned mark = o->b[j].mark;
        if (2*mark < dot || mark > 5*dot || !before(end+dot, p) || !before(p+2*mark+dot, b)) continue;
        for (e = m->n++; e > i+1; --e) { m->b[e] = m->b[e-1]; m->at[e] = m->at[e-1]; }
        unsigned lead = (p-end)/2, gap = (b-p-2*mark)/2;
        m->b[i].gap = lead > 255 ? 255 : lead;
        m->at[i+1] = p;
        m->b[i+1] = (Beat){mark, gap > 255 ? 255 : gap, dot, 0};
    }
}
// The pause between two marks, for the earlier one.
static void mark_gap(Marks *m, unsigned i, uint32_t next) {
    uint32_t end = mark_end(m, i), gap = before(end, next) ? (next-end)/2 : 1;
    m->b[i].gap = gap > 255 ? 255 : gap;
}
// Marks i..j of the first reading in place of k..e of the second.
static void second_take(Line *l, unsigned i, unsigned j, unsigned k, unsigned e) {
    Marks *m = &l->two;
    const Marks *o = &l->one;
    unsigned add = j-i, old = e-k, x;
    if (m->n+add-old > LM_MARKS) return;
    if (add > old) for (x = m->n; x-- > e; ) { m->b[x+add-old] = m->b[x]; m->at[x+add-old] = m->at[x]; }
    else for (x = e; x < m->n; ++x) { m->b[x+add-old] = m->b[x]; m->at[x+add-old] = m->at[x]; }
    for (x = 0; x < add; ++x) { m->b[k+x] = o->b[i+x]; m->b[k+x].ch &= ~BLANK; m->at[k+x] = o->at[i+x]; }
    m->n += add-old;
    if (l->sure >= e) l->sure += add-old; else if (l->sure > k) l->sure = k;
    if (k) mark_gap(m, k-1, m->at[k]);
    e = k+add;
    if (e < m->n) { if (!m->b[e].ch) m->b[e].ch = '~'; }
    else l->end = mark_end(m, e-1);
    mark_gap(m, e-1, e < m->n ? m->at[e] : l->sec.now);
}
// A call, or a word of the lists.
static int line_known(const Line *l, const char *w, unsigned n) {
    if (n > CWQ_CALL) return 0;
    if (cwq_is_call(w)) return 1;
    for (unsigned i = 0; i < n; ++i) if (!((w[i] >= 'A' && w[i] <= 'Z') || (w[i] >= '0' && w[i] <= '9'))) return 0;
    return n > 2 && fix_word(&l->fix, w);
}
// A call sign that the first reading has and the second has not. Who is right was counted on 288 simulated contacts:
// a proved call 26 : 0 for the first reading; a new one 7 : 0 where the second has no call there, 3 : 95 where it has.
static void second_calls(Line *l) {
    Marks *m = &l->two;
    const Marks *o = &l->one;
    if (!l->good) return;
    for (unsigned i = 0, j; i < l->first; i = j) {
        char w[CWQ_CALL+1], u[CWQ_CALL+1];
        unsigned n = 0, k, e, x = 0;
        for (j = i; j < l->first && (j == i || !(o->b[j].ch & BLANK)); ++j) if (o->b[j].ch) { if (n < CWQ_CALL) w[n] = o->b[j].ch & ~BLANK; ++n; }
        if (j == l->first && l->first < o->n) return;                   // its next letter is on the way
        if (n > CWQ_CALL) continue;
        w[n] = 0;
        if (!cwq_is_call(w)) continue;
        uint32_t to = mark_end(o, j-1), from = i ? mark_end(o, i-1)/2+o->at[i]/2 : o->at[i]-40;
        if (before(l->sec.now, to+SEC_AFTER)) return;
        to = j < o->n ? to/2+o->at[j]/2 : to+2*o->b[j-1].dot;
        for (k = 0; k < m->n && before(m->at[k], from); ++k) {}
        for (e = k; e < m->n && before(m->at[e], to); ++e) if (m->b[e].ch) { if (x < CWQ_CALL) u[x] = m->b[e].ch; ++x; }
        if ((k < m->n && !m->b[k].ch) || (e < m->n && !m->b[e].ch)) continue;           // a letter across the limit
        u[x < CWQ_CALL ? x : CWQ_CALL] = 0;
        if (x == n) for (x = 0; x < n && u[x] == w[x]; ++x) {}
        else x = CWQ_CALL+1;
        if (x != n && (line_proved(l, w) || !cwq_is_call(u))) second_take(l, i, j, k, e);
    }
}
// What was received means something, known here or not: the second reading may read a sound otherwise, but may not lose
// it. Where it has nothing at all, the letters of the first come back - not inside a word that it hears without a pause,
// nor noise: words of E, T, I and M, and at HIGH all but calls, words of the lists, R, and those of line_strong().
static void second_count(Line *l) {
    Marks *m = &l->two;
    const Marks *o = &l->one;
    char w[CWQ_CALL+1];
    unsigned noise = 0, n, x;                   // noise: letter i belongs to such a word
    if (!l->good) return;
    for (unsigned i = 0, j; i < l->first; i = j) {
        unsigned had = 0, k, e;
        uint32_t from = i ? mark_end(o, i-1)/2+o->at[i]/2 : o->at[i]-40, to;
        for (j = i;; ) {                        // as far as a pause that no letter of the second reading spans
            if (!j || (o->b[j].ch & BLANK)) {
                for (n = 0, x = j; x < l->first && (x == j || !(o->b[x].ch & BLANK)); ++x) if (o->b[x].ch) { if (n < CWQ_CALL) w[n] = o->b[x].ch & ~BLANK; ++n; }
                w[n < CWQ_CALL ? n : CWQ_CALL] = 0;
                for (x = 0; w[x] == 'E' || w[x] == 'T' || w[x] == 'I' || w[x] == 'M' || w[x] == '~'; ++x) {}
                noise = !w[x] || (!l->corr && !line_known(l, w, n) && !(n == 1 && *w == 'R') && (n > 2 || line_strong(w, n) < 3));
            }
            had |= !noise;
            for (++j; j < l->first && !o->b[j].ch; ++j) {}
            to = mark_end(o, j-1);
            if (j == l->first) { to += 2*o->b[j-1].dot; break; }
            to = to/2+o->at[j]/2;
            for (x = 0; x < m->n && before(m->at[x], to); ++x) {}
            if (!x || x == m->n || m->b[x].ch) break;
        }
        if (before(l->sec.now, mark_end(o, j-1)+SEC_AFTER)) return;     // the second has not had its time there
        for (k = 0; k < m->n && before(m->at[k], from); ++k) {}
        for (e = k; e < m->n && before(m->at[e], to) && !m->b[e].ch; ++e) {}
        if (!had || (e < m->n && before(m->at[e], to))) continue;
        if (k && k < m->n && !line_ends(l, &m->b[k-1])) continue;
        second_take(l, i, j, k, e);
    }
}
// final: no more of this will come
static void second_run(Line *l, int final) {
    Second *s = &l->sec;
    Marks *m = &l->two;
    if (before(l->settled, s->start)) l->settled = s->start;
    uint32_t now = s->now-l->away;           // what came since is on another tone
    if (before(now, l->settled)) now = l->settled;
    // Before the sound is read anew: what has got old enough since the last reading stays as that one has it.
    line_settle(l, now, l->ran);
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
    second_mend(l, l->sure);
    if (l->good) l->wpm_dot = s->dot;
    if (!final) line_settle(l, now, now);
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
        m->b[i].ch = letter_of(bits);
        if (!m->b[i].ch) m->b[i].ch = '~';
    }
    second_count(l);
    second_calls(l);
    second_weigh(l);
    for (unsigned k = 0; k+1 < l->sure; ++k)      // noise is out by now: this is how the station sends
        if (!before(m->at[k], l->gap_at)) { line_gap(l, &m->b[k]); l->gap_at = m->at[k]+1; }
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

// Noise reads as E, T, I ...: such a run is not text. Neither are long pieces of 1.65 marks
// a letter or less (TENNESSEE has 1.67), nor, by more, three or four and more very short pieces with A, N, M, S too.
// Above step 0: nor any run of three letters or more with 1.5 marks a letter or less and no word of the lists.
static int line_noise(const Line *l, const char *s, unsigned n, unsigned more) {
    static const char marks[] = "24431434243422344331343444";
    unsigned sum = 0, only = 1;
    char w[12];
    for (unsigned i = 0; i < n; ++i) {
        unsigned c = (unsigned char)s[i], m = c-'A' < 26 ? marks[c-'A']-'0' : c == '~' ? 1 : 5;
        sum += m;
        if (i < sizeof w) w[i] = c;
        if (m > 1 && c != 'I' && !(more && (m == 2 || c == 'S'))) only = 0;
    }
    if (more > 1) {
        if (!only || 2*sum > 3*n) return 0;
        if (n < 2 || n >= sizeof w) return 1;
        w[n] = 0;
        return !fix_word(&l->fix, w);
    }
    return only || (n >= 8 && 20*sum <= 33*n);
}
static void line_quiet(Line *l) {
    l->hidden = 0;
    for (unsigned more = 0; more < noise_reject(); ++more) {
        unsigned at = 0, to = 0, n = l->next_n, cut = n;
        char *t = l->next;
        while (at < n) {
            unsigned end = at, count = 0, next, words = 0;
            for (next = at; next < n; ) {       // consecutive pieces of nothing but these letters
                unsigned e = next;
                while (e < n && t[e] != ' ') ++e;
                if (e == next || !line_noise(l, t+next, e-next, more)) break;
                count += e-next; ++words;
                end = e;
                next = e < n ? e+1 : e;
            }
            // The rest of noise whose beginning is final by now is noise, however short it is.
            int rest = l->noisy && !at && count;
            if ((rest && (more != 1 || 2*count <= 3*words)) || (more > 1 ? count >= 3 : more ? (words >= 3 && 2*count <= 3*words) || (words >= 4 && count <= 2*words) : count >= 3 && (words >= 2 || count > 4))) {
                if (cut == n && l->cut < next) { cut = to; l->hidden |= l->cut > at; }
                at = next;
                continue;
            }
            if (more) for (end = at; end < n && t[end] != ' '; ) ++end;     // the run may begin at the next piece
            if (end == at) while (end < n && t[end] != ' ') ++end;
            if (at < n && end < n) ++end;
            if (cut == n && l->cut < end) cut = to+(l->cut > at ? l->cut-at : 0);
            while (at < end) t[to++] = t[at++];
        }
        l->next_n = to;
        l->cut = cut < to ? cut : to;
    }
}

// Every 10 ms of reception. hz: the pitch the first reading uses, 0: none.
static void line_sound(Line *l, const int16_t *pcm, unsigned hz) {
    Second *s = &l->sec;
    int d = (int)hz-s->mix.hz, o = (int)hz-l->other.hz;
    // The pitch leaves a station that can be read: noise, or somebody louder? Wait before following, but keep the new tone.
    if (hz && s->mix.hz && (d >= SEC_JUMP || d <= -SEC_JUMP) && l->good && s->now-l->end < SEC_HOLD && l->away < SEC_AWAY) {
        if (!l->away || o >= 25 || o <= -25) {
            if (!l->away) l->lead = l->gap;
            l->away = 0;
            l->other.hz = hz;
            l->other.step = hz*536871u;
            l->other.phase = s->mix.phase;
        }
        sec_mix(&l->other, pcm, l->kept+l->away);
        l->away += 2;
        sec_feed(s, pcm);
        return;
    }
    unsigned kept = hz && o < 25 && o > -25 ? l->away : 0;
    if (s->mix.hz && (!hz || d >= SEC_JUMP || d <= -SEC_JUMP)) {
        // Its first letter came before the new tone was sure, in the pause of the station before: that sound is kept too.
        unsigned lead = !hz || d > SEC_NEAR || d < -SEC_NEAR ? 0 : l->away ? l->lead : l->gap;
        Mixer m = s->mix;
        uint32_t from = s->now-kept;
        if (l->away && !kept) lead = 0;
        if (lead > from-s->start) lead = from-s->start;
        l->away = kept+lead;
        line_break(l);
        if (l->away) {
            sec_turn(s, from-lead, from, (kept ? l->other.hz : (int)hz)-m.hz);
            for (unsigned i = 0; i < kept; ++i) for (unsigned k = 0; k < 2; ++k) sec_at(s, from+i)[k] = l->kept[i][k];
            if (kept) s->mix = l->other;
            else { s->mix = m; s->mix.hz = hz; s->mix.step = hz*536871u; }
            from -= lead;
            s->start = l->settled = from;
            l->sure_end = l->end = l->two.n ? from-510 : from;
            if (hz != s->mix.hz) sec_tune(s, hz);
        }
    }
    l->away = 0;
    if (hz) { sec_tune(s, hz); sec_feed(s, pcm); }
    else { s->now += 2; s->start = s->now; s->mix.hz = 0; }
}

// A call read the same way twice is right: a later reading that lost a part of it does not replace it.
static unsigned line_word(const char *t, unsigned n, unsigned *at, char w[CWQ_CALL+1]) {
    unsigned k = 0;
    while (*at < n && t[*at] == ' ') ++*at;
    for (; *at < n && t[*at] != ' '; ++*at, ++k) if (k < CWQ_CALL) w[k] = t[*at];
    w[k < CWQ_CALL ? k : CWQ_CALL] = 0;
    return k;
}
static unsigned line_count(const char *t, unsigned n, const char *call) {
    char w[CWQ_CALL+1];
    unsigned at = 0, seen = 0, k, i;
    while ((k = line_word(t, n, &at, w))) {
        for (i = 0; w[i] && w[i] == call[i]; ++i) {}
        seen += k <= CWQ_CALL && w[i] == call[i];
    }
    return seen;
}
// len letters of w in place of k characters of next[]; cut stays at its word.
static int line_swap(Line *l, unsigned at, unsigned k, const char *w, unsigned len) {
    unsigned i;
    if (l->next_n+len-k > LINE_OUT) return 0;
    if (len > k) for (i = l->next_n; i-- > at+k; ) l->next[i+len-k] = l->next[i];
    else if (len < k) for (i = at+k; i < l->next_n; ++i) l->next[i+len-k] = l->next[i];
    for (i = 0; i < len; ++i) l->next[at+i] = w[i];
    if (l->cut >= at+k) l->cut += len-k;
    else if (l->cut > at) l->cut = at;
    l->next_n += len-k;
    return 1;
}
static int only_of(const char *s, unsigned n, const char *set) {
    for (; n; --n, ++s) { const char *p = set; while (*p && *p != *s) ++p; if (!*p) return 0; }
    return 1;
}
// Noise behind the K of an over (PSE KEEEI, SP9ABC KTE) and behind TU; a call sent as IK3/ UY7LA or OK3KLM /P.
static void line_over(Line *l) {
    char w[CWQ_CALL+1], p[CWQ_CALL+1];
    unsigned at = 0, k, n = 0;              // n: size of the word before, p[]
    while ((p[n] = l->last[n])) ++n;        // it may be final already (PSE before KEEE)
    while ((k = line_word(l->next, l->next_n, &at, w))) {
        unsigned from = at-k, keep = 0, i;
        if (from && n && n+k <= CWQ_CALL && (p[n-1] == '/' || w[0] == '/')) {
            for (i = 0; i < k; ++i) p[n+i] = w[i];
            p[n+k] = 0;
            if (cwq_is_call(p) && line_swap(l, from-1, 1, "", 0)) { --at; n += k; continue; }
            p[n] = 0;
        }
        if (k > 1 && k <= CWQ_CALL) {          // at AIF too: it is only noise that goes
            int pse = n == 3 && p[0] == 'P' && p[1] == 'S' && p[2] == 'E';
            if (w[0] == 'K' && ((pse && only_of(w+1, k-1, "EITSANU")) || (n && cwq_is_call(p) && only_of(w+1, k-1, "EIT")))) keep = 1;
            else if (k > 3 && w[0] == 'T' && w[1] == 'U' && only_of(w+2, k-2, "EIT")) keep = 2;
        }
        if (keep && line_swap(l, from+keep, k-keep, "", 0)) { at = from+keep; k = keep; w[k] = 0; }
        for (i = 0; i <= CWQ_CALL; ++i) p[i] = w[i];
        n = k <= CWQ_CALL ? k : 0;
    }
}

// FQ and EQ before a call, CQ, DE or TEST are CQ with a dash lost.
static void line_rules(Line *l) {
    char w[CWQ_CALL+1], p[CWQ_CALL+1];
    unsigned at = 0, k;
    if (l->level != FIX_AI) return;
    while ((k = line_word(l->next, l->next_n, &at, w))) {
        unsigned next = at, m;
        if (k != 2 || w[1] != 'Q' || (w[0] != 'F' && w[0] != 'E')) continue;
        m = line_word(l->next, l->next_n, &next, p);
        if (!m || m > CWQ_CALL) continue;
        if (cwq_is_call(p) || (m == 2 && ((p[1] == 'Q' && (p[0] == 'C' || p[0] == 'F' || p[0] == 'E')) || (p[0] == 'D' && p[1] == 'E'))) ||
            (m == 4 && p[0] == 'T' && p[1] == 'E' && p[2] == 'S' && p[3] == 'T')) l->next[at-2] = 'C';
    }
}

static void line_put(Line *l, char c) { if (l->next_n < LINE_OUT) l->next[l->next_n++] = c; }

// Where the letters that the first reading has given end: before the letter it is on, or behind its last mark.
static uint32_t line_given(const Line *l, uint32_t none) {
    const Marks *o = &l->one;
    return l->first < o->n ? o->at[l->first] : o->n ? o->at[o->n-1]+2*o->b[o->n-1].mark : none;
}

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
        if (line_ends(l, &m->b[k])) { end = k+1; letters = 0; }
    }
    if (all && l->good && m->n && before(l->settled, l->end+SEC_DONE)) {
        // The pause has come: what has been read by now stays. Later noise shall not change the threshold for it.
        l->sure = m->n;
        l->sure_end = l->end;
        l->settled = l->end+SEC_DONE;
    }
    l->partial = !all;
    if (all) end = m->n;
    else if (letters >= LINE_GLUED || whole >= LINE_FULL) end = whole;
    if (!all) {
        // A word is taken only when the first reading has given its letters: it would add them a second time.
        uint32_t till = line_given(l, l->settled);
        if (before(till, l->sec.now-SEC_WAIT)) till = l->sec.now-SEC_WAIT;
        while (end && !before(m->at[end-1], till))
            do --end; while (end && !line_ends(l, &m->b[end-1]));      // back to the end of a word
    }
    for (k = 0; k < end; ++k) {
        hash = (hash^(m->b[k].mark | m->b[k].gap << 8 | m->b[k].dot << 16))*16777619u;
        if (k+1 == end) hash |= 1;
    }
    if (hash != l->hash || !end) {
        lm->n = end;
        for (k = 0; k < end; ++k) lm->beat[k] = m->b[k];
        if (end) line_read(l, lm); else lm->outs = lm->tokens = 0;
        l->hash = end ? hash : 0;
    }
    for (k = 0; k < lm->outs; ++k) line_put(l, lm->out[k]);
    line_quiet(l);
    line_over(l);
    line_rules(l);
    l->view = l->base;
    line_feed(&l->view, l->next, l->next_n);
    if (all && l->good) return end;
    if (l->next_n && l->next[l->next_n-1] != ' ') line_put(l, ' ');
    l->tail = l->next_n;
    // The unfinished word stays as it was heard: it is corrected when it is complete.
    from = end < m->n ? m->at[end] : m->n ? l->end : l->settled;
    if (!l->good) { from = l->sec.now-SEC_DOUBT; if (before(from, l->end) && m->n) from = l->end; }
    else {
        from -= 4*(m->n ? m->b[m->n-1].dot : 6);
        if (end) from = line_behind(l, end-1, from);
        else if (l->one.n && before(l->one.at[0], from)) from = l->one.at[0];
    }
    for (k = 0; k < l->first; ++k) if (l->one.b[k].ch && !before(l->one.at[k], from)) {
        if ((l->one.b[k].ch & BLANK) && l->next_n && l->next[l->next_n-1] != ' ') line_put(l, ' ');
        line_put(l, l->one.b[k].ch & ~BLANK);
    }
    l->tail = l->next_n-l->tail;
    return end;
}

// The first reading's marks for the reader. A prosign stands apart: one close to other letters is two of them that lost
// their gap (CARL, not C<AR>L), and is given as those.
static void line_marks(Line *l, unsigned n) {
    Beat *b = l->lm.beat;
    unsigned k, e, first;
    l->lm.n = n;
    for (k = 0; k < n; ++k) { b[k] = l->one.b[k]; b[k].ch &= ~BLANK; }
    for (k = 0; k < n; k = e) {
        const char *sign = prosign(b[k].ch);
        for (e = k+1; e < n && !b[e].ch; ++e) {}
        if (!sign || ((!k || b[k-1].gap >= 3*b[k].dot) && (e == n || b[e-1].gap >= 3*b[k].dot))) continue;
        first = *sign == 'A' ? 2 : *sign == 'B' ? 4 : 3;
        if (k+first >= e) continue;
        b[k].ch = sign[0];
        b[k+first].ch = sign[1];
    }
}

// E E after the K or TU that ends an over is a farewell, not noise. The first reading hears it well; the second
// loses one or both, or makes more of them. So where the first has it, the text ends with just that.
static void line_bye(Line *l) {
    unsigned state = 0, n = l->next_n;          // 1: after K or TU; 2: and one E; 3: and the second
    char last = 0;
    for (unsigned k = 0; k < l->first; ++k) {
        char c = l->one.b[k].ch & ~BLANK;
        if (!c) continue;
        if (c == 'K' || (c == 'U' && last == 'T')) state = 1;
        else if (c == 'E' && state) {
            const Beat *b = &l->one.b[k-1];     // and the pause before it
            // A farewell is a word apart (not KEE) and follows soon (noise in the pause after an over comes late).
            if (state < 3 && (b->gap > 20*b->dot || (state == 1 && b->gap < 5*b->dot))) state = 0;
            else state = state < 3 ? state+1 : 3;
        }
        else if (state < 3 || (c != 'T' && c != 'I' && c != '~')) state = 0;
        last = c;
    }
    if (state < 3) return;
    while (n && only_of(l->next+n-1, 1, " ETI~")) --n;
    unsigned sign = n && l->next[n-1] == 'K' ? 1 : n > 1 && l->next[n-1] == 'U' && l->next[n-2] == 'T' ? 2 : 0;
    if (!sign || (n > sign && l->next[n-sign-1] != ' ')) return;     // the K or TU is a word of its own
    l->next_n = n;
    for (const char *t = " E E"; *t; ++t) line_put(l, *t);
    l->tail = 0;
}

// Read the window into next[]; all: also the last word (the station paused).
static void line_fix(Line *l, int all) {
    l->tail = 0;
    Lm *m = &l->lm;
    unsigned n = l->one.n, end = all || l->letters >= LINE_GLUED || n >= LINE_FULL ? l->first : l->word, k;
    l->next_n = 0;
    l->fresh = 0;
    if (l->pair) { second_fix(l, all); line_bye(l); return; }
    if (l->level) {
        line_marks(l, end);
        l->next_n = line_read(l, m);
        for (k = 0; k < l->next_n; ++k) l->next[k] = m->out[k];
        line_quiet(l);
        line_over(l);
        line_rules(l);
        l->view = l->base;
        line_feed(&l->view, l->next, l->next_n);
    } else {
        for (k = 0; k < l->shown_n; ++k) l->next[k] = l->shown[k];  // As the decoder gave it.
        l->next_n = l->shown_n;
        return;
    }
    if (end < l->first) {
        if (l->next_n && l->next[l->next_n-1] != ' ') line_put(l, ' ');
        l->tail = l->next_n;
        for (k = end; k < l->first; ++k) if (l->one.b[k].ch) line_put(l, l->one.b[k].ch & ~BLANK);
        l->tail = l->next_n-l->tail;
    }
    line_bye(l);
}

// The words that are final: all that have been read. Text once read is not read again, so it cannot change or vanish
// long after it was received.
static unsigned line_final(const Line *l) {
    const Lm *m = &l->lm;
    unsigned t = m->tokens;
    // ME A ... : text, or the beginning of noise? What comes next will tell.
    while (t && line_noise(l, m->out+m->token[t-1].at, m->token[t-1].len, 1)) --t;
    // Of several words lm_trim keeps the last, to be read once more with the next: that is where a stroke is looked for.
    if (m->tokens > 1 && t >= m->tokens) t = m->tokens-1;
    // A call sent as SV9/ LZ3FN or LZ3FN /P is shown as one word: the two parts become final together.
    while (t && (m->out[m->token[t-1].at+m->token[t-1].len-1] == '/' || (t < m->tokens && m->out[m->token[t].at] == '/'))) --t;
    // FQ and EQ wait for the word behind them, which tells whether they are CQ (line_rules).
    while (t && m->token[t-1].len == 2 && m->out[m->token[t-1].at+1] == 'Q' && (m->out[m->token[t-1].at] == 'F' || m->out[m->token[t-1].at] == 'E')) --t;
    return t;
}
// Forget the final words; their fields stay in base. shown[] is up to date.
static void line_trim(Line *l) {
    unsigned at, k, cut, skip = 0;
    Marks *m = l->pair ? &l->two : &l->one;
    if (!l->level) {
        if (m->n < LINE_FULL) return;
        log_final(l, l->shown_n, 1, l->sec.now+1);
        line_drop(l);
        return;
    }
    unsigned old = l->lm.n ? line_final(l) : 0;
    if (!old) {
        if (m->n < LINE_FULL || !l->lm.tokens) return;
        old = l->lm.tokens;                 // endless noise, or no gaps at all
    }
    cut = lm_trim(&l->lm, old, &at);
    // shown[] is out[] without the noise, some calls put right, and the unfinished word: count the words from the end.
    unsigned words = 0;
    for (k = l->next_n = 0; k < l->lm.outs; ++k) line_put(l, l->lm.out[k]);
    l->cut = cut;
    line_quiet(l);
    line_over(l);
    line_rules(l);
    for (k = l->cut; k < l->next_n; ++k) if (l->next[k] != ' ' && (k == l->cut || l->next[k-1] == ' ')) ++words;
    skip = l->shown_n > l->tail ? l->shown_n-l->tail : 0;
    for (; words && skip; --words) {
        while (skip && l->shown[skip-1] == ' ') --skip;
        while (skip && l->shown[skip-1] != ' ') --skip;
    }
    l->noisy = l->hidden;
    log_final(l, skip, 1, at < m->n ? m->at[at]-10 : l->sec.now+1);
    unsigned b = skip, a;
    while (b && l->shown[b-1] == ' ') --b;
    for (a = b; a && l->shown[a-1] != ' '; --a) {}
    if (b > a) {
        for (k = 0; k < b-a && k < CWQ_CALL; ++k) l->last[k] = l->shown[a+k];
        l->last[b-a <= CWQ_CALL ? k : 0] = 0;
    }
    line_feed(&l->base, l->shown, skip);
    for (k = skip; k < l->shown_n; ++k) l->shown[k-skip] = l->shown[k];
    l->shown_n -= skip;
    if (!l->pair) { first_drop(l, at); return; }
    unsigned gap = m->b[at-1].gap;
    uint32_t from = at < m->n ? line_behind(l, at-1, m->at[at]-(gap > 200 ? 200 : gap)) : l->end;
    if (before(l->settled, from)) { l->settled = from; l->sure = at; l->sure_end = from; }
    second_drop(l, at);
    for (k = 0; k < l->one.n && before(l->one.at[k], from); ++k) {}
    first_drop(l, k);
}

// The mark that begins the last count characters of the decoder.
static unsigned line_last(const Line *l, unsigned count) {
    unsigned at = l->first;
    while (at && count) if (l->one.b[--at].ch) --count;
    return at;
}
// Another transmission begins with the last count characters of the decoder.
static void line_restart(Line *l, unsigned count) {
    Marks *m = &l->one;
    unsigned at = line_last(l, count), n = 0;
    uint32_t from;
    for (unsigned i = at; i < l->first; ++i) n += m->b[i].ch != 0;
    lm_keep(&l->lm, l->lm.tokens);
    from = at < m->n ? m->at[at]-10 : before(l->sec.now-SEC_BACK, l->broke) ? l->broke : l->sec.now;
    first_drop(l, at);
    l->two.n = l->sure = 0;
    l->hash = 0;
    if (before(l->settled, from)) l->settled = from;
    if (before(l->sec.start, from)) l->sec.start = before(l->sec.now, from) ? l->sec.now : from;
    l->sure_end = l->end = l->settled;
    l->shown_n = l->next_n = l->partial = l->overrun = l->noisy = l->last[0] = 0;
    l->letters = n;
    l->base = l->view;
}
// Another station: its hand is not known yet. The marks received since stay.
static void line_other(Line *l) {
    lm_reset(&l->lm);
    l->wpm_dot = l->gap_n = l->ends = 0;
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
        for (unsigned i = 0; i < k; ++i) { l->two.b[i] = l->one.b[i]; l->two.b[i].ch &= ~BLANK; l->two.at[i] = l->one.at[i]; }
        l->two.n = l->sure = k;
        l->settled = from;
        l->sure_end = l->end = k ? l->two.at[k-1]+2*l->two.b[k-1].mark : from;
        if (before(l->sec.start, from)) l->sec.start = from;
        l->hash = 0;
    } else if (!pair && l->pair) {
        // The text of the second reading is better than what the first has: it stays, and a new window begins.
        log_final(l, l->shown_n, 1, l->sec.now+1);
        line_feed(&l->base, l->shown, l->shown_n);
        l->view = l->base;
        line_drop(l);
    }
    l->pair = pair;
    l->level = level;
}
// The end of what this line shows: the window, or, when every word there has been read and has left it, the last one.
static const char *line_end(const Line *l, unsigned *n) {
    const char *s = l->shown;
    if (!(*n = l->shown_n)) for (s = l->last; s[*n]; ++*n) {}
    return s;
}
// The text ends with a closing: SK, 73, EE.
static int line_closed(const Line *l) {
    unsigned n, b;
    const char *s = line_end(l, &n);
    while (n && (s[n-1] == ' ' || s[n-1] == '=' || (prosign(s[n-1]) && s[n-1] != '>'))) --n;
    if (n && s[n-1] == '>') return 1;
    for (b = n; b && s[b-1] != ' '; --b) {}
    return n-b == 2 && ((s[b] == 'S' && s[b+1] == 'K') || (s[b] == '7' && s[b+1] == '3') || (s[b] == 'E' && s[b+1] == 'E'));
}

static uint32_t line_every(const Line *l) { return l->corr == 2 ? SEC_EVERY_LOW : SEC_EVERY; }

// Characters that have just been shown; 1: time to correct
// The noise step: how much of what the first reading hears is junk (E TT I ME ~), over some 20 s; every 5 s the
// threshold moves one step. The first reading does not depend on the threshold, so the threshold cannot hide the junk
// it is set by.
enum { AU_EVERY = 1000, AU_FEW = 6*16, AU_HIGH = 18, AU_LOW = 10 };       // 5 ms steps; letters*16; percent
static int au_junk(const Fix *f, const char *w, unsigned n) {
    for (unsigned i = 0; i < n; ++i) { const char *p = "ETIANMS~"; while (*p && *p != w[i]) ++p; if (!*p) return 0; }
    return n < 2 || !(fix_word(f, w) & (W_STRONG|W_HAM|W_ENGLISH|W_NAME|W_STOP|W_JARGON|W_WX|W_RIG|W_ANT|W_PLACE));
}
static void au_heard(Line *l, char c) {
    Auto *a = &l->au;
    if (c != ' ' && c != '\n') { if (a->n < sizeof a->w-1) a->w[a->n++] = c; }
    else if (a->n) {
        a->w[a->n] = 0;
        a->all += a->n*16;
        if (au_junk(&l->fix, a->w, a->n)) a->junk += a->n*16;
        a->n = 0;
    }
    if (l->sec.now-a->checked < AU_EVERY) return;
    a->checked = l->sec.now;
    int busy = a->all >= AU_FEW;
    if (busy && 100*a->junk > AU_HIGH*a->all) { if (a->up < 2) ++a->up; }
    else if (!busy || 100*a->junk < AU_LOW*a->all) { if (a->up) --a->up; }
    a->junk -= a->junk/4;
    a->all -= a->all/4;
}
static int line_add(Line *l, const char *s, unsigned n) {
    if (l->overrun) { log_final(l, l->shown_n, 1, l->one.n ? l->one.at[0]-10 : l->sec.now+1); l->overrun = 0; l->shown_n = 0; l->base = l->view; }
    for (; n--; ++s) {
        au_heard(l, *s);
        if (!l->shown_n && *s == ' ') continue;
        if (l->shown_n < LINE_OUT) l->shown[l->shown_n++] = *s;
        l->partial = 1;
    }
    return l->fresh && (!l->pair || l->sec.now-l->ran >= line_every(l)/2);
}
// Time for the second reading, also if the first finds nothing.
static int line_due(const Line *l) {
    uint32_t since = l->sec.now-l->ran, every = line_every(l);
    return l->pair && since >= (l->fresh ? every : SEC_EVERY*3/2);   // in silence LOW too: SK and 73 begin a new line
}
