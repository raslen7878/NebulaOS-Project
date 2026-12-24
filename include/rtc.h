#ifndef NEBULA_RTC_H
#define NEBULA_RTC_H

#include "types.h"

typedef struct {
    uint8_t second, minute, hour;
    uint8_t day, month;
    uint16_t year;
} rtc_time_t;

/* Read the date and time from the CMOS real-time clock. */
void rtc_read(rtc_time_t *out);

#endif
