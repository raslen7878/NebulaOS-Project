/*
 *  NebulaOS ATA/IDE Header
 */

#ifndef NEBULA_ATA_H
#define NEBULA_ATA_H

#include "../types.h"

/* ============================================================
   Drive Information
   ============================================================ */
typedef struct {
    bool     present;         /* هل القرص موجود؟ */
    uint32_t sectors;         /* عدد القطاعات */
    uint32_t sector_size;     /* حجم القطاع */
    uint32_t size_mb;         /* الحجم بالميجابايت */
    char     model[41];       /* اسم القرص */
} ata_drive_info_t;

/* ============================================================
   API
   ============================================================ */

/* تهيئة الأقراص */
int ata_init(void);

/* قراءة قطاع واحد (512 bytes) */
int ata_read_sector(uint8_t drive, uint32_t lba, uint8_t *buffer);

/* كتابة قطاع واحد */
int ata_write_sector(uint8_t drive, uint32_t lba, const uint8_t *buffer);

/* many sectors, one command (count 1..128) */
int ata_read_sectors(uint8_t drive, uint32_t lba, uint32_t count, uint8_t *buffer);
int ata_write_sectors(uint8_t drive, uint32_t lba, uint32_t count, const uint8_t *buffer);

/* disk image loaded by GRUB as a multiboot module (RAM, read/write, lost at power off) */
int ata_image_available(void);
int ata_image_active(void);              /* drive 0 is the image */
int ata_image_use(int on);               /* 1: drive 0 = image, 0: drive 0 = IDE disk; -1 = no image */

/* SATA disks through AHCI (read only): drive 0 can be one of them */
int ata_ahci_count(void);
int ata_ahci_active(void);
void ata_ahci_allow_writes(uint32_t first, uint32_t count); /* active SATA disk */
int ata_ahci_use(int index);             /* index >= 0: drive 0 = that disk, -1: IDE; -1 result = invalid */

/* تعريف القرص */
int ata_identify(uint8_t drive, ata_drive_info_t *info);

/* معلومات القرص */
const ata_drive_info_t *ata_get_info(uint8_t drive);

#endif /* NEBULA_ATA_H */
