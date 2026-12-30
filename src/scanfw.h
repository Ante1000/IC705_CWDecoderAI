// The judgement of scan.h in the radio. Main task, but for scan_letter(), scan_row() and cw_squelch().
// Icom's two places for a scan that runs; the first is that of the programmed scan.
static unsigned scan_running(void) { return U8(0x203e8546) & 1 || U8(0x203e88c3); }

static void scan_poll(Session *s, uint32_t now) {
    Scan *c = night;
    scan_judge(c, s->active && cw_mode() && scan_running() && !(U8(0x203809a1) & 0x30), U8(0x203806fc), U32(0x20380714), now);
    // The sign SCAN on the status line, about a second on and a second off.
    unsigned sign = scan_running() ? 0x80 | (now >> 10 & 1) : 0;
    if (sign && !c->shown) knob_to_sql();       // the scan has started
    if (c->shown != sign) {
        c->shown = sign;
        request_refresh();
    }
}

// Icom's squelch routine, at its end. r: the receiver; 0 is the one heard.
unsigned cw_squelch(unsigned open, unsigned r, unsigned was) {
    if (!cw_state_anchor || r || U8(0x203809a1) & 0x30) return open;
    unsigned v = scan_squelch(night, open, was, U32(0x20380714), U32(0x20381e08));
    night->shut = !v;
    return v;
}
// The state of the RX/TX box as Icom stores it for the painter: bit 7 while receiving with the squelch closed.
unsigned cw_rx_state(unsigned state) {
    return cw_state_anchor && night->shut && (state == 1 || state == 4) ? state | 0x80 : state;
}
// The state of the place of EMR, which only DV uses: SCAN there while the radio scans.
unsigned cw_scan_state(unsigned icom) { return cw_state_anchor && night->shown ? night->shown : icom; }
