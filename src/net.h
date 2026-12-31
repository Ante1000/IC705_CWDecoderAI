// Wi-Fi: solar data (hamqsl.com) and a QRZ XML lookup. A test version: not yet proven on a radio.
// The addresses of the radio's Wi-Fi (TI SimpleLink) functions were read from BI1BIF's HFE04.APP for E140
// (https://github.com/BI1BIF/IC-705-Firmware). Their meaning is inferred from the arguments: unproven here.
#pragma once
#include <stdint.h>

#define NET_FILE "C:\\IC-705\\NET.TXT"

typedef struct { uint16_t family, port; uint32_t ip; } NetAddr;       // port and ip in network order

typedef struct {
    int (*socket)(int family, int type, int protocol);
    int (*setopt)(int fd, int level, int option, const void *value, int length);
    int (*connect)(int fd, const NetAddr *to, int length);
    int (*send)(int fd, const void *data, int length, int flags);
    int (*recv)(int fd, void *data, int length, int flags);
    int (*close)(int fd);
    int (*dns)(const char *name, unsigned length, uint32_t *ip, int family);     // blocks
    void (*sleep)(unsigned ms);
    uint32_t (*now)(void);
    int (*open)(const char *path, unsigned how, int *fd);             // 0: done
    int (*read)(int fd, void *to, unsigned most, unsigned *got);      // 0: done
    int (*done)(int fd);
} NetPort;

enum {
    NET_OK = 0, NET_NO_CONFIG = -1, NET_NO_HOST = -2, NET_NO_SOCKET = -3, NET_NO_CONNECT = -4,
    NET_CERT = -5, NET_TIMEOUT = -6, NET_BROKEN = -7, NET_HTTP = -8, NET_NO_DATA = -9, NET_NO_WIFI = -11,
};

typedef struct { char sfi[6], k[4]; } Solar;
typedef struct { char name[13], qth[25], key[36]; } Station;          // key: the QRZ session, kept between calls
typedef struct { uint16_t muf, foe, fmin, fof2; } Iono;               // GIRO, in 0.01 MHz; 0: none

char *net_number(char *to, unsigned v);                                       // under 10000
int net_cfg(const NetPort *p, const char *key, char *to, unsigned most);      // 1: the line KEY=VALUE is there
int net_ready(void);                                                          // radio.c
int solar_fetch(const NetPort *p, Solar *out);
int muf_fetch(const NetPort *p, const uint8_t *clock, Iono *out);
unsigned net_hundredths(const char *s, unsigned n);                       // "27.043": 2704; not a number: ~0
// luf.c. sfi 0: not known. out: 6 characters, "2.7", "*1.5" (from the night table of LUF.TXT) or "--".
void luf_text(const NetPort *p, const uint8_t *clock, const Iono *io, unsigned sfi, unsigned k, char *out);
int qrz_lookup(const NetPort *p, const char *call, Station *out);
