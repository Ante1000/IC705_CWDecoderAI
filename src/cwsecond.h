/* Second detection of received Morse: the tone is kept for 15 s as complex 5 ms samples and its marks are found again,
   eight seconds at a time, with a window matched to the speed and a threshold that follows fading.
   No libc, no heap, no floats. */
#ifndef CWSECOND_H
#define CWSECOND_H
#include <stdint.h>
enum { SEC_RING = 3072, SEC_PART = 1600, SEC_SIDE = 400, SEC_SPAN = SEC_PART+2*SEC_SIDE+40, SEC_EDGES = 700, SEC_BINS = 384,
       SEC_GRID = SEC_SPAN/20+2, SEC_FIT = 8847, SEC_FIT_NORMAL = 7500, SEC_FIT_HIGH = 6900, SEC_JUMP = 40, SEC_NEAR = 120, SEC_WORD = 10 };      /* SEC_WORD: edges a word needs to be judged */
typedef struct {                            /* only while a piece is read: lies in memory of the next step */
    uint16_t edge[SEC_EDGES+2];             /* starts and ends of the marks, from the begin of the piece */
    int16_t work[SEC_SPAN][2];
    uint16_t level[SEC_SPAN], hi[SEC_GRID], lo[SEC_GRID], bin[2][SEC_BINS];
} SecWork;
typedef struct { uint32_t phase, step; uint16_t hz; } Mixer;
typedef struct {
    int16_t iq[SEC_RING][2];
    uint32_t now, start;                    /* 5 ms steps: next sample; the oldest that belongs to this station */
    Mixer mix;
    uint16_t at;                            /* of now in iq[] */
    uint8_t tone;                           /* 1..15: where load() found the tone the last time it read something; 0: not known */
    uint16_t dot, fit, edges;               /* dot: 1/16 sample (5 ms); fit: how badly the marks fit their rhythm, 1/65536 */
} Second;
int16_t *sec_at(Second *s, uint32_t t);                /* the sample of a time still kept */
void sec_reset(Second *s);
void sec_turn(Second *s, uint32_t from, uint32_t to, int d);       /* what is kept of from..to: to a pitch d Hz higher, as at to */
void sec_tune(Second *s, unsigned hz);                 /* a small step keeps what was received */
void sec_mix(Mixer *m, const int16_t *pcm, int16_t (*out)[2]);   /* 80 samples at 8 kHz -> 2 */
void sec_feed(Second *s, const int16_t *pcm);
unsigned sec_read(Second *s, SecWork *t, uint32_t from, uint32_t to, unsigned fixed, unsigned hint, unsigned low, unsigned high, unsigned fit, unsigned drop, unsigned rescue);  /* number of edges; 0: no Morse there */
#endif
