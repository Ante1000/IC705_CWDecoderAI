/* Second reading of received Morse: the length of every mark and gap is weighed together with the word lists
   and the form of call signs, reports and locators. No libc, no heap, no floats. */
#ifndef CWLM_H
#define CWLM_H
#include "cwfix.h"
enum { LM_MARKS = 176, LM_HYPS = 10, LM_CALLS = 10, LM_OUT = 260, LM_TOKENS = 90, LM_TODO = 256 };
enum { LM_TWICE = 4*16 };    /* extra_cost of a call or name that has been read twice */
typedef struct { uint8_t mark, gap, dot; char ch; } Beat;   /* 10 ms ticks; ch: decoder's character that begins here, or 0 */
/* 0: between words; then what the letters so far may be: a word, a call sign, a number, a locator */
enum { S_WORD = 1, S_K1, S_K2, S_K3, S_K4, S_S1, S_S2, S_S3, S_S4, S_SL, S_SX, S_N1, S_N2, S_NU, S_L1, S_L2, S_L3, S_L4, S_L5, S_L6, STATES };
typedef struct { uint16_t cost; uint8_t from, state; char ch; uint8_t end; } Cell;  /* word cells: ch 1 and word in end/.. */
typedef struct { uint16_t cost; uint8_t next, end; char ch; uint8_t pad; } Hyp;
typedef struct {
    const Fix *f;
    int16_t bias;                                           /* marks look longer and gaps shorter by this, 1/16 tick */
    uint16_t dash;                                          /* 1/16 dot */
    uint16_t letter, blank;                                 /* this operator's gaps, 1/16 dot */
    uint8_t n, hand, rest;                    /* hand, rest: how unsteady marks and gaps are, 1/32 octave */
    char extra[LM_CALLS][13];                               /* call signs, names already known here */
    uint16_t extra_cost[LM_CALLS];
    uint8_t extra_kept[LM_CALLS];     /* from text already finished: calls of the text still being read may be halves */
    Beat beat[LM_MARKS];
    uint16_t unit[LM_MARKS+1];                              /* 1/16 tick per dot */
    Hyp hyp[LM_MARKS][LM_HYPS];
    uint8_t hyps[LM_MARKS];
    struct { uint16_t lo, hi, cost; uint8_t pos, depth; } todo[LM_TODO];   /* searches in progress: the radio's stack is small */
    uint16_t free[LM_MARKS+1];
    Cell cell[LM_MARKS+1][STATES];
    uint16_t word[LM_MARKS+1];                              /* pool offset of the word that ends here; 0: spelled */
    char out[LM_OUT];
    uint16_t outs, tokens;
    struct { uint8_t at, len, mark; uint16_t word; } token[LM_TOKENS];
} Lm;
void lm_words(Lm *m, const Fix *f);                         /* after the lists are read */
void lm_reset(Lm *m);                                       /* another station */
unsigned lm_read(Lm *m, int spaces_only); /* 1: keep the letters; 2: no word lists either */        /* beat[0..n) -> out */
void lm_mine(Lm *m, const char *call);
void lm_keep(Lm *m, unsigned tokens);
int lm_plain(const Lm *m, unsigned from, unsigned to, const char *s, unsigned len);     /* do the marks carry s? */
unsigned lm_div(unsigned a, unsigned b);                    /* rounded down; by 0: 0 */
unsigned lm_trim(Lm *m, unsigned t, unsigned *beats);
#endif
