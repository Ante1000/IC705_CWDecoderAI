// The clock chip's own correction (Epson RX8130CE, "digital offset"), set from how far the clock drifted between two
// times GPS has set it. Every such time is written to IC-705\RTC_SYNC.TXT; the correction is taken from that file.
#ifndef RTCCAL_H
#define RTCCAL_H
#include <stdint.h>
enum { RTC_AT = 0x2e700, RTC_LINE = 80 };
typedef struct {
    // The records of the file that belong to the clock as it is: one mark in the chip, one correction.
    int32_t ref_after, sum;             // ms: the clock's error after the reference; what has been set away since
    uint32_t ref_min, now_min;          // minutes since 2000; ref_min 0: none
    uint8_t id;                         // the mark: gone when the clock is set by hand or has lost its battery
    int8_t reg;
    // This run.
    int32_t off;                        // ms: GPS less the clock, at the last comparison
    uint32_t set_at;                    // ms tick of the last setting
    // The record on its way to the card.
    int32_t before;
    int32_t after;
    int16_t ppm;                        // tenths; 0: nothing was corrected from it
    uint8_t rid;
    int8_t rreg;
    uint8_t when[7];                    // the clock as it was set
    volatile uint8_t state;             // 0: none, 1: set, the comparison after it is awaited, 2: to be written
    uint8_t read, corrected;            // the file has been read; the correction was changed in this run
    uint8_t n;
    uint16_t tries;
    char line[RTC_LINE];
} RtcCal;
uint32_t rtc_minutes(const uint8_t bcd[7]);       // of the radio's clock
void cw_gps_compare(const uint8_t *t);            // Icom's two times: GPS at 0, the clock at 10
void rtc_written(void);                           // Icom has just set the clock from GPS
void cw_rtc_manual(void);                         // ... or something else has set it
void rtc_job(char *buf, unsigned size);           // the file, on the thread for files
#endif
