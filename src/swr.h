// HI SWR! and ALC near P.AMP while sending: an SWR of 4 or more, and more than the ALC zone of Icom's meter, both by
// Icom's own calculation of those meters.
enum { SWR_AT = 0x2dd80, SWR_HIGH = 10800,      // its value at 4 (at 3: 8191, at 5: 13197), the full scale is 16383
       ALC_HIGH = 8300,                         // the zone ends at 8191 (CI-V 120, "Maximum")
       SWR_SURE = 3, SWR_EACH = 20, SWR_HOLD = 1500 };     // readings, 20 ms apart; ms: between dots and words there is no power to measure
typedef struct { uint32_t at; uint8_t high, shown; } Swr;
#define swr ((Swr *)(STATE_BASE+SWR_AT))        // two of them: SWR, then ALC
_Static_assert(GPS_AT+sizeof(GpsTime) <= SWR_AT && SWR_AT+2*sizeof(Swr) <= SCAN_AT, "places in the state");
static void warn_poll(Swr *w, unsigned (*meter)(void), unsigned limit, uint32_t now) {
    unsigned level = U8(0x203809a1) & 0x30 ? meter() : 0, shown;          // 0 also without power
    if (level >= limit) {
        if (now-w->at >= SWR_EACH) {
            w->at = now;
            if (w->high < SWR_SURE) ++w->high;
        }
    } else if (level || now-w->at >= SWR_HOLD) w->high = 0;
    shown = w->high == SWR_SURE || (w->shown && now-w->at < SWR_HOLD);
    if (shown != w->shown) { w->shown = shown; request_refresh(); }
}
static void swr_poll(uint32_t now) {
    warn_poll(swr, (unsigned (*)(void))0x200b5a44, SWR_HIGH, now);
    warn_poll(swr+1, (unsigned (*)(void))0x200b5aa4, ALC_HIGH, now);
}
// Icom's state of P.AMP and ATT, 0 to 4, or of COMP, 0 to 1.
unsigned cw_swr_state(unsigned icom) { return cw_state_anchor ? (icom & 0x3f) | swr[0].shown << 7 | swr[1].shown << 6 : icom; }
