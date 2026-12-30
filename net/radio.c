// The radio's side of NetPort. ADDRESSES FOR E140 1.40; not yet run on a radio.
#include "net.h"

#define CALL(type, address) ((type)(address))

static void rest(unsigned ms) { CALL(void (*)(unsigned), 0x202d45b1)(ms); }
static uint32_t now(void) { return *(volatile uint32_t *)0x20381e08; }
static int sock(int f, int t, int pr) { return CALL(int (*)(int, int, int), 0x20256da4)(f, t, pr); }
static int setopt(int fd, int l, int o, const void *v, int n) {
    return CALL(int (*)(int, int, int, const void *, int), 0x20257874)(fd, l, o, v, n);
}
static int conn(int fd, const NetAddr *a, int n) { return CALL(int (*)(int, const NetAddr *, int), 0x2025713c)(fd, a, n); }
static int snd(int fd, const void *d, int n, int f) { return CALL(int (*)(int, const void *, int, int), 0x2025742c)(fd, d, n, f); }
static int rcv(int fd, void *d, int n, int f) { return CALL(int (*)(int, void *, int, int), 0x20257800)(fd, d, n, f); }
static int shut(int fd) { return CALL(int (*)(int), 0x20256df0)(fd); }
static int dns(const char *h, unsigned n, uint32_t *ip, int f) {
    return CALL(int (*)(const char *, unsigned, uint32_t *, int), 0x20255d54)(h, n, ip, f);
}
static int copen(const char *path, unsigned how, int *fd) { return CALL(int (*)(const char *, unsigned, int *), 0x2023ffac)(path, how, fd); }
static int cread(int fd, void *to, unsigned n, unsigned *got) { return CALL(int (*)(int, void *, unsigned, unsigned *), 0x2023ffe4)(fd, to, n, got); }
static int cdone(int fd) { return CALL(int (*)(int), 0x2023ffc8)(fd); }

// Is the Wi-Fi unit joined and idle enough to be used? As BI1BIF tests it.
int net_ready(void) {
    unsigned driver = *(volatile uint16_t *)0x20381ddc;
    return (driver & 0x0704) == 0x0200 && (!(driver & 0x0018) || (driver & 0x0040)) && *(volatile uint32_t *)0x20381de0;
}

const NetPort radio_port = {sock, setopt, conn, snd, rcv, shut, dns, rest, now, copen, cread, cdone};
