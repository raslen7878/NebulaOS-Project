/* Finds the network cards on the PCI bus. Reading only: nothing is sent. */
#ifndef NEBULA_NIC_H
#define NEBULA_NIC_H

#include "types.h"

typedef struct {
    int found;                  /* a wired card is present */
    int supported;              /* its registers can be read here */
    uint16_t vendor, device;
    const char *name;
    uint8_t mac[6];
    int mac_ok;
    const char *wifi;           /* NULL: no wireless card seen */
} nic_info_t;

/* Scans the bus the first time, then returns the same record. */
const nic_info_t *nic_get(void);
/* Cable state right now: -1 unknown, 0 unplugged, else speed in Mb/s. */
int nic_link_speed(void);
/* Lets a supported card use DMA. Returns its I/O base, 0 when there is none. */
uint16_t nic_enable_dma(void);

#endif
