// RF GAIN on Icom's main screen and in the S-meter; the touch of the spectrum.
#include <stdint.h>

#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))
#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
enum { SCOPE_ZOOM = 0 };                    // 1: Icom's magnifying window opens first, as in the original

// As Icom's pop-up shows it. 100 also where the radio does not use the setting (DV).
static unsigned percent(void) {
    if (!((unsigned (*)(unsigned))0x200946f0)(0)) return 100;
    unsigned v = U8(0x203eb11a)*100, p = 0;
    while (v >= 255) v -= 255, ++p;
    return p+(2*v >= 255);
}

// The label between NR and AGC: Icom's own (EMR ...), else the RF gain below 100 %.
unsigned cw_gain_state(unsigned icom) {
    unsigned p;
    return icom || (p = percent()) >= 100 ? icom : 0x80 | p;
}
// sp: of Icom's drawing function; [15] the label's place. big: its larger text size
void cw_gain_label(const uint32_t *sp, unsigned state, unsigned big) {
    char text[4];
    unsigned p = state & 0x7f, n = 0, theme = U8(0x204bab61);
    int16_t at[2] = {0, big ? 11 : 10};
    if (p >= 10) { for (text[0] = '0'; p >= 10; p -= 10) ++text[0]; n = 1; }
    text[n++] = '0'+p; text[n++] = '%';
    ((void (*)(unsigned, uint32_t, const char *, unsigned, unsigned, unsigned, unsigned, const int16_t *, unsigned, unsigned))0x2014277c)
        (theme == 2 ? 15 : theme == 1 ? 13 : 11, sp[15], text, n, 0, big ? 14 : 13, 0x17, at, 0, 0);    // 0x17: the orange of RFG
}

// The S-meter with the RF gain turned down. Measured on the radio: S9 at 100 % is S1 at 50 %, S9+20 dB is S1 at 30 %.
// raw: 17293 is full scale; S9 at 8138 (54 dB above S0), S9+60 at 16344.
enum { RAW_FULL = 17293, RAW_S9 = 8138, LOW_DB = 2411, HIGH_DB = 2188, KNEE = 452 };    // raw per dB, in 1/16; half of S1
unsigned cw_meter(unsigned raw) {
    unsigned p = percent();
    if (p >= 100 || !raw) return raw;
    unsigned lost = 100-p, db = lost <= 50 ? lost*246 : 50*246+(lost-50)*256;           // 1/256 dB
    if (raw < KNEE) db = db*(raw*145 >> 8) >> 8;            // nothing received stays nothing, and noise does not jump
    unsigned to = raw, room = raw < RAW_S9 ? RAW_S9-raw : 0, need = db*(LOW_DB/16) >> 8;
    if (room >= need) to += need;
    else {
        to += room;
        to += (need-room)*(HIGH_DB*256/LOW_DB) >> 8;
    }
    return to > RAW_FULL ? RAW_FULL : to;
}

// The spectrum was touched: tune there at once.
// Icom's function gets the whole width in place of the window: x, centre, half of the span, 0. Round values, finer than a finger.
unsigned cw_scope_place(unsigned x) {
    unsigned half = U32(0x203ff014), step = half < 50000 ? 10 : half < 500000 ? 100 : 1000, up = 0, f, rest;
    f = ((unsigned (*)(unsigned, unsigned, unsigned, unsigned))0x20108c10)(x, U32(0x203ff020), half, 0);
    for (rest = f; rest >= 1000000; ) rest -= 1000000;
    for (; rest >= 10000; ) rest -= 10000;
    while (rest >= step) rest -= step;
    up = 2*rest >= step ? step-rest : 0;
    return up ? f+up : f-rest;
}
unsigned cw_scope_touch(void) {
    if (SCOPE_ZOOM) return ((unsigned (*)(void))0x20088d68)();
    if (!((unsigned (*)(unsigned))0x20108cc0)(0)) return 2 | 0x40;          // sending, locked ...: Icom's error beep
    U8(0x2038042d) = 0;
    return (((unsigned (*)(void))0x20108d58)() ? 2 : 3) | 0x40;
}
