#include <stdint.h>
#include "netui.h"

#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern const uintptr_t cw_state_anchor;
#define netstate ((NetState *)(cw_state_anchor+NET_AT))
// Digits of a text such as " 2"; 0 without any.
static unsigned value(const char *s) {
    unsigned n = 0;
    for (; *s; ++s) {
        unsigned d = *s-'0';
        if (d < 10 && n < 1000) n = n*10+d;
        else if (n) break;
    }
    return n;
}
extern const NetPort radio_port;

// "E2": our number (net.h). "C452": the Wi-Fi unit refused the connection with its code -452.
static void code_text(int rc, char *to) {
    unsigned e = -rc, v = e >> 4;
    if (v) *to++ = (e & 15) == 8 ? 'H' : 'C'; else *to++ = 'E', v = e;     // H404: the server's answer
    *net_number(to, v) = 0;
}

// The trap in the unused RX HISTORY code was met: a line with the time is added to the file.
void cw_cd_log(void) {
    char line[] = "20yy-mm-dd hh:mm UTC RX HISTORY code entered\r\n";
    static const uint8_t from[] = {0, 1, 2, 4, 5}, mask[] = {0xff, 0x1f, 0x3f, 0x3f, 0x7f};
    for (unsigned i = 0; i < 5; ++i) {
        unsigned b = *(volatile uint8_t *)(uintptr_t)(0x2038079a+from[i]) & mask[i];
        line[2+3*i] = '0'+(b >> 4);
        line[3+3*i] = '0'+(b & 15);
    }
    int fd;
    unsigned done;
    if (((int (*)(const char *, unsigned, int *))0x2023ffac)("C:\\IC-705\\CD_TRAP.TXT", 0x202, &fd)) return;
    if (!((int (*)(int, int, unsigned, unsigned *))0x20240048)(fd, 0, 2, &done)
            && !((int (*)(int, const void *, unsigned, unsigned *))0x2023fffc)(fd, line, sizeof line-1, &done))
        netstate->trap = 2;
    ((int (*)(int))0x2023ffc8)(fd);
}

// The thread. It ends when it returns.
void cw_net_thread(void) {
    NetState *n = netstate;
    unsigned job = n->running;
    if (job == NET_LOG) {                       // nothing on the screen depends on it
        cw_log_write();
        n->running = 0;
        return;
    }
    if (job == NET_SUN) {
        Solar got;
        int rc = solar_fetch(&radio_port, &got);
        if (!rc)
            for (unsigned i = 0; i < sizeof got; ++i) ((char *)&n->sun)[i] = ((const char *)&got)[i];
        n->sun_rc = rc;
        code_text(rc, n->sun_text);
        n->next = U32(0x20381e08) + (rc ? NET_AGAIN : NET_SOLAR_EVERY);
    } else if (job == NET_MUF) {
        uint8_t clock[6];
        for (unsigned i = 0; i < sizeof clock; ++i) clock[i] = *(volatile uint8_t *)(uintptr_t)(0x2038079a+i);
        Iono io;
        int rc = muf_fetch(&radio_port, clock, &io);
        if (!rc) {
            char luf[6];
            luf_text(&radio_port, clock, &io, value(n->sun.sfi), value(n->sun.k), luf);
            for (unsigned i = 0; i < sizeof luf; ++i) n->luf[i] = luf[i];
            if (io.muf) *net_number(n->muf, ((io.muf+50)*5243u) >> 19) = 0;
            else n->muf[0] = n->muf[1] = '-', n->muf[2] = 0;
        } else if (rc == NET_NO_DATA) {             // no line good enough: not the figures of an hour ago
            n->muf[0] = n->muf[1] = n->luf[0] = n->luf[1] = '-';
            n->muf[2] = n->luf[2] = 0;
        }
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
