/* CMOS real-time clock: a small chip on the motherboard, powered by a battery,
 * that keeps the time while the machine is off. Ports 0x70 (index) / 0x71. */
#include "../include/rtc.h"
#include "../include/io.h"

static uint8_t cmos(uint8_t reg)
{
    outb(reg, 0x70);
    return inb(0x71);
}

static void read_raw(uint8_t v[6])
{
    static const uint8_t regs[6] = { 0x00, 0x02, 0x04, 0x07, 0x08, 0x09 };
    uint32_t i, spin;

    /* wait while the chip is updating (bounded, never hang the desktop) */
    for (spin = 0; spin < 100000u && (cmos(0x0A) & 0x80u); ++spin)
        ;
    for (i = 0; i < 6u; ++i)
        v[i] = cmos(regs[i]);
}

static uint8_t bcd(uint8_t v)
{
    return (uint8_t)((v >> 4) * 10u + (v & 0x0Fu));
}

void rtc_read(rtc_time_t *out)
{
    uint8_t a[6], b[6], status, pm;
    uint32_t i, tries, same;

    /* two identical reads in a row = not caught in the middle of an update */
    read_raw(a);
    for (tries = 0; tries < 4u; ++tries) {
        read_raw(b);
        for (i = 0, same = 1; i < 6u; ++i) {
            if (a[i] != b[i])
                same = 0;
            a[i] = b[i];
        }
        if (same)
            break;
    }

    status = cmos(0x0B);
    pm = a[2] & 0x80u;
    a[2] &= 0x7Fu;
    if (!(status & 0x04u))              /* values are BCD */
        for (i = 0; i < 6u; ++i)
            a[i] = bcd(a[i]);
    if (!(status & 0x02u))              /* 12 hour mode */
        a[2] = (uint8_t)(a[2] % 12u + (pm ? 12u : 0u));

    out->second = a[0];
    out->minute = a[1];
    out->hour   = a[2];
    out->day    = a[3];
    out->month  = a[4];
    out->year   = (uint16_t)(2000u + a[5]);
}
