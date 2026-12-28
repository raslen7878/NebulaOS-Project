/* Real CPU, RAM and disk figures for the desktop widget. */
#ifndef NEBULA_SYSSTAT_H
#define NEBULA_SYSSTAT_H

#include "types.h"

#define SYSSTAT_HISTORY 48u

typedef struct {
    int cpu, ram, disk;                 /* percent, -1 = not known yet */
    int disk_in_ram;                    /* no real disk: the RAM disk */
    uint8_t history[SYSSTAT_HISTORY];   /* cpu percent, oldest first */
} sysstat_t;

/* Use instead of a bare hlt in the idle loop, so idle time is measured. */
void sysstat_idle(void);
/* Call once a second. */
void sysstat_sample(void);
/* Call from the main loop: counts the used disk space bit by bit. */
void sysstat_disk_step(void);
const sysstat_t *sysstat_get(void);

#endif
