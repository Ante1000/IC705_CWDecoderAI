// NIGHT SCAN in the radio: scan.h decides, here it is carried out. Main task, but for scan_log().
static int scan_higher(void) { return (U8(0x203e2128) >> 4 == 2) == !U8(0x203eaab0); }

// SCAN 80m on page < 3 >. It is never on after the radio has been switched on.
static void scan_toggle(Session *s) {
    Scan *c = night;
    if (c->state) { c->state = SCAN_OFF; return; }
    if (!cw_mode()) return;
    width_auto(s);                              // AUTO follows whatever tone the station has
    set_filter(1);                              // the step of the dial needs the wide filter of the radio
    set_hz(scan_start(c, U32(0x20380714), hold_now()));
    s->own_page = 0;                            // back to the received text
}

static void scan_poll(Session *s, uint32_t now) {
    Scan *c = night;
    unsigned was = c->state;
    if (!was) return;
    if (!s->active) {
        // EXIT ends it. A menu or a message that closes the decoder for a while only holds it up.
        if (!ext->want_open) c->state = SCAN_OFF;
        else c->since = c->heard = now;
        return;
    }
    // The operator is there: a turn of the VFO, another mode or BW, or a transmission ends it.
    if (!cw_mode() || ext->tx_on || U8(0x203809a1) & 0x30 || ext->narrow || s->filter_mode != FILTER_AUTO ||
        (now-c->since > 1000 && U32(0x20380714) != c->dial)) c->state = SCAN_OFF;
    else {
        uint32_t dial = scan_step(c, now, cw_pitch(), scan_higher());
        if (dial) set_hz(dial);
    }
    if (c->state != was) request_refresh();
}
