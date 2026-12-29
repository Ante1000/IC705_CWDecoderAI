// The decoder, the tracker and the audio-fft listen to the receiver's intermediate frequency (IF), not to the audio.
// The IF-DSP sends it beside the WLAN audio, as the second sample of each frame: 48000 samples a second, the dial
// frequency at 12000 Hz, before the DSP filter, noise reduction, notch and blanker, whatever "WLAN AF/IF Output" says.
// Measured on the radio: a station heard at CW PITCH-d Hz (CW, side LSB) stands at 12000+d Hz. Demodulated here, with
// a band of 250 to 1250 Hz of our own: down by 12000 Hz (a quarter of the sample rate), to 8000 samples a second, down
// to the middle of the band as two channels, one low pass each, and up again. In Narrow the middle is the CW PITCH and
// three running means make the band about 200 Hz. Icom's audio blocks still arrive and set the pace. Integers.
#include <stdint.h>
#ifndef RADIO8
#define RADIO8(a) (*(volatile uint8_t *)(a))
#endif
extern const uintptr_t cw_state_anchor;
enum { TAP_AT = 0x2de00, RING = 8, TAPS1 = 36, TAPS2 = 95, HISTORY = 128, MIDDLE = 750,
       BOX = 29 };  // TAP_AT: the place of the card file of received text, switched off. BOX: samples of one running mean
typedef struct {
    volatile uint8_t head, tail, narrow;
    uint8_t at, pos;
    uint32_t down, up;                                  // phases, 2^32 a turn
    int16_t first[2][2*TAPS1];                          // the last block and this one, after the quarter turns
    int16_t second[2][HISTORY];
    int16_t box[3][2][BOX];                            // Narrow: what the running means hold, and their sums
    int32_t sum[3][2];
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
    if (!cw_radio(&lsb)) return;
    unsigned pitch = RADIO8(0x203eb127) | RADIO8(0x203eb128) << 8;
    if (pitch-300 > 600) pitch = 600;
    const unsigned narrow = t->narrow;
    const int middle = narrow ? (int)pitch : MIDDLE;                    // of the band, as heard
    const int centre = lsb ? (int)pitch-middle : middle-(int)pitch;     // the same from the dial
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
        int half[2] = { low[0] >> 14, low[1] >> 14 };
        if (narrow) {
            for (unsigned side = 0; side < 2; ++side) {
                int v = clamp(half[side]);
                for (unsigned s = 0; s < 3; ++s) {
                    t->sum[s][side] += v-t->box[s][side][t->pos];
                    t->box[s][side][t->pos] = v;
                    v = t->sum[s][side]*(32768/BOX) >> 15;
                }
                half[side] = v;
            }
            if (++t->pos >= BOX) t->pos = 0;
        }
        const unsigned b = t->up >> 24;
        t->up += middle*536871u;
        const int re = half[0], im = lsb ? half[1] : -half[1];
        out[n] = clamp((re*cw_if_sine[(b+64) & 255]+im*cw_if_sine[b]) >> 13);       // twice: the other half went with the image
    }
    ++t->head;
}

// The six samples the decoder gets: of the IF in CW and CW-R, Icom's own block otherwise. Silence if the IF does not arrive.
const int16_t *cw_wl_pick(const int16_t *block, unsigned narrow) {
    static const int16_t silence[6];
    Tap *t = tap;
    unsigned lsb;
    t->narrow = narrow;
    if (!cw_radio(&lsb)) return block;
    unsigned waiting = (uint8_t)(t->head-t->tail);
    if (!waiting) return silence;
    if (waiting >= RING) t->tail = t->head-2;           // the two run from one clock: only after a stall
    return t->ring[t->tail++ & (RING-1)];
}
