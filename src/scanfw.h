// NIGHT SCAN in the radio: scan.h decides, here it is carried out. Main task, but for scan_log().
static int scan_higher(void) { return (U8(0x203e2128) >> 4 == 2) == !U8(0x203eaab0); }

// The Fixed edges of the spectrum (CI-V 27 1E): for each of 17 frequency ranges four pairs of Hz, and in
// 203e8507+range the number of the Edge in use. The scan stays between the two of the range the dial is in.
static int scan_edge(Scan *c, uint32_t dial) {
    static const uint16_t from[17] = {0, 16, 20, 60, 80, 110, 150, 200, 220, 260, 300, 450, 600, 748, 1080, 1370, 4000};
    unsigned r = 16;
    while (r && dial < from[r]*100000u) --r;
    const volatile uint8_t *p = (const volatile uint8_t *)(0x203eaec3u + r*32 + (U8(0x203e8507+r) & 3)*8);
    uint32_t edge[2] = {0, 0};
    for (unsigned i = 0; i < 8; ++i) edge[i >> 2] |= (uint32_t)p[i] << 8*(i & 3);
    scanset->low = edge[0], scanset->high = edge[1];
    return edge[0] >= 30000 && edge[0] < edge[1] && edge[1] <= 470000000;
}

// Started and stopped by holding the key '-'. It is never on after the radio has been switched on.
static void scan_toggle(Session *s) {
    Scan *c = night;
    if (c->state) { c->state = SCAN_OFF; return; }
    if (!cw_mode() || !scan_edge(c, U32(0x20380714))) return;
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
