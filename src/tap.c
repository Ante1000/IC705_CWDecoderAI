// TEST VERSION 6.8.8t3 only: the decoder, the tracker and the audio-fft may listen to the second stream the IF-DSP
// sends beside the WLAN audio ("WL2") instead of the recording audio ("REC1", after noise reduction). On the radio a
// station heard at a Hz stands in WL2 at 22700-a Hz (CW PITCH 700). Every other sample changes sign, which puts
// it at a+1300 Hz, the right way round. It is then moved back and filtered on the way:
// down by 2000 Hz into two channels, both low-passed, up again by 700 Hz, so that nothing folds onto the audio;
// then a band filter of 300 to 1200 Hz, because this stream is as wide as the receiver's intermediate frequency.
// The keys: a short touch of "-" changes the source. Integers only.
#include <stdint.h>
extern const uintptr_t cw_state_anchor;
enum { TAP_AT = 0x2de00, RING = 8, TAPS = 63, HISTORY_WL = 64 };                    // the place of the card file of received text, switched off
typedef struct {
    volatile uint8_t on, head, tail;
    uint8_t turn;
    int32_t low[2][2];                                  // two low passes for each channel
    int32_t c, s;                                       // 700 Hz at 8000 samples a second, 1 << 14
    int16_t ring[RING][6];
    int16_t past[HISTORY_WL];                           // for the band filter
    uint8_t at;
} Tap;
_Static_assert(TAP_AT+sizeof(Tap) <= 0x2e700, "before the clock correction");
#define tap ((Tap *)(cw_state_anchor+TAP_AT))

// 300 to 1200 Hz at 8000 samples a second: a windowed sinc of 63 taps, its first half and the middle (1 << 15).
static const int16_t band[TAPS/2+1] = {
    -45, -20, 9, 24, 10, -24, -42, 0, 108, 226, 262, 176, 34, -15, 130, 396, 542, 338, -204, -766, -938, -578, -42, 0, -911, -2513, -3781, -3507, -1159, 2568, 5989, 7373 };

static int filtered(Tap *t, int x) {
    const unsigned at = t->at++;
    t->past[at & (HISTORY_WL-1)] = x;
    int32_t sum = band[TAPS/2]*t->past[(at-TAPS/2) & (HISTORY_WL-1)] >> 2;
    for (unsigned k = 0; k < TAPS/2; ++k)
        sum += band[k]*((t->past[(at-k) & (HISTORY_WL-1)]+t->past[(at-(TAPS-1)+k) & (HISTORY_WL-1)]) >> 2);
    const int y = sum >> 13;
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}

static const int16_t wave[24] = {                       // cos, 2000 Hz at 48000 samples a second
    16384, 15826, 14189, 11585, 8192, 4240, 0, -4240, -8192, -11585, -14189, -15826,
    -16384, -15826, -14189, -11585, -8192, -4240, 0, 4240, 8192, 11585, 14189, 15826 };

void cw_wl_feed(const int32_t *block) {                 // interrupt: 36 frames in, 6 samples of audio out
    Tap *t = tap;
    if (!t->on) return;
    int16_t *out = t->ring[t->head & (RING-1)];
    unsigned p = 0;                                     // a block is one and a half turns of 2000 Hz
    if (t->head & 1) p = 12;
    for (unsigned n = 0; n < 6; ++n) {
        int32_t sum[2] = { 0, 0 };
        for (unsigned i = 0; i < 6; ++i) {
            const int x = i & 1 ? -(block[1] >> 16) : block[1] >> 16;   // second sample of the frame, mirrored
            block += 2;
            sum[0] += x*wave[p] >> 3;
            sum[1] -= x*wave[p >= 6 ? p-6 : p+18] >> 3;
            p = p == 23 ? 0 : p+1;
        }
        int v[2];
        for (unsigned side = 0; side < 2; ++side) {
            int32_t in = sum[side] >> 10;               // 16 times the sample, for the low passes
            for (unsigned k = 0; k < 2; ++k) in = t->low[side][k] += (in-t->low[side][k]) >> 1;
            v[side] = in >> 4;
        }
        if (!t->turn) t->c = 1 << 14, t->s = 0;         // 80 samples are seven turns: no drift
        const int y = (v[0]*t->c-v[1]*t->s) >> 14;
        out[n] = filtered(t, y > 32767 ? 32767 : y < -32767 ? -32767 : y);
        const int32_t c = (t->c*13970-t->s*8561+8192) >> 14;
        t->s = (t->s*13970+t->c*8561+8192) >> 14;
        t->c = c;
        t->turn = t->turn == 79 ? 0 : t->turn+1;
    }
    ++t->head;
}

// The six samples the decoder gets: Icom's own, or ours. Silence if WL2 does not arrive.
const int16_t *cw_wl_pick(const int16_t *block) {
    static const int16_t silence[6];
    Tap *t = tap;
    if (!t->on) return block;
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
