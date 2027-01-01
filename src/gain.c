// RF GAIN on Icom's main screen and in the S-meter; the touch of the spectrum.
#include <stdint.h>

#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))
#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
enum { SCOPE_ZOOM = 0 };                    // 1: Icom's magnifying window opens first, as in the original

// As Icom's pop-up shows it. 100 also where the radio does not use the setting (DV).
static unsigned percent(void) {
    if (!((unsigned (*)(unsigned))0x200946f0)(0)) return 100;
    unsigned v = U8(0x203eb11a)*100, p = 0;
    while (v >= 255) v -= 255, ++p;
    return p+(2*v >= 255);
}

#include "netui.h"
extern const uintptr_t cw_state_anchor;
enum { RULER_PLACE = 759, RULER_Y = 8, RULER_LEFT = 2, RULER_SFI = 22, RULER_KN = 56, RULER_K = 12,
       RULER_END = 474, RULER_DIGIT = 7, RULER_TRAP = 212,
       RULER_DASH = 5, RULER_GAP = 2, RULER_LEFT_END = 76, RULER_HIGH = 12 };   // RULER_END: where the MHz on the right end

// Colours of our own besides Icom's 0x51: RF gain, TIME SET. In place of Icom's look-up for texts.
enum { OUR_ORANGE = 0x60, OUR_GREEN, OUR_GREY, OUR_BRIGHT, OUR_YELLOW, OUR_VIVID };   // grey: 68 % black; bright: Icom's 0x808080 and 35 %
_Static_assert(OUR_BRIGHT == 0x63, "cw_bright_bridge");
unsigned cw_colour(unsigned mode, unsigned colour, uint32_t *rgb) {
    if (colour == OUR_ORANGE) { *rgb = 0xff7d2dff; return 0; }
    if (colour == OUR_GREEN) { *rgb = 0x00dc00ff; return 0; }
    if (colour == OUR_GREY) { *rgb = 0x525252ff; return 0; }
    if (colour == OUR_BRIGHT) { *rgb = 0xacacacff; return 0; }
    if (colour == OUR_YELLOW) { *rgb = 0xffdd00ff; return 0; }
    if (colour == OUR_VIVID) { *rgb = 0xff9a00ff; return 0; }     // SCAN
    return ((unsigned (*)(unsigned, unsigned, uint32_t *))0x20141c10)(mode, colour, rgb);
}
// Text on Icom's main screen, from the left of one of its places.
static void label(unsigned place, const char *text, unsigned n, unsigned size, unsigned colour, int x, int y) {
    unsigned theme = U8(0x204bab61);
    int16_t at[2] = {x, y};
    ((void (*)(unsigned, uint32_t, const char *, unsigned, unsigned, unsigned, unsigned, const int16_t *, unsigned, unsigned))0x2014277c)
        (theme == 2 ? 15 : theme == 1 ? 13 : 11, place, text, n, 1, size, colour, at, 0, 0);
}
// Black over what is left of a longer text, beyond the place it was written from. rect: x, y, width, height.
static void blank(unsigned layer, int x, int y, int width, int height) {
    int16_t rect[4] = {x, y, width, height};
    uint32_t black;
    ((int (*)(unsigned, unsigned, uint32_t *))0x20141c10)(U8(0x20380cdc), 0, &black);
    ((void (*)(unsigned, const int16_t *, uint32_t))0x2014775c)(layer, rect, black);
}
// The frequency ruler: SFI at its left end, K at its right, or why there is none yet (net.h).
static int ruler_y(void) { return U8(0x203e84c9) == 9 ? 11 : RULER_Y; }   // the full spectrum's figures sit lower
static void ruler_text(unsigned layer, const char *text, unsigned n, unsigned colour, int x) {
    int16_t at[2] = {x, ruler_y()};
    ((void (*)(unsigned, uint32_t, const char *, unsigned, unsigned, unsigned, unsigned, const int16_t *, unsigned, unsigned))0x2014277c)
        (layer, RULER_PLACE, text, n, 1, 10, colour, at, 0, 0);    // the size of the ruler's figures
}
static unsigned digits(const char **s) {
    while (**s == ' ') ++*s;
    unsigned n = 0;
    while ((*s)[n] > ' ') ++n;
    return n;
}
// Where the text at the right end begins: "LUF - MUF", or why there is none. 480: nothing there.
static int ruler_right(const NetState *s) {
    const char *muf = s->muf, *luf = s->luf, *no = s->muf_text;
    unsigned mn = digits(&muf), ln = digits(&luf), ml = digits(&no);
    if (mn) {
        int x = RULER_END-RULER_DIGIT*mn-RULER_DASH-RULER_GAP;
        for (unsigned i = 0; i < ln; ++i) x -= luf[i] == '.' ? 3 : RULER_DIGIT;
        return x;
    }
    return s->muf_rc && s->muf_rc != NET_NO_CONFIG ? RULER_END-RULER_DIGIT*(int)ml : 480;    // no GIRO lines: nothing
}
// The name in light grey (it looks as thin as the ruler's figures), its value behind it.
static void ruler_pair(unsigned layer, const char *name, unsigned x, unsigned gap, const char *value, unsigned n,
                       unsigned colour) {
    ruler_text(layer, name, name[1] ? 3 : 1, OUR_BRIGHT, x);
    ruler_text(layer, value, n, colour, x+gap);
}
// Left: "SFI nnn  K n". Right: "LUF - MUF" in MHz without names; "*": the LUF comes from the night table.
void cw_ruler_text(unsigned layer) {
    const NetState *s = (const NetState *)(cw_state_anchor+NET_AT);
    const char *sfi = s->sun.sfi, *k = s->sun.k;
    unsigned n = digits(&sfi), m = digits(&k);
    const char *muf = s->muf, *luf = s->luf, *no = s->muf_text;
    unsigned mn = digits(&muf), ln = digits(&luf), ml = digits(&no);
    if (s->trap) ruler_text(layer, "CD!", 3, OUR_ORANGE, RULER_TRAP);
    int x = ruler_right(s);                     // whatever stands there is cleared first
    if (x < 480) blank(layer, x-2, ruler_y()-1, RULER_END+2-(x-2), RULER_HIGH);
    if (mn) {                                   // "LUF - MUF"
        ruler_text(layer, luf, ln, OUR_ORANGE, x);
        x = RULER_END-RULER_DIGIT*mn;
        ruler_text(layer, "-", 1, OUR_ORANGE, x-RULER_DASH);
        ruler_text(layer, muf, mn, OUR_ORANGE, x);
    } else if (x < 480)
        ruler_text(layer, no, ml, OUR_ORANGE, x);
    if (!n && !s->sun_rc) return;               // not asked yet
    blank(layer, RULER_LEFT, ruler_y()-1, RULER_LEFT_END-RULER_LEFT, RULER_HIGH);
    const char *fail = s->sun_text;
    unsigned len = digits(&fail);
    ruler_pair(layer, "SFI", RULER_LEFT, RULER_SFI, n ? sfi : fail, n ? n : len,
               !n || n == 1 || (n == 2 && sfi[0] < '7') ? OUR_ORANGE : OUR_GREEN);
    if (m) ruler_pair(layer, "K", RULER_KN, RULER_K, k, m, m == 1 && k[0] > '3' ? OUR_ORANGE : OUR_GREEN);
}
// Icom's figures under ours are left out while ours are shown.
unsigned cw_ruler_hides(const int16_t *at, unsigned length) {   // Icom's figure of so many characters
    const NetState *s = (const NetState *)(cw_state_anchor+NET_AT);
    if (!cw_state_anchor) return 0;
    return (at[0] < RULER_LEFT_END+2 && (s->sun.sfi[0] || s->sun_rc))
        || at[0]+(int)(RULER_DIGIT*length) > ruler_right(s)-4;
}
// Where DV has EMR: SCAN while the radio scans. state: 0x80 and the half of the blinking.
unsigned cw_scan_sign(uint32_t place, unsigned state) {
    if (!(state & 0x80)) return state;
    if (!(state & 1)) label(place, "SCAN", 4, 11, OUR_VIVID, -2, U8(0x204bab61) ? 9 : 11);
    return 0;
}
// HI SWR! (bit 7), ALC! (bit 6) or both as one text: a second one would cut off the end of the first.
static void warning(unsigned place, unsigned high, unsigned size, int x, int y) {
    if (high == 0x80) label(place, "HI SWR!", 7, size, 9, x, y);
    else if (high == 0x40) label(place, "ALC!", 4, size, 9, x, y);
    else label(place, "HI SWR! ALC!", 12, size, 9, x, y);
}
// Beside the S-meter: "RF 80%" where Icom writes RFG, only while the gain is below 100 %.
unsigned cw_gain_state(unsigned icom) {
    unsigned p = icom ? percent() : 100;
    return p < 100 ? 0x80 | p : 0;
}
// "RF 80%" or "AF 20%": one above the other beside the S-meter.
static void level_sign(uint32_t place, char name, unsigned p, unsigned colour, int down) {
    char text[7] = {name, 'F', ' '};
    // Two layouts of the large spectrum have another sign close by: no space there.
    unsigned big = !U8(0x204bab61), n = big && U8(0x204bab80) ? 2 : 3;
    n = net_number(text+n, p)-text;
    text[n++] = '%';
    label(place, text, n, 12, colour, 0, (big ? 11 : 9)+down);
}
void cw_gain_label(uint32_t place, unsigned state) { level_sign(place, 'R', state & 0x7f, OUR_VIVID, 0); }
// Above RF: the AF gain where Icom has SPLIT or DUP, while neither is shown. The state of that sign carries it:
// 0 none, 1 SPLIT, 2 and 3 DUP, from 4 our text: the per cent + 4. The radio has a level for each of its two outputs
// and names the one in use (30 or 31 of its controls).
void cw_af_state(volatile uint8_t *state) {
    if (state[0x4e]) return;
    unsigned v = U8(((unsigned (*)(void))0x200b88bc)() == 31 ? 0x203eb119 : 0x203eb118)*100, p = 0;
    while (v >= 255) v -= 255, ++p;             // as Icom's pop-up counts it
    state[0x4e] = 4+(p > 99 ? 99 : p);          // two figures: full is 99
}
void cw_af_label(uint32_t place, unsigned code) { level_sign(place, 'A', code-4, OUR_GREEN, 3); }
// P.AMP, NB and NR while off, in their places (cleared by Icom, which draws nothing there), so that one sees where
// to touch. Not where the frequency stands there (the wide spectrum): then a touch does not reach them either.
static void off_sign(uint32_t place, const char *text, unsigned n, int x) {
    if (((unsigned (*)(unsigned, unsigned))0x20107c08)(300, 25)) return;
    unsigned layout = U8(0x204bab61);           // letters and place as Icom has them in this layout
    label(place, text, n, layout ? 13 : 14, OUR_GREY, x, layout ? 10 : 11);
}
// NB, NR (nr 1), AN (nr 2) and MN (nr 3). Returns the state, for Icom to go on with.
unsigned cw_off_sign(uint32_t place, unsigned state, unsigned nr) {
    if (!state) off_sign(place, nr == 3 ? "MN" : nr == 2 ? "AN" : nr ? "NR" : "NB", 2, nr >= 2 ? 1 : nr ? 0 : U8(0x204bab61) ? 17 : 19);   // NB: midway to NR
    return state;
}
// HI SWR! in red and in the letters of P.AMP. With the large S-meter: right behind its bar, where P.AMP has its place in
// the layout with a call sign (there it stands in place of P.AMP). Returns what is still to be drawn of P.AMP.
unsigned cw_swr_label(uint32_t place, unsigned state) {
    unsigned called = U8(0x204bab80), high = state & 0xc0;
    if (!(state & 0x3f) && !(high && called && !U8(0x204bab61))) off_sign(place, "P.AMP", 5, 0);
    if (U8(0x204bab61)) return state & 0x3f;
    if (!called) {
        ((void (*)(unsigned, unsigned, unsigned))0x201431c8)(11, place = 0xaa, 0);     // cleared by us
        blank(11, 346, 114, 43, 19);            // the end of HI SWR! ALC! is beyond that place
    }
    // On the call sign screens there is only the place of P.AMP: HI SWR! alone there when both apply.
    if (high) warning(place, high == 0xc0 && called ? 0x80 : high, 14, 0, 11);
    return high && called ? 0 : state & 0x3f;
}
// With the small S-meter: right above it, in place of COMP; below P.AMP the digits of the frequency leave no room.
void cw_swr_small(uint32_t place) {
    unsigned theme = U8(0x204bab61), wide = U32(0x20380714) >= 100000000;      // the digits begin at 157 then, else at 180
    if (!theme || U8(0x204bab80)) return;
    // Icom has cleared the place of COMP, up to 146.
    blank(theme == 2 ? 15 : 13, 146, 46, wide ? 11 : 34, 13);
    unsigned full = U8(0x204babab) == 3, tight = wide && full;          // F-BKIN; with early digits: least room
    int x = tight ? 7 : wide ? 0 : 10;                                  // clear of F-BKIN
    unsigned high = U8(0x204babac) & 0xc0;
    // Both at once: shorter words, smaller where the digits of 144 and 430 MHz begin early; beside F-BKIN there, "SWR A".
    if (high == 0xc0) label(place, "SWR ALC", tight ? 5 : 7, wide && !tight ? 11 : 13, 9, x, 10);
    else if (high) warning(place, high, tight && high == 0x80 ? 11 : 13, x, 10);
}
// Over the clock and the function indicator beside it.
void cw_clock_label(void) {
    label(((uint32_t (*)(unsigned))0x2015afe4)(0x16), "TIME SET", 8, 17, OUR_GREEN, 0, 0);
}

// Behind the minutes: the clock has been set from GPS lately.
void cw_clock_dot(unsigned flags) {      // orange: the chip's correction was changed
    uint32_t place = ((uint32_t (*)(unsigned))0x2015afe4)(0x18);
    for (unsigned i = 0; i < 4; ++i) label(place, ".", 1, 17, flags & 0x20 ? OUR_ORANGE : OUR_GREEN, 20+(i & 1), -(i >> 1));       // 3 by 3
}

// The band stacking register, yellow at the right edge of the mode box.
unsigned cw_register_shown(void);
void cw_register_label(unsigned place) {
    char c = '0'+cw_register_shown();
    if (c != '0') label(place, &c, 1, 12, OUR_YELLOW, 62, 12);
}

// Icom leaves the battery's place empty on external power once the pack is full, or with no pack. A lightning stands
// there then: external power is told by the Vd meter (13.8 V; a pack has 8.4 V at most). While the pack charges, Icom's
// own blinking sign stays as it is.
unsigned cw_battery_state(unsigned icom) {
    if (icom || U8(0x20387172) || U8(0x20387176)) return icom;      // a picture, charging, or Icom's own blinking
    return ((unsigned (*)(void))0x200b4d4c)() >= 10*1024 ? 8 : icom;
}
// A lightning in the (cleared) place of the battery, smooth on black: 12 x 12, two bits a pixel for its strength.
void cw_bolt_label(uint32_t place, unsigned theme) {
    static const uint32_t row[12] = {0x1ffc00, 0x0bfe00, 0x02ff40, 0x00ffc0, 0x6affe0, 0x1ffff4,
                                     0x07fffd, 0x00be54, 0x002f00, 0x000780, 0x0001d0, 0x000010};
    static const uint32_t shade[4] = {0, 0x554a00ff, 0xaa9300ff, 0xffdd00ff};
    uint16_t of[7];
    ((void (*)(uint16_t *, unsigned, uint32_t))0x20142198)(of, 0, place);
    for (unsigned y = 0; y < 12; ++y)
        for (unsigned x = 0, bits = row[y]; bits; ++x, bits >>= 2) {
            if (!(bits & 3)) continue;
            int16_t at[4] = {of[1]+7+x, of[2]+2+y, 1, 1};
            ((void (*)(unsigned, const int16_t *, uint32_t))0x2014775c)(theme == 2 ? 15 : theme == 1 ? 13 : 11, at, shade[bits & 3]);
        }
}

// The PA temperature: Icom's smoothed reading of its sensor, 0..1023, which Icom shows only as the TEMP bar. The sensor
// is a thermistor (R961, NTC) in a divider. Against a reference thermometer on the radio: x/4 + 5 up to 17 degrees and
// x/4 + 6 from 18 on (right at 14, 20 and 36); far above that it may run high. Returns degrees+1, 0: nothing.
static unsigned temp_degrees(void) {
    unsigned x = ((unsigned (*)(void))0x200b4ce8)();
    if (x < 7) return 0;                                        // as Icom: no sensor
    if (x > 452) x = 452;                                       // 119 degrees, the state byte holds up to 126
    return ((x + (x < 50 ? 20 : 24)) >> 2) + 1;
}
// Left of the battery: "nn" and the degree sign, coloured as the TEMP bar is at this reading: green where the bar is
// blue (to segment 11 of 35: a reading under 197), red where it is underlined as hot (from segment 28: 531), orange between.
// Before it, after the TX/RX box: the square root of the light sensor's reading (PHOTOL, A/D channel 0, 0 to 1023).
// Icom's own conversions cover the channel while receiving; the result is only read.
static void light_label(unsigned place) {
    unsigned v = *(volatile uint16_t *)0xe8005800 >> 6, r = 0;
    while ((r+1)*(r+1) <= v) ++r;
    if (v-r*r > r) ++r;                                         // to the nearest: 0 to 32
    char text[2];
    label(place, text, net_number(text, r)-text, 12, OUR_VIVID, 3, 11);
}
void cw_temp_label(unsigned place, unsigned code) {
    light_label(place);
    code &= 0x7f;
    if (!code || code > 119) return;
    char text[6];
    unsigned len = net_number(text, code-1)-text;
    text[len++] = '\x81'; text[len++] = '\x8b';
    int x = len == 3 ? 40 : len == 4 ? 33 : 26;         // ends beside the battery, 1 to 3 digits
    unsigned r = ((unsigned (*)(void))0x200b4ce8)();
    label(place, text, len, 12, r >= 531 ? 9 : r >= 197 ? OUR_ORANGE : OUR_GREEN, x, 11);
}
// The supply voltage behind the battery, where Icom writes "USB COM", and only while that sign (or T1 / M1 beside it) is
// not shown. The flag of the sign carries it: 0 nothing, 1 USB COM, from 2 our text: 2*(tenths-50) + 1 if low.
unsigned cw_volt_state(unsigned usb, uint8_t *frame) {
    // Icom's signs left of the battery are off (+0x29, +0x2b): +0x2a, the picture number of the first, is free then.
    // It carries our temperature (degrees+1), so that the painter draws when it changes.
    // Its top bit follows the seconds, so that the painter runs each second and the light reading stays fresh.
    if (!frame[0x29] && !frame[0x2b]) frame[0x2a] = temp_degrees() | (U32(0x20381e08) >> 10 & 1) << 7;
    // For one look longer than T1 / M1: Icom clears its place after ours has been drawn, over the end of "13.8V".
    if (usb || frame[0x31] || U8(0x204bd690+0x31)) return usb;
    unsigned v = ((unsigned (*)(void))0x200b4d4c)()*10;         // Icom's Vd meter, 1/1024 V: tenths << 10
    unsigned t = (v+512) >> 10, old = frame[0x30];
    if (old >= 2) {                                             // stays until 0.075 V off: no flicker
        unsigned was = 50+((old-2) >> 1);
        if (v+768 > was << 10 && v < (was << 10)+768) t = was;
    }
    if (t < 50 || t > 170) return 0;                            // nothing measured
    unsigned icon = frame[0x2f];                                // Icom's battery picture: 5 red, 1 empty
    unsigned low = t < 70 || icon == 5 || icon == 1 || U8(0x20387176);  // the last: about to switch off
    return 2+2*(t-50)+low;
}
void cw_volt_label(unsigned place, unsigned code) {
    char text[6];
    unsigned n = net_number(text, 50+((code-2) >> 1))-text;    // tenths of a volt: at least two figures
    text[n] = text[n-1]; text[n-1] = '.'; ++n; text[n++] = 'V';
    label(place, text, n, 12, code & 1 ? OUR_ORANGE : OUR_GREEN, 0, 11);
}

// The S-meter with the RF gain turned down. Measured on the radio: S9 at 100 % is S1 at 50 %, S9+20 dB is S1 at 30 %.
// raw: 17293 is full scale; S9 at 8138 (54 dB above S0), S9+60 at 16344.
enum { RAW_FULL = 17293, RAW_S9 = 8138, LOW_DB = 2411, HIGH_DB = 2188, KNEE = 452 };    // raw per dB, in 1/16; half of S1
unsigned cw_meter(unsigned raw) {
    unsigned p = percent();
    if (p >= 100 || !raw) return raw;
    unsigned lost = 100-p, db = lost <= 50 ? lost*246 : 50*246+(lost-50)*256;           // 1/256 dB
    if (raw < KNEE) db = db*(raw*145 >> 8) >> 8;            // nothing received stays nothing, and noise does not jump
    unsigned to = raw, room = raw < RAW_S9 ? RAW_S9-raw : 0, need = db*(LOW_DB/16) >> 8;
    if (room >= need) to += need;
    else {
        to += room;
        to += (need-room)*(HIGH_DB*256/LOW_DB) >> 8;
    }
    return to > RAW_FULL ? RAW_FULL : to;
}

void cw_tapped(void);
// The spectrum was touched: tune there at once.
// Icom's function gets the whole width in place of the window: x, centre, half of the span, 0. Round values, finer than a finger.
unsigned cw_scope_place(unsigned x) {
    unsigned half = U32(0x203ff014), step = half < 50000 ? 10 : half < 500000 ? 100 : 1000, up = 0, f, rest;
    f = ((unsigned (*)(unsigned, unsigned, unsigned, unsigned))0x20108c10)(x, U32(0x203ff020), half, 0);
    for (rest = f; rest >= 1000000; ) rest -= 1000000;
    for (; rest >= 10000; ) rest -= 10000;
    while (rest >= step) rest -= step;
    up = 2*rest >= step ? step-rest : 0;
    cw_tapped();
    return up ? f+up : f-rest;
}
unsigned cw_scope_touch(void) {
    if (SCOPE_ZOOM) return ((unsigned (*)(void))0x20088d68)();
    if (!((unsigned (*)(unsigned))0x20108cc0)(0)) return 2 | 0x40;          // sending, locked ...: Icom's error beep
    U8(0x2038042d) = 0;
    return (((unsigned (*)(void))0x20108d58)() ? 2 : 3) | 0x40;
}
