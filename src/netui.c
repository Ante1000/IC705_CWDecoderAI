#include <stdint.h>
#include "netui.h"

#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern const uintptr_t cw_state_anchor;
#define netstate ((NetState *)(cw_state_anchor+NET_AT))
extern const NetPort radio_port;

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
        n->next = U32(0x20381e08) + (rc ? NET_AGAIN : NET_HOUR);
    } else
        n->qrz_rc = qrz_lookup(&radio_port, n->call, &n->station);
    n->done = job;
    n->running = 0;
}

// What the "-" key says: QRZ, waiting, or why it failed (the numbers are in net.h).
const char *cw_net_key(void) {
    static const char names[] = "QRZ\0...\0E1\0 E2\0 E3\0 E4\0 E5\0 E6\0 E7\0 E8\0 E9\0 E?\0 E11";
    const NetState *n = netstate;
    if (n->wanted || n->running == NET_QRZ) return names+4;
    unsigned e = -n->qrz_rc;
    return !e ? names : names+4+4*(e < 12 ? e : 10);
}
