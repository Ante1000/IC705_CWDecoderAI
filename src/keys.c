// Front keys while a VFO is in use: MPAD = band up, SCAN = band down, CALL/DR = next of the three registers of this band.
// Held: MPAD and SCAN as Icom meant them, CALL = CW. Memory, DR and scanning keep the original keys entirely.
#include <stdint.h>
#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))
typedef unsigned (*Action)(void);
static unsigned key(unsigned original, unsigned pressed, unsigned held) {
    unsigned vfo = U8(0x203e84c0)>>3 & 1;
    if (((unsigned (*)(unsigned))0x20207e10)(vfo) != 2     // not a VFO: memory or call channel
        || ((unsigned (*)(unsigned))0x2020e308)(vfo)       // scanning: the key stops it
        || U8(0x203ebc2b+vfo)                              // DR
        || (U8(0x203809a1) & 0x30))                        // transmitting
        return ((Action)(uintptr_t)original)();
    ((void (*)(unsigned, unsigned, unsigned, unsigned))0x2007d4ec)(pressed, held, 0x7d, 0);
    return 1;
}
unsigned cw_band_up(void);
unsigned cw_band_down(void);
unsigned cw_band_register(void);
unsigned cw_call_held(void);
#define FN(f) (unsigned)(uintptr_t)(f)
unsigned cw_key_mpad(void) { return key(0x20084a00, FN(cw_band_up), 0x2008485c); }
unsigned cw_key_scan(void) { return key(0x200e8114, FN(cw_band_down), 0x200e7cf0); }
unsigned cw_key_call(void) { return key(0x20083f14, FN(cw_band_register), FN(cw_call_held)); }
