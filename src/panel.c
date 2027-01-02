// Emulator-only session. These addresses are tied to the verified Japanese 1.40 image.
#define CW_SESSION
static void beat_in(unsigned mark, unsigned ticks, unsigned dot);
static void letter_in(char ch);
#define CW_SEGMENT(mark, ticks, dot) beat_in(mark, ticks, dot)
#define CW_LETTER(ch) letter_in(ch)
#include "cw-arm.c"
#include "cw-audio-spectrum.h"

#define U8(a) (*(volatile const uint8_t *)(a))
#define U16(a) (*(volatile const uint16_t *)(a))
#define U32(a) (*(volatile const uint32_t *)(a))

enum { TEXT = 128, QUEUE = 2048, QUEUE_AT = 0x23a00, LOG_AT = 0x29a00, TITLE_TOP = 149, BAR_H = 20, BAR_TEXT = 13, BODY_TOP = TITLE_TOP+19, BODY_BOTTOM = 240, PANEL_BOTTOM = 272,
       SET_Y = 242, KEY_STEP = 96, KEY_W = 93, KEY_H = 28, HOLD_X = 98,
       FALL_X = 387, FALL_Y = 180, FALL_W = 88, FALL_H = 58,  // audio spectrum with its waterfall below
       FFT_W = 87, FFT_H = 26, HISTORY = FALL_H-FFT_H,
       SAVE_X = 387, SAVE_W = 42, MULTI_LEFT = 361,
       AF_RIGHT = 118, AF_TOP = 157,
       TWIN_LEFT = 130, TWIN_TOP = 153, TWIN_RIGHT = 350, TWIN_BOTTOM = 239,
       FALL_INTERVAL_MS = 240, FALL_SPECTRA = 6 };
enum { WLAN_ON = 0x203eaae2 };                   // Icom's setting WLAN ON/OFF (0x203eb18e is Connection Type)
enum { TOUCH_IDLE, TOUCH_OTHER, TOUCH_HOLD, TOUCH_STOCK, TOUCH_SEND, TOUCH_BW, TOUCH_WORD, TOUCH_WIDE, TOUCH_QRZ, TOUCH_FALL };
enum { MIN_LEVEL = 350 };
enum { FILTER_WIDE, FILTER_AUTO, FILTER_FIX, TRACK_DELAY = 4 };
enum { RGB_FFT = 0x5ae7ffff, RGB_TX = (int)0xffaa28ff, RGB_RX = 0x00dc00ff, RGB_SIGN = (int)0xffff00ff };
typedef struct { uint32_t generation, fed, hz, live; } FallStamp;
typedef struct {
    uint32_t active, blocked, fed, pending, text_length;
    char text[TEXT];
    Decoder decoder;
    int16_t pcm[80];
    uint32_t separate, generation, worker_generation, read, write, drops;
    uint32_t auto_dot, touch;
    uint32_t held, held_length, hold_started;
    char held_text[TEXT];
    uint32_t own_page, fix_hz;             // own_page: < 2 > the contacts, < 3 > the operator's own data
    uint32_t filter_mode, tracked_hz;
    uint32_t audio_refresh;
    uint32_t blank_touch_polls;
    uint32_t frame_at;
    FallStamp fall_stamp;
    uint32_t fall_at;
} Session;

extern const uintptr_t cw_state_anchor;
#define STATE_BASE cw_state_anchor
#define session ((Session *)STATE_BASE)
#define audio_queue ((int16_t (*)[6])(STATE_BASE+QUEUE_AT))  // 1.5 s: a long correction or a slow card must not lose sound
typedef struct {
    uint32_t next, count;
    uint8_t row[HISTORY][CW_SPECTRUM_BINS];
    CwAudioSpectrum work;
    int16_t delay[TRACK_DELAY][80];
    unsigned head, pitch, strength, candidate, quiet, side;
} Spectrum;
#define spectrum ((Spectrum *)(STATE_BASE+0x780))
#define rx_filter ((FixedFilter *)(STATE_BASE+FILTER_AT))

// Additional display history follows the unchanged 4 KiB capture/decoder ABI.
// The one startup allocation owns it for the whole session; no UI-owned frees.
enum { RX_TEXT = 384, RX_ROWS = 4, RX_WIDTH = (287-8-2)*64, RX_MAGIC = 0x43575235 };
typedef struct {
    uint32_t length, rows;
    uint16_t start[RX_ROWS], length_at[RX_ROWS];
    char text[RX_TEXT];
} RxPage;
typedef struct { uint32_t magic, revision; RxPage live, held; } RxText;
#define rx_text ((RxText *)(STATE_BASE+0x1000))
_Static_assert(sizeof(RxText) <= 1024 && 4*(RX_WIDTH/215)+16 < RX_TEXT,
               "four narrow-glyph rows and decoder output fit the extra state KiB");
static unsigned receive_advance(unsigned char ch);
static unsigned text_advance(unsigned char ch) {        // of the RX window; TX_MARK: our own text has no prosigns
    const char *sign = ch & 0x80 ? 0 : prosign(ch);
    return sign ? receive_advance(sign[0])+receive_advance(sign[1]) : receive_advance(ch & 0x7f);
}
typedef uint16_t FallCanvas[FALL_H][FALL_W];
#define canvas (**(FallCanvas **)(STATE_BASE+0x714))
#define canvas_allocation (*(void **)(STATE_BASE+0x718))
enum { FALL_ALIGN_EXTRA = 24 };
_Static_assert((FALL_W*sizeof(uint16_t)) % 16 == 0 &&
               ((FALL_H-1)*FALL_W*sizeof(uint16_t)) % 32 == 16,
               "RGB565 pitch and last-row alignment");
_Static_assert(sizeof(Session) <= 0x700, "state block");
_Static_assert(sizeof(Spectrum) <= 0x680, "separate capture buffers");

// The offline profile runs ARM System mode on a single core. Guard sharing
// against interrupt-driven preemption; never run the detector with IRQ masked.
static inline uint32_t lock(void) {
    uint32_t status;
    __asm__ volatile ("mrs %0,cpsr\n\tcpsid i" : "=r"(status) :: "memory");
    return status;
}

static inline void unlock(uint32_t status) {
    __asm__ volatile ("msr cpsr_c,%0" :: "r"(status) : "memory");
}

static int cw_mode(void) {
    return U8(0x203e2128) >> 5 == 1;  // mode nibble 2 or 3 (CW, CW-R on VFO A)
}

static void wifi_toggle(void) {                  // as SET > WLAN Set > WLAN: Icom's network task follows the byte
    *(volatile uint8_t *)WLAN_ON ^= 1;
    *(volatile uint16_t *)0x2040208c = 0;       // the time without traffic, for Icom's own switching off
}

static int message_up(void) {                    // a message window of Icom ("Please set Password." and the like)
    return ((int (*)(int))0x200478a8)(0) || ((int (*)(int))0x200478a8)(1);
}

static int stock_popup(void) {
    return U8(0x204bd0f4) != 0;  // Stock compositor's popup flag; M.SCOPE uses a different field.
}

static int live_popup(void) {
    return ((int (*)(void))0x200f10c0)();
}

static int stock_multi_drawn(void) {
    return U8(0x204bd028) != 0;  // Original committed MULTI side panel on target 4.
}

static int stock_af_drawn(void) {
    return U8(0x204bd19e) && U8(0x204bd19f) == 2;  // Original AF side panel on target 3.
}

static int stock_twin_drawn(void) {
    return U8(0x204bd0bc) && U8(0x204bd0bd) == 1;  // Timed TWIN PBT tip, target 9.
}

static void request_refresh(void) {
    // The normal main-loop display dispatcher consumes this stock dirty bit.
    volatile uint8_t *dirty = (volatile uint8_t *)0x203806f7;
    uint32_t status = lock();
    *dirty |= 0x40;
    unlock(status);
}

static void clear(void *ptr, size_t len) {
    for (uint8_t *p = ptr; len; --len)
        *p++ = 0;
}

enum { RX_CLEAR, RX_MODE, RX_UI, RX_PTT, RX_REQ, RX_WAIT, RX_DSP, RX_KEY };


#include "qso.h"

static void rx_page_copy(RxPage *to, const RxPage *from) {
    to->length = from->length;
    to->rows = from->rows;
    for (unsigned i = 0; i < RX_ROWS; ++i) {
        to->start[i] = from->start[i];
        to->length_at[i] = from->length_at[i];
    }
    for (unsigned i = 0; i < from->length; ++i)
        to->text[i] = from->text[i];
}

// Caller holds the lock. Invalidate an in-flight worker snapshot after CLR/EXIT.
static void rx_text_reset(void) {
    ++rx_text->revision;
    rx_text->magic = RX_MAGIC;
    rx_text->live.length = rx_text->live.rows = 0;
    rx_text->held.length = rx_text->held.rows = 0;
}

// Use the same proportional advances and word breaks as the stock text painter.
// This pure layout work is called outside the capture/worker critical sections.
__attribute__((noinline))
static void rx_page_layout(RxPage *p) {
    for (;;) {
        unsigned start = 0, row = 0, first_next = 0;
        for (unsigned i = 0; i < RX_ROWS; ++i)
            p->start[i] = p->length_at[i] = 0;
        while (start < p->length && row < RX_ROWS) {
            unsigned remaining = p->length-start, n = 0, width = 0;
#define CH(i) (p->text[start+(i)] & 0x7f)  // The top bit marks our own transmission.
            while (n < remaining && CH(n) != '\n') {
                width += text_advance(p->text[start+n]);
                if (width > RX_WIDTH)
                    break;
                ++n;
            }
            if (remaining > n && CH(n) > ' ') {
                unsigned split = n;
                while (split && CH(split) != ' ')
                    --split;
                // All supported glyphs are narrower than a row; still ensure progress.
                n = split ? split : n ? n : 1;
            }
            if (n) {
                p->start[row] = start;
                p->length_at[row++] = n;
            }
            start += n;
            if (start < p->length && CH(0) <= ' ')
                ++start;
            if (row == 1)
                first_next = start;
        }
        p->rows = row;
        if (start == p->length)
            return;
        // The fifth line starts a new bottom row: discard a whole first row.
        for (unsigned i = first_next; i < p->length; ++i)
            p->text[i-first_next] = p->text[i];
        p->length -= first_next;
    }
}

__attribute__((noinline))
static void rx_page_append(RxPage *p, char ch) {
    // Layout keeps at most 328 narrowest supported glyphs in four rows.
    if (p->length < RX_TEXT)
        p->text[p->length++] = ch;
    rx_page_layout(p);
}

// Caller holds the lock. Logical reset is constant time even with a full queue.
static void discontinuity(Session *s) {
    ++s->generation;
    s->read = s->write;
    s->tracked_hz = 0;
    s->auto_dot = 0;
    s->separate = s->text_length != 0;
}

// Original OSTM0 IRQ 134 adds one to the RTX tick each 32,000 P0 clocks (1 ms).
static uint32_t hold_now(void) {
    return U32(0x20381e08);
}

static int hold_elapsed(uint32_t start) {
    return hold_now() - start >= 1000u;
}

static void end_hold_touch(Session *s, int clear_text) {
    uint32_t status = lock();
    if (clear_text) {
        s->text_length = s->held = s->held_length = s->separate = 0;
        rx_text_reset();
        clear_fields();
    } else if ((s->held ^= 1)) {
        rx_page_copy(&rx_text->held, &rx_text->live);
    }
    unlock(status);
    request_refresh();
}

static void decoder_setting(Session *s, unsigned mode, unsigned hz) {
    uint32_t status = lock();
    if (mode != s->filter_mode || hz != s->fix_hz) {
        // Do not publish buffered marks identified using a previous channel.
        ++s->generation;
        s->read = s->write;
        s->auto_dot = 0;
        s->tracked_hz = 0;
        s->separate = s->text_length != 0;
    }
    s->fix_hz = hz;
    s->filter_mode = mode;
    unlock(status);
}

static unsigned peak_pitch(const uint8_t *levels, unsigned bin);
static unsigned pitch_bin(unsigned pitch);
#include "bands.h"
#include "scanfw.h"

static const char grid_keys[] = "QWERTYUIOP789ASDFGHJKL-456ZXCVBNM./0123*&!@$%#?=,'^:";
_Static_assert(sizeof grid_keys == GRID_N*GRID_ROWS+1, "four full rows of keys");

static unsigned send_key(unsigned x, unsigned y) {
    if (ext->editing)
        return 0;
    if (y >= TITLE_TOP && y < BODY_TOP+5 && x < 306)
        return x < 125 ? K_CALL : x < 197 ? K_FNAME : K_FQTH;
    if (browse_wide() || x < BTN_X-1 || x >= BTN_X+2*BTN_DX || y < BTN_Y || y >= BTN_Y+2*BTN_DY)
        return 0;
    return first_button() + (x >= BTN_X+BTN_DX-1) + 2*(y >= BTN_Y+BTN_DY-1);
}

static void save_settings(void) {
    ext->loaded = 1;
    ext->unsaved = 1;
}

static unsigned row_at(unsigned y) { return (y-BODY_TOP+1)/14 < MY_ROWS ? (y-BODY_TOP+1)/14 : MY_ROWS-1; }

static int my_touch(unsigned col, unsigned y) {
    Ext *e = ext;
    if (col > 3) e->row = (y >= BODY_TOP+SET_PAD+SET_ROW_H) + (y >= BODY_TOP+SET_PAD+2*SET_ROW_H) + (y >= BODY_TOP+SET_PAD+3*SET_ROW_H)+e->top;
    else if (col > 1) e->row = col == 2 ? (e->row ? e->row-1 : MY_LINES-1) : e->row == MY_LINES-1 ? 0 : e->row+1;
    else if (e->row == 1 || e->row == 2) {
        e->editing = e->row;
        put(e->edit, e->row == EDIT_NAME ? e->my_name : e->my_qth);
    } else if (e->row > 2) {
        if (e->row == 3) e->rst_fixed ^= 1;
        else if (e->row == 4) e->auto_on ^= 1;
        else if (e->row == 5) e->follow ^= 1;
        else if (e->row == 6) do e->rx_min = e->rx_min == sizeof rx_mins-1 ? 0 : e->rx_min+1; while (!rx_limits_fit());
        else if (e->row == 9) e->corr = e->corr == 2 ? 0 : e->corr+1;
        else if (e->row == 10) e->sd_log = e->sd_log == 1 ? LOG_LAST : 1;
        else if (e->row == 8) {
            ((void (*)(unsigned))0x2008014c)(CW_KEY_SET);       // Icom's own list: key type, paddle, side tone ...
            return 1;
        }
        else do e->rx_max = e->rx_max == sizeof rx_maxs-1 ? 0 : e->rx_max+1; while (!rx_limits_fit());
        save_settings();
    } else return 0;
    if (e->row < e->top) e->top = e->row;
    if (e->row >= e->top+SET_ROWS) e->top = e->row-SET_ROWS+1;
    return 1;
}

static void word_take(void);
static void wake_worker(void);
const int16_t *cw_wl_pick(const int16_t *block, unsigned width);     // tap.c
// A short touch on a field or a button: its content in the editor.
static void open_editor(unsigned key) {
    Ext *e = ext;
    uint32_t status = lock();
    if (key == K_CALL) e->editing = EDIT_F_CALL, put(e->edit, e->call);
    else if (key == K_FNAME) e->editing = EDIT_F_NAME, put(e->edit, e->name);
    else if (key == K_FQTH) e->editing = EDIT_F_QTH, put(e->edit, e->qth);
    else {
        e->editing = EDIT_BTN;
        e->edit_slot = button_slot(key);
        put(e->edit, texts->button[e->edit_slot].text);
    }
    unlock(status);
}

static unsigned edit_most(void) {
    const Ext *e = ext;
    switch (e->editing) {
    case EDIT_FIND: return CWQ_CALL;
    case EDIT_LOG: return field_most[browse->field];
    case EDIT_NAME: return NAME_MAX;
    case EDIT_QTH: return QTH_MAX;
    case EDIT_F_CALL: return CWQ_CALL;
    case EDIT_F_NAME: return CWQ_NAME;
    case EDIT_F_QTH: return CWQ_QTH;
    default: return TEXT_MOST;
    }
}

// OK in the editor. 0: not accepted, the editor stays.
static int edit_done(void) {
    Ext *e = ext;
    if (e->editing >= EDIT_LOG && e->editing <= EDIT_FIND) return browse_edited(e->edit);
    if (e->editing == EDIT_NAME || e->editing == EDIT_QTH) {
        put(e->editing == EDIT_NAME ? e->my_name : e->my_qth, e->edit);
        save_settings();
    } else if (e->editing == EDIT_F_CALL) {
        if (e->edit[0]) {
            put(e->touched, e->edit);
            word_take();
        } else {                            // An empty call: all fields are forgotten, as by CQ.
            uint32_t status = lock();
            clear_fields();
            unlock(status);
            wake_worker();
        }
    } else if (e->editing == EDIT_F_NAME || e->editing == EDIT_F_QTH) {
        const int name = e->editing == EDIT_F_NAME;
        uint32_t status = lock();
        put(name ? e->picked_name : e->picked_qth, e->edit);
        put(name ? e->name : e->qth, e->edit);
        e->pick |= name ? 2 : 4;
        e->hz = U32(0x20380714);
        unlock(status);
        wake_worker();
    } else {
        put(texts->button[e->edit_slot].text, e->edit);
        e->bunsaved = 1; e->btries = 0;
    }
    return 1;
}

static int edit_touch(unsigned col, unsigned x, unsigned y) {
    Ext *e = ext;
    unsigned n = size_of(e->edit), c = 0;
    if (col < 5) {
        if (col == 0 && n) e->edit[n-1] = 0;
        if (col == 1) c = ' ';
        if (col == 2) e->edit[0] = 0;
        if (col == 4) {
            while (n && e->edit[n-1] == ' ') e->edit[--n] = 0;
            if (!edit_done()) return 0;
        }
        if (col > 2) e->editing = 0;
    } else if (x >= GRID_X && x < GRID_X+GRID_N*GRID_W && y >= GRID_Y && y < GRID_Y+GRID_ROWS*GRID_H) {
        c = grid_keys[(x-GRID_X)/GRID_W + GRID_N*((y-GRID_Y)/GRID_H)];
        if (e->editing != EDIT_BTN)         // The signs that stand for values belong to the texts of the buttons.
            for (const char *p = "*&!@$%#^"; *p; ++p)
                if (c == *p) return 0;
    } else return 0;
    if (c && n < edit_most() && (n || c != ' ')) {
        e->edit[n] = c;
        e->edit[n+1] = 0;
    }
    return 1;
}

static void touch_done(void) {
    ((void (*)(unsigned))0x2007d3e0)(1);  // Same tone as a stock MENU tile; respects Beep and level settings.
    request_refresh();
}

// Auto <> fixed; from Wide to Auto. The fixed filter freezes the tone AUTO is on (without one: the CW PITCH setting).
static void next_width(Session *s) {
    unsigned next = s->filter_mode == FILTER_AUTO ? FILTER_FIX : FILTER_AUTO;
    decoder_setting(s, next, next != FILTER_FIX ? 0 : s->tracked_hz ? s->tracked_hz : cw_pitch());
    touch_done();
}

// The word of the RX window under the finger. Rows are small: a call sign up to 10 pixels away comes before other words.
static int word_at(unsigned x, unsigned y, char *to) {
    RxPage *p = &ext->page;
    char mine[9];
    unsigned best = 21;
    uint32_t status = lock();
    rx_page_copy(p, session->held ? &rx_text->held : &rx_text->live);
    unlock(status);
    my_call(mine);
    for (unsigned row = 0; row < p->rows; ++row) {
        const char *line = p->text+p->start[row];
        unsigned n = p->length_at[row], top = 171+17*row, left = 8*64;
        unsigned dy = y < top ? top-y : y > top+15 ? y-top-15 : 0;
        for (unsigned at = 0; at < n; ++at) {
            char w[CWQ_CALL+1];
            unsigned k = 0, from = left, ch;
            for (; at < n && (ch = line[at] & 0x7f) > ' ' && ch != '=' && ch != '?' && !prosign(line[at]); ++at) {
                if ((ch-'A' < 26 || ch-'0' < 10 || ch == '/') && ++k <= CWQ_CALL) w[k-1] = ch;     // only what a call consists of
                left += receive_advance(ch);
            }
            unsigned a = from >> 6, b = left >> 6, dx = x < a ? a-x : x > b ? x-b : 0;
            if (at < n) left += text_advance(line[at]);
            if (k < 3 || k > CWQ_CALL) continue;
            w[k] = 0;
            if (dy > dx) dx = dy;
            if (dx > 10 || !differs(w, mine)) continue;
            if (dx && (is_locator(w) || !cwq_is_call(w))) dx += 10;     // beside the words a call is preferred
            if (dx < best) { best = dx; put(to, w); }
        }
    }
    return best < 21;
}
static void word_take(void) {
    Ext *e = ext;
    uint32_t status = lock();
    put(e->picked, e->touched);
    if (differs(e->call, e->picked)) {
        if (!same_station(e->call, e->picked)) e->name[0] = e->qth[0] = e->rst[0] = e->loc[0] = 0;
        e->land[0] = 0;
        put(e->call, e->picked);
        ++e->calls;                         // its report is measured from here
    }
    e->hz = U32(0x20380714);
    e->pick |= 1;
    unlock(status);
    wake_worker();
}

// A window or menu of Icom lies on top. Its hit test (0x20108494) asks the same in turn and looks for a field of the
// main screen only when all say no. The small boxes at the sides are not here: see stock_touch below.
static int icom_window(void) {
    static const uint32_t ask[] = {0x200d5f24, 0x200f10e0, 0x200b711c, 0x200ccfe0, 0x200f10c0};
    for (unsigned i = 0; i < sizeof ask/4; ++i)
        if (((int (*)(void))ask[i])()) return 1;
    return message_up() || ((int (*)(void))0x200966a0)() == 15 ||
           U8(0x204021a4) || stock_popup() || U8(0x203807dd);
}

unsigned cw_lab_touch(void) {
    Session *s = session;
    if (icom_window()) {                // the decoder takes no touch; what is down stays Icom's until released
        s->touch = TOUCH_STOCK;
        s->blank_touch_polls = 0;
        ext->press = 0;
        return 0;
    }
    if (!s->active) {
        s->touch = TOUCH_IDLE;
        s->blank_touch_polls = 0;
        return 0;
    }
    // Snapshot the mailbox together, as the stock touch reader does.
    uint32_t saved = lock();
    unsigned up = U8(0x203e1f23);
    unsigned x = U8(0x203e1f24) * 256u + U8(0x203e1f25);
    unsigned y = U8(0x203e1f26) * 256u + U8(0x203e1f27);
    unlock(saved);
    int no_position = x == 9999 && y == 9999;  // Stock panel's released coordinates.
    if (up || no_position || !(x | y)) {
        // One missing report during a press is not necessarily a release.
        int blank = !up && !no_position;
        if (blank && s->touch != TOUCH_IDLE && ++s->blank_touch_polls < 2)
            return 1;
        if (s->touch == TOUCH_WORD && hold_now()-ext->press_at < PICK_MS) {
            end_hold_touch(s, 0);           // a short touch of the received text: HOLD on or off
            ((void (*)(unsigned))0x2007d3e0)(1);
        }
        if (s->touch == TOUCH_QRZ && netui_ask()) {         // released before 1 s: ask
            ((void (*)(unsigned))0x2007d3e0)(1);
            request_refresh();
        }
        if (s->touch == TOUCH_BW) {
            if (!ext->narrow) next_width(s);
            else {
                narrow_off(s);
                touch_done();
            }
        }
        if (s->touch == TOUCH_FALL) {
            unsigned hz = 300 + ((ext->pick_x-FALL_X)*95 + (FFT_W-1)/2)/(FFT_W-1)*10;
            if (ext->medium) hz = hz < MED_LOW ? MED_LOW : hz > MED_HIGH ? MED_HIGH : hz;
            if (ext->narrow) width_auto(s);
            else decoder_setting(s, FILTER_FIX, hz);
            touch_done();
        }
        if (s->touch == TOUCH_SEND && ext->press && !ext->editing && hold_now()-ext->press_at < SEND_MS) {
            open_editor(ext->press);                                // a short touch
            touch_done();
        }
        if (ext->press) {
            ext->press = 0;
            request_refresh();
        }
        s->touch = TOUCH_IDLE;
        s->blank_touch_polls = 0;
        return blank;  // Let the stock reader see its own release, never the raw (0,0) report.
    }
    if (x >= 480 || y >= 272)
        return 1;
    s->blank_touch_polls = 0;
    // Stock input wakes the display before dispatching a button; consume that gesture.
    if (s->touch == TOUCH_IDLE &&
        (((int (*)(void))0x20090598)() || ((int (*)(unsigned))0x200909e8)(0) || U8(0x20380721))) {
        s->touch = TOUCH_OTHER;
        return 1;
    }
    int stock_touch = y < (ext->editing ? EDIT_TOP : TITLE_TOP);    // the editor reaches above the panel
    unsigned side = U8(0x20380569);  // Stock side-panel ID, before the next LCD frame.
    stock_touch |= !ext->editing && (side == 18 ? x < AF_RIGHT && y >= AF_TOP : side && x >= MULTI_LEFT);
    stock_touch |= !ext->editing && U8(0x203804a6) && U8(0x203804a7) == 1 && x >= TWIN_LEFT && x < TWIN_RIGHT &&
                   y >= TWIN_TOP && y < TWIN_BOTTOM;
    // A gesture starting in the stock UI stays there until release.
    if (s->touch == TOUCH_STOCK || (s->touch == TOUCH_IDLE && stock_touch)) {
        s->touch = TOUCH_STOCK;
        return 0;
    }
    unsigned key = send_key(x, y);
    if (s->touch == TOUCH_SEND) {
        if (key != ext->press || hold_now()-ext->press_at >= SEND_MS) {
            if (key == ext->press)
                tx_start(s, key);
            ext->press = 0;
            s->touch = TOUCH_OTHER;
            request_refresh();
        }
    } else if (s->touch == TOUCH_WORD) {
        unsigned dx = x > ext->pick_x ? x-ext->pick_x : ext->pick_x-x, dy = y > ext->pick_y ? y-ext->pick_y : ext->pick_y-y;
        if (dx > 16 || dy > 16) {
            s->touch = TOUCH_OTHER;
        } else if (hold_elapsed(ext->press_at)) {       // held for 1 s: CLR
            s->touch = TOUCH_OTHER;
            end_hold_touch(s, 1);
            touch_done();
        } else if (ext->touched[0] && hold_now()-ext->press_at >= PICK_MS) {
            word_take();
            ext->touched[0] = 0;                        // once; the touch goes on towards CLR
            touch_done();
        }
    } else if (s->touch == TOUCH_QRZ) {
        if (x < 2+KEY_STEP || x >= 2+2*KEY_STEP || y < SET_Y || y >= SET_Y+KEY_H) {
            s->touch = TOUCH_OTHER;
        } else if (hold_elapsed(s->hold_started)) {             // held for 1 s: Wi-Fi on or off
            s->touch = TOUCH_OTHER;
            wifi_toggle();
            touch_done();
        }
    } else if (s->touch == TOUCH_FALL) {
        if (x < FALL_X || x >= FALL_X+FFT_W || y < FALL_Y || y >= FALL_Y+FALL_H) {
            s->touch = TOUCH_OTHER;
        } else if (!ext->narrow && hold_elapsed(s->hold_started) && !ext->tx_on && !(U8(0x203809a1) & 0x30)) {
            s->touch = TOUCH_OTHER;
            medium_toggle(s);
            touch_done();
        }
    } else if (s->touch == TOUCH_BW || s->touch == TOUCH_WIDE) {
        if (x < 2+4*KEY_STEP || y < SET_Y || y >= SET_Y+KEY_H) {
            s->touch = TOUCH_OTHER;
        } else if (s->touch == TOUCH_WIDE) {
            if (hold_now()-s->hold_started >= WIDE_MS) {      // held on: Wide instead of Narrow
                s->touch = TOUCH_OTHER;
                width_wide(s, 1);
                touch_done();
            }
        } else if (hold_now()-s->hold_started >= NARROW_MS) {
            if (ext->narrow) {                                // held again, in Narrow: Wide
                s->touch = TOUCH_OTHER;
                width_wide(s, 0);
                touch_done();
            } else {
                s->touch = TOUCH_WIDE;
                if (!ext->tx_on && !(U8(0x203809a1) & 0x30)) {
                    narrow_on(s);
                    touch_done();
                }
            }
        }
    } else if (s->touch == TOUCH_IDLE) {
        s->touch = TOUCH_OTHER;
        int accepted = 1;
        int bottom = y >= SET_Y && y < SET_Y+KEY_H;
        unsigned col = 5;
        if (bottom)
            for (unsigned k = 0; k < 5; ++k)
                if (x >= 2+k*KEY_STEP && x < 2+k*KEY_STEP+KEY_W)
                    col = k;
        if (ext->editing) {
            accepted = edit_touch(col, x, y);
        } else if (key) {
            if (ext->tx_on) {
                tx_stop();  // Second touch: silence.
            } else {
                ext->press = key;
                ext->press_at = hold_now();
                s->touch = TOUCH_SEND;
                accepted = 0;
                request_refresh();
            }
        } else if (x >= SAVE_X-3 && x < SAVE_X+SAVE_W+6 && y >= TITLE_TOP && y < TITLE_TOP+22) {
            accepted = ext->call[0] != 0;
            contact_ask();
        } else if (s->own_page == PAGE_LOG && browse->view == V_LIST && x >= FALL_X-2 && y >= BTN_Y-1 && y < BTN_Y+22) {
            accepted = browse_touch(6, 0, x);
        } else if (s->own_page == PAGE_LOG && (col < 5 ? col || browse->view : (x < 287 || browse_wide()) && y >= BODY_TOP && y < BODY_BOTTOM-1)) {
            accepted = browse_touch(col, row_at(y), x);
        } else if (s->own_page && ((col > 0 && col < 4) || (x < 287 && y >= BODY_TOP && y < BODY_BOTTOM-1))) {
            accepted = my_touch(col, y);
        } else if (!s->own_page && x < 287 && y >= BODY_TOP && y < BODY_BOTTOM) {
            // The received text. A short touch: HOLD on or off. A word held for 300 ms: the call. 1 s: CLR.
            accepted = 0;
            if (y < BODY_TOP+5 || !word_at(x, y, ext->touched)) ext->touched[0] = 0;
            ext->pick_x = x; ext->pick_y = y;
            ext->press_at = hold_now();
            s->touch = TOUCH_WORD;
        } else if (col == 4) {  // BW: short = Auto/fixed or out of Narrow, 500 ms = Narrow, on or again = Wide
            {
                s->hold_started = hold_now();
                s->touch = TOUCH_BW;
                accepted = 0;
            }
        } else if (!s->own_page && col == 1) {  // QRZ: short = ask, 1 s = Wi-Fi on or off
            s->hold_started = hold_now();
            s->touch = TOUCH_QRZ;
            accepted = 0;
        } else if (!s->own_page && col == 2) {  // NO AI > AIF > AIF+AC
            ext->ai = ext->ai > 1 ? 0 : ext->ai+1;
            ext->unsaved = 1;
        } else if (!s->own_page && col == 3) {  // MEM1 > MEM2 > MEM3
            ext->more = ext->more >= 2 ? 0 : ext->more+1;
        } else if (col == 0) {
            s->own_page = s->own_page == PAGE_OWN ? 0 : s->own_page+1;
            if (s->own_page == PAGE_LOG) browse_open();
        } else if (y >= FALL_Y && y < FALL_Y+FALL_H && x >= FALL_X && x < FALL_X+FFT_W) {
            s->hold_started = hold_now();       // short: listen there, 1 s: the medium band on or off
            ext->pick_x = x;
            s->touch = TOUCH_FALL;
            accepted = 0;
        } else {
            accepted = 0;
        }
        if (accepted) {
            // Same confirmation tone as a stock MENU tile; respects Beep and level settings.
            ((void (*)(unsigned))0x2007d3e0)(1);
            request_refresh();
        }
    }
    return 1;
}

static int page_put(Session *, RxPage *, const char *, unsigned, unsigned, unsigned, unsigned);

// The worker's place among the radio's threads (a higher number goes first; sound 243, display 237, most others 108 to
// 229). A correction takes some 10 million instructions at once: it gives way to all of those, the live letters do not.
// When sound piles up meanwhile, cw_lab_pcm() puts the worker back.
enum { BEHIND = QUEUE/4 };
static void worker_rank(unsigned rank) {
    const unsigned thread = U32(STATE_BASE+0x700);
    if (thread)
        ((unsigned (*)(unsigned, unsigned))0x202d4a41)(thread, rank);
}
static int behind(void) { return session->write - session->read >= BEHIND; }

static void wake_worker(void) {
    const unsigned thread = U32(STATE_BASE+0x700);
    if (thread)
        ((unsigned (*)(unsigned, unsigned))0x202d4931)(thread, 1);
}

// Feed the keyer ring and show each character when its Morse starts.
static void tx_poll(Session *s) {
    Ext *e = ext;
    if (!e->tx_on)
        return;
    unsigned waiting = 64-KEYER_FREE;
    int running = KEYER_FLAGS & 0x80;
    uint32_t now = hold_now();
    if (running || waiting != e->tx_left)
        e->tx_seen = now;
    if (now-e->tx_seen > 3000)  // Nothing is being keyed any more, whatever is left.
        waiting = 0, e->tx_put = e->tx_len;
    if (!running && e->tx_left > 1) {  // Key touched or Icom stopped it: the rest was never sent.
        tx_over();
        return;
    }
    unsigned sent = e->tx_put > waiting ? e->tx_put-waiting : 0;
    if (sent > e->tx_echo && page_put(s, &e->page, e->tx+e->tx_echo, sent-e->tx_echo, TX_MARK, 0, rx_text->revision)) {
        e->tx_echo = sent;
        request_refresh();
    }
    if (e->tx_put < e->tx_len) {
        unsigned n = e->tx_len-e->tx_put;
        if (n > 30) n = 30;  // Limit of one CAT command.
        if (n <= KEYER_FREE) {
            if (keyer_send(e->tx+e->tx_put, n)) {
                tx_stop();
                return;
            }
            e->tx_put += n;
        }
    } else if (!waiting && !running) {
        tx_over();
    }
    e->tx_left = 64-KEYER_FREE;
}

static void cw_open_panel(void);
#include "gpstime.h"
#include "swr.h"

// 60 m lies in the range 2..6 MHz of the spectrum's edges, which has only four: there it uses EDGE 4, and when the band
// is left by whatever way the one used before comes back.
#define EDGE_3M5 U8(0x203e8507+U8(0x20307a9c+24*4+6))   // EDGE of that range, from 0
static void edge_poll(void) {
    Ext *e = ext;
    int on = on_m60() && !(U8(0x203ebc2e + 73*(U8(0x203e84c0) >> 3 & 1)) & 1);
    if (on == e->on60 || e->io) return;         // the settings file first, if there is a card
    if (!e->loaded && (U8(0x20380172)-3u < 2 || hold_now()-gps->begun < 8000)) return;
    unsigned range = U8(0x20307a9c+24*4+6);
    e->on60 = on;
    if (on) {
        if (!e->edge) e->edge = EDGE_3M5+1;     // else the radio was switched off on 60 m
        ((void (*)(unsigned, unsigned))0x200ec648)(3, range);
    } else if (e->edge) {
        ((void (*)(unsigned, unsigned))0x200ec648)(e->edge-1, range);
        e->edge = 0;
    }
    e->unsaved = 1;
}

// RF GAIN is remembered for every amateur band and comes back with the band.
static void rfg_poll(uint32_t now) {
    Ext *e = ext;
    if (!e->loaded && (U8(0x20380172)-3u < 2 || now-gps->begun < 8000)) return;    // the card's values first
    if (e->io) return;
    if (e->rfg_dirty && now-e->rfg_at > 3000) e->rfg_dirty = 0, e->unsaved = 1;    // written once the knob rests
    int band = band_index(U32(0x20380714)/1000000);
    if (band < 0) { e->rfg_band = 0; return; }      // outside the amateur bands: left as it is
    unsigned gain = U8(0x203eb11a);
    if (e->rfg_band != band+1) {                    // another band: its own value comes back
        e->rfg_band = band+1;
        if (e->rfg[band] && e->rfg[band] != gain+1) {
            *(volatile uint8_t *)0x203eb11a = e->rfg[band]-1;
            ((void (*)(void))0x200b6c24)();         // Icom's "RF GAIN changed"
        }
    } else if (e->rfg[band] != gain+1) {
        e->rfg[band] = gain+1;
        e->rfg_dirty = 1;
        e->rfg_at = now;
    }
}

unsigned cw_volt_state(unsigned usb, const uint8_t *frame);       // gain.c

// The editor lies over the ruler under the spectrum scope, and Icom draws that only when the scope's settings change.
// Its painter asks here: after the editor the ruler is drawn anew, three times for the three buffers of the screen.
unsigned cw_ruler_due(void) {
    Ext *e = ext;
    if (!e->covered || (session->active && e->editing))
        return 0;
    --e->covered;
    return 1;
}

// A touch of the spectrum tuned, by however little.
void cw_tapped(void) { if (ext->ready) leave_fix(session); }

// Every main-loop pass, panel open or not.
// TX on the FUNCTION screen, page 2, in the field after MAX TX PWR: the radio transmits with its present settings
// until the field is touched again, at the latest for 10 minutes. The command is CI-V 1C 00.
enum { FN_TX_MOST = 10*60*1000 };
static int on_air(void) { return U8(0x203809a1) & 0x30; }
static void ptt(unsigned on) {
    uint8_t set[2] = {0, on};
    cat(0x200224f0, set, 2);
}
// Page 2 of FUNCTION: the fourth field is TX, the fifth Wi-Fi.
unsigned cw_key_function(void) {          // Icom's key of a field of that screen
    unsigned field = U8(0x2038042c);
    if (U8(0x203e8500) != 1 || field-3 > 1) return ((unsigned (*)(void))0x200883f8)();
    if (field == 4) {                           // the screen closes: Icom would not draw our ON / OFF anew
        wifi_toggle();
        ((void (*)(void))0x20089d80)();         // Icom's back key
        request_refresh();
        return 1;
    }
    Ext *e = ext;
    unsigned on = !on_air();
    e->fn_tx = on;
    e->fn_tx_at = hold_now();
    ptt(on);
    // The radio leaves this screen when it goes on the air; off the air, Icom's back key does the same, so that the
    // field's old texts do not stand there.
    if (!on) ((unsigned (*)(void))0x20089d80)();
    request_refresh();
    return 1;
}
static void fn_tx_poll(uint32_t now) {
    Ext *e = ext;
    if (!e->fn_tx) return;
    if (now-e->fn_tx_at >= FN_TX_MOST) ptt(0);
    else if (now-e->fn_tx_at < 1000 || on_air()) return;  // Else: it has ended some other way.
    e->fn_tx = 0;
}
// Every new press passes here from the key scanner (cw_key_code_bridge). While TX of the FUNCTION screen is on, EXIT
// and the push of MULTI end it. Returns the key that Icom gets, 0: none.
enum { KEY_EXIT = 9, KEY_MULTI = 16 };
unsigned cw_key_code(unsigned code) {
    if ((code != KEY_EXIT && code != KEY_MULTI) || !STATE_BASE || !ext->ready || !ext->fn_tx) return code;
    ext->fn_tx = 0;
    ptt(0);
    // FUNCTION itself closes, as with the field: Icom would not draw our ON / OFF anew.
    return U8(0x203807dd) == 6 ? KEY_EXIT : 0;           // 6: FUNCTION is open
}
// Called in place of Icom's picture of an empty field of page 2: draws it, then on the first of them its two texts.
void cw_function_draw(unsigned screen, unsigned field, unsigned a, unsigned b, unsigned c) {
    ((void (*)(unsigned, unsigned, unsigned, unsigned, unsigned))0x20144380)(screen, field, a, b, c);
    if (field-0x319 > 1) return;
    void (*draw)(unsigned, unsigned, const char *, unsigned, unsigned, unsigned, unsigned, int16_t *, unsigned, unsigned) =
        (void (*)(unsigned, unsigned, const char *, unsigned, unsigned, unsigned, unsigned, int16_t *, unsigned, unsigned))0x2014277c;
    int16_t at[2] = {45, 33};
    unsigned wifi = field != 0x319, on = wifi ? U8(WLAN_ON) != 0 : on_air() != 0, red = on && !wifi;
    draw(screen, field, wifi ? "Wi-Fi" : "TX", wifi ? 5 : 2, 1, 17, red ? 9 : 15, at, 1, 0);
    at[1] = 68;
    draw(screen, field, on ? "ON" : "OFF", on ? 2 : 3, 1, 14, red ? 9 : on ? 15 : 28, at, 1, 0);
}

// Wi-Fi: start a job when one is due, take the result of the last one.
static __attribute__((noinline)) void netui_poll(uint32_t now) {
    NetState *n = netstate;
    Ext *e = ext;
    if (n->done) {
        if (n->done == NET_QRZ && !n->qrz_rc && !differs(e->call, n->call)) {
            // As a call touched in the text and a name and QTH typed by hand: the worker takes all three.
            uint32_t status = lock();
            put(e->picked, e->call);
            put(e->picked_name, netui_plain(n->station.name));
            put(e->picked_qth, netui_plain(n->station.qth));
            if (n->station.name[0]) put(e->name, n->station.name);      // shown at once, not only through the worker
            if (n->station.qth[0]) put(e->qth, n->station.qth);
            e->pick |= 1 | (n->station.name[0] ? 2 : 0) | (n->station.qth[0] ? 4 : 0);
            unlock(status);
            wake_worker();
        }
        n->done = 0;
        e->covered = 3;                         // the ruler anew: see cw_ruler_due
        request_refresh();
    }
    unsigned up = net_ready();
    if (up && !n->up) n->next = n->muf_next = now+2000;         // just connected: SFI, K and LUF - MUF at once
    n->up = up;
    if (n->running || U8(0x20380172)-3u >= 2) return;
    unsigned job = n->wanted ? NET_QRZ : rxlog->ask && !rxlog->wrote ? NET_LOG : now <= NET_FIRST ? 0 : (int32_t)(now-n->next) >= 0 ? NET_SUN
        : (int32_t)(now-n->muf_next) >= 0 ? NET_MUF : 0;
    if (!job) return;
    if (!up && job != NET_LOG) {
        if (job == NET_QRZ) { n->qrz_rc = NET_NO_WIFI; n->wanted = 0; request_refresh(); }
        return;
    }
    n->thread[0] = (uint32_t)(uintptr_t)cw_net_entry;
    n->thread[1] = job == NET_LOG ? RANK_BACKGROUND : RANK_LIVE;
    n->thread[2] = 1;
    n->thread[3] = 4096;
    n->running = job;
    if (((unsigned (*)(const uint32_t *, void *))0x202d49a1)(n->thread, 0))
        { if (job == NET_QRZ) n->wanted = 0; }
    else
        n->running = 0;                         // the last thread has not quite ended: next time
}

// The "-" key: ask QRZ about the call in its field.
static __attribute__((noinline)) unsigned netui_ask(void) {
    NetState *n = netstate;
    if (!ext->call[0] || n->wanted || n->running == NET_QRZ) return 0;
    put(n->call, ext->call);
    n->qrz_rc = 0;
    n->wanted = 1;
    return 1;
}

static void qso_poll(Session *s) {
    Ext *e = ext;
    uint32_t now = hold_now();
    int cw = cw_mode();
    fn_tx_poll(now);
    netui_poll(now);
    // Power on: cw_backlight_bridge in bridge.s holds the brightness down for 4 s. Then Icom is asked to send it again.
    if (now-4000 < 300) W8(0x203802d7) = 1;
    // The clock is UTC, set from GPS, from NTP or by hand: Icom's UTC Offset stays at 0:00.
    if (*(volatile int16_t *)0x203eae88) *(volatile int16_t *)0x203eae88 = 0;
    if (!e->ready) {
        e->ready = e->auto_on = e->ai = 1;
        e->io = IO_WORDS;
        e->want_open = 2;
        e->born = now;
        s->filter_mode = FILTER_AUTO;  // Reads weak signals that WIDE misses.
    }
    if (!e->loaded && now-e->born > 5000 && U8(0x20380172)-3u < 2) {
        e->loaded = 1;
        e->io = IO_LOAD;
    }
    // The card may be busy, or not quite ready after power-on: both ways are tried again.
    if (e->unsaved && !e->io && (e->loaded || U8(0x20380172)-3u >= 2) && now-e->tried_at > 1500) {
        e->tried_at = now;
        e->io = IO_SAVE;
    }
    if (e->bunsaved && e->bread && !e->io && now-e->tried_at > 1500) {       // never before the card was read
        e->tried_at = now;
        e->io = IO_BUTTONS;
    }
    RtcCal *cal = (RtcCal *)(STATE_BASE+RTC_AT);      // RTC_SYNC.TXT: read once, then a line for each setting
    if (e->loaded && !e->io && (!cal->read || cal->state == 2) && U8(0x20380172)-3u < 2 && now-e->tried_at > 1500) {
        e->tried_at = now;
        e->io = IO_RTC;
    }
    gps_poll(now);
    mode_lock(now);
    if (netstate->trap == 1 && e->loaded && !e->io && U8(0x20380172)-3u < 2 && now-e->tried_at > 1500) {
        e->tried_at = now;
        e->io = IO_TRAP;
    }
    if (e->loaded && !e->io) {                  // what MULTI turns: kept for the next start
        unsigned knob = U8(0x203e8503) ? U8(0x203e8504)+1u : 0;
        if (knob != e->knob && knob < 100) e->knob = knob, save_settings();
    }
    if (now-e->volt_at > 1000) {                // the voltage beside the battery: nothing else redraws it in time
        e->volt_at = now;
        const uint8_t *frame = (const uint8_t *)0x204bab5c;
        if (cw_volt_state(frame[0x30] == 1, frame) != frame[0x30])
            request_refresh();
    }
    swr_poll(now);
    edge_poll();
    rfg_poll(now);
    if (e->io || e->log_close)
        wake_worker();
    scan_poll(s, now);
    if (s->active) {
        tx_poll(s);
        uint32_t hz = U32(0x20380714);
        if (e->retune_at && now-e->retune_at < RETUNE_MS) {
            e->hz = hz;  // Narrow moved the dial onto the same station.
        } else if (hz-e->hz+100 > 200) {  // Tuned away by more than 100 Hz: another station.
            int band = hz-e->hz+1000000 > 2000000;
            e->hz = hz;
            uint32_t status = lock();
            clear_fields();
            e->rx_newline = 1;
            unlock(status);
            leave_fix(s);
            if (band) width_fil();              // the band's register has brought its own filter
        }
        if (U8(0x203809a1) & 0x30 && (!e->tx_on || e->tx_key != K_CQ)) contact_begin();  // with the key as well
        meter_poll(now);
        return;
    }
    uint32_t hz = U32(0x20380714);
    if (!cw || hz-e->cw_hz+1000000 > 2000000) {  // Not CW, or another band: EXIT no longer counts.
        e->want_open = 2;
        e->cw_hz = hz;
    }
    // 2: CW was just entered, then the decoder also replaces an open KEYER (13). 1: back from a menu.
    unsigned below = U8(0x203e84c9);
    if (!cw || !e->want_open || U8(0x203807dd) || (below && (below != 13 || e->want_open < 2 || !e->auto_on)) || U8(0x203e84ca) || U8(0x204bab5d) != 1 ||
        live_popup() || (e->loaded ? e->io : now-e->born < 9000)) {
        e->cw_at = now;
    } else if (now-e->cw_at >= 300) {
        unsigned asked = e->want_open == 3;
        e->want_open = 0;
        if (e->auto_on || asked)
            cw_open_panel();
    }
}

void cw_lab_input(void) {
    qso_poll(session);
    unsigned page = U8(0x203807dd);
    int submenu = U8(0x203e84c9) | U8(0x203e84ca);
    if (session->active) {
        unsigned key = U8(0x20380431);
        // The stock scanner has already dispatched the navigation key.
        int exit = key == 9;
        // The last composed state identifies the stock side panel that received EXIT.
        exit &= !stock_multi_drawn() && !stock_af_drawn();
        int leave = exit || (page != 0 && page != 5) || submenu || !cw_mode();
        // Use the stock live query that feeds the compositor. Its previous frame
        // can still show KEYER/DECODE after the selection callback has closed it.
        leave |= key == 5 || key == 6 || key == 8 || live_popup() || ext->want_open == 4;     // 4: CALL held again
        if (!leave && !page) {
            int diag_refresh = 0;
            uint32_t now = hold_now();
            // Keep new PCM at full rate; coalesce only unsolicited LCD redraws.
            // Physical controls still request an immediate original UI update.
            if (diag_refresh || (session->fed - session->audio_refresh >= 8 &&
                                 now - session->frame_at >= FALL_INTERVAL_MS)) {
                session->audio_refresh = session->fed;
                session->frame_at = now;
                request_refresh();
            }
        }
        if (leave) {
            tx_stop();
            narrow_off(session);
            ext->editing = ext->press = 0;
            // Back from Icom's CW-KEY SET, opened from the Settings, the decoder returns even with AUTO DECODER off.
            ext->want_open = ext->want_open == 4 ? 0 : U8(0x203e84c9) == CW_KEY_SET ? 3 : !exit;
            ext->log_close = 1;
            ext->cw_hz = U32(0x20380714);
            uint32_t status = lock();
            session->active = session->blocked = session->fed = session->text_length = session->drops = 0;
            session->touch = 0;
            session->blank_touch_polls = 0;
            session->held = session->held_length = session->own_page = 0;
            ext->more = 0;
            session->audio_refresh = 0;
            session->frame_at = 0;
            discontinuity(session);
            spectrum->next = spectrum->count = 0;
            rx_text_reset();
            unlock(status);
            // EXIT at HOME can change only the overlay, not the stock page ID.
            if (!page)
                request_refresh();
        }
        return;
    }
}

static void cw_open_panel(void) {
    // Close the original lower-screen application through its own teardown.
    ((void (*)(void))0x200f1a10)();
    uint32_t status = lock();
    session->touch = TOUCH_OTHER;
    session->blocked = 1;
    session->active = 1;
    unlock(status);
    ((void (*)(unsigned))0x200eff48)(0);
}

// MENU > KEYER: straight to the decoder. Icom's KEYER screen is gone; CW-KEY SET is reached from the Settings.
// A menu item's function returns the sound of the key press: Icom's 1 is the ordinary beep.
int cw_menu_decode(void) {
    if (cw_mode() && STATE_BASE)
        cw_open_panel();
    return 1;
}

// MENU, the tile in the place of Icom's VOICE (other modes than CW): switch to CW and open the decoder, as CALL held does.
int cw_menu_voice(void) {
    if (STATE_BASE) {
        if (!session->active)
            cw_call_held();
        cw_open_panel();
    }
    return 1;
}

// Caller holds the lock. Both capture and the worker see a TX request even
// if the other task has not yet reached the next audio callback.
static int receiving(Session *s) {
    if (!s->active)
        return 0;
    // DSP TX feedback is the same upstream bit used to draw the solid TX icon.
    // Stock requests and key activity can precede it. Raw PTT can stay asserted
    // while stock is still receiving (D1 field trace); it isn't a TX request.
    unsigned guard = !cw_mode() ? RX_MODE : (U8(0x203806f4) & 0xa0) ? RX_UI :
                     U32(0x203809ac) ? RX_REQ :
                     U32(0x203809b0) ? RX_WAIT : (U8(0x203809a1) & 0x10) ? RX_DSP :
                     U8(0x203e1e68) ? RX_KEY : RX_CLEAR;
    if (guard) {
        if (!s->blocked) {
            discontinuity(s);
            s->blocked = 1;
        }
        return 0;
    }
    // Use the same ungated PCM source as stock AUDIO SCOPE. The recording
    // gate is not a TX indication; the real TX checks above still apply.
    s->blocked = 0;
    return 1;
}

// Lay out new text outside the lock, publish it if nobody else did meanwhile. mark: our own transmission.
static int page_put(Session *s, RxPage *page, const char *out, unsigned count, unsigned mark,
                    unsigned epoch, unsigned revision) {
    for (;;) {
        uint32_t status = lock();
        if (rx_text->revision != revision || (!mark && (!receiving(s) || s->generation != epoch))) {
            unlock(status);
            return 0;
        }
        uint32_t commits = ext->commits;
        unsigned lead = mark ? (ext->tx_echo ? 0 : '\n') : ext->rx_newline ? '\n' : s->separate ? ' ' : 0;
        rx_page_copy(page, &rx_text->live);
        // No blank at the start, nor a second one: the second reading may have put it.
        if (lead == ' ' && (!page->length || page->text[page->length-1] == ' ')) lead = 0;
        if (!mark)
            ext->lead = lead;
        unlock(status);
        rx_page_layout(page);
        if (count && lead && page->length)
            rx_page_append(page, lead);
        for (unsigned i = count && lead == '\n' && out[0] == ' '; i < count; ++i)
            if (page->length || out[i] != ' ')
                rx_page_append(page, out[i] | mark);
        status = lock();
        if (rx_text->revision == revision && ext->commits == commits) {
            ++ext->commits;
            rx_page_copy(&rx_text->live, page);
            s->text_length = page->length;
            if (count && !mark)
                s->separate = ext->rx_newline = 0;
            unlock(status);
            return 1;
        }
        unlock(status);
    }
}

static void append_received(Session *s, const char *out, unsigned count, unsigned epoch,
                            unsigned revision) {
    RxPage page;
    // One blank, not two: the second reading may have put it already.
    const RxPage *live = &rx_text->live;
    if (count && *out == ' ' && live->length && live->text[live->length-1] == ' ') ++out, --count;
    if (count && page_put(s, &page, out, count, 0, epoch, revision))
        recognise(&page, out, count, revision);
}


void cw_lab_pcm(const int16_t *block) {
    Session *s = session;
    block = cw_wl_pick(block, ext->narrow ? 1 : 2*ext->medium);
    uint32_t status = lock();
    if (!receiving(s)) {
        unlock(status);
        return;
    }
    if (s->write - s->read == QUEUE) {
        // The worker is late: give up the oldest 0.2 s, not the station, its text and the waterfall.
        s->drops += QUEUE/8;
        s->read += QUEUE/8;
    }
    int wake = s->read == s->write;
    int16_t *slot = audio_queue[s->write & (QUEUE-1)];
    for (unsigned i = 0; i < 6; ++i)
        slot[i] = block[i];
    ++s->write;
    int late = s->write - s->read == BEHIND;
    unlock(status);
    if (late) worker_rank(RANK_LIVE);
    // Only notify on empty -> nonempty, and never issue an SVC in the critical section.
    if (wake) {
        const unsigned thread = U32(STATE_BASE+0x700);
        if (thread)
            ((unsigned (*)(unsigned, unsigned))0x202d4931)(thread, 1);
    }
}

static unsigned peak_pitch(const uint8_t *levels, unsigned bin) {
    unsigned center = 300 + 50*bin;
    if (!bin || bin+1 == CW_SPECTRUM_BINS)
        return center;
    int left = levels[bin-1], right = levels[bin+1];
    int slope = right-left, curve = 2*levels[bin]-left-right;
    // Round the three-bin parabolic estimate to 10 Hz without a division helper.
    int magnitude = slope < 0 ? -slope : slope;
    unsigned step = 5*magnitude > 3*curve ? 20 : 5*magnitude > curve ? 10 : 0;
    return slope < 0 ? center-step : center+step;
}

static unsigned pitch_bin(unsigned pitch) {
    return (pitch-300+25)/50;
}

// How often the call of the field stands in the text.
static unsigned calls_shown(void) {
    return window->gone+line_count(window->shown, window->shown_n, ext->call);
}
static int lock_near(unsigned hz) { return finder->home && hz+LOCK_HZ >= finder->home && hz <= finder->home+LOCK_HZ; }
// AUTO stays on the station whose call has been read, however long it is silent: it may send again. Only a turn of the VFO,
// a new CQ or another BW forgets the tone; then the call has to be read again.
static void lock_state(const Spectrum *s) {
    Find *f = finder;
    uint32_t hz = U32(0x20380714);
    if (hz != f->hz || !ext->call[0]) {
        f->settle = hz != f->hz && f->hz ? LOCK_SETTLE : 0;
        f->hz = hz;
        f->calls = ext->calls;
        f->locked = f->home = f->due = 0;
        f->wait = 1;
        f->heard = calls_shown();
        return;
    }
    if (f->calls != ext->calls) {
        f->calls = ext->calls;
        if (!f->locked) { f->due = 1; f->wait = 0; }
        else if (!lock_near(s->pitch)) f->home = s->pitch;      // the partner's call has been read: now it is the station
    }
    if (f->settle) { --f->settle; if (f->wait) f->heard = calls_shown(); }
    else if (f->wait) {
        unsigned n = calls_shown();
        if (n > f->heard) { f->due = 1; f->wait = 0; }
        else f->heard = n;
    }
}
static void lock_on(Spectrum *s) {
    Find *f = finder;
    if (!f->due || f->settle) return;
    // The call is known a little after it was sent: if the other station has begun meanwhile, back to the one with the call.
    if (f->before && f->age < TONE_NEW) s->pitch = f->before;
    f->home = s->pitch;
    f->due = f->away = 0;
    f->locked = 1;
}
// The station under the cursor: 1 when it is in this spectrum. It is followed in steps of 10 Hz; noise in its pauses does not count.
static int tone_follow(Spectrum *s, const uint8_t *levels) {
    Find *f = finder;
    int home = f->locked && lock_near(s->pitch);
    unsigned at = pitch_bin(home ? f->home : s->pitch), best = at;
    if (at && levels[at-1] > levels[best]) best = at-1;
    if (at+1 < CW_SPECTRUM_BINS && levels[at+1] > levels[best]) best = at+1;
    unsigned peak = levels[best], top = (!best || levels[best] >= levels[best-1]) && (best+1 == CW_SPECTRUM_BINS || levels[best] >= levels[best+1]);
    unsigned hz = peak_pitch(levels, best);
    // A tone between two of the bins, 75 Hz away, is a peak in neither: it is not its signal if its own bin is weak.
    if (peak < 78 || peak+LOCK_FADE < f->loud || (home && (top ? !lock_near(hz) : levels[at]+LOCK_FADE < peak)) ||
        (f->locked && !home && top && distance(hz, f->home) < distance(hz, s->pitch))) {     // home sends again: no gliding to it
        // It may come back weaker: what counts as its signal goes down by 4 a second.
        if (++f->away >= 6) { f->away = 0; if (f->loud > 78) --f->loud; }
        return 0;
    }
    f->away = 0;
    if (peak > f->loud) f->loud = peak;
    else if (peak < f->loud) --f->loud;
    if (top) {
        unsigned side = hz > s->pitch+5 ? 2 : hz+5 < s->pitch ? 1 : 0;
        if (side && side == s->side) s->pitch += side == 2 ? 10 : -10;
        s->side = side;
    }
    return 1;
}
// Another station: over the last 0.6 s one tone stands clearly above all others, that of the cursor included.
// Noise never does, whatever the filter of the radio; a strong station does within 0.2 s, a weak one within a second or two.
static unsigned tone_other(const Spectrum *s, const uint8_t *levels) {
    Find *f = finder;
    unsigned best = 0, next = 0, at = pitch_bin(s->pitch);
    for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i) if (f->mean[i] > f->mean[best]) best = i;
    int here = best+1 >= at && best <= at+1;
    if (f->locked && best != at && s->quiet >= LOCK_GAP && distance(peak_pitch(levels, best), s->pitch) > LOCK_HZ) here = 0;
    for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i)
        if ((i+1 < best || i > best+1) && (here || i+1 < at || i > at+1) && f->mean[i] > next) next = f->mean[i];
    if (f->mean[best] < next+TONE_CLEAR) return 0;
    if (here) { f->kept = TONE_KEPT; return 0; }
    if (levels[best] < 78 || levels[best]*16 < f->mean[best]) return 0;
    // Between the words of the station under the cursor only a much stronger one takes over.
    if (f->locked ? s->quiet < LOCK_GAP : s->quiet < TONE_GAP ? levels[best] < s->strength+24 : f->mean[best] < f->mean[at]+TONE_MORE) return 0;
    f->kept = TONE_KEPT;
    return peak_pitch(levels, best);
}
// Lock keeps the tone of the station with the call, f->home. While it is silent, its partner is read: who begins near that tone
// after it (one heard already during its sending is a stranger). hz: another tone, or 0. Returns the tone to go to, or 0.
static unsigned lock_partner(const Spectrum *s, const uint8_t *levels, unsigned hz) {
    Find *f = finder;
    unsigned home = pitch_bin(f->home), at = pitch_bin(hz ? hz : f->home), v = levels[home];
    if (hz && distance(hz, f->home) > LOCK_SPAN) hz = 0;
    if (lock_near(s->pitch)) {
        if (hz && levels[at]+LOCK_FADE < f->loud) hz = 0;       // noise in a narrow filter
        f->level = f->loud;
        f->back = 0;
        if (s->quiet < LOCK_GAP) {
            ++f->ticks;
            for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i) {
                if (levels[i] > f->busy[i]) f->busy[i] = levels[i];
                else if (f->busy[i] && !(f->ticks & 1)) --f->busy[i];
            }
        }
        // The bin next to home has its own signal in it: no comparison there.
        return hz && !lock_near(hz) && distance(at, home) > 1 && levels[at] < f->busy[at]+LOCK_NEW ? 0 : hz;
    }
    // Home sends again, or the partner has been silent for 10 s: back.
    if (v >= 78 && v+LOCK_FADE/2 >= f->level && (!home || v+3 >= levels[home-1]) && (home+1 == CW_SPECTRUM_BINS || v+3 >= levels[home+1])) ++f->back;
    else if (f->back) --f->back;
    return f->back >= LOCK_BACK || !f->kept || (hz && lock_near(hz)) ? f->home : hz;
}
static void track_pitch(Spectrum *s, const uint8_t *levels) {
    Find *f = finder;
    lock_state(s);
    for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i) f->mean[i] += levels[i]-(f->mean[i] >> 4);
    if (f->age < 255) ++f->age;
    if (s->strength > 2) s->strength -= 2;
    if (s->pitch && levels[pitch_bin(s->pitch)] > s->strength) s->strength = levels[pitch_bin(s->pitch)];
    unsigned next = 0;
    if (f->locked && !s->pitch) s->pitch = f->home;
    unsigned hz = 0;
    if (f->settle || !s->pitch) f->kept = 0;
    else if (f->kept) --f->kept;
    if (s->pitch) hz = tone_other(s, levels);
    if (f->locked) hz = lock_partner(s, levels, hz);
    else if (!f->kept && !hz) {      // No station yet, or none for 10 s: the strongest tone at once.
        unsigned best = 0, sum = 0;
        for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i) {
            if (levels[i] > levels[best]) best = i;
            sum += levels[i];
        }
        if (levels[best] >= 78 && levels[best] >= sum/CW_SPECTRUM_BINS+42) {
            unsigned louder = levels[best] >= s->strength+24;
            if (!s->pitch || s->quiet >= 10 || (louder && s->candidate == best+1)) hz = peak_pitch(levels, best);
            next = louder ? best+1 : 0;
        }
    }
    if (hz) {
        if (f->settle || !s->pitch) f->before = 0;
        else if (distance(pitch_bin(hz), pitch_bin(s->pitch)) > 1) { f->before = s->pitch; f->age = 0; }
        window->gap = 8*s->quiet;           // 40 ms in samples of 5 ms
        s->pitch = hz;
        f->loud = s->strength = levels[pitch_bin(hz)];
        f->away = s->side = 0;
    }
    s->candidate = next;
    if (s->pitch) {
        if (tone_follow(s, levels)) s->quiet = 0;
        else if (s->quiet < TONE_GAP) ++s->quiet;
        if (!f->locked) lock_on(s);
    }
}

static int partner_read(void) { return finder->locked && session->filter_mode == FILTER_AUTO && !lock_near(spectrum->pitch); }

// C:\\IC-705\\CWQSO.TXT: NAME=, QTH=, AUTO=, RST599= ... TIME= (gpstime.h), one per line. Runs on the worker thread.
// The word lists of the card: IC-705\\CWDICT\\*.TXT, plain text. Without them only a few abbreviations are known.
static void load_words(int card) {
    static const char names[] = "ABBREV\0  PREFIX\0  WORDS\0   NAMES\0   PLACES\0  COUNTRY\0 STATIONS\0BUTTONS";
    Line *l = window;
    fix_init(&l->fix);
    lists_init(lists);
    l->blind = 0;
    if (!(ext->bunsaved && ext->bread)) extra_reset();      // an edit not yet written stays
    for (unsigned i = 0; i < 8; ++i) {
        char path[40], piece[128];
        unsigned count = 0;
        int fd;
        put(put(put(path, "C:\\IC-705\\CWDICT\\"), names+9*i), ".TXT");
        if (!card || U8(0x20380172)-3u >= 2 || ((int (*)(const char *, unsigned, int *))0x2023ffac)(path, 0, &fd)) {
            if (!i) fix_builtin(&l->fix);
            if (i == 2) l->blind = 1;       // Without the words only the spacing can be judged.
            if (i == 7 && card && U8(0x20380172)-3u < 2) ext->bread = 1;      // a card without the file
            continue;
        }
        if (i == 7) { if (ext->bunsaved && ext->bread) { ((int (*)(int))0x2023ffc8)(fd); continue; } extra_reset(); }
        do {
            count = 0;
            if (((int (*)(int, void *, unsigned, unsigned *))0x2023ffe4)(fd, piece, sizeof piece, &count) || count > sizeof piece)
                break;
            if (i < 5) fix_feed(&l->fix, piece, count);
            else if (i == 5) lists_country(lists, piece, count);
            else if (i == 7) extra_feed(piece, count);
            else lists_station(lists, &l->fix, piece, count);
        } while (count == sizeof piece);
        if (i < 5) fix_feed(&l->fix, "\n", 1);
        else if (i == 5) lists_country(lists, "\n", 1);
        else if (i == 7) { extra_feed("\n", 1); ext->bread = 1; }
        else lists_station(lists, &l->fix, "\n", 1);
        ((int (*)(int))0x2023ffc8)(fd);
    }
    lm_words(&l->lm, &l->fix);
    l->hash = 0;
    l->base.known_name = l->view.known_name = known_name;
}

// An edited text: the whole file is written anew, a line at a time.
static void buttons_file(void) {
    Ext *e = ext;
    static const char head[] = "# NAME=TEXT  * call  & name  ! QTH  @ my call  $ my name  % my QTH  # report\r\n";
    int fd;
    if (U8(0x20380172)-3u >= 2 || ((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\CWDICT\\BUTTONS.TXT", 0x201, &fd)) {
        if (++e->btries > 5) e->bunsaved = 0;      // no card, or no folder CWDICT on it: kept until power off
        return;
    }
    e->bunsaved = 0;
    unsigned bad = 0;
    for (unsigned i = 0; i <= BUTTONS; ++i) {      // the head, the bar, the 12 tiles in their order
        unsigned slot = i <= 3 ? SLOT_CALL+i-1 : i-4;
        char *p = e->file;
        if (!i) p = put(p, head);
        else p = put(put(put(put(p, i <= 3 ? field_keys+5*(i-1) : texts->button[slot].label), "="), texts->button[slot].text), "\r\n");
        unsigned count = 0;
        ((int (*)(int, void *, unsigned, unsigned *))0x2023fffc)(fd, e->file, p-e->file, &count);
        bad |= count != (unsigned)(p-e->file);
    }
    ((int (*)(int))0x2023ffc8)(fd);
    if (bad) e->bunsaved = 1;
}

static void settings_file(void) {
    Ext *e = ext;
    unsigned saving = e->io == IO_SAVE, count = 0;
    char *p = e->file;
    int fd;
    if (e->io == IO_BUTTONS) { buttons_file(); e->io = 0; return; }
    if (e->io == IO_RTC) { rtc_job(e->file, sizeof e->file); e->io = 0; return; }
    if (e->io == IO_TRAP) { cw_cd_log(); e->io = 0; return; }
    if (!saving) {
        // Reading the lists begins the text again: a second time only if they are missing and nothing has been received.
        if (e->io == IO_WORDS || !e->tries || (window->blind && !window->one.n && !window->shown_n)) load_words(e->io == IO_LOAD);
        if (e->io == IO_WORDS) { e->io = 0; return; }
    }
    if (saving) {
        e->unsaved = 0;     // A change made from now on is saved again.
        p = put(put(p, "NAME="), e->my_name);
        p = put(put(p, "\r\nQTH="), e->my_qth);
        p = put(put(p, "\r\nAUTO="), e->auto_on ? "1" : "0");
        p = put(put(p, "\r\nRST599="), e->rst_fixed ? "1" : "0");
        p = put(put(p, "\r\nAI="), e->ai ? e->ai > 1 ? "2" : "1" : "0");
        p = put(put(p, "\r\nFOLLOW="), e->follow ? "1" : "0");
        p = put(p, "\r\nMIN=");
        *p++ = '0'+e->rx_min;
        p = put(p, "\r\nMAX=");
        *p++ = '0'+e->rx_max;
        p = put(p, "\r\nCOR=");           // AI CORR: 0 HIGH, 1 MID, 2 LOW
        *p++ = '0'+e->corr;
        {
            uint32_t v = gps->known ? gps->last : 0;
            p = put(p, "\r\nTIME=");
            for (unsigned i = 9; i--; p[i] = '0'+v%10, v /= 10) ;
            p += 9;
        }
        p = put(p, "\r\nEDGE=");
        *p++ = '0'+e->edge;
        p = put(p, "\r\nRFG=");
        for (unsigned i = 0; i < RFG_BANDS; ++i) {
            unsigned v = e->rfg[i];
            *p++ = v ? "0123456789ABCDEF"[(v-1) >> 4] : '-';
            *p++ = v ? "0123456789ABCDEF"[(v-1) & 15] : '-';
        }
        p = put(put(p, "\r\nSDLOG="), e->sd_log == 1 ? "1" : "0");      // in the place of WAIT, which is no longer a setting
        p = put(p, "\r\nKNOB=");
        {
            unsigned tens = e->knob*205 >> 11;
            *p++ = '0'+tens;
            *p++ = '0'+e->knob-10*tens;
        }
        p = put(p, "\r\n");
    }
    if (U8(0x20380172)-3u >= 2 || ((int (*)(const char *, unsigned, int *))0x2023ffac)(
            "C:\\IC-705\\CWQSO.TXT", saving ? 0x201 : 0, &fd)) {
        if (saving) e->unsaved = 1;
        else if (++e->tries < 8) {      // Perhaps there is no such file yet.
            e->born = hold_now()-3000;
            e->loaded = 0;
        }
        e->io = 0;
        return;
    }
    ((int (*)(int, void *, unsigned, unsigned *))(saving ? 0x2023fffc : 0x2023ffe4))(
        fd, e->file, saving ? p-e->file : sizeof e->file-1, &count);
    if (saving && count != (unsigned)(p-e->file)) e->unsaved = 1;
    e->io = 0;
    ((int (*)(int))0x2023ffc8)(fd);
    if (saving || count >= sizeof e->file)
        return;
    e->file[count] = 0;
    p = e->file;
    uint32_t last = 0;
    for (unsigned i = 0; i < 14; ++i) {
        while (*p && *p != '=') ++p;
        if (!*p++) break;
        if (i == 12) { if (!e->unsaved) e->sd_log = *p == '1'; continue; }
        if (i == 13) {              // KNOB: two digits
            unsigned v = (p[0]-'0')*10u + (p[1]-'0');
            if (p[0]-'0' < 10u && p[1]-'0' < 10u) {
                e->knob = v;
                if (v) *(volatile uint8_t *)0x203e8504 = v-1;
                *(volatile uint8_t *)0x203e8503 = v != 0;
                *(volatile uint8_t *)0x203806f7 |= 0x40;    // the screen is to be updated
            }
            break;
        }
        if (i == 11) {              // RFG: two hex digits a band, -- where none is known
            for (unsigned band = 0; band < RFG_BANDS && p[0] >= ' ' && p[1] >= ' '; ++band, p += 2) {
                unsigned hi = p[0] <= '9' ? p[0]-'0' : p[0]-'A'+10, lo = p[1] <= '9' ? p[1]-'0' : p[1]-'A'+10;
                if (hi < 16 && lo < 16) e->rfg[band] = hi*16+lo+1;
            }
            e->rfg_band = 0;        // the value of this band is set now
            continue;
        }
        char *to = i ? e->my_qth : e->my_name;
        unsigned n = 0;
        for (; (unsigned char)*p >= ' '; ++p) {
            char c = *p >= 'a' && *p <= 'z' ? *p-32 : *p;
            if (i == 10) { if (!e->on60 && c-'0' < 5u) e->edge = c-'0'; }
            else if (i == 9) {
                if (c-'0' < 10u) last = last*10+(c-'0');
            } else if (i == 4) e->ai = e->unsaved ? e->ai : c == '0' || c == '2' ? c-'0' : 1;
            else if (i > 5) {
                unsigned v = c-'0';
                if (i == 6) e->rx_min = v < sizeof rx_mins ? v : 0;
                else if (i == 7) e->rx_max = v < sizeof rx_maxs ? v : 0;
                else e->corr = v < 3 ? v : 0;
                if (!rx_limits_fit()) e->rx_max = 0;
            } else if (i > 1) *(i == 2 ? &e->auto_on : i == 3 ? &e->rst_fixed : &e->follow) = c == '1';
            else if (n < (i ? QTH_MAX : NAME_MAX) && c <= 'Z') to[n++] = c;
        }
        if (i < 2) to[n] = 0;
    }
    if (last && !gps->state && !gps->known) { gps->last = last; gps->known = 1; }
}

// Single, non-reentrant decoder worker. It may be preempted by capture or EXIT.
unsigned cw_lab_work(unsigned budget) {
    Session *s = session;
    unsigned done = 0;
    if (ext->io)
        settings_file();
    if (s->active && ext->ready && window->fix.words) {
        RxPage page;
        recognise_idle(&page);
    }
    if (ext->ready)
        log_poll();
    pick_poll();
    contact_poll();
    browse_poll();
    find_poll();
    for (; done < budget; ++done) {
        int16_t samples[6];
        uint32_t status = lock();
        if (!receiving(s) || s->read == s->write) {
            unlock(status);
            break;
        }
        unsigned epoch = s->generation;
        unsigned text_revision = rx_text->revision;
        unsigned filter_mode = s->filter_mode;
        const unsigned setting = FIXED_AUTO_LEVEL | MIN_LEVEL << 16;
        unsigned pitch = s->fix_hz;
        const int16_t *slot = audio_queue[s->read++ & (QUEUE-1)];
        for (unsigned i = 0; i < 6; ++i) {
            samples[i] = slot[i];
        }
        unlock(status);
        if (s->worker_generation != epoch) {
            clear(&s->decoder, sizeof s->decoder);
            line_break(window);
            if (filter_mode != FILTER_WIDE)
                clear(rx_filter, sizeof *rx_filter);
            if (filter_mode == FILTER_AUTO) {
                clear(spectrum->delay, sizeof spectrum->delay);
                spectrum->head = spectrum->pitch = spectrum->strength = spectrum->candidate = spectrum->quiet = 0;
            }
            cw_spectrum_reset(&spectrum->work);
            s->pending = 0;
            s->worker_generation = epoch;
        }
        for (unsigned i = 0; i < 6; ++i) {
            s->pcm[s->pending++] = samples[i];
            if (s->pending == 80) {
                s->pending = 0;
                uint8_t levels[CW_SPECTRUM_BINS];
                int new_row = cw_spectrum_feed(&spectrum->work, s->pcm, levels);
                unsigned n;
                int changed_station = 0;
                if (new_row && night->state) scan_row(night, levels);
                if (filter_mode == FILTER_AUTO) {
                    unsigned previous = spectrum->pitch;
                    if (new_row) track_pitch(spectrum, levels);
                    pitch = spectrum->pitch;
                    changed_station = previous && distance(pitch_bin(pitch), pitch_bin(previous)) > 1;
                    if (changed_station) {
                        clear(&s->decoder, sizeof s->decoder);
                        line_unfinished(window);
                        rx_filter->peak = 0;
                        rx_filter->noise = 0;
                        rx_filter->marks = 0;
                    }
                    // Wait for the spectrum before deciding whether the first mark was present.
                    int16_t *delayed = spectrum->delay[spectrum->head];
                    line_sound(window, delayed, pitch);
                    n = pitch ? cw_feed_fixed(&s->decoder, delayed, rx_filter, setting | pitch | FIXED_AUTO_TRACK, 0) : 0;
                    for (unsigned j = 0; j < 80; ++j)
                        delayed[j] = s->pcm[j];
                    spectrum->head = (spectrum->head+1) % TRACK_DELAY;
                } else if (finder->hz = 0, pitch) {     // back in AUTO the station is looked for again
                    line_sound(window, s->pcm, pitch);
                    n = cw_feed_fixed(&s->decoder, s->pcm, rx_filter, setting | pitch, 0);
                } else {
                    line_sound(window, s->pcm, 0);
                    n = cw_feed(&s->decoder, s->pcm, 0);
                }
                line_times(window, s->decoder.signal, s->decoder.age);
                status = lock();
                if (receiving(s) && s->generation == epoch) {
                    s->tracked_hz = filter_mode == FILTER_AUTO ? pitch : 0;
                    if (changed_station && s->text_length)
                        s->separate = 1;
                    if (new_row) {
                        // One line and one picture each 240 ms: the processor time is needed for the text.
                        unsigned at = spectrum->next, fresh = !ext->half;
                        ext->half = ext->half == FALL_SPECTRA-1 ? 0 : ext->half+1;
                        if (!fresh)
                            at = at ? at-1 : HISTORY-1;
                        for (unsigned bin = 0; bin < CW_SPECTRUM_BINS; ++bin)
                            if (fresh || levels[bin] > spectrum->row[at][bin])
                                spectrum->row[at][bin] = levels[bin];
                        if (fresh) {
                            spectrum->next = at == HISTORY-1 ? 0 : at+1;
                            if (spectrum->count < HISTORY)
                                ++spectrum->count;
                        }
                    }
                    ++s->fed;
                    s->auto_dot = window->pair && window->good ? (window->wpm_dot+16)>>5 : s->decoder.dot;
                }
                unlock(status);
                if (n)
                    append_received(s, s->decoder.output, n, epoch, text_revision);
                if (line_due(window) && !behind())          // the live letters go first
                    second_due();
            }
        }
    }
    return done;
}

// Reuse the original text painter without touching the RTTY queues or page state.
// The test panel supplies the background on the emulator's LCD surface.
typedef void (*StockText)(unsigned, unsigned, const char *, unsigned, unsigned,
                          unsigned, unsigned, const uint16_t *, unsigned, unsigned);
static const StockText draw_text = (StockText)0x2014277c;

static void draw_line_color(const char *text, unsigned length, unsigned x, unsigned y, unsigned size, unsigned color) {
    const uint16_t point[2] = {x, y};
    draw_text(18, 0, text, length, 1, size, color, point, 0, 0);
}

static void draw_line(const char *text, unsigned length, unsigned x, unsigned y, unsigned size) {
    draw_line_color(text, length, x, y, size, 15);
}

static void draw_center(const char *text, unsigned length, unsigned x, unsigned y, unsigned size, unsigned color) {
    const uint16_t point[2] = {x, y};
    draw_text(18, 0, text, length, 1, size, color, point, 1, 0); // Stock text alignment: centered.
}

static void draw_key(const char *text, unsigned length, unsigned column, unsigned color) {
    draw_center(text, length, 48+column*KEY_STEP, SET_Y+19, length > 7 ? 15 : 17, color);
}

static void draw_painted(const char *text, unsigned length, unsigned x, unsigned y, unsigned size, const uint32_t *rgb) {
    typedef void (*PaintedText)(unsigned, unsigned, const char *, unsigned, unsigned,
                               unsigned, const uint32_t *, const uint16_t *, unsigned, unsigned);
    const uint16_t point[] = {x, y};
    ((PaintedText)0x20142980)(18, 0, text, length, 1, size, rgb, point, 0, 0);
}

__attribute__((noinline))
static void draw_rgb_line(const char *text, unsigned length, unsigned x, unsigned y, unsigned size, unsigned rgb) {
    uint32_t colors[length];
    for (unsigned i = 0; i < length; ++i)
        colors[i] = rgb;
    draw_painted(text, length, x, y, size, colors);
}

void cw_lab_title_strip(void) {
    const uint16_t low[2] = {2, TITLE_TOP+BAR_H-16}, heading[2] = {2, TITLE_TOP};
    typedef void (*Tile)(unsigned, unsigned, const uint16_t *, unsigned, unsigned);
    ((void (*)(unsigned, unsigned, const uint16_t *))0x20145538)(18, 0x9a, low);
    ((Tile)0x2014831c)(18, 0x9a, heading, 477, BAR_H-15);
}

void cw_lab_softkeys(void) {
    typedef void (*Tile)(unsigned, unsigned, const uint16_t *, unsigned, unsigned);
    typedef void (*Repeat)(unsigned, unsigned, const uint16_t *, unsigned, unsigned, unsigned);
    const Tile tile = (Tile)0x2014831c;
    const Repeat repeat = (Repeat)0x20148514;
    // Same three stock RTTY sprites, with full-screen coordinates on target 18.
    for (unsigned x = 0; x < 5*KEY_STEP; x += KEY_STEP) {
        uint16_t point[2] = {x+12, SET_Y};
        repeat(18, 0xbd, point, 17, 4, KEY_H);
        point[0] = x+80;
        repeat(18, 0xbd, point, 1, 5, KEY_H);
        point[0] = x+2;
        tile(18, 0xbe, point, 10, KEY_H);
        point[0] = x+85;
        tile(18, 0xbc, point, 10, KEY_H);
    }
}

static void digits(char *end, unsigned number) {
    for (; number; ) {
        unsigned next = number/10;
        *--end = '0'+number-10*next;
        number = next;
    }
}


static unsigned receive_advance(unsigned char ch) {
    // J140's stock size-15 typeface advances in 1/64 pixels, measured at the text renderer.
    static const uint16_t letters[] = {
        800,710,681,808,618,564,804,802,328,431,738,562,1060,826,868,654,868,715,574,619,806,741,1118,743,736,626
    };
    if (ch >= 'A' && ch <= 'Z')
        return letters[ch-'A'];
    if (ch >= '0' && ch <= '9')
        return 629;
    switch (ch) {
    case ' ': return 293;
    case '.': case ',': case ':': return 313;
    case '?': return 596;
    case '/': return 480;
    case '=': return 629;
    case '-': return 319;
    case '\'': return 215;
    case '"': return 380;
    default: return 780;  // ~ (unrecognized pattern)
    }
}

// One field of the title strip, shrunk until it fits.
enum { CENTRED = 0x8000 };                 // with the width: the text stands in its middle
static void draw_fit(const char *text, unsigned x, unsigned y, unsigned width, unsigned size, unsigned rgb) {
    const unsigned centred = width & CENTRED;
    width &= ~CENTRED;
    unsigned n = size_of(text), sum = 0;
    if (!n) {
        draw_line_color("-", 1, x, y, size, 6);
        return;
    }
    for (unsigned i = 0; i < n; ++i)
        sum += receive_advance(text[i]);
    while (size > 7 && sum*size > width*64*15)
        --size;
    if (centred)
        x += (width - ((sum*size*1093) >> 20)) >> 1;    // sum*size/(64*15), without a division
    draw_rgb_line(text, n, x, y, size, rgb);
}

static const uint16_t field_x[] = {2, 125, 197, 306, 344, 382};
enum { WHITE = 0xffffffff };

// Call signs in the received text: orange like the report.
static void mark_calls(const char *line, unsigned n, uint32_t *rgb) {
    for (unsigned at = 0; at < n; ) {
        char w[14];
        unsigned end = at, k = 0;
        while (end < n && line[end] != ' ' && line[end] != '=' && line[end] != '?' && !prosign(line[end])) {
            if (k < 13) w[k++] = line[end];
            ++end;
        }
        w[k] = 0;
        if (k > 2 && end-at == k && !is_locator(w) && cwq_is_call(w) && fix_prefix(&window->fix, w) != 1)
            for (; at < end; ++at) rgb[at] = RGB_TX;
        at = end+1;
    }
}

static void draw_strip(const Session *s) {
    char field[5][CWQ_QTH+8], report[4];
    uint32_t status = lock();
    put(field[0], ext->call); put(field[1], ext->name); char *place = put(field[2], ext->qth);
    unsigned land = !ext->qth[0] && !ext->loc[0];
    if (land) put(place, ext->land);
    else if (ext->loc[0]) put(ext->qth[0] ? put(place, " ") : place, ext->loc);
    put(field[3], ext->rst);
    unlock(status);
    sent_report(field[4]);
    unsigned no_name = !field[1][0];
    if (no_name) put(field[1], "OM");
    for (unsigned i = 0; i < 5; ++i)
        draw_fit(field[i], field_x[i]+4, TITLE_TOP+BAR_TEXT+1, (field_x[i+1]-field_x[i]-8) | (i == 1 || i == 2 ? CENTRED : 0), i == 2 ? 11 : 14,     // QTH: always as small as eleven letters need
                   (i == 2 && land) || (i == 1 && no_name) ? 0x909090ff : i < 3 ? WHITE : i == 3 ? RGB_RX : RGB_TX);  // grey: the country, or no name yet
    // Switched off: an orange H at the end of the country field during HOLD (the frame below shows it instead).
    // if (s->held) draw_fit("H", field_x[3]-13, TITLE_TOP+BAR_TEXT, 11, 14, RGB_TX);
}

static void draw_buttons(void) {
    unsigned size = 14;                             // one size for the page: the widest name fits its tile
    char number[3];
    for (unsigned i = 0; i < 4; ++i) {
        const char *name = button_name(4*ext->more+i, number);
        unsigned sum = 0;
        while (*name) sum += receive_advance(*name++);
        while (size > 7 && sum*size > (BTN_W-6)*64*15) --size;
    }
    for (unsigned i = 0; i < 4; ++i) {
        const char *name = button_name(4*ext->more+i, number);
        unsigned x = BTN_X+BTN_W/2+(i&1)*BTN_DX, y = BTN_Y+22+(i>>1)*BTN_DY;
        draw_center(name, size_of(name), x, y, size, 15);
    }
}

static void draw_my_page(void) {
    static const char labels[] = "MY CALL\0     MY NAME\0     MY QTH\0      RST SENT\0    AUTO DECODER\0SEND SPEED\0  RX SPEED MIN\0RX SPEED MAX\0CW-KEY SET\0  AI CORR\0     SD LOG";
    const Ext *e = ext;
    char mine[12], low[] = "   WPM", high[] = "   WPM", meter[] = "AUTO   now S0 (   )";
    meter[12] = '0'+s_unit(e->calm/16, 1);
    digits(meter+18, e->calm/16);
    digits(low+2, rx_mins[e->rx_min]);
    digits(high+2, rx_maxs[e->rx_max]);
    const char *const values[] = {my_call(mine) ? mine : "- (SET > My Station)", e->my_name, e->my_qth,
                                  e->rst_fixed ? "599" : meter, e->auto_on ? "ON (CW)" : "OFF",
                                  e->follow ? "AS RECEIVED" : "KEY SPEED",
                                  e->rx_min ? low : "Auto", e->rx_max ? high : "Auto",
                                  "OPEN", e->corr == 0 ? "HIGH" : e->corr == 1 ? "MID" : "LOW", e->sd_log == 1 ? "ON" : "OFF"};
    for (unsigned i = 0, first = e->top; i < SET_ROWS; ++i) {
        const char *label = labels+13*(first+i), *value = *values[first+i] ? values[first+i] : "-";
        draw_line(label, size_of(label), 9, BODY_TOP+SET_PAD+11+SET_ROW_H*i, 12);
        draw_line(value, size_of(value), 135, BODY_TOP+SET_PAD+11+SET_ROW_H*i, 12);
    }
}

// Page < 2 >: the contacts, or all fields of one of them.
static unsigned browse_line(void) {         // the marked one of the five lines
    const Browse *b = browse;
    return !b->rows || b->note ? MY_ROWS : b->view == V_RECORD ? b->field-LOG_ROWS*field_column(b->field) : b->row;
}
static char *pairs(char *p, const char *from, char between) {   // 1432 > 14:32
    for (unsigned i = 0; from[i]; ++i) {
        if (i && !(i & 1)) *p++ = between;
        *p++ = from[i];
    }
    *p = 0;
    return p;
}
static int find_shown(void) { return session->own_page == PAGE_LOG && browse->view != V_RECORD && !ext->editing; }
static void draw_log(void) {
    static const char notes[] = "NO CONTACTS\0NO SD CARD\0 CARD ERROR\0 NOT FOUND";
    const Browse *b = browse;
    if (b->note || !b->rows) {
        if (b->note) draw_line(notes+12*(b->note-1), size_of(notes+12*(b->note-1)), 9, BODY_TOP+11, 12);
        return;
    }
    if (b->view == V_RECORD) {
        for (unsigned i = 0; i < F_COUNT && b->ask != B_RECORD; ++i) {
            char value[CWQ_QTH+1];
            unsigned column = field_column(i), at = column_x[column], y = BODY_TOP+11+14*(i-LOG_ROWS*column), wide = i < LOG_ROWS ? 64 : 68;
            uint32_t status = lock();
            put(value, b->value[i]);
            unlock(status);
            draw_line_color(field_name[i], size_of(field_name[i]), at+4, y, 11, 6);
            draw_fit(value, at+wide, y, column_x[column+1]-at-wide-4, 12, i ? WHITE : RGB_TX);
        }
        return;
    }
    for (unsigned i = 0; i < b->rows; ++i) {
        char date[12], time[8];
        uint32_t status = lock();
        LogRow r = b->list[i];
        unlock(status);
        pairs(date, r.date[0] && r.date[1] ? r.date+2 : r.date, '-');
        pairs(time, r.time, ':');
        draw_fit(date, 7, BODY_TOP+11+14*i, 56, 11, WHITE);
        draw_fit(time, 67, BODY_TOP+11+14*i, 36, 11, WHITE);
        draw_fit(r.call, 107, BODY_TOP+11+14*i, 82, 12, RGB_TX);
        draw_fit(r.band, 193, BODY_TOP+11+14*i, 34, 11, WHITE);
        draw_fit(r.name, 231, BODY_TOP+11+14*i, 53, 11, WHITE);
    }
}
static void draw_log_keys(void) {
    const Browse *b = browse;
    int none = !b->rows || b->note;
    if (b->view == V_DELETE) {
        draw_key("CANCEL", 6, 2, 15);
        draw_key("DELETE", 6, 4, 15);
        return;
    }
    draw_key(b->view ? "BACK" : "< 2 >", b->view ? 4 : 5, 0, 15);
    draw_key("EDIT", 4, 1, none ? 6 : 15);
    draw_key("DELETE", 6, 2, none ? 6 : 15);
    draw_key("UP", 2, 3, none ? 6 : 15);
    draw_key("DOWN", 4, 4, none ? 6 : 15);
}

static void draw_edit(void) {
    const Ext *e = ext;
    static const char btn_names[] = "MY NAME\0   MY QTH\0    ?\0         FIND CALL\0 CALL\0      NAME\0      QTH\0       ?\0         ?";
    char number[3];
    const char *title = e->editing == EDIT_LOG ? field_name[browse->field] : e->editing == EDIT_BTN ?
        button_name(e->edit_slot, number) : btn_names+11*(e->editing-1);
    draw_line(title, size_of(title), 9, EDIT_TOP+13, 12);
    if (e->editing == EDIT_BTN) {
        static const char legend[] = "*=CALL &=NAME !=QTH  @=MY CALL $=MY NAME %=MY QTH #=RST";
        draw_line(legend, sizeof legend-1, 60, EDIT_TOP+13, 11);
    }
    unsigned from = 0, n = size_of(e->edit), wide = 0;
    for (unsigned i = 0; i < n; ++i) wide += receive_advance(e->edit[i])*15 >> 4;
    while (wide > 456*64) wide -= receive_advance(e->edit[from++])*15 >> 4;     // a long text: its end is shown
    draw_line(e->edit+from, n-from, 9, EDIT_TOP+31, 14);
    draw_line("|", 1, 9+(wide>>6), EDIT_TOP+31, 14);
    const char *key = grid_keys;
    for (unsigned y = 0; y < GRID_ROWS; ++y)
        for (unsigned x = 0; x < GRID_N; ++x)
            draw_center(key++, 1, GRID_X+GRID_W/2+x*GRID_W, GRID_Y+16+y*GRID_H, 15, 15);
    draw_key("DEL", 3, 0, 15);
    draw_key("SPACE", 5, 1, 15);
    draw_key("CLEAR", 5, 2, 15);
    draw_key("CANCEL", 6, 3, 15);
    draw_key("OK", 2, 4, 15);
}

void cw_lab_draw(void) {
    const Session *s = session;
    RxPage page;
    uint32_t status = lock();
    unsigned active = s->active, held = s->held;
    unsigned own = s->own_page, filter_mode = s->filter_mode;
    unsigned hz = s->fix_hz;
    unsigned dot = s->auto_dot;
    rx_page_copy(&page, held ? &rx_text->held : &rx_text->live);
    unlock(status);
    if (!active)
        return;
    if (ext->editing) {
        draw_edit();
        return;
    }
    const int wide = own == PAGE_LOG && browse_wide();
    if (!wide) draw_buttons();
    char width[] = "    ";
    digits(width+4, hz);
    if (find_shown()) {
        const char *text = browse->ask == B_FIND ? "..." : finder->want[0] ? finder->want : "FIND";
        draw_center(text, size_of(text), FALL_X+FFT_W/2, BTN_Y+14, 13, 15);
    } else if (!wide) {
        draw_line(ext->narrow ? "Narrow" : filter_mode == FILTER_FIX ? width : filter_mode == FILTER_AUTO ? finder->locked ? "Lock" : "Auto" : "Wide", ext->narrow ? 6 : 4, 387, 181, 12);
        if (!ext->narrow && filter_mode == FILTER_FIX) {        // "700 Hz", half a space between
            unsigned end = 387*64;
            for (unsigned i = 0; i < 4; ++i) end += receive_advance(width[i])*12/15u;
            draw_line("Hz", 2, (end >> 6)+3, 181, 12);
        }
    }
    draw_strip(s);
    if (own) {
        if (own == PAGE_LOG) draw_log(); else draw_my_page();
        page.rows = 0;
    }
    const unsigned first_row = 183, row_step = 17;
    for (unsigned row = 0; row < page.rows; ++row) {
        unsigned n = page.length_at[row];
        char *line = page.text+page.start[row];
        uint32_t rgb[2*n];
        char out[2*n];
        for (unsigned i = 0; i < n; ++i) rgb[i] = line[i] & TX_MARK ? RGB_TX : RGB_RX;
        mark_calls(line, n, rgb);
        unsigned to = 2*n;
        for (unsigned i = n; i--;) {            // from the end: a prosign becomes two letters
            const char *sign = prosign(line[i]);
            uint32_t color = sign || line[i] == '=' ? RGB_SIGN : rgb[i];
            if (sign) { rgb[--to] = color; out[to] = sign[1]; }
            rgb[--to] = color; out[to] = sign ? sign[0] : line[i] & 0x7f;
        }
        draw_painted(out+to, 2*n-to, 8, first_row+row_step*row, 15, rgb+to);
    }
    char speed[] = " --";
    if (dot) {
        // The detector has 10 ms resolution. Avoid a division routine in the lab ELF.
        unsigned wpm = 0;
        for (unsigned ticks = 120 + dot/2; ticks >= dot; ticks -= dot)
            ++wpm;
        if (wpm >= 100) {
            speed[0] = '1';
            wpm -= 100;
        }
        speed[1] = wpm >= 10 || speed[0] != ' ' ? '0' : ' ';
        for (; wpm >= 10; wpm -= 10)
            ++speed[1];
        speed[2] = '0' + wpm;
    }
    // Disabled labels preserve the reference positions without implying a function.
    if (own == PAGE_LOG) {
        draw_log_keys();
    } else if (own) {
        draw_key("< 3 >", 5, 0, 15);
        draw_key("EDIT", 4, 1, 15);
        draw_key("UP", 2, 2, 15);
        draw_key("DOWN", 4, 3, 15);
    } else {
        draw_key("< 1 >", 5, 0, 15);
        const char *qrz = cw_net_key();
        draw_center(qrz, size_of(qrz), 48+KEY_STEP, SET_Y+19, 15, U8(WLAN_ON) ? 15 : 6);     // grey: Wi-Fi off
        draw_center(ext->more == 2 ? "MEM3" : ext->more ? "MEM2" : "MEM1", 4, 48+3*KEY_STEP, SET_Y+19, 15, 15);
        static const char levels[] = "NO AI\0        AIF\0          AIF+AC";
        const char *name = levels+14*ext->ai;
        draw_center(name, size_of(name), 48+2*KEY_STEP, SET_Y+19, 15, ext->ai ? 15 : 6);
    }
    if (own != PAGE_LOG) draw_center("BW", 2, 48+4*KEY_STEP, SET_Y+19, 15, 15);
    unsigned right = 475*64;
    for (const char *p = "wpm"; *p; ++p) right -= receive_advance(*p)*9/15u;
    unsigned speed_rgb = ext->rx_min || ext->rx_max ? RGB_TX : WHITE, blank = speed[0] == ' ';     // orange: RX SPEED is limited
    draw_rgb_line("wpm", 3, right>>6, TITLE_TOP+BAR_TEXT, 9, speed_rgb);
    for (unsigned i = blank; i < 3; ++i) right -= receive_advance(speed[i])*11/15u;
    draw_rgb_line(speed+blank, 3-blank, (right>>6)-2, TITLE_TOP+BAR_TEXT, 11, speed_rgb);
    draw_line_color("SAVE", 4, SAVE_X+7, TITLE_TOP+BAR_TEXT, 11, !ext->call[0] ? 6 : contact->saved ? 53 : 15);
}

#include "cw-fall-pixels.h"

static unsigned power_at(const uint8_t *levels, unsigned scaled) {
    unsigned bin = scaled >> 8, frac = scaled & 255;
    return bin == CW_SPECTRUM_BINS-1 ? levels[bin] :
           (levels[bin]*(256-frac) + levels[bin+1]*frac) >> 8;
}

static uint16_t rgb565(unsigned rgba) {
    return ((rgba >> 16) & 0xf800) | ((rgba >> 13) & 0x7e0) | ((rgba >> 11) & 0x1f);
}

enum { WATERFALL_FLOOR = 32 };          // 8 dB (four steps a dB): so much of the noise stays black
// Spectrum line and waterfall, on the original redraw thread.
static void fall_draw(void) {
    uint8_t rows[HISTORY][CW_SPECTRUM_BINS];
    uint32_t status = lock();
    int live = receiving(session);
    unsigned hz = !live ? 0 : session->filter_mode == FILTER_AUTO ? session->tracked_hz : session->fix_hz;
    unsigned history = spectrum->count;    // while sending the last picture stays
    uint16_t fft_color = rgb565(RGB_FFT);
    FallStamp stamp = {session->generation, session->fed, hz, live ? 2u : 1u};
    const FallStamp *old = &session->fall_stamp;
    uint32_t now = hold_now();
    if (stamp.generation == old->generation && stamp.hz == old->hz &&
        stamp.live == old->live) {
        // RF frames also call us. Cap actual raster work, not just dirty requests.
        if (stamp.fed == old->fed || now - session->fall_at < FALL_INTERVAL_MS) {
            unlock(status);
            return;
        }
    }
    unsigned at = spectrum->next;
    for (unsigned y = 0; y < history; ++y) {
        at = at ? at-1 : HISTORY-1;
        for (unsigned bin = 0; bin < CW_SPECTRUM_BINS; ++bin)
            rows[y][bin] = spectrum->row[at][bin];
    }
    unlock(status);

    // Both canvas bases are 32-bit aligned. Clear two RGB565 pixels at once;
    // may_alias keeps the halfword/word views explicit to the compiler.
    typedef uint32_t CanvasPair __attribute__((may_alias));
    CanvasPair *pairs = (CanvasPair *)canvas;
    for (unsigned i = 0; i < sizeof(FallCanvas)/sizeof(CanvasPair); ++i)
        pairs[i] = 0;
    unsigned fft_previous = FFT_H-1;
    for (unsigned x = 0; x < FFT_W; ++x) {
        unsigned position = fft_positions[x];
        unsigned level = history ? power_at(rows[0], position) : 0;
        unsigned fft_next = FFT_H-1 - ((level*(FFT_H-2)*257 + 257) >> 16);
        if (!x)
            fft_previous = fft_next;
        for (unsigned y = fft_next < fft_previous ? fft_next : fft_previous;
             y <= (fft_next > fft_previous ? fft_next : fft_previous); ++y)
            canvas[y][x] = fft_color;
        fft_previous = fft_next;
        for (unsigned y = 0; y < history; ++y)
            {
            unsigned v = power_at(rows[y], position);
            canvas[FFT_H+y][x] = waterfall_palette[v > WATERFALL_FLOOR ? v-WATERFALL_FLOOR : 0];
        }
    }
    if (hz) {
        unsigned marker = ((hz-300)*(FFT_W-1)+475)/950;
        for (unsigned y = 6; y < FALL_H; y += 4)
            canvas[y][marker] = 0xffff;
    }
    // Stock 0x20148164 cleans CPU pixels before vgWritePixels consumes them.
    uintptr_t end = (uintptr_t)canvas + sizeof(FallCanvas);
    for (uintptr_t line = (uintptr_t)canvas & ~(uintptr_t)31; line < end; line += 32)
        __asm__ volatile ("mcr p15, 0, %0, c7, c10, 1\n\tdmb sy" :: "r"(line) : "memory");
    __asm__ volatile ("dsb sy" ::: "memory");
    // These keys describe the snapshot, even if the worker advanced while drawing.
    session->fall_stamp = stamp;
    session->fall_at = now;
}

// Only the waterfall needs RGB565 scratch; the graphics backend fills the rest.
static void fill_rect(const float *rgba, int x, int y, int w, int h) {
    ((void (*)(unsigned, unsigned, const float *))0x202632d7)(0x1121, 4, rgba);
    ((void (*)(int, int, int, int))0x20263713)(x, 272-y-h, w, h);
}

static void blit_cw_rect(const uint16_t *target, int left, int top, int right, int bottom) {
    enum { WIDTH = 480 };
    typedef void (*Blit)(const uint16_t *, int, unsigned, int, int, int, int);
    ((Blit)0x20263bf7)(target + (bottom-1)*WIDTH + left, -WIDTH*2, 3,
                      left, PANEL_BOTTOM-bottom, right-left, bottom-top);
}

void cw_rtx_draw(void) {
    enum { WIDTH = 480 };
    typedef unsigned (*Select)(unsigned, unsigned);
    typedef void (*Blit)(const uint16_t *, int, unsigned, int, int, int, int);
    const Blit blit = (Blit)0x20263bf7;
    const unsigned offscreen = ((unsigned (*)(void))0x2019526c)();
    const unsigned display = ((unsigned (*)(void))0x20194cf4)();
    if (!offscreen || !display)
        return;
    FallCanvas **fall = (FallCanvas **)(STATE_BASE+0x714);
    if (!session->active && *fall) {
        ((void (*)(void *))0x20127b5c)(canvas_allocation);
        canvas_allocation = 0;
        *fall = 0;
        session->fall_stamp.live = 0;
    }
    if (!session->active) {
        return;
    }

    // A stock screen can take over before the next input poll closes CW.
    if (U8(0x204bab5d) != 1 || stock_popup() || message_up())   // a message has its button under the decoder
        return;

    if (!*fall) {
        void *raw = ((void *(*)(unsigned))0x20127b0c)(sizeof(FallCanvas) + FALL_ALIGN_EXTRA);
        if (raw) {
            canvas_allocation = raw;
            // Heap guarantees 8-byte alignment; the last RGB565 row is the original blitter's source.
            *fall = (FallCanvas *)((((uintptr_t)raw + 15u) & ~31u) + 16u);
        }
    }
    if (!*fall)
        return;
    fall_draw();
    if (!((Select)0x20195290)(offscreen, 18))
        return;
    float saved[4];
    const float background[] = {0, 0, 0, 1};
    const float title[] = {41/255.0f, 40/255.0f, 41/255.0f, 1};
    const float border[] = {74/255.0f, 73/255.0f, 74/255.0f, 1};
    ((void (*)(unsigned, unsigned, float *))0x20263385)(0x1121, 4, saved);
    fill_rect(background, 0, TITLE_TOP, WIDTH, BAR_H);
    fill_rect(background, 0, BODY_TOP, WIDTH, PANEL_BOTTOM-BODY_TOP);
    cw_lab_title_strip();  // Stock RTTY title strip.
    fill_rect(border, 2, TITLE_TOP, WIDTH-4, 1);        // its top line, for the taller bar
    const unsigned dividers[] = {2, 287, 382, 478};
    for (unsigned i = 0; i < 4; ++i)
        fill_rect(border, dividers[i], BODY_TOP, 1, BODY_BOTTOM-BODY_TOP);
    fill_rect(border, 2, BODY_BOTTOM-1, WIDTH-3, 1);
    static const float edge[] = {.35f, .51f, .71f, 1}, tile[] = {.15f, .227f, .33f, 1}, hot[] = {.59f, .314f, 0, 1},
                       row[] = {.157f, .275f, .43f, 1},
                       warn[] = {.55f, .1f, .1f, 1};
    const unsigned lit = ext->tx_on ? ext->tx_key : ext->press;
    if (session->held && !session->own_page && !ext->editing) {    // HOLD: an orange frame around the standing text
        static const float still[] = {.9f, .55f, 0, 1};
        fill_rect(still, 2, BODY_TOP, 286, 1);
        fill_rect(still, 2, BODY_BOTTOM-1, 286, 1);
        fill_rect(still, 2, BODY_TOP, 1, BODY_BOTTOM-BODY_TOP);
        fill_rect(still, 287, BODY_TOP, 1, BODY_BOTTOM-BODY_TOP);
    }
    if (ext->editing) {
        fill_rect(background, 0, TITLE_TOP, WIDTH, PANEL_BOTTOM-TITLE_TOP);
        fill_rect(edge, 1, EDIT_TOP, WIDTH-2, TITLE_TOP-EDIT_TOP-1);
        fill_rect(title, 3, EDIT_TOP+2, WIDTH-6, TITLE_TOP-EDIT_TOP-5);
        fill_rect(border, GRID_X-1, GRID_Y-1, GRID_N*GRID_W+1, GRID_ROWS*GRID_H+1);
        for (unsigned y = 0; y < GRID_ROWS; ++y)
            for (unsigned x = 0; x < GRID_N; ++x)
                fill_rect(title, GRID_X+x*GRID_W, GRID_Y+y*GRID_H, GRID_W-1, GRID_H-1);
    } else if (browse_wide()) {
        fill_rect(background, 0, BODY_TOP+1, WIDTH, BODY_BOTTOM-BODY_TOP-2);
    } else for (unsigned i = 0; i < 4; ++i) {
        unsigned x = BTN_X+(i&1)*BTN_DX, y = BTN_Y+(i>>1)*BTN_DY;
        fill_rect(edge, x, y, BTN_W, BTN_H);
        fill_rect(lit == first_button()+i ? hot : tile, x+1, y+1, BTN_W-2, BTN_H-2);
    }
    if (find_shown()) {
        fill_rect(edge, FALL_X, BTN_Y, FFT_W, 19);
        fill_rect(finder->want[0] ? hot : tile, FALL_X+1, BTN_Y+1, FFT_W-2, 17);
    }
    if (!ext->editing) {
        if (lit == K_CALL)
            fill_rect(hot, 2, TITLE_TOP, field_x[1]-3, BAR_H);
        if (lit == K_FNAME || lit == K_FQTH)
            fill_rect(hot, field_x[1+lit-K_FNAME]+1, TITLE_TOP, field_x[2+lit-K_FNAME]-field_x[1+lit-K_FNAME]-1, BAR_H);
        for (unsigned i = 1; i < 6; ++i)
            fill_rect(border, field_x[i], TITLE_TOP+1, 1, BAR_H-2);
        fill_rect(edge, SAVE_X, TITLE_TOP+2, SAVE_W, BAR_H-5);
        fill_rect(contact->n ? hot : tile, SAVE_X+1, TITLE_TOP+3, SAVE_W-2, BAR_H-7);
    }
    const unsigned lit_column = field_column(browse->field), lit_row = session->own_page == PAGE_LOG ? browse_line() : ext->row-ext->top < SET_ROWS ? ext->row-ext->top : SET_ROWS-1;
    if (!ext->editing && session->own_page && lit_row < MY_ROWS)
        fill_rect(browse->view == V_DELETE && session->own_page == PAGE_LOG ? warn : row, browse_wide() ? column_x[lit_column] : 4, (session->own_page == PAGE_LOG ? BODY_TOP+14*lit_row+!lit_row : BODY_TOP+SET_PAD+SET_ROW_H*lit_row),
                  browse_wide() ? column_x[lit_column+1]-column_x[lit_column]-2 : 282, session->own_page == PAGE_LOG ? 14-!lit_row : SET_ROW_H);
    ((void (*)(unsigned, unsigned, const float *))0x202632d7)(0x1121, 4, saved);
    if (!ext->editing && !browse_wide())
        blit(canvas[FALL_H-1], -FALL_W*2, 3, FALL_X, 272-FALL_Y-FALL_H, FFT_W, find_shown() ? FALL_H-12 : FALL_H);
    cw_lab_softkeys();
    cw_lab_draw();
    // Finish the producer while its offscreen context is current. The display
    // copy must not sample a surface with outstanding GPU writes.
    ((void (*)(void))0x20263275)();
    if (!((Select)0x20194cfc)(display, U8(0x20380cbc)))
        return;
    const uint16_t *target = *(const uint16_t **)((unsigned (*)(unsigned))0x20195274)(18);
    int right = stock_multi_drawn() ? MULTI_LEFT : WIDTH;
    int left = stock_af_drawn() ? AF_RIGHT : 0;
    if (stock_twin_drawn()) {
        blit_cw_rect(target, left, TITLE_TOP, right, TWIN_TOP);
        blit_cw_rect(target, left, TWIN_TOP, TWIN_LEFT, TWIN_BOTTOM);
        blit_cw_rect(target, TWIN_RIGHT, TWIN_TOP, right, TWIN_BOTTOM);
        blit_cw_rect(target, left, TWIN_BOTTOM, right, PANEL_BOTTOM);
    } else {
        blit_cw_rect(target, left, TITLE_TOP, right, PANEL_BOTTOM);
    }
    if (left)
        blit_cw_rect(target, 0, TITLE_TOP, left, AF_TOP);
    if (ext->editing) {
        blit_cw_rect(target, 0, EDIT_TOP, WIDTH, TITLE_TOP);
        ext->covered = 3;                       // see cw_ruler_due
    }
    // Match stock copy/restore ordering; the original final finish precedes VDC submit.
    // The next original frame creates its text objects in the offscreen context.
    ((Select)0x20195290)(offscreen, 18);
}
