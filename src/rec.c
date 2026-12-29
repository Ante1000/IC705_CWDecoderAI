// TEST VERSION 6.8.8t5 only: what the IF-DSP sends to the processor, written to the card as it arrives.
// Three serial inputs, two 32-bit samples in each frame: 0 recording audio (the decoder's), 1 WLAN audio or IF,
// 2 the input of the RTTY and RF scopes. A short touch of "-" records 2 pieces of each into IC-705\TAP_hhmmss.BIN.
// A piece: "TAP1", input, number, frames (four words of 32 bits), then the frames. No decoding meanwhile: the
// samples lie where the audio queue lies.
#include <stdint.h>
extern const uintptr_t cw_state_anchor;
enum { REC_AT = 0x2de00, BUFFER_AT = 0x23a00, FRAMES = 3072, PIECES = 2, INPUTS = 3, NONE = 255 };
enum { IDLE, ASKED, TAKING };
typedef struct {
    volatile uint8_t state, input, failed;
    uint8_t next, piece;
    volatile uint16_t n;                                // frames in the buffer
    uint32_t since;
    int fd;
    char path[32];
    uint32_t head[4];
} Rec;
_Static_assert(REC_AT+sizeof(Rec) <= 0x2e700, "before the clock correction");
#define rec ((Rec *)(cw_state_anchor+REC_AT))
#define buffer ((int32_t *)(cw_state_anchor+BUFFER_AT))
#define now() (*(volatile uint32_t *)0x20381e08)

void cw_rec_feed(const int32_t *block, unsigned input) {          // interrupt: copy a block of 36 frames
    Rec *r = rec;
    if (r->state != TAKING || r->input != input) return;
    const unsigned n = r->n;
    if (n+36 > FRAMES) return;
    for (unsigned i = 0; i < 72; ++i) buffer[2*n+i] = block[i];
    r->n = n+36;
}

unsigned cw_rec_busy(void) { return rec->state == TAKING || rec->state == ASKED; }
const char *cw_rec_label(void) { return cw_rec_busy() ? "REC" : rec->failed == 1 ? "ERR" : "TAP"; }
void cw_rec_start(void) {
    Rec *r = rec;
    if (cw_rec_busy()) return;
    r->failed = 0;
    r->state = ASKED;
}

static int put_card(Rec *r, const void *data, unsigned size) {
    const char *from = data;
    while (size) {
        unsigned part = size > 512 ? 512 : size, got = 0;
        if (((int (*)(int, const void *, unsigned, unsigned *))0x2023fffc)(r->fd, from, part, &got) || got != part) return 0;
        from += part, size -= part;
    }
    return 1;
}

static void take(Rec *r) {
    r->since = now();
    r->n = 0;
    r->input = r->next;                                 // last: the interrupt copies from here on
}

// Decoder thread. 1: the key's label has changed.
unsigned cw_rec_run(void) {
    Rec *r = rec;
    if (r->state == ASKED) {
        char *p = r->path;
        for (const char *s = "C:\\IC-705\\TAP_"; *s;) *p++ = *s++;
        for (unsigned i = 4; i < 7; ++i) {              // the radio's clock, in BCD
            const unsigned b = *(volatile uint8_t *)(0x2038079a+i);
            *p++ = '0'+(b>>4 & 15); *p++ = '0'+(b & 15);
        }
        for (const char *s = ".BIN"; (*p++ = *s++);) {}
        if (*(volatile uint8_t *)0x20380172-3u >= 2
            || ((int (*)(const char *, unsigned, int *))0x2023ffac)(r->path, 0x201, &r->fd)) {
            r->failed = 1, r->state = IDLE;
            return 1;
        }
        r->next = r->piece = 0;
        r->input = NONE;
        r->state = TAKING;
        take(r);
        return 1;
    }
    if (r->state != TAKING || (r->n+36 <= FRAMES && now()-r->since < 1500)) return 0;
    r->input = NONE;
    r->head[0] = 0x31504154;                            // "TAP1"
    r->head[1] = r->next, r->head[2] = r->piece, r->head[3] = r->n;
    const int ok = put_card(r, r->head, 16) && put_card(r, buffer, r->n*8u);
    if (++r->piece == PIECES) r->piece = 0, ++r->next;
    if (ok && r->next < INPUTS) {
        take(r);
        return 0;
    }
    ((int (*)(int))0x2023ffc8)(r->fd);
    r->failed = !ok;
    r->state = IDLE;
    return 1;
}
