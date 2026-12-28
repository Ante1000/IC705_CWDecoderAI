// HI SWR! near P.AMP while sending with an SWR of 4 or more, by Icom's own calculation of the SWR meter.
enum { SWR_AT = 0x2dd80, SWR_HIGH = 10800,      // its value at 4 (at 3: 8191, at 5: 13197), the full scale is 16383
       SWR_SURE = 3, SWR_EACH = 20, SWR_HOLD = 1500 };     // readings, 20 ms apart; ms: between dots and words there is no power to measure
typedef struct { uint32_t at; uint8_t high, shown; } Swr;
#define swr ((Swr *)(STATE_BASE+SWR_AT))
_Static_assert(GPS_AT+sizeof(GpsTime) <= SWR_AT && SWR_AT+sizeof(Swr) <= PAIR_AT, "places in the state");
static void swr_poll(uint32_t now) {
    unsigned level = U8(0x203809a1) & 0x30 ? ((unsigned (*)(void))0x200b5a44)() : 0, shown;    // 0 also without power
    if (level >= SWR_HIGH) {
        if (now-swr->at >= SWR_EACH) {
            swr->at = now;
            if (swr->high < SWR_SURE) ++swr->high;
        }
    } else if (level || now-swr->at >= SWR_HOLD) swr->high = 0;
    shown = swr->high == SWR_SURE || (swr->shown && now-swr->at < SWR_HOLD);
    if (shown != swr->shown) { swr->shown = shown; request_refresh(); }
}
// Icom's state of P.AMP and ATT, 0 to 4, or of COMP, 0 to 1.
unsigned cw_swr_state(unsigned icom) { return cw_state_anchor ? (icom & 0x7f) | swr->shown << 7 : icom; }
