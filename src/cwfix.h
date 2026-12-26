/* Word and prefix lists of the IC-705 CW panel. No libc, no heap, no floats: all state is in Fix. */
#ifndef CWFIX_H
#define CWFIX_H
#include <stdint.h>
enum { FIX_OFF, FIX_SPACES, FIX_AI };
enum { /* word classes, one per [SECTION] of the list files */
    W_STRONG = 1, W_HAM = 2, W_ENGLISH = 4, W_NAME = 8, W_STOP = 16, W_JARGON = 32, W_WX = 64, W_RIG = 128, W_ANT = 256,
    P_NEVER = 512, P_RARE = 1024, P_OK = 2048, W_PLACE = 4096, W_CALL = 8192
};
enum { FIX_POOL = 40*1024, FIX_WORDS = 4600 };
typedef struct { const char *s; uint16_t n, at; } Str;
typedef struct {
    uint16_t used, words, lost, section;
    uint8_t len, comment, header;
    char word[20];
    uint16_t index[FIX_WORDS];
    char pool[FIX_POOL];
} Fix;
void fix_init(Fix *f);                                      /* empty dictionary */
void fix_feed(Fix *f, const char *text, unsigned n);        /* contents of a list file, any pieces */
void fix_add(Fix *f, const char *w, unsigned section);
void fix_builtin(Fix *f);                                   /* a few basic abbreviations, for a radio without the card */
unsigned fix_word(const Fix *f, const char *w);             /* classes of a word */
int fix_is_call(const Fix *f, const char *w);
int fix_prefix(const Fix *f, const char *w);                /* 0 normal, 1 never on the air, 2 rare */
#endif
