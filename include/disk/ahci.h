/*
 *  NebulaOS AHCI (SATA) driver
 */
#ifndef NEBULA_AHCI_H
#define NEBULA_AHCI_H

#include "../types.h"
#include "ata.h"

/* scan PCI for AHCI controllers and identify the SATA disks; returns the number of disks */
int ahci_init(void);
int ahci_disk_count(void);
int ahci_disk_info(int index, ata_drive_info_t *info);

/* read count (1..128) 512-byte sectors */
int ahci_read(int index, uint32_t lba, uint32_t count, uint8_t *buffer);

/* writes work only inside [first, first + count) of that disk */
void ahci_allow_writes(int index, uint32_t first, uint32_t count);
int ahci_write(int index, uint32_t lba, uint32_t count, const uint8_t *buffer);

/* text report of what the scan found (PCI storage controllers, ports, disks) */
const char *ahci_report(void);

#endif
