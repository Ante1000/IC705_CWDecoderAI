// Narrow reception (BW held), the 60 m band and band stepping inside 1.8-50 MHz.
#define W8(a) (*(volatile uint8_t *)(uintptr_t)(a))
enum { VFO_HZ = 0x203e20fc, BAND_LOW = 0x2030120c, REGS = 0x203e632f+0x132b, REG_AT = 0x203e632f+0x197f,
       REG = 0x24, GENE = 14, M60 = 15, M60_LOW = 5250000, M60_HIGH = 5450000, NARROW_MS = 500, WIDE_MS = 1500, RETUNE_MS = 700 };

// CAT command 05 or 06 through Icom's own handler, which checks and applies it like one from a computer.
static void cat(unsigned handler, const uint8_t *data, unsigned n) {
    uint8_t was[5];
    for (unsigned i = 0; i < n; ++i) {
        was[i] = W8(0x203892da+i);
        W8(0x203892da+i) = data[i];
    }
    ((unsigned (*)(unsigned))(uintptr_t)handler)(n);
    for (unsigned i = 0; i < n; ++i) W8(0x203892da+i) = was[i];
}

static void set_hz(uint32_t hz) {
    static const uint32_t tens[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000};
    uint8_t bcd[5];
    for (int i = 4; i >= 0; --i) {
        bcd[i] = 0;
        while (hz >= tens[2*i+1]) { hz -= tens[2*i+1]; bcd[i] += 16; }
        while (hz >= tens[2*i]) { hz -= tens[2*i]; ++bcd[i]; }
    }
    cat(0x2001d71c, bcd, 5);
}


// The tone being received: what AUTO follows, else the strongest one of the last two seconds.
static unsigned tone_now(const Session *s) {
    uint8_t top[CW_SPECTRUM_BINS];
    unsigned best = 0, sum = 0;
    if (s->filter_mode == FILTER_AUTO) return s->tracked_hz;
    for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i) {
        top[i] = 0;
        for (unsigned k = 1; k <= 9 && k <= spectrum->count; ++k) {
            unsigned at = spectrum->next >= k ? spectrum->next-k : spectrum->next+HISTORY-k;
            if (spectrum->row[at][i] > top[i]) top[i] = spectrum->row[at][i];
        }
        sum += top[i];
    }
    // A fixed width: only the station under the cursor, a peak within 50 Hz of it. With none there the filter takes
    // the cursor's own tone: never a neighbour's.
    if (s->filter_mode == FILTER_FIX) {
        unsigned at = pitch_bin(s->fix_hz), floor = sum/CW_SPECTRUM_BINS+30, found = 0;
        if (floor < 78) floor = 78;
        for (unsigned i = at ? at-1 : 0; i <= at+1 && i < CW_SPECTRUM_BINS; ++i) {
            if (top[i] < floor || (i && top[i] < top[i-1]) || (i+1 < CW_SPECTRUM_BINS && top[i] < top[i+1])) continue;
            if (!found || top[i] > top[best]) best = i, found = 1;
        }
        // The skirt of a stronger station two places off would pull the estimate towards it: then the place itself.
        if (!found) return s->fix_hz;
        return (best >= 2 && top[best-2] > top[best]) || (best+2 < CW_SPECTRUM_BINS && top[best+2] > top[best])
               ? 300+50*best : peak_pitch(top, best);
    }
    for (unsigned i = 0; i < CW_SPECTRUM_BINS; ++i)
        if (top[i] > top[best]) best = i;
    return top[best] < 78 || top[best] < sum/CW_SPECTRUM_BINS+30 ? 0 : peak_pitch(top, best);
}

static unsigned cw_pitch(void) {  // SET > CW PITCH is 300-900 Hz
    unsigned hz = U8(0x203eb127) | U8(0x203eb128) << 8;
    return hz-300 > 600 ? 600 : hz;
}

// Icom's filter goes with the width: FIL1 usual, FIL2 medium, FIL3 Narrow. It is for the ear, the decoder has its own.
static void width_fil(void) {
    unsigned to = ext->narrow ? 2 : ext->medium, now = U8(VFO_HZ+4);
    if (now >> 5 == 1 && (now & 15) != to)              // CW and CW-R only: the mode may have been left already
        ((void (*)(unsigned, unsigned))0x20072468)(to, U8(0x203e84c0)>>3 & 1);
}

static void narrow_on(Session *s) {
    Ext *e = ext;
    unsigned tone = tone_now(s), pitch = cw_pitch();
    e->narrow_mode = s->filter_mode;
    e->narrow_hz = s->fix_hz;
    e->narrow = 1;
    e->retune_at = hold_now();
    e->narrow_from = 0;
    if (tone && tone != pitch) {
        // CW with Normal Side LSB: a higher dial gives a higher tone. CW-R, or the other side: the opposite.
        int higher = (U8(0x203e2128) >> 4 == 2) == !U8(0x203eaab0);
        e->narrow_from = U32(VFO_HZ);
        set_hz(e->narrow_from + (higher ? pitch-tone : tone-pitch));
    }
    decoder_setting(s, FILTER_FIX, pitch);
    width_fil();
}

static void narrow_off(Session *s) {
    Ext *e = ext;
    if (!e->narrow) return;
    e->narrow = 0;
    decoder_setting(s, e->narrow_mode, e->narrow_hz);
    width_fil();
}

// The audio spectrum held for 1 s: the usual band (250-1250 Hz) or the medium one; Auto, Wide and a fixed tone stay.
enum { MED_LOW = 500, MED_HIGH = 900 };
static void medium_toggle(Session *s) {
    unsigned hz = s->filter_mode == FILTER_AUTO ? s->tracked_hz : s->filter_mode == FILTER_FIX ? s->fix_hz : 0;
    ext->medium ^= 1;
    if (ext->medium && hz && hz-MED_LOW > MED_HIGH-MED_LOW) {       // that station is outside now: Auto looks anew
        decoder_setting(s, FILTER_WIDE, 0);
        decoder_setting(s, FILTER_AUTO, 0);
    }
    width_fil();
}

// Out of Narrow if it is on, and to Auto in any case.
static void width_auto(Session *s) {
    ext->narrow_mode = FILTER_AUTO;
    ext->narrow_hz = 0;
    if (ext->narrow) narrow_off(s);
    else decoder_setting(s, FILTER_AUTO, 0);
}

// BW held long: Wide. In the same hold that went to Narrow, the dial also goes back to where it was.
static void width_wide(Session *s, int same_hold) {
    Ext *e = ext;
    if (!e->narrow) {
        decoder_setting(s, FILTER_WIDE, 0);
        return;
    }
    if (same_hold && e->narrow_from) {
        set_hz(e->narrow_from);
        e->retune_at = hold_now();
    }
    e->narrow_mode = FILTER_WIDE;
    e->narrow_hz = 0;
    narrow_off(s);
}

// Tuned elsewhere: the fixed filter would listen beside the station.
static void leave_fix(Session *s) {
    if (ext->narrow) {
        if (ext->narrow_mode == FILTER_FIX) {
            ext->narrow_mode = FILTER_AUTO;
            ext->narrow_hz = 0;
        }
    } else if (s->filter_mode == FILTER_FIX)
        decoder_setting(s, FILTER_AUTO, 0);
}

static int on_m60(void) { return U32(VFO_HZ)-M60_LOW < M60_HIGH-M60_LOW; }

// Every band change passes here instead of 0x200845c0. Icom has no 60 m band: 5 MHz belongs to GENE.
// Band 15 borrows a GENE register for the length of the call; the GENE registers are then put back.
void cw_band_stock(unsigned band);
static void copy(uintptr_t to, uintptr_t from, unsigned n) { while (n--) W8(to++) = W8(from++); }
void cw_band(unsigned band) {
    static const uint32_t start[3] = {5352000, 5357000, 5360000};
    Ext *e = ext;
    unsigned vfo = U8(0x203e84c0) >> 3 & 1, bank = U8(0x203e84c0) >> 1 & 1;
    int memory = U8(0x203ebc2e + 73*vfo) & 1, away = !memory && on_m60();
    if (!cw_state_anchor || ((unsigned (*)(void))0x200f1078)() == 2 || (band != M60 && !away)) {
        cw_band_stock(band == M60 ? GENE : band);
        return;
    }
    uintptr_t gene = REGS + bank*0x654 + GENE*3*REG, at = REG_AT + bank*15 + GENE;
    uint8_t was[3*REG];
    unsigned slot = U8(at) < 3 ? U8(at) : 0, next = slot == 2 ? 0 : slot+1;
    if (!e->m60_ready) {
        e->m60_ready = 1;
        for (unsigned i = 0; i < 3; ++i) {
            uintptr_t r = (uintptr_t)e->m60[i];
            copy(r, gene, REG);
            for (unsigned k = 0; k < 4; ++k) W8(r+k) = start[i] >> 8*k;
            W8(r+4) = i ? 0x10 : 0x20;  // USB, CW; FIL1
            W8(r+5) &= 0xfe;            // no DATA
        }
    }
    int general = !memory && !away && ((unsigned (*)(uint32_t))0x2000ef64)(U32(VFO_HZ)) == GENE;
    if (away) copy((uintptr_t)e->m60[e->m60_at], VFO_HZ, REG);
    copy((uintptr_t)was, gene, sizeof was);
    if (band == M60) {
        if (away) e->m60_at = e->m60_at == 2 ? 0 : e->m60_at+1;
        copy(gene + (away || general ? next : slot)*REG, (uintptr_t)e->m60[e->m60_at], REG);
    } else if (band == GENE) {
        W8(at) = slot ? slot-1 : 2;  // Icom sees GENE again and takes the next one: make that the last used.
    }
    cw_band_stock(band == M60 ? GENE : band);
    if (general) copy((uintptr_t)was + slot*REG, gene + slot*REG, REG);  // left just now
    copy(gene, (uintptr_t)was, sizeof was);
    W8(at) = slot;
}

static unsigned refresh_band(unsigned band) {
    cw_band(band);
    ((void (*)(unsigned))0x20100e54)(U8(0x203e84c0) >> 3 & 1);
    return 0;
}

static unsigned band_step(int up) {
    static const uint8_t order[] = {0, 1, M60, 2, 3, 4, 5, 6, 7, 8, 9};
    uint32_t hz = U32(VFO_HZ);
    unsigned band = ((unsigned (*)(uint32_t))0x2000ef64)(hz), n = sizeof order, next = 0;
    if (on_m60()) next = up ? 3 : 1;
    else if (band <= 9) {
        next = band + (band > 1);
        next = up ? next+1 : next ? next-1 : n-1;
    } else {
        while (next < n && (order[next] == M60 ? M60_LOW : U32(BAND_LOW+8*order[next])) < hz) ++next;
        if (!up) next = next ? next-1 : n-1;
    }
    return refresh_band(order[next < n ? next : 0]);
}
unsigned cw_band_up(void) { return band_step(1); }
unsigned cw_band_down(void) { return band_step(0); }
unsigned cw_band_register(void) { return on_m60() ? refresh_band(M60) : ((unsigned (*)(void))0x200861f4)(); }

// BAND page, a tile held: Icom's list of the band's three registers. There is no such page for 60 m.
unsigned cw_tile_held(void) {
    return ((unsigned (*)(void))(uintptr_t)(U8(0x2038042c) == M60 ? 0x20084708 : 0x20084728))();
}

// Band stacking: the register in use, 1..3; 0: none to show (memory mode).
static unsigned register_now(void) {
    unsigned state = U8(0x203e84c0), vfo = state >> 3 & 1, bank = state >> 1 & 1;
    if (U8(0x203ebc2e + 73*vfo) & 1) return 0;
    if (on_m60()) return ext->m60_at+1;
    unsigned band = ((unsigned (*)(uint32_t))0x2000ef64)(U32(VFO_HZ));
    if (band > GENE) return 0;
    unsigned slot = U8(REG_AT + bank*15 + band);
    return slot < 3 ? slot+1 : 0;
}
// The amateur bands: 1.8-50, 144, 430 and 60 m. GENE, AIR and WFM are left alone.
static int lock_band(void) {
    if (on_m60()) return 1;
    unsigned band = ((unsigned (*)(uint32_t))0x2000ef64)(U32(VFO_HZ));
    return band < 10 || band == 12 || band == 13;
}
// Register 1 holds CW or CW-R, register 3 LSB or USB without DATA: any other mode, chosen by hand or by a computer,
// is put back.
static void mode_lock(uint32_t now) {
    if (now-ext->lock_at < 300 || !lock_band()) return;
    unsigned at = register_now(), b = U8(VFO_HZ+4), mode = b >> 4;
    if (at != 1 && at != 3) return;
    if (at == 1 ? mode == 2 || mode == 3 : mode < 2 && !(U8(VFO_HZ+5) & 1)) return;
    ext->lock_at = now;
    const uint8_t set[2] = {at == 1 ? 3 : mode < 2 ? mode : U32(VFO_HZ) < 10000000 && !on_m60() ? 0 : 1, (b & 15)+1};   // USB-D: USB
    cat(0x2001dbd0, set, 2);
}

unsigned cw_register_redraw(unsigned all) {     // the painter of the mode box: draw it again if the number changed
    return cw_state_anchor && register_now() != ext->reg_shown ? 1 : all;
}
unsigned cw_register_shown(void) {
    if (!cw_state_anchor) return 0;
    return ext->reg_shown = register_now();
}

// The small spectrum above the decoder: also when the full-screen one (page 9) or none is on. Icom's own M.SCOPE steps.
static void small_scope(void) {
    if (U16(0x203e84c9) == 9) ((void (*)(void))0x200f0a38)();
    if (!(U8(0x203e84c0) & 4) && !((unsigned (*)(void))0x200f1f2c)()) ((void (*)(unsigned))0x200f1fe8)(1);
}

// Spectrum between fixed edges, those of number 1.
static void scope_edge(void) {
    uint8_t fixed[3] = {0x14, 0, 1 | (U8(0x203e8dc9) & 1) << 1}, edge[3] = {0x16, 0, 1};  // CAT 27 14, 27 16
    if (!U8(0x203e8505)) cat(0x20023630, fixed, 3);
    if (on_m60()) edge[2] = 4;
    cat(0x20023760, edge, 3);
}

// Icom's numbers of the knob's functions; the sign at the top right has the number plus 5. Our FIL borrows Icom's
// manual notch number and takes sign 21, an empty record that no function of this radio uses. Our SQL takes number
// 16, which Icom has no function for, and the look of sign 12 (NB DEPTH's).
enum { KNOB_NB = 6, KNOB_NR = 9, KNOB_NOTCH = 10, KNOB_SQL = 16, SIGN_SQL = 12, SIGN_FIL = 21 };
enum { SQL_LEVEL = 0x203eb11b };            // Icom's squelch level, 0 to 255

// Which notches Icom has in this mode: 1 automatic (not where a steady tone is the signal, as in CW), 2 manual.
static unsigned notch_kinds(void) {
    unsigned side = U8(0x203e84c0)>>3 & 1, mode = U8(0x203e2128 + 7*side) >> 4;
    return U8(0x202e2a56 + ((unsigned (*)(unsigned))0x2002e534)(mode)) & 3;
}
// The selected VFO: mode in the high half, filter 0..2 in the low one. Icom's own FIL sign does nothing in modes 8 and 10.
static int filter_fits(void) {
    unsigned mode = U8(VFO_HZ+4) >> 4;
    return mode != 8 && mode != 10;
}
static unsigned knob_own(void) {            // FIL or SQL: what Icom itself must not turn
    return U8(0x203e8503) && (U8(0x203e8504) == KNOB_NOTCH || U8(0x203e8504) == KNOB_SQL);
}
static unsigned byte_percent(unsigned n) { return (n*100 + 1 + (n*100 >> 8)) >> 8; }   // n*100/255, no division
static unsigned offset_on(unsigned side) {  // RIT or dTX
    return ((unsigned (*)(unsigned))0x2002ee0c)(side) || ((unsigned (*)(unsigned))0x2002e8e0)(side);
}
static void knob_set(unsigned to) {
    *(volatile uint8_t *)0x203e8504 = to;
    *(volatile uint8_t *)0x203e8503 = 1;
    *(volatile uint8_t *)0x2038071f = 0;                // no value shown from before
    *(volatile uint8_t *)0x203806f7 |= 0x40;            // the screen is to be updated
}
// The scan starts: the knob takes the squelch and keeps it. With RIT or dTX on and nothing assigned it stays theirs.
static void knob_to_sql(void) {
    if (U8(0x203e8503) || !offset_on(U8(0x203e84c0)>>3 & 1)) knob_set(KNOB_SQL);
}

// MULTI held goes round: NR level, NB level, FIL, SQL. KNOB_KHZ 1 brings back kHz after SQL. With RIT or dTX on, Icom's
// own stays: SQL gives the knob back to the offset, which is then cleared. Any other function assigned is taken back.
enum { KNOB_KHZ = 0 };
unsigned cw_knob_held(void) {
    unsigned side = U8(0x203e84c0)>>3 & 1, to = 0;
    if (U8(0x203e8503)) {
        unsigned now = U8(0x203e8504);
        if (now == KNOB_NR) to = KNOB_NB;
        else if (now == KNOB_NB && cw_state_anchor && filter_fits()) to = KNOB_NOTCH;
        else if (now == KNOB_NB || now == KNOB_NOTCH) to = KNOB_SQL;
        else if (now == KNOB_SQL && !KNOB_KHZ && !offset_on(side)) to = KNOB_NR;
    } else if (!offset_on(side))
        to = KNOB_NR;
    if (!to) return ((unsigned (*)(void))0x2008313c)();
    knob_set(to);
    return 1;
}

// A value is shown (or not) on the screen: for FIL and SQL it also says which, so that a change is drawn.
unsigned cw_knob_popup(unsigned visible) {
    if (!knob_own()) return visible;
    unsigned sql = U8(0x203e8504) == KNOB_SQL;
    *(volatile uint8_t *)0x204bab9c = sql ? SIGN_SQL : SIGN_FIL;        // the sign's number in the screen's state
    return visible ? 2 + (sql ? byte_percent(U8(SQL_LEVEL)) : U8(VFO_HZ+4) & 15) : 0;
}

// What stands on the sign: its name FIL or SQL, or while a value is shown the value alone. NB is 0..100 as Icom
// counts it. Returned: the text in the low half, its length in the high one.
#define SIGN_TEXT(p, n) ((uint64_t)(n) << 32 | (uint32_t)(uintptr_t)(p))
uint64_t cw_knob_value(const uint8_t *screen, char *out, const char *text, unsigned length) {
    unsigned sign = screen[0x40], shown = screen[0x42], n = screen[0x44];
    if (sign == SIGN_FIL) {
        out[0] = 'F'; out[1] = 'I'; out[2] = 'L';
        out[3] = shown ? '1' + shown - 2 : 0;
        if (shown) return SIGN_TEXT(out, 4);
        return SIGN_TEXT("FIL", 3);
    }
    if (sign == SIGN_SQL) {
        if (U8(0x203e8504) != KNOB_SQL) return SIGN_TEXT(text, length);     // NB DEPTH, on Icom's own knob
        if (!shown) return SIGN_TEXT("SQL", 3);
        n = shown - 2;
    } else if (sign == KNOB_NB+5) n = byte_percent(n);
    length = n > 99 ? 3 : n > 9 ? 2 : 1;
    for (unsigned i = length; i--; n = n*205 >> 11)                        // n/10
        out[i] = '0' + n - 10*(n*205 >> 11);
    return SIGN_TEXT(out, length);
}

// The knob turned its assigned function: NR and NB come on with it and go off at 0; FIL goes one filter a step
// and stops at FIL1 and FIL3; SQL moves by one per cent a step.
unsigned cw_knob_turn(unsigned direction, unsigned steps) {
    if (knob_own() && U8(0x203e8504) == KNOB_SQL) {
        unsigned was = byte_percent(U8(SQL_LEVEL));
        unsigned to = direction ? was + steps : was > steps ? was - steps : 0;
        if (to > 100) to = 100;
        unsigned n = (to*653 + 255) >> 8;                                   // to*255/100, rounded up
        *(volatile uint8_t *)SQL_LEVEL = n > 255 ? 255 : n;
        ((void (*)(void))0x200b48f0)();                                     // Icom's squelch thresholds
        ((void (*)(void))0x200b6c24)();                                     // as after its own change of a level
        return 1;
    }
    if (knob_own()) {
        unsigned to = (U8(VFO_HZ+4) & 15) + (direction ? 1 : -1);
        if (!filter_fits() || to > 2) return 0;
        ((void (*)(unsigned, unsigned))0x20072468)(to, U8(0x203e84c0)>>3 & 1);   // as Icom's FIL sign does
        return 1;
    }
    unsigned changed = ((unsigned (*)(unsigned, unsigned))0x200b7c70)(direction, steps);
    if (U8(0x203e8503) && U8(0x203e8504) == KNOB_NR) {
        uint8_t set[2] = {0x40, U8(0x203eb12d) != 0};                                  // CAT 16 40
        cat(0x2001f3a8, set, 2);
    } else if (U8(0x203e8503) && U8(0x203e8504) == KNOB_NB) {
        uint8_t set[2] = {0x22, U8(0x203eb12a) > 2};                              // CAT 16 22; up to 2 it shows 0
        cat(0x2001f39c, set, 2);
    }
    return changed;
}

// The notch on the main screen like NB and NR: AN where there is an automatic one, else (CW, RTTY) MN.
// The state of the sign: Icom's 0 off, 1 AN, 2 MN; ours for "off but to be had", drawn dark grey: 3 AN, 5 MN
// (Icom has no text for these two; 4 is its OVF).
unsigned cw_an_state(unsigned icom) {
    unsigned kinds = notch_kinds();
    return icom || !kinds ? icom : kinds & 1 ? 3 : 5;
}
void cw_an_zone(unsigned on) { if (cw_state_anchor) ext->an_touch = on; }
// Its touch zone shares NB's code and key; which of the two was touched last is remembered.
int cw_an_touched(void) { return cw_state_anchor && ext->an_touch && notch_kinds(); }
// MN on and Icom's window for its frequency (POSITION) and width. As holding NOTCH does it, without Icom's passing
// box "MN / WIDE", which would cover the signs next to MN.
unsigned cw_mn_open(void) {
    unsigned side = U8(0x203e84c0)>>3 & 1;
    if (((unsigned (*)(unsigned))0x20081ff0)(side) != 2) ((void (*)(unsigned, unsigned))0x20082044)(2, side);
    ((void (*)(unsigned))0x200b700c)(0xd);
    *(volatile uint8_t *)0x203806f7 |= 0x40;            // the screen is to be updated
    return 4;
}
unsigned cw_an_held(void) { return notch_kinds() == 2 ? (unsigned)(uintptr_t)cw_mn_open : 0x2007d2c0; }
unsigned cw_an_toggle(void) {
    unsigned side = U8(0x203e84c0)>>3 & 1;
    if (notch_kinds() & 1) {
        uint8_t set[2] = {0x41, U8(0x203eb12e) != 1};                              // CAT 16 41
        cat(0x2001f510, set, 2);
    } else if (((unsigned (*)(unsigned))0x20081ff0)(side) != 2)
        return cw_mn_open();
    else ((void (*)(unsigned, unsigned))0x20082044)(0, side);
    *(volatile uint8_t *)0x203806f7 |= 0x40;            // the screen is to be updated
    return 1;
}

// CALL held: the decoder on and off. On: CW with FIL1, small spectrum between edges 1, width Auto; NR stays as it is.
// It opens also with AUTO DECODER off and after EXIT.
unsigned cw_call_held(void) {
    static const uint8_t cw[2] = {3, 1};
    if (cw_state_anchor && session->active) {
        ext->want_open = 4;
        return 4;
    }
    if (lock_band() && register_now() == 3) cw_band_register();     // register 3 is for SSB: CW goes to register 1
    if (U8(VFO_HZ+4) != 0x20) cat(0x2001dbd0, cw, 2);
    small_scope();
    scope_edge();
    if (cw_state_anchor) {
        ext->medium = 0;
        width_auto(session);
    }
    if (cw_state_anchor) ext->want_open = 3;
    return 4;
}
