/* Two lists of the card: COUNTRY.TXT (prefix -> country) and STATIONS.TXT (own regular stations). */
#ifndef CWLISTS_H
#define CWLISTS_H
#include "cwfix.h"
enum { CTY_TEXT = 3840, CTY_PREFIXES = 1100, STN_TEXT = 8192, CTY_NAME = 14 };
typedef struct {
    uint16_t names, prefixes, stations, count, lost;        /* bytes of cty and stn used, number of entries */
    uint8_t len, field, comment, skip;
    char line[28];
    struct { char p[4]; char last; uint8_t pad; uint16_t name; } prefix[CTY_PREFIXES];  /* last: end of a range, SN-SR */
    char cty[CTY_TEXT], stn[STN_TEXT];                      /* names; call 0 name 0 qth 0 ... */
} Lists;
void lists_init(Lists *l);
void lists_country(Lists *l, const char *text, unsigned n); /* contents of the file, any pieces; ends with a new line */
void lists_station(Lists *l, Fix *f, const char *text, unsigned n);
const char *lists_country_of(const Lists *l, const char *call);
const char *lists_find(const Lists *l, const char *call);   /* name 0 qth 0, or 0 */
int is_locator(const char *w);                              /* KO00 or KO00AB */
#endif
