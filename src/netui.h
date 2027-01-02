// Wi-Fi in the radio: SFI, MUF and K on the frequency ruler, QRZ under the "-" key. A thread of its own asks, one
// job at a time; the main loop starts it and takes what it brought. All of it in the panel's memory.
#include "net.h"

enum { NET_AT = 0x2f000, NET_SUN = 1, NET_QRZ = 2, NET_MUF = 3, NET_LOG = 4, NET_MUF_EVERY = 1800000, NET_FIRST = 20000, NET_SOLAR_EVERY = 10800000, NET_AGAIN = 300000 };

typedef struct {
    uint32_t thread[4];                 // RTX: function, priority, instances, stack
    volatile uint8_t running, done;     // the job in the thread; the job just finished
    uint8_t wanted;                     // QRZ asked for by the key
    volatile uint8_t trap;              // 1: the unused RX HISTORY code was entered (bridge.s), 2: written down
    int16_t sun_rc, qrz_rc; char sun_text[6], qrz_text[6];
    uint32_t next;                      // when SFI and K are due
    Solar sun;                          // empty until the first good answer
    Station station;                    // the last answer, and the QRZ session
    char call[13];                      // asked about
    uint32_t muf_next;                  // when the MUF is due
    int16_t muf_rc; char muf_text[6], muf[4], luf[6];
    uint8_t up;                         // the network was there at the last look

} NetState;
void cw_log_write(void);                // the received text onto the card (rxlog.h)
void cw_cd_log(void);                   // one line in CD_TRAP.TXT, on the thread for files
_Static_assert(__builtin_offsetof(NetState, trap) == 19, "cw_cd_trap in bridge.s");
