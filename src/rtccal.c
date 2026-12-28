#include "rtccal.h"
#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))
#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern const uintptr_t cw_state_anchor;
#define rtc ((RtcCal *)(cw_state_anchor+RTC_AT))
#define TICK U32(0x20381e08)

enum { CHIP_ID = 0x21, CHIP_OFFSET = 0x30,      // user RAM (Icom uses 0x20 only); digital offset
       AGE_LEAST = 48*60, AGE_MOST = 60*24*60,  // minutes to the reference
       DRIFT_LEAST = 1000, OFF_MOST = 60000,    // ms
       PPM_MOST = 500, STEPS_MOST = 8,          // tenths of ppm: more is not the crystal; steps of 3.05 ppm at a time
       AFTER_LEAST = 1500 };                    // ms: the clock shows the new time by then

// Icom's own transfers to the clock chip.
static void chip_write(unsigned reg, uint8_t *b, unsigned n) { ((void (*)(unsigned, uint8_t *, unsigned))0x200e39f8)(reg, b, n); }
static void chip_read(unsigned reg, uint8_t *b, unsigned n) { ((void (*)(unsigned, uint8_t *, unsigned))0x200e3b84)(reg, b, n); }

static unsigned over(unsigned a, unsigned b) {
    unsigned q = 0;
    if (!b || !a) return 0;
    for (int k = __builtin_clz(b)-__builtin_clz(a); k >= 0; k--) if (a >> k >= b) a -= b << k, q |= 1u << k;
    return q;
}
static uint32_t days(unsigned y, unsigned m, unsigned d) {      // since 2000
    static const uint16_t before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (m-1 > 11) m = 1;
    return y*365+((y+3)>>2)+before[m-1]+d+(m > 2 && !(y & 3));
}
#define DEC(v) (((v)>>4)*10u+((v)&15))
uint32_t rtc_minutes(const uint8_t b[7]) {
    return (days(DEC(b[0]), DEC(b[1] & 0x1f), DEC(b[2] & 0x3f))*24+DEC(b[4] & 0x3f))*60+DEC(b[5] & 0x7f);
}
static void clock_read(uint8_t to[7]) {
    do for (unsigned i = 0; i < 7; ++i) to[i] = U8(0x2038079a+i);
    while (to[6] != U8(0x2038079a+6));
}

// GPS less the clock: both are year, month, day, hour, minute and the milliseconds of the minute.
void cw_gps_compare(const uint8_t *t) {
    if (!cw_state_anchor) return;
    RtcCal *c = rtc;
    const uint8_t *r = t+10;
    int d = (int)days(t[0], t[1], t[2])-(int)days(r[0], r[1], r[2]);
    int off = 0x7fffffff;
    if (d >= -1 && d <= 1)
        off = d*86400000+((t[3]-r[3])*60+(t[4]-r[4]))*60000+*(const uint16_t *)(t+6)-*(const uint16_t *)(r+6);
    c->off = off;
    if (c->state == 1 && TICK-c->set_at >= AFTER_LEAST) {
        c->after = off;
        c->state = 2;
    }
}
static int usable(int ms) { return ms > -OFF_MOST && ms < OFF_MOST; }

// A record joins the chain, or begins a new one.
static void chain_add(RtcCal *c, uint32_t min, int before, int after, unsigned id, int reg) {
    if (id != c->id || reg != c->reg || !usable(before) || !usable(after)) {
        c->ref_min = 0;
        c->id = id;
        c->reg = reg;
    } else if (c->ref_min) c->sum += before-after;
    if ((!c->ref_min || c->now_min-c->ref_min > AGE_MOST) && c->now_min-min <= AGE_MOST && usable(after)) {
        c->ref_min = min;
        c->ref_after = after;
        c->sum = 0;
    }
}

// Right after Icom has written the clock, on its thread: the drift since the reference, and the chip's correction.
void rtc_written(void) {
    RtcCal *c = rtc;
    uint32_t tick = TICK;
    if (c->state != 1) {
        uint8_t mark[2], r;
        chip_read(CHIP_ID, mark, 2);
        chip_read(CHIP_OFFSET, &r, 1);
        int reg = r & 0x80 ? (int)((r & 0x7f)^0x40)-0x40 : 0;
        unsigned id = mark[0];
        clock_read(c->when);
        c->now_min = rtc_minutes(c->when);
        c->ppm = 0;
        if (!id || mark[1] != (uint8_t)~id) {       // the chain is broken
            id = (c->now_min << 1 | 1) & 0xff;      // from the time: the file may not have been read
            if (id == c->id) id ^= 2;
            mark[0] = id;
            mark[1] = ~id;
            chip_write(CHIP_ID, mark, 2);
        } else if (id == c->id && reg == c->reg && c->ref_min && usable(c->off)) {
            uint32_t age = c->now_min-c->ref_min;
            int drift = c->off-c->ref_after+c->sum;             // ms: positive, the clock is slow
            unsigned much = drift < 0 ? -drift : drift;
            if (age >= AGE_LEAST && age <= AGE_MOST && much > DRIFT_LEAST && much < 1u << 22) {
                unsigned ppm = over(much*500, age*3);           // tenths
                if (ppm <= PPM_MOST) {
                    unsigned steps = over(ppm*2+30, 61);
                    if (steps > STEPS_MOST) steps = STEPS_MOST;
                    int to = drift < 0 ? reg-(int)steps : reg+(int)steps;
                    to = to < -64 ? -64 : to > 63 ? 63 : to;
                    if (to != reg) {
                        r = to ? 0x80 | (to & 0x7f) : 0;
                        chip_write(CHIP_OFFSET, &r, 1);
                        reg = to;
                        c->ppm = drift < 0 ? -(int)ppm : (int)ppm;
                        c->corrected = 1;
                    }
                }
            }
        }
        c->rid = id;
        c->rreg = reg;
        c->before = c->off;
    }
    c->set_at = tick;
    c->state = 1;
}

// Set by hand, over CI-V or from the network: the errors seen from now on say nothing about the crystal.
void cw_rtc_manual(void) {
    uint8_t mark[2] = {0, 0};
    chip_write(CHIP_ID, mark, 2);
    if (!cw_state_anchor) return;
    rtc->ref_min = 0;
    rtc->state = 0;
}

// ---- IC-705\RTC_SYNC.TXT: one line of fixed places for each setting ----
//                 0         1         2         3         4         5         6         7
//                 01234567890123456789012345678901234567890123456789012345678901234567890123456
static const char form[] = "20YY-MM-DD hh:mm:ss UTC before ?00.000 after ?00.000 reg ?00 id 000 ppm ?00.0\r\n";
enum { AT_BEFORE = 31, AT_AFTER = 45, AT_REG = 57, AT_ID = 64, AT_PPM = 72, FORM = sizeof form-1 };

static void number(char *p, int v, unsigned width) {       // a sign and width places, a point among them kept
    unsigned u = v < 0 ? -v : v;
    p[0] = v < 0 ? '-' : '+';
    for (unsigned i = width; i; --i) {
        if (p[i] == '.') continue;
        unsigned q = (uint64_t)u*0xcccccccdu >> 35;          // u/10: there is no library to divide
        p[i] = '0'+u-q*10;
        u = q;
    }
}
static int value(const char *p, unsigned width) {
    unsigned u = 0;
    for (unsigned i = 1; i <= width; ++i) if (p[i] != '.') u = u*10+p[i]-'0';
    return *p == '-' ? -(int)u : (int)u;
}
static unsigned two_of(const char *p) { return (p[0]-'0')*10+p[1]-'0'; }
static void line_in(RtcCal *c, const char *l) {
    if (l[0] != '2') return;
    uint32_t min = (days(two_of(l+2), two_of(l+5), two_of(l+8))*24+two_of(l+11))*60+two_of(l+14);
    chain_add(c, min, value(l+AT_BEFORE, 6), value(l+AT_AFTER, 6), value(l+AT_ID-1, 3), value(l+AT_REG, 2));
}

static int open_file(unsigned how, int *fd) { return !((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\RTC_SYNC.TXT", how, fd); }
static void close_file(int fd) { ((int (*)(int))0x2023ffc8)(fd); }

void rtc_job(char *buf, unsigned size) {
    RtcCal *c = rtc;
    int fd;
    unsigned got = 0;
    if (!c->read) {                                 // once: the chain as the file tells it
        if (!open_file(0, &fd)) {
            if (++c->tries >= 8) c->read = 1;       // there is none yet
            return;
        }
        uint8_t now[7];
        clock_read(now);
        c->now_min = rtc_minutes(now);
        c->n = 0;
        while (!((int (*)(int, void *, unsigned, unsigned *))0x2023ffe4)(fd, buf, size, &got) && got && got <= size) {
            for (unsigned i = 0; i < got; ++i) {
                if (buf[i] == '\n') {
                    if (c->n >= FORM-2) line_in(c, c->line);
                    c->n = 0;
                } else if (c->n < RTC_LINE-1) c->line[c->n++] = buf[i];
            }
        }
        close_file(fd);
        c->read = 1;
    }
    if (c->state != 2 || !open_file(0x202, &fd)) return;        // existing or new, nothing erased
    static const uint8_t where[] = {2, 5, 8, 11, 14, 17};
    static const uint8_t which[] = {0, 1, 2, 4, 5, 6};
    static const uint8_t mask[] = {0xff, 0x1f, 0x3f, 0, 0x3f, 0x7f, 0x7f};
    char *l = c->line;
    for (unsigned i = 0; i < FORM; ++i) l[i] = form[i];
    for (unsigned i = 0; i < 6; ++i) {
        unsigned b = c->when[which[i]] & mask[which[i]];
        l[where[i]] = '0'+(b >> 4);
        l[where[i]+1] = '0'+(b & 15);
    }
    int before = c->before, after = c->after;
    number(l+AT_BEFORE, usable(before) ? before : before < 0 ? -99999 : 99999, 6);
    number(l+AT_AFTER, usable(after) ? after : after < 0 ? -99999 : 99999, 6);
    number(l+AT_REG, c->rreg, 2);
    number(l+AT_ID-1, c->rid, 3);
    l[AT_ID-1] = ' ';
    number(l+AT_PPM, c->ppm, 4);
    if (!((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, 0, 2, &got)
            && !((int (*)(int, const void *, unsigned, unsigned *))0x2023fffc)(fd, l, FORM, &got) && got == FORM) {
        c->now_min = rtc_minutes(c->when);
        chain_add(c, c->now_min, before, after, c->rid, c->rreg);
        c->state = 0;
    }
    close_file(fd);
}
