// The TX frame and RIT on Icom's main screen.
#include <stdint.h>

enum { TX_W = 40, TX_H = 19, TX_BYTES = TX_W*TX_H*4, MARK_AT = 0x27a00 };  // MARK_AT: in the panel's state, STATE_SIZE in bridge.s
extern const uintptr_t cw_state_anchor;

// In place of Icom's image look-up: the TX frame at 60 % brightness while the radio is not sending.
// 3: red outline, 6: dotted outline, 7: orange outline; 4 and 8, the filled ones, mean transmitting.
void cw_image(unsigned image, const uint8_t **pixels, uint32_t *rows, uint32_t *columns, uint32_t *stride) {
    ((void (*)(unsigned, const uint8_t **, uint32_t *, uint32_t *, uint32_t *))0x201454d4)(image, pixels, rows, columns, stride);
    if (!cw_state_anchor || (image != 3 && image != 6 && image != 7)) return;
    uint8_t *dim = (uint8_t *)((cw_state_anchor+MARK_AT+31) & ~(uintptr_t)31);
    if (*stride**rows != TX_BYTES && *stride**columns != TX_BYTES) return;
    const uint8_t *from = *pixels;
    for (unsigned i = 0; i < TX_BYTES; ++i) dim[i] = (i & 3) == 3 ? from[i] : from[i]*154u >> 8;  // the fourth byte is opacity
    for (uintptr_t line = (uintptr_t)dim; line < (uintptr_t)dim+TX_BYTES; line += 32)
        __asm__ volatile ("mcr p15, 0, %0, c7, c10, 1" :: "r"(line) : "memory");
    __asm__ volatile ("dsb sy" ::: "memory");
    *pixels = dim;
}
