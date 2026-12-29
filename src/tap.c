// TEST VERSION 6.8.8t6 only: the decoder, the tracker and the audio-fft may listen to the receiver's intermediate
// frequency ("IF") instead of the recording audio ("AF"). The IF-DSP sends it beside the WLAN audio, as the second
// sample of each frame: 48000 samples a second, the dial frequency at 12000 Hz, before the DSP filter, noise
// reduction, notch and blanker, whatever "WLAN AF/IF Output" says. Measured on the radio: a station heard at
// CW PITCH-d Hz (CW, side LSB) stands at 12000+d Hz. Demodulated here, with a band of 250 to 1250 Hz of our own:
// down by 12000 Hz (a quarter of the sample rate), to 8000 samples a second, down to the middle of the band as two
// channels, one low pass each, up by 750 Hz. A short touch of "-" changes the source. CW and CW-R only. Integers.
#include <stdint.h>
#ifndef RADIO8
#define RADIO8(a) (*(volatile uint8_t *)(a))
#endif
extern const uintptr_t cw_state_anchor;
enum { TAP_AT = 0x2de00, RING = 8, TAPS1 = 36, TAPS2 = 95, HISTORY = 128, MIDDLE = 750 };  // the place of the card file of received text, switched off
typedef struct {
    volatile uint8_t on, head, tail;
    uint8_t at;
    uint32_t down, up;                                  // phases, 2^32 a turn
    int16_t first[2][2*TAPS1];                          // the last block and this one, after the quarter turns
    int16_t second[2][HISTORY];
    int16_t ring[RING][6];
} Tap;
_Static_assert(TAP_AT+sizeof(Tap) <= 0x2e700, "before the clock correction");
#define tap ((Tap *)(cw_state_anchor+TAP_AT))

// The tables lie in tapdata.c, in the room of Icom's keyer.
extern const int16_t cw_if_first[TAPS1], cw_if_second[TAPS2], cw_if_sine[256];

static int clamp(int y) { return y > 32767 ? 32767 : y < -32767 ? -32767 : y; }

static int cw_radio(unsigned *lsb) {                    // is it CW or CW-R, and is a station above the dial heard lower?
    const unsigned mode = RADIO8(0x203e2128) >> 4;      // 2: CW, 3: CW-R
    *lsb = (mode == 2) == !RADIO8(0x203eaab0);          // SET > CW Normal Side
    return mode >> 1 == 1;
}

void cw_wl_feed(const int32_t *block) {                 // interrupt: 36 frames in, 6 samples of audio out
    Tap *t = tap;
    unsigned lsb;
    if (!t->on || !cw_radio(&lsb)) return;
    unsigned pitch = RADIO8(0x203eb127) | RADIO8(0x203eb128) << 8;
    if (pitch-300 > 600) pitch = 600;
    const int centre = lsb ? (int)pitch-MIDDLE : MIDDLE-(int)pitch;     // of the band, from the dial
    for (unsigned i = 0; i < TAPS1; ++i) {              // 36 samples are nine turns of 12000 Hz
        const int x = block[2*i+1] >> 16;
        const int re = i & 1 ? 0 : i & 2 ? -x : x, im = !(i & 1) ? 0 : i & 2 ? x : -x;
        t->first[0][i] = t->first[0][i+TAPS1], t->first[1][i] = t->first[1][i+TAPS1];
        t->first[0][i+TAPS1] = clamp(re), t->first[1][i+TAPS1] = clamp(im);
    }
    int16_t *out = t->ring[t->head & (RING-1)];
    for (unsigned n = 0; n < 6; ++n) {
        int32_t sum[2] = { 0, 0 };
        for (unsigned k = 0; k < TAPS1; ++k)
            for (unsigned side = 0; side < 2; ++side)
                sum[side] += cw_if_first[k]*t->first[side][TAPS1+6*n+5-k];
        const int i0 = sum[0] >> 15, q0 = sum[1] >> 15;
        const unsigned a = t->down >> 24;
        const int c = cw_if_sine[(a+64) & 255], s = cw_if_sine[a];
        t->down += (uint32_t)(centre*536871);           // 2^32/8000
        const unsigned at = t->at++ & (HISTORY-1);
        t->second[0][at] = clamp((i0*c+q0*s) >> 14);
        t->second[1][at] = clamp((q0*c-i0*s) >> 14);
        int32_t low[2] = { 0, 0 };
        for (unsigned k = 0; k < TAPS2; ++k)
            for (unsigned side = 0; side < 2; ++side)
                low[side] += cw_if_second[k]*t->second[side][(at-k) & (HISTORY-1)];
        const unsigned b = t->up >> 24;
        t->up += MIDDLE*536871u;
        const int re = low[0] >> 14, im = lsb ? low[1] >> 14 : -(low[1] >> 14);
        out[n] = clamp((re*cw_if_sine[(b+64) & 255]+im*cw_if_sine[b]) >> 13);       // twice: the other half went with the image
    }
    ++t->head;
}

// The six samples the decoder gets: Icom's own, or ours. Silence if the IF does not arrive.
const int16_t *cw_wl_pick(const int16_t *block) {
    static const int16_t silence[6];
    Tap *t = tap;
    unsigned lsb;
    if (!t->on || !cw_radio(&lsb)) return block;
    unsigned waiting = (uint8_t)(t->head-t->tail);
    if (!waiting) return silence;
    if (waiting >= RING) t->tail = t->head-2;           // the two run from one clock: only after a stall
    return t->ring[t->tail++ & (RING-1)];
}

unsigned cw_wl_on(void) { return tap->on == 1; }
void cw_wl_toggle(void) {
    Tap *t = tap;
    t->on = t->on != 1;
    t->tail = t->head;
}
