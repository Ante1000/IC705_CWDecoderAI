// Front keys while a VFO is in use: MPAD = band up, SCAN = band down, CALL/DR = next of the three registers of this band.
// Held: MPAD and SCAN as Icom meant them, CALL = CW. Memory, DR and scanning keep the original keys entirely.
#include <stdint.h>
#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))
typedef unsigned (*Action)(void);
static unsigned key(unsigned original, unsigned pressed, unsigned held) {
    unsigned vfo = U8(0x203e84c0)>>3 & 1;
    if (((unsigned (*)(unsigned))0x20207e10)(vfo) != 2     // not a VFO: memory or call channel
        || U8(0x203e8546+2*vfo) & 1                         // scanning (programmed scan and others): the key stops it
        || ((unsigned (*)(unsigned))0x2020e308)(vfo)
        || U8(0x203ebc2b+vfo)                              // DR
        || (U8(0x203809a1) & 0x30))                        // transmitting
        return ((Action)(uintptr_t)original)();
    ((void (*)(unsigned, unsigned, unsigned, unsigned))0x2007d4ec)(pressed, held, 0x7d, 0);
    return 1;
}
unsigned cw_band_up(void);
unsigned cw_band_down(void);
unsigned cw_band_register(void);
unsigned cw_call_held(void);
void cw_an_zone(unsigned on);
int cw_an_touched(void);
unsigned cw_an_state(unsigned icom);
unsigned cw_an_toggle(void);
unsigned cw_an_held(void);
static int notch_fits(void) { return cw_an_state(0) != 0; }
#define FN(f) (unsigned)(uintptr_t)(f)
unsigned cw_key_mpad(void) { return key(0x20084a00, FN(cw_band_up), 0x2008485c); }
// SCAN held: the Fixed edges of the spectrum in use for the dial go into the program scan edge P00, named EDGE 1, 2 ...
// (what was in P00 is replaced); then Icom's scan menu opens. CI-V 27 1E: for each of 17 frequency ranges four
// pairs of Hz, and in 203e8507+range the number of the Edge in use.
static unsigned cw_scan_held(void) {
    static const uint16_t from[17] = {0, 16, 20, 60, 80, 110, 150, 200, 220, 260, 300, 450, 600, 748, 1080, 1370, 4000};
    uint32_t dial = *(volatile uint32_t *)0x20380714, edge[2] = {0, 0};
    unsigned r = 16;
    while (r && dial < from[r]*100000u) --r;
    unsigned used = U8(0x203e8507+r) & 3;                   // the number of the Edge, from 0
    const volatile uint8_t *p = (const volatile uint8_t *)(0x203eaec3u + r*32 + used*8);
    uint8_t record[27] __attribute__((aligned(4)));         // low, high, three bytes, the name
    for (unsigned i = 0; i < 8; ++i) edge[i >> 2] |= (uint32_t)(record[i] = p[i]) << 8*(i & 3);
    for (unsigned i = 11; i < sizeof record; ++i) record[i] = i < 16 ? "EDGE "[i-11] : ' ';
    record[16] = '1' + used;
    record[8] = record[10] = 0xff;
    record[9] = 0;
    if (edge[0] >= 30000 && edge[0] < edge[1] && edge[1] <= 470000000)
        ((void (*)(unsigned, const void *))0x200e9b70)(0, record);      // Icom's own store of a scan edge
    return ((Action)(uintptr_t)0x200e7cf0)();
}
unsigned cw_key_scan(void) { return key(0x200e8114, FN(cw_band_down), FN(cw_scan_held)); }
unsigned cw_key_call(void) { return key(0x20083f14, FN(cw_band_register), FN(cw_call_held)); }

// SCAN SET - Resume Timer has 10 and 20 s before HOLD: the list of the menu (Icom's own words, 0 to 5 s, 10 s, 20 s,
// HOLD) and the times of the scan in tenths of a second, 255 for HOLD. The build also raises the menu's last number.
const uint32_t cw_resume_names[9] = {0x20358db0, 0x20358db8, 0x20358dc0, 0x20358dc8, 0x20358dd0, 0x20358c88,
                                     0x20358c70, 0x2035948c, 0x2035945c};
const uint8_t cw_resume_times[9] = {0, 10, 20, 30, 40, 50, 100, 200, 255};

// MAIN DIAL Auto TS. Icom's own measurement calls the dial fast only from 585 steps a second, kept up for a second: no hand
// turns it so. Here 100 steps a second for 0.1 s are enough, 220 are very fast.
// Low: the smaller step of Icom's two (twice); High: the larger one (five times) when very fast, else the smaller;
// Highest: always the larger.
extern const uintptr_t cw_state_anchor;
enum { DIAL_AT = 0x2dd00, DIAL_FAST = 100, DIAL_VERY = 220, DIAL_WINDOW = 60, DIAL_STOP = 250 };  // counts a second; ms
typedef struct { uint32_t at; uint16_t from; uint8_t speed, slower; } Dial;
unsigned cw_dial(unsigned row, const uint8_t *steps) {
    (void)row;
    unsigned setting = U8(0x203eaaab);
    if (!cw_state_anchor || !setting) return steps[1];
    Dial *d = (Dial *)(cw_state_anchor+DIAL_AT);
    uint32_t now = *(volatile uint32_t *)0x20381e08, ms = now-d->at;
    unsigned count = U8(0x203e1f15)*256u+U8(0x203e1f16);        // as far as the dial has been followed
    int turned = (int16_t)(count-d->from);
    if (turned < 0) turned = -turned;
    if (ms > DIAL_STOP) {
        d->speed = 0;
    } else if (ms >= DIAL_WINDOW) {
        unsigned speed = turned*1000u >= DIAL_VERY*ms ? 2 : turned*1000u >= DIAL_FAST*ms ? 1 : 0;
        // One slower moment, as when the finger is moved, does not end the large steps.
        if (speed >= d->speed || d->slower) { d->speed = speed; d->slower = 0; }
        else d->slower = 1;
    }
    if (ms >= DIAL_WINDOW) { d->at = now; d->from = count; }
    if (!d->speed) return steps[1];
    return steps[setting > 2 || (setting == 2 && d->speed == 2) ? 3 : 2];
}

// SPEECH pressed shortly: the tuning step on and off, as the touch of the kHz digits did (the build takes it from there).
// Memory call by DR and a locked dial: the radio speaks as before. Held, the key locks as Icom meant it.
unsigned cw_key_speech(void) {
    unsigned vfo = U8(0x203e84c0)>>3 & 1;
    int icom = (U8(0x203ebc2e + 73*vfo) & 1) || U8(0x203e84c4);
    return ((Action)(uintptr_t)(icom ? 0x20081d54 : 0x20081168))();
}

// The clock: its menu opens when it is held, not on a touch (0x2007d2c0 does nothing).
unsigned cw_key_clock(void) {
    ((void (*)(unsigned, unsigned, unsigned, unsigned))0x2007d4ec)(0x2007d2c0, 0x20088bac, 0x7d, 0);
    return 1;
}

// The VFO / MEMO sign at the top right. A touch: VFO A or B, only in a VFO. Held: Icom's menu.
unsigned cw_vfo_swap(void) {
    unsigned vfo = U8(0x203e84c0)>>3 & 1;
    if (((unsigned (*)(unsigned))0x20207e10)(vfo) == 2 && !(U8(0x203809a1) & 0x30))     // the function of CI-V 07 00 / 07 01
        ((unsigned (*)(unsigned, unsigned))0x2001dbe8)(vfo, (U8(0x203ebc78 + 5*vfo) >> 2 & 1) ^ 1);
    return ((Action)(uintptr_t)0x2007d2c0)();
}
// Not while the decoder is open: the menu would come up behind it.
static unsigned cw_vfo_menu(void) {
    if (cw_state_anchor && U8(cw_state_anchor)) return ((Action)(uintptr_t)0x2007d2c0)();
    return ((Action)(uintptr_t)0x200838f8)();
}
unsigned cw_key_vfo(void) {
    ((void (*)(unsigned, unsigned, unsigned, unsigned))0x2007d4ec)((unsigned)(uintptr_t)cw_vfo_swap, (unsigned)(uintptr_t)cw_vfo_menu, 0x7d, 0);
    return 1;
}

// NB's key, also AN's and MN's: they act when released, as the other two do; held, MN opens its window.
unsigned cw_key_nb(void) {
    if (*(volatile uint16_t *)0x204021b8 != 27 || !cw_an_touched()) return ((Action)(uintptr_t)0x2007faf0)();
    ((void (*)(unsigned, unsigned, unsigned, unsigned))0x2007d4ec)((unsigned)(uintptr_t)cw_an_toggle, cw_an_held(), 0x7d, 0);
    return 1;
}

// With MN's window open Icom sees a touch on the sign only as a touch beside the window, and just closes it. The sign
// takes that touch too: MN goes off at once.
void cw_window_touch(unsigned code, void *out, void *state) {
    uint16_t x = 9999, y = 9999;
    unsigned side = U8(0x203e84c0)>>3 & 1;
    if (code == 0x18) {                                                                 // beside an open window
        ((void (*)(uint16_t *, uint16_t *, unsigned))0x20108634)(&x, &y, 0);              // where the finger is
        if (x >= 234 && x < 265 && y >= 6 && y <= 47 && ((unsigned (*)(unsigned))0x20081ff0)(side) == 2) {
            ((void (*)(unsigned, unsigned))0x20082044)(0, side);
            *(volatile uint8_t *)0x203806f7 |= 0x40;                                    // the screen is to be updated
        }
    }
    ((void (*)(unsigned, void *, void *))0x201089d8)(code, out, state);
}

// Touch codes 25 to 28 are used by nothing else; the build gives them Icom's own keys AGC, P.AMP/ATT, NB and NR.
unsigned cw_home_zone(unsigned x, unsigned y) {
    unsigned (*icom)(unsigned, unsigned) = (unsigned (*)(unsigned, unsigned))0x20107c08;
    unsigned zone = icom(x, y);
    if (zone || y < 6 || y > 47 || icom(300, 25)) return zone;      // with the wide spectrum the frequency stands there
    if (y < 16 && x >= 366) return 0;                               // the clock is above AGC
    // AN (in CW: MN) stands between P.AMP and NB; where it can be had, it takes a strip of its own and shares NB's code.
    unsigned an = x >= 234 && x < 265 && notch_fits();
    if (an || (x >= 265 && x < 310)) cw_an_zone(an);
    return an ? 27 : x >= 170 && x < 250 ? 26 : x >= 254 && x < 310 ? 27 : x >= 310 && x < 354 ? 28 : x >= 366 && x < 452 ? 25 : 0;
}
