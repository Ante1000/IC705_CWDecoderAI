// QSO fields, one-touch CW sending, own data and auto-open. Lives after the author's 5 KiB of state.
#define LINE_LOG
#include "line.h"
#include "cwlists.h"
enum { EXT_AT = 0x1400, LINE_AT = 0x1900, LISTS_AT = 0x1e800, CONTACT_AT = 0x2a700, LOG_END = 0x2aa00, FILTER_AT = 0x2e800, TEXTS_AT = 0x2eb00, STATE_SIZE = 0x2f400, PAGE_LOG = 1, PAGE_OWN, K_CALL = 1, K_CQ, K_RST, K_INFO, K_73, K_MORE, K_FNAME = 10, K_FQTH, K_MEM3, SEND_MS = 400, SLOT_CALL = 12, BUTTONS = 15, TEXT_MOST = 57, EDIT_TOP = 112, PICK_MS = 300, RFG_BANDS = 13, TX_MARK = 0x80,
       BTN_X = 289, BTN_Y = 170, BTN_DX = 47, BTN_DY = 35, BTN_W = 45, BTN_H = 33,
       IO_LOAD = 1, IO_SAVE, IO_WORDS, IO_BUTTONS, IO_RTC = 9, IO_TRAP, EDIT_NAME = 1, EDIT_QTH, EDIT_LOG, EDIT_FIND, EDIT_F_CALL, EDIT_F_NAME, EDIT_F_QTH, EDIT_BTN, NAME_MAX = 12, QTH_MAX = 16, MY_ROWS = 5, SET_ROWS = 4, SET_ROW_H = 14, SET_PAD = 7, MY_LINES = 11, CW_KEY_SET = 156,
       GRID_X = 6, GRID_Y = 150, GRID_W = 36, GRID_H = 22, GRID_N = 13, GRID_ROWS = 4,
       SLOTS = 4, SLOT_MS = 500, METER_MOST = 32, IDLE_MS = 1500, OVER_MS = 2200 };
#include "scan.h"
// Ext is full: the judgement of SCAN has its own place, after Swr and before TAP_AT of tap.c.
enum { SCAN_AT = 0x2dd90 };
_Static_assert(SCAN_AT+sizeof(Scan) <= 0x2de00, "places in the state");
#define night ((Scan *)(STATE_BASE+SCAN_AT))
typedef struct {
    char call[CWQ_CALL+1], name[CWQ_NAME+1], qth[CWQ_QTH+1], rst[4], loc[7], land[CTY_NAME+1];  // published under the lock
    char my_name[NAME_MAX+1], my_qth[QTH_MAX+1], edit[TEXT_MOST+1], tx[100];
    uint8_t ready, auto_on, rst_fixed, row, editing;
    volatile uint8_t io, clear_fields, tx_log, log_close;  // tx_log: characters sent, for the log
    uint8_t loaded, half, want_open, press, tx_on, tx_key, tx_len, tx_put, tx_echo, tx_left, rx_newline, corr;
    uint32_t born, cw_at, cw_hz, press_at, slot_at, hz, commits, tx_seen, fresh_at, volt_at, covered;
    uint8_t peak[SLOTS], slot, level;       // S-meter: highest value in each half second, and now
    uint16_t mean_sum, calm;                // calm: the S-meter smoothed, times 16, for page <3>
    uint32_t calm_at;
    uint8_t mean_n, words_seen, calls_seen;
    volatile uint8_t words, calls, ai;      // counted by the worker: words read, changes of the call field; ai: FIX_ level
    char lead;
    char file[224];
    uint16_t rfg[RFG_BANDS];                // RF GAIN of every amateur band, plus 1; 0: none yet
    uint8_t rfg_band, rfg_dirty;
    uint32_t rfg_at;
    uint8_t narrow, narrow_mode, m60_ready, m60_at, m60[3][0x24];
    uint32_t narrow_hz, retune_at, tried_at, narrow_from;
    volatile uint8_t unsaved, tries;       // own data and AI level changed but not on the card yet; tries to read them
    uint8_t rx_min, rx_max, top;            // RX SPEED: places in rx_mins and rx_maxs; first line shown of page < 3 >
    uint8_t follow, fast;                   // send at the speed of the station; Icom's keyer runs at it now
    uint8_t more, extra_n, extra_at, extra_text;    // more: the page of buttons shown, 0..2: MEM1..MEM3 (until the panel closes)
    volatile uint8_t pick;                  // the operator touched a word: the worker shall keep it as the call
    char touched[CWQ_CALL+1], picked[CWQ_CALL+1], picked_name[CWQ_NAME+1], picked_qth[CWQ_QTH+1];
    volatile uint8_t bunsaved;              // a text was edited and BUTTONS.TXT has not been written since
    uint8_t edit_slot, btries, bread;        // bread: the card has been looked at for BUTTONS.TXT
    uint16_t pick_x, pick_y;
    uint8_t reg_shown;                      // band stacking register written on the mode box
    uint32_t lock_at;                       // the mode of a locked register was set
    uint8_t knob;                           // what MULTI turns, as on the card; 0: kHz, else Icom's number + 1
    uint8_t an_touch;                       // the last touch of NB's zone was on AN
    uint8_t edge, on60;                     // EDGE of 2..6 MHz before 60 m, 1..4, 0: not on 60 m; on60: 60 m now
    uint32_t fn_tx_at;                      // TX of the FUNCTION screen was switched on
    uint8_t fn_tx;
    uint8_t medium, sd_log;                 // BW: the medium band, 500-900 Hz; SD LOG of the Settings:
                                            // 0 off, 1 on, LOG_LAST: just switched off, the last words are still to be written
    RxPage page;                            // main task scratch: keep it off that stack
} Ext;
typedef struct {
    char line_label[6], line_text[TEXT_MOST+1];     // the line of BUTTONS.TXT being read
    struct { char label[6], text[TEXT_MOST+1]; } button[BUTTONS];   // the 12 tiles (MEM1-MEM3), then CALL, NAME, QTH
} Texts;
#define texts ((Texts *)(STATE_BASE+TEXTS_AT))
#define ext ((Ext *)(STATE_BASE+EXT_AT))
#define window ((Line *)(STATE_BASE+LINE_AT))
#define lists ((Lists *)(STATE_BASE+LISTS_AT))
_Static_assert(sizeof(Ext) <= LINE_AT-EXT_AT && LINE_AT+sizeof(Line) <= LISTS_AT && LISTS_AT+sizeof(Lists) <= QUEUE_AT && QUEUE_AT+QUEUE*12 <= LOG_AT, "allocation of STATE_SIZE in bridge.s");
_Static_assert(TEXTS_AT+sizeof(Texts) <= STATE_SIZE, "allocation of STATE_SIZE in bridge.s");

static void rx_page_copy(RxPage *to, const RxPage *from);
static void rx_page_layout(RxPage *p);
static void rx_page_append(RxPage *p, char ch);

// The compiler copies structures with this; there is no C library here.
__attribute__((used, optimize("no-tree-loop-distribute-patterns")))
void *memcpy(void *to, const void *from, size_t n) {
    char *d = to;
    const char *s = from;
    while (n--) *d++ = *s++;
    return to;
}

// RX SPEED: limits for both readings, with 10 % to spare. Dots in 1/32 of 10 ms.
static const uint8_t rx_mins[] = {0, 10, 12, 15, 18, 20, 25}, rx_maxs[] = {0, 20, 25, 30, 35, 40};
static unsigned dot_high(void) {
    static const uint16_t dots[] = {65535, 427, 356, 284, 237, 213, 171};
    return dots[ext->rx_min];
}
static unsigned dot_low(void) {
    static const uint8_t dots[] = {0, 174, 139, 116, 99, 87};
    return dots[ext->rx_max];
}
static unsigned noise_pos(void) { return window->au.up; }
static int rx_limits_fit(void) { return !ext->rx_min || !ext->rx_max || rx_mins[ext->rx_min] < rx_maxs[ext->rx_max]; }

static unsigned size_of(const char *s) { unsigned n = 0; while (s[n]) ++n; return n; }
static char *put(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }

// SET > My Station > My Call Sign: eight characters padded with blanks.
static unsigned my_call(char *out) {
    unsigned n = 0;
    for (; n < 8 && U8(0x203e2499+n) > ' '; ++n) out[n] = U8(0x203e2499+n);
    out[n] = 0;
    return n;
}

// Worker: from inside the decoder.
static void beat_in(unsigned mark, unsigned ticks, unsigned dot) { line_beat(window, mark, ticks, dot); }
static void log_raw(char c, uint32_t at);
static void letter_in(char ch) {
    Line *l = window;
    scan_letter(night, ch);
    log_raw(ch, l->first < l->one.n ? l->one.at[l->first] : l->sec.now);
    line_letter(l, ch);
}

// Report from the S-meter: nothing while there is no call.
static unsigned s_unit(unsigned level, unsigned count) {
    unsigned s = 0;
    while (s < 9 && level*6u >= (2*s+1)*40*count) ++s;  // Icom scale: 120 is S9
    return s;
}
static void sent_report(char out[4]) {
    const Ext *e = ext;
    unsigned s = s_unit(e->mean_sum, e->mean_n);
    out[0] = 0;
    if (!e->call[0] || (!e->rst_fixed && !e->mean_n)) return;
    out[0] = '5'; out[1] = e->rst_fixed ? '9' : s ? '0'+s : '1'; out[2] = '9'; out[3] = 0;
}

// Tuned away or transmitted: the next quarter of a second still shows the old signal.
static void meter_restart(uint32_t now) {
    Ext *e = ext;
    for (unsigned i = 0; i < SLOTS; ++i) e->peak[i] = 0;
    e->fresh_at = now;
}

// Always measured while the receiver is on, whatever the decoder does.
static void meter_poll(uint32_t now) {
    Ext *e = ext;
    if (U8(0x203809a1) & 0x30) {  // transmitting
        e->level = 0;
        meter_restart(now);
        return;
    }
    unsigned level = ((unsigned (*)(unsigned))0x200b5c08)(0), raw = U16(0x203804f8)*241u >> 14;
    if (raw > 255) raw = 255;
    if (raw > level) level = raw;  // The variable behind the S-meter on the screen.
    if (level > 255) level = 255;
    e->level = level;
    if (now-e->calm_at >= 100) {            // a time constant of 1.6 s: the number can be read
        e->calm_at = now;
        e->calm = e->calm-e->calm/16+level;
    }
    if (now-e->slot_at >= SLOT_MS) {
        e->slot = (e->slot+1)%SLOTS;
        e->peak[e->slot] = 0;
        e->slot_at = now;
    }
    if (now-e->fresh_at > 250 && level > e->peak[e->slot]) e->peak[e->slot] = level;
    unsigned call = e->calls_seen != e->calls;
    if (e->words_seen == e->words && !call) return;
    e->words_seen = e->words;
    e->calls_seen = e->calls;
    // The strength of the last two seconds: the mean of the high half seconds, without the pauses.
    unsigned top = 0, sum = 0, n = 0;
    for (unsigned i = 0; i < SLOTS; ++i) if (e->peak[i] > top) top = e->peak[i];
    if (!top) top = level;
    for (unsigned i = 0; i < SLOTS; ++i) if (e->peak[i]*4u >= top*3) { sum += e->peak[i]; ++n; }
    if (!n) sum = top, n = 1;
    level = 0;
    while (sum >= n) { sum -= n; ++level; }
    if (call) e->mean_sum = e->mean_n = 0;  // The call goes into its field: this is its report. Later words refine it.
    if (e->mean_n == METER_MOST) e->mean_sum -= e->mean_sum/METER_MOST;
    else ++e->mean_n;
    e->mean_sum += level;
}

static void contact_forget(void);
static void clear_fields(void) {
    Ext *e = ext;
    e->call[0] = e->name[0] = e->qth[0] = e->rst[0] = e->loc[0] = e->land[0] = 0;
    e->clear_fields = 1;
    e->pick = 0;
    contact_forget();
    e->mean_sum = e->mean_n = 0;
    e->words_seen = e->words;
    e->calls_seen = e->calls;
    meter_restart(U32(0x20381e08));
}

static void wake_worker(void);
enum { RANK_LIVE = 0xe8, RANK_BACKGROUND = 100 };
static void worker_rank(unsigned rank);
static int behind(void);
static int partner_read(void);
static int differs(const char *a, const char *b) { while (*a && *a == *b) ++a, ++b; return *a != *b; }

static int found_station(const char *call, const char **name, const char **qth);
static void fields_of(const Cwq *q, const char **name, const char **qth) {
    const char *own = q->call[0] ? lists_find(lists, q->call) : 0;
    *name = q->name; *qth = q->qth;
    if (own) {                              // One of the operator's regular stations.
        if (*own && !(q->fixed & CWQ_FIXED_NAME)) *name = own;
        own += size_of(own)+1;
        if (*own && !(q->fixed & CWQ_FIXED_QTH)) *qth = own;
    }
    const char *old_name, *old_qth;
    if (found_station(q->call, &old_name, &old_qth)) {  // Worked before: what the log knows and has not been heard now.
        if (!**name) *name = old_name;
        if (!**qth) *qth = old_qth;
    }
}

#include "netui.h"
#define netstate ((NetState *)(STATE_BASE+NET_AT))
extern void cw_net_entry(void);
static unsigned netui_ask(void);
const char *cw_net_key(void);
// The radio's font and fields: capitals and ASCII only.
static const char *netui_plain(char *s) {
    char *to = s;
    for (const char *from = s; *from; ++from)
        if ((uint8_t)*from < 127) *to++ = *from >= 'a' && *from <= 'z' ? *from-32 : *from;
    *to = 0;
    return s;
}
#include "rxlog.h"
#include "qsolog.h"
#include "browse.h"
static int found_station(const char *call, const char **name, const char **qth) {
    *name = finder->name; *qth = finder->qth;
    return call[0] && !differs(finder->call, call);
}

// Worker: put what was recognised into the fields.
static void publish(void) {
    Ext *e = ext;
    const Cwq *q = &window->view;
    const char *name, *qth, *land = q->call[0] ? lists_country_of(lists, q->call) : 0;
    if (!ext->clear_fields) find_station(q->call);
    fields_of(q, &name, &qth);
    uint32_t status = lock();
    if (!e->clear_fields && !e->pick) {
        int call = differs(e->call, q->call);
        if (call || differs(e->name, name) || differs(e->qth, qth) || differs(e->rst, q->rst) || differs(e->loc, q->loc)) {
            put(e->call, q->call); put(e->name, name); put(e->qth, qth); put(e->rst, q->rst);
            put(e->loc, q->loc); put(e->land, land ? land : "");
            e->hz = U32(0x20380714);  // Tuning away is measured from where the station was read.
            if (call && q->call[0]) ++e->calls; else ++e->words;
        }
    }
    unlock(status);
}

// Worker: the word touched in the RX window is the call now, whatever is recognised later.
static void pick_poll(void) {
    char call[CWQ_CALL+1], name[CWQ_NAME+1], qth[CWQ_QTH+1];
    uint32_t status = lock();
    unsigned due = ext->clear_fields ? 0 : ext->pick;
    if (due) { put(call, ext->picked); put(name, ext->picked_name); put(qth, ext->picked_qth); ext->pick = 0; }
    unlock(status);
    if (!due) return;
    Cwq *const both[2] = {&window->base, &window->view};
    for (unsigned i = 0; i < 2; ++i) {
        if (due & 1) cwq_pick(both[i], call);
        if (due & 2) cwq_set(both[i], CWQ_FIXED_NAME, name);
        if (due & 4) cwq_set(both[i], CWQ_FIXED_QTH, qth);
    }
    publish();
}

// Rewrite the end of the RX window: old text is what it shows there now.
static void page_fix(RxPage *page, const char *old, unsigned on, const char *text, unsigned n, unsigned revision) {
    unsigned same = 0, tail = 0, seen = 0, from;
    while (same < on && same < n && old[same] == text[same]) ++same;
    if (same == on && same == n) return;
    for (;;) {
        uint32_t status = lock();
        uint32_t commits = ext->commits;
        if (rx_text->revision != revision) { unlock(status); return; }
        rx_page_copy(page, &rx_text->live);
        unlock(status);
        while (seen < on && seen < page->length && page->text[page->length-1-seen] == old[on-1-seen]) ++seen;
        if (!seen) return;
        if (on-same <= seen) {
            page->length -= on-same;
            from = same;
        } else {                            // The change begins above the first row still shown.
            while (tail < on && tail < n && old[on-1-tail] == text[n-1-tail]) ++tail;
            if (tail >= seen) return;
            page->length -= seen;
            from = n > seen ? n-seen : 0;
            while (from && from < n && text[from-1] != ' ') ++from;
        }
        rx_page_layout(page);
        for (; from < n; ++from)
            if (page->length || text[from] != ' ') rx_page_append(page, text[from]);
        status = lock();
        if (rx_text->revision == revision && ext->commits == commits) {
            ++ext->commits;
            rx_page_copy(&rx_text->live, page);
            session->text_length = page->length;
            unlock(status);
            return;
        }
        unlock(status);
        seen = tail = 0;
    }
}

static int page_put(Session *, RxPage *, const char *, unsigned, unsigned, unsigned, unsigned);
static void correct(RxPage *page, int all) {
    Line *l = window;
    if (l->pair) worker_rank(RANK_BACKGROUND);
    line_fix(l, all);
    if (l->shown_n) page_fix(page, l->shown, l->shown_n, l->next, l->next_n, l->revision);
    // The second reading has found text where the first shows nothing.
    else if (l->next_n) {
        session->separate = 1;              // apart from the words that have left the window
        if (!page_put(session, page, l->next, l->next_n, 0, session->generation, l->revision)) l->next_n = 0;
    }
    for (l->shown_n = 0; l->shown_n < l->next_n; ++l->shown_n) l->shown[l->shown_n] = l->next[l->shown_n];
    if (l->level) publish();
    if (l->pair) l->at = U32(0x20381e08)-5*(l->sec.now-l->end);
    unsigned had = line_count(l->shown, l->shown_n, ext->call);
    line_trim(l);
    l->gone += had-line_count(l->shown, l->shown_n, ext->call);
    if (l->pair) worker_rank(RANK_LIVE);
}

// Worker: new characters are on the screen already; correct the line and fill the fields.
// Another station or a new line: the window begins again with the last letters of the first reading.
static void renew(unsigned letters, unsigned reset, unsigned revision) {
    Line *l = window;
    // A window that has not been read yet has nothing to begin anew: a restart would lose the sound heard so far.
    if (l->ran) {
        unsigned at = line_last(l, letters);
        log_final(l, l->shown_n, 1, at < l->one.n ? l->one.at[at]-10 : l->sec.now+1);
        rxlog->done = 0;
        log_line();
        line_restart(l, letters);
    }
    if (reset) {
        line_other(l);
        log_forget();
    }
    l->revision = revision;
    l->over = 0;
}
static unsigned take_reset(void) {
    uint32_t status = lock();
    unsigned reset = ext->clear_fields;
    ext->clear_fields = 0;
    unlock(status);
    return reset;
}
static void own_words(void) {
    Line *l = window;
    my_call(l->base.mycall);
    lm_mine(&l->lm, l->base.mycall);
}
static void recognise(RxPage *page, const char *out, unsigned count, unsigned revision) {
    Ext *e = ext;
    Line *l = window;
    // The marks of these characters are in the window already: keep them when it starts again here.
    unsigned reset = take_reset();
    if (reset || l->revision != revision || e->lead == '\n') {
        unsigned letters = 0;
        for (unsigned i = 0; i < count; ++i) letters += out[i] != ' ';
        renew(letters, reset, revision);
    }
    if (!l->pair) { l->at = U32(0x20381e08); l->over = 0; }
    own_words();
    if (e->lead == ' ') line_add(l, " ", 1);
    if (line_add(l, out, count) && !(l->pair && behind())) {
        if (!partner_read()) ++e->words;
        correct(page, 0);
    }
}
// Every second or so of reception: the second reading, whether or not the first has found anything.
static void second_due(void) {
    Line *l = window;
    RxPage page;
    if (!window->fix.words) return;
    if (ext->clear_fields || l->revision != rx_text->revision) renew(0, take_reset(), rx_text->revision);
    else if (ext->rx_newline && (l->shown_n || l->last[0])) renew(0, 0, l->revision);   // after our own transmission
    own_words();
    unsigned had = l->shown_n;
    correct(&page, 0);
    if (l->shown_n != had && !partner_read()) ++ext->words;      // the report is that of the station in the fields
    if (!l->over && (l->shown_n || l->last[0]) && l->sec.now-l->end > SEC_OVER) {
        l->over = 1;                        // SK or 73 and silence: the next words begin a new line.
        contact_heard(l);
        if (line_closed(l)) {
            ext->rx_newline = 1;
            renew(0, 0, l->revision);
            l->over = 1;
        }
    }
}
static void recognise_idle(RxPage *page) {
    Line *l = window;
    int tone = session->filter_mode != FILTER_WIDE;
    l->corr = ext->corr;
    if (l->level != ext->ai || l->pair != (ext->ai == FIX_AI && tone)) {
        line_level(l, ext->ai, tone);
        if (l->revision == rx_text->revision && !ext->clear_fields && (l->shown_n || l->pair)) correct(page, !l->pair);
    }
    if (l->revision != rx_text->revision || ext->clear_fields || (!l->shown_n && !l->last[0])) return;
    if (l->partial && U32(0x20381e08)-l->at > IDLE_MS && (!l->pair || session->blocked)) {
        l->partial = 0;                     // blocked: transmitting, no more sound to wait for
        correct(page, 1);
    }
    if (l->pair) return;
    if (!l->over && !l->partial && l->level && U32(0x20381e08)-l->at > OVER_MS) {
        l->over = 1;
        contact_heard(l);
        if (line_closed(l)) ext->rx_newline = 1;
    }
}

// 1: a name; -1: a word of the QSO language (WORK, SO, NOW); 0: neither
static int known_name(const char *w) {
    unsigned c = fix_word(&window->fix, w);
    return c & W_NAME ? 1 : c & (W_STRONG|W_HAM|W_ENGLISH|W_STOP|W_JARGON|W_WX|W_RIG|W_ANT) ? -1 : 0;
}

#define KEYER_FREE U8(0x2038023a)
#define KEYER_FLAGS U8(0x2038023b)
// Icom's own handler of CAT command 17 (send CW text): checks the mode, fills the keyer ring, starts it.
static unsigned keyer_send(const char *text, unsigned n) {
    volatile uint8_t *box = (volatile uint8_t *)0x203892da;
    for (unsigned i = 0; i < n; ++i) box[i] = text[i];
    return ((unsigned (*)(unsigned))0x2001fa18)(n);
}

// The buttons at the speed of the station. KEY SPEED is not touched: Icom's own three functions work out the keyer
// times from it, here once from another value, and again when the text is over.
#define KEY_SPEED (*(volatile uint8_t *)0x203eb126)
static void keyer_times(void) {
    ((void (*)(void))0x20060330)();
    ((void (*)(void))0x2006037c)();
    ((void (*)(void))0x200603a4)();
}
static void keyer_follow(void) {
    unsigned dot = window->pair && window->good ? window->wpm_dot : session->auto_dot*32;   // 1/32 of 10 ms
    if (!ext->follow || !dot) return;
    if (dot < 96) dot = 96;                 // 40 WPM
    if (dot > 480) dot = 480;               // 8 WPM
    unsigned sum = 0, raw = 0;              // 6 WPM and 42/255 of a WPM a step: 7 raw + 255 = 163200/dot
    for (unsigned n = 0; sum+dot <= 163200; sum += dot) ++n, raw = n;
    raw = raw > 255 ? raw-255 : 0;
    unsigned step = 0;
    for (; raw >= 7; raw -= 7) ++step;
    uint32_t status = lock();
    uint8_t own = KEY_SPEED;
    KEY_SPEED = step+(raw > 3);
    keyer_times();
    KEY_SPEED = own;
    unlock(status);
    ext->fast = 1;
}
static void keyer_own(void) {
    if (!ext->fast) return;
    ext->fast = 0;
    keyer_times();
}

static void tx_over(void) {
    Ext *e = ext;
    e->tx_on = 0;
    keyer_own();
    e->tx_log = e->tx_echo;
    if (e->tx_key == K_73 && e->tx_echo >= e->tx_len) contact_ask();
    e->rx_newline = 1;
    wake_worker();
    request_refresh();
}

static void tx_stop(void) {
    if (!ext->tx_on) return;
    keyer_send("\xff", 1);
    tx_over();
}

// The texts of the buttons: * their call, & their name, ! their place, @ own call, $ own name, % own place, # report.
// All of them, names and texts, are in BUTTONS.TXT of the card: the program holds none. The three buttons of the bar
// have fixed names; a tile that the card gives no name shows its number, 1 to 12.
static const char field_keys[] = "CALL\0NAME\0QTH\0";
static const char *button_name(unsigned slot, char number[3]) {
    if (slot >= SLOT_CALL) return field_keys+5*(slot-SLOT_CALL);
    if (texts->button[slot].label[0]) return texts->button[slot].label;
    *net_number(number, slot+1) = 0;
    return number;
}

// BUTTONS.TXT, any pieces: LABEL=TEXT. Lines that begin with # are comments.
static void extra_reset(void) {
    Ext *e = ext;
    e->extra_n = e->extra_at = e->extra_text = 0;
    texts->line_label[0] = 0;
    for (unsigned i = 0; i < BUTTONS; ++i) texts->button[i].label[0] = texts->button[i].text[0] = 0;
}
// CALL=, NAME= and QTH= are the bar; every other line is the next tile.
static void button_line(void) {
    Ext *e = ext;
    unsigned slot = SLOT_CALL;
    while (slot < BUTTONS && differs(texts->line_label, field_keys+5*(slot-SLOT_CALL))) ++slot;
    if (slot == BUTTONS) {
        if (e->extra_n >= SLOT_CALL) return;
        slot = e->extra_n++;
    }
    put(texts->button[slot].label, texts->line_label);
    put(texts->button[slot].text, texts->line_text);
}
static void extra_feed(const char *s, unsigned n) {
    Ext *e = ext;
    for (; n; --n, ++s) {
        char c = *s >= 'a' && *s <= 'z' ? *s-32 : *s;
        if (c == '\n') {
            if (e->extra_text == 1) button_line();
            e->extra_at = e->extra_text = 0;
            texts->line_label[0] = 0;
        } else if (e->extra_text > 1 || (c == '#' && !(e->extra_at | e->extra_text))) {
            e->extra_text = 2;      // a comment
        } else if (c == '=' && !e->extra_text) {
            e->extra_text = 1;
            e->extra_at = 0;
            texts->line_text[0] = 0;
        } else if (((c >= ' ' && c <= 'Z') || c == '^') && e->extra_at < (e->extra_text ? TEXT_MOST : 5)) {
            char *to = e->extra_text ? texts->line_text : texts->line_label;
            to[e->extra_at++] = c;
            to[e->extra_at] = 0;
        }
    }
}
static unsigned first_button(void) { return ext->more == 2 ? K_MEM3 : ext->more ? K_MORE : K_CQ; }
// The text slot of a key of the four.
static unsigned button_slot(unsigned key) { return key >= K_MEM3 ? 8+(key-K_MEM3) : key >= K_MORE ? 4+(key-K_MORE) : key-K_CQ; }

// "NAME " or "QTH " with nothing to follow it is left out.
static char *drop_word(const char *from, char *p) {
    if (p-from >= 5 && p[-5] == 'N' && p[-4] == 'A' && p[-3] == 'M' && p[-2] == 'E' && p[-1] == ' ') return p-5;
    if (p-from >= 4 && p[-4] == 'Q' && p[-3] == 'T' && p[-2] == 'H' && p[-1] == ' ') return p-4;
    return p;
}
static int has(const char *t, char c) { while (*t && *t != c) ++t; return *t == c; }
static unsigned tx_expand(const char *t, const char *mine, const char *report) {
    Ext *e = ext;
    char *p = e->tx, *end = e->tx+sizeof e->tx-1;
    for (; *t && p < end; ++t) {
        const char *v = *t == '*' ? e->call : *t == '&' ? (e->name[0] ? e->name : "OM") : *t == '!' ? e->qth : *t == '@' ? mine
                      : *t == '$' ? e->my_name : *t == '%' ? e->my_qth : *t == '#' ? report : 0;
        if (v) {
            if (!*v && (*t == '$' || *t == '%')) p = drop_word(e->tx, p);
            while (*v && p < end) *p++ = *v++;
        } else if (*t != ' ' || (p != e->tx && p[-1] != ' ')) *p++ = *t;    // no blank for a missing value
    }
    while (p != e->tx && p[-1] == ' ') --p;
    *p = 0;
    return p-e->tx;
}

static void tx_start(Session *s, unsigned key) {
    Ext *e = ext;
    char mine[12], report[4];
    if (!my_call(mine)) {
        s->own_page = PAGE_OWN;  // Show what is missing.
        return;
    }
    unsigned slot = key == K_FNAME || key == K_FQTH ? SLOT_CALL+1+(key-K_FNAME) : key == K_CALL ? SLOT_CALL : button_slot(key);
    const char *text = texts->button[slot].text;
    // A text memory (M1-M8) being keyed shares Icom's Morse generator.
    if (!*text || (key == K_CALL && !e->call[0]) || (key == K_FQTH && !e->qth[0]) || (KEYER_FLAGS & 0x80) || (U8(0x20380237) & 0x80)) return;
    if (key == K_INFO && !e->my_name[0] && !e->my_qth[0] && (has(text, '$') || has(text, '%'))) return;    // nothing to tell
    sent_report(report);
    if (!report[0]) put(report, "599");
    if (key == K_CQ) {  // A new contact: forget the last station and its strength.
        uint32_t status = lock();
        clear_fields();
        unlock(status);
    }
    e->tx_len = tx_expand(text, mine, report);
    if (!e->tx_len) return;
    if (key != K_CQ && e->call[0]) keyer_follow();
    if (key != K_CQ) contact_begin();
    for (const char *t = text; *t; ++t)
        if (*t == '#') put(contact->sent, report);
    e->tx_put = e->tx_echo = e->tx_left = 0;
    e->tx_seen = U32(0x20381e08);
    e->tx_key = key;
    e->tx_on = 1;
}
