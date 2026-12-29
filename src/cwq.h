/* CW QSO field recogniser for IC-705 (prototype). No libc, no heap, fixed state. */
#ifndef CWQ_H
#define CWQ_H
#include <stdint.h>
enum { CWQ_CALL = 12, CWQ_NAME = 12, CWQ_QTH = 24, CWQ_WORD = 15, CWQ_CANDS = 6 };
typedef struct {
    char call[CWQ_CALL+1], name[CWQ_NAME+1], qth[CWQ_QTH+1], rst[4], loc[7]; /* results, "" = not known; rst = received */
    char mycall[CWQ_CALL+1], myname[CWQ_NAME+1];           /* own call and name: never the other station's */
    char word[CWQ_WORD+1], prev[3][CWQ_WORD+1];
    struct { char c[CWQ_CALL+1]; uint8_t score, heard; } cand[CWQ_CANDS];
    uint8_t len, expect, name_hits, name_known, joined, join_add, changed, pieced, asked, fixed; /* fixed: the operator chose the call */
    int (*known_name)(const char *); /* optional dictionary from SD, may be 0 */
} Cwq;
void cwq_reset(Cwq *q);          /* new frequency / CLR: keeps mycall and dictionary */
void cwq_char(Cwq *q, char c);   /* every decoded character, ' ' ends a word */
void cwq_pick(Cwq *q, const char *call); /* the operator's choice: stays until cwq_reset */
enum { CWQ_FIXED_CALL = 1, CWQ_FIXED_NAME = 2, CWQ_FIXED_QTH = 4 };
void cwq_set(Cwq *q, int which, const char *s); /* name or place typed by the operator; "": the decoder's again */
int cwq_is_call(const char *s);
#endif
