// The RX frame and RIT on Icom's main screen.
#include <stdint.h>

enum { TX_W = 40, TX_H = 19, TX_BYTES = TX_W*TX_H*4, MARK_AT = 0x2aa00 };  // MARK_AT: in the panel's state, STATE_SIZE in bridge.s
extern const uintptr_t cw_state_anchor;

// An R as wide and heavy as the T of Icom's icon: 16 x 13 pixels, 4 bits of opacity each.
static const uint8_t letter_r[13][8] = {
    {0x6a, 0xaa, 0xaa, 0x99, 0x99, 0x71, 0x00, 0x00},
    {0x9f, 0xff, 0xff, 0xff, 0xff, 0xff, 0x30, 0x00},
    {0x9f, 0xfe, 0x00, 0x01, 0x2c, 0xff, 0xe0, 0x00},
    {0x9f, 0xfe, 0x00, 0x00, 0x04, 0xff, 0xf3, 0x00},
    {0x9f, 0xfe, 0x00, 0x00, 0x04, 0xff, 0xf3, 0x00},
    {0x9f, 0xfe, 0x00, 0x00, 0x07, 0xff, 0xf1, 0x00},
    {0x9f, 0xff, 0xaa, 0x99, 0xbf, 0xff, 0x80, 0x00},
    {0x9f, 0xff, 0xff, 0xff, 0xff, 0xe8, 0x00, 0x00},
    {0x9f, 0xff, 0x11, 0xcf, 0xff, 0x30, 0x00, 0x00},
    {0x9f, 0xfe, 0x00, 0x1e, 0xff, 0xe2, 0x00, 0x00},
    {0x9f, 0xfe, 0x00, 0x03, 0xff, 0xfd, 0x10, 0x00},
    {0x9f, 0xfe, 0x00, 0x00, 0x5f, 0xff, 0xc0, 0x00},
    {0x9f, 0xfe, 0x00, 0x00, 0x07, 0xff, 0xfb, 0x00}
};

// In place of Icom's image look-up: a green RX in a green frame while the radio is not sending.
// 3: red outline, 6: dotted outline (no transmission here); 4 and 8, the filled ones, mean transmitting; 7 is orange.
void cw_image(unsigned image, const uint8_t **pixels, uint32_t *rows, uint32_t *columns, uint32_t *stride) {
    ((void (*)(unsigned, const uint8_t **, uint32_t *, uint32_t *, uint32_t *))0x201454d4)(image, pixels, rows, columns, stride);
    if (!cw_state_anchor || (image != 3 && image != 6)) return;
    uint8_t *to = (uint8_t *)((cw_state_anchor+MARK_AT+31) & ~(uintptr_t)31);
    if (*stride**rows != TX_BYTES && *stride**columns != TX_BYTES) return;
    const uint8_t *from = *pixels;
    // While receiving with the squelch closed (bit 7 of the box's state): the same picture, the green at 40 %.
    const unsigned dim = *(volatile uint8_t *)0x204bab84 & 0x80;
    for (unsigned y = 0; y < TX_H; ++y)
        for (unsigned x = 0; x < TX_W; ++x) {
            uint8_t *p = to+(y*TX_W+x)*4;
            unsigned a = from[(y*TX_W+x)*4+3], pair;
            if (x-4 < 16 && y-3 < 13) {
                pair = letter_r[y-3][(x-4)>>1];
                a = (x & 1 ? pair & 15 : pair >> 4)*17;
            } else if (x == 3 && y-3 < 13) a = 0;       // the T began here
            p[0] = dim ? 0x13 : 0x30; p[1] = dim ? 0x58 : 0xdc; p[2] = dim ? 0x06 : 0x10; p[3] = a;    // blue, green, red, opacity
        }
    for (uintptr_t line = (uintptr_t)to; line < (uintptr_t)to+TX_BYTES; line += 32)
        __asm__ volatile ("mcr p15, 0, %0, c7, c10, 1" :: "r"(line) : "memory");
    __asm__ volatile ("dsb sy" ::: "memory");
    *pixels = to;
}
