// Front keys while a VFO is in use: MPAD = band up, SCAN = band down, CALL/DR = next of the three registers of this band.
// Held: MPAD and SCAN as Icom meant them, CALL = CW. Memory, DR and scanning keep the original keys entirely.
#include <stdint.h>
#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))
typedef unsigned (*Action)(void);
static unsigned key(unsigned original, unsigned pressed, unsigned held) {
    unsigned vfo = U8(0x203e84c0)>>3 & 1;
    if (((unsigned (*)(unsigned))0x20207e10)(vfo) != 2     // not a VFO: memory or call channel
        || ((unsigned (*)(unsigned))0x2020e308)(vfo)       // scanning: the key stops it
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
#define FN(f) (unsigned)(uintptr_t)(f)
unsigned cw_key_mpad(void) { return key(0x20084a00, FN(cw_band_up), 0x2008485c); }
unsigned cw_key_scan(void) { return key(0x200e8114, FN(cw_band_down), 0x200e7cf0); }
unsigned cw_key_call(void) { return key(0x20083f14, FN(cw_band_register), FN(cw_call_held)); }

// MULTI held. Icom: with RIT or dTX it clears the offset, with a function assigned to the knob it takes it back.
// Otherwise nothing was left to do: now the knob gets the NR level, until it is held again.
const char cw_nr_level[] = "NR Level";          // the sign at the top right, in the place of Icom's "NR LEV"
unsigned cw_knob_held(void) {
    unsigned side = U8(0x203e84c0)>>3 & 1;
    if (!U8(0x203e8503) && !((unsigned (*)(unsigned))0x2002ee0c)(side) && !((unsigned (*)(unsigned))0x2002e8e0)(side)) {
        U8(0x203e8504) = 9;                     // Icom's number of the NR level among the knob's functions
        U8(0x203e8503) = 1;
        U8(0x203806f7) |= 0x40;                 // the screen is to be updated
        return 1;
    }
    return ((Action)(uintptr_t)0x2008313c)();
}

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

// Touch codes 25 to 28 are used by nothing else; the build gives them Icom's own keys AGC, P.AMP/ATT, NB and NR.
unsigned cw_home_zone(unsigned x, unsigned y) {
    unsigned (*icom)(unsigned, unsigned) = (unsigned (*)(unsigned, unsigned))0x20107c08;
    unsigned zone = icom(x, y);
    if (zone || y < 6 || y > 47 || icom(300, 25)) return zone;      // with the wide spectrum the frequency stands there
    if (y < 16 && x >= 366) return 0;                               // the clock is above AGC
    return x >= 170 && x < 250 ? 26 : x >= 254 && x < 302 ? 27 : x >= 304 && x < 354 ? 28 : x >= 366 && x < 452 ? 25 : 0;
}
