#include <stdint.h>
#include "netui.h"

#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern const uintptr_t cw_state_anchor;
#define netstate ((NetState *)(cw_state_anchor+NET_AT))
extern const NetPort radio_port;

// "E2": our number (net.h). "C452": the Wi-Fi unit refused the connection with its code -452.
static void code_text(int rc, char *to) {
    unsigned e = -rc, v = e >> 4;
    if (v) *to++ = 'C'; else *to++ = 'E', v = e;
    *net_number(to, v) = 0;
}

// The thread. It ends when it returns.
void cw_net_thread(void) {
    NetState *n = netstate;
    unsigned job = n->running;
    if (job == NET_SUN) {
        Solar got;
        int rc = solar_fetch(&radio_port, &got);
        if (!rc)
            for (unsigned i = 0; i < sizeof got; ++i) ((char *)&n->sun)[i] = ((const char *)&got)[i];
        n->sun_rc = rc;
        code_text(rc, n->sun_text);
        n->next = U32(0x20381e08) + (rc ? NET_AGAIN : NET_SOLAR_EVERY);
    } else if (job == NET_MUF) {
        uint8_t clock[5];
        for (unsigned i = 0; i < sizeof clock; ++i) clock[i] = *(volatile uint8_t *)(uintptr_t)(0x2038079a+i);
        char got[3];
        int rc = muf_fetch(&radio_port, clock, got);
        if (!rc)
            for (unsigned i = 0; i < sizeof got; ++i) n->muf[i] = got[i];
        n->muf_rc = rc;
        code_text(rc, n->muf_text);
        n->muf_next = U32(0x20381e08) + (rc ? NET_AGAIN : NET_MUF_EVERY);
    } else
        n->qrz_rc = qrz_lookup(&radio_port, n->call, &n->station);
    n->done = job;
    n->running = 0;
}

// What the "-" key says: QRZ, waiting, or why it failed.
const char *cw_net_key(void) {
    NetState *n = netstate;
    if (n->wanted || n->running == NET_QRZ) return "...";
    if (!n->qrz_rc) return "QRZ";
    code_text(n->qrz_rc, n->qrz_text);
    return n->qrz_text;
}
