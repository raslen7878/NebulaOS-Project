/*
 *  NebulaOS ATA/IDE Disk Driver
 *
 *  قيادة أقراص ATA/IDE عبر المنافذ 0x1F0-0x1F7
 *  مستخرج من linux/drivers/ata/libata-core.c + linux/drivers/ide/ide-io.c
 */

#include "../../include/disk/ata.h"
#include "../../include/io.h"
#include "../../include/types.h"
#include "../../include/string.h"
#include "../../include/multiboot.h"
#include "../../include/disk/ahci.h"
#include <stdint.h>
#include <stddef.h>

extern void serial_write(const char *);
extern void serial_write_dec(uint32_t);

/* ============================================================
   ATA Ports (من Intel ICH datasheet)
   ============================================================ */
#define ATA_PRIMARY_DATA        0x1F0   /* بيانات القرص */
#define ATA_PRIMARY_ERROR       0x1F1   /* سجل الأخطاء */
#define ATA_PRIMARY_SECCOUNT    0x1F2   /* عدد القطاعات */
#define ATA_PRIMARY_LBA_LOW     0x1F3   /* LBA low byte */
#define ATA_PRIMARY_LBA_MID     0x1F4   /* LBA mid byte */
#define ATA_PRIMARY_LBA_HIGH    0x1F5   /* LBA high byte */
#define ATA_PRIMARY_DRIVE       0x1F6   /* اختيار القرص + LBA */
#define ATA_PRIMARY_STATUS      0x1F7   /* حالة القرص */
#define ATA_PRIMARY_COMMAND     0x1F7   /* أمر القرص (كتابة) */

#define ATA_PRIMARY_CONTROL     0x3F6   /* سجل التحكم */

/* ============================================================
   ATA Commands (من ATA/ATAPI spec T13)
   ============================================================ */
#define ATA_CMD_READ_SECTORS    0x20    /* قراءة قطاعات */
#define ATA_CMD_WRITE_SECTORS   0x30    /* كتابة قطاعات */
#define ATA_CMD_IDENTIFY        0xEC    /* تعريف القرص */
#define ATA_CMD_CACHE_FLUSH     0xE7    /* تفريغ الكاش */

/* ============================================================
   ATA Status Bits (من ATA spec)
   ============================================================ */
#define ATA_SR_BSY  0x80   /* Busy - القرص مشغول */
#define ATA_SR_DRQ  0x08   /* Data Request - البيانات جاهزة */
#define ATA_SR_DF   0x20   /* Drive Write Fault */
#define ATA_SR_ERR  0x01   /* Error */

/* ============================================================
   ATA Drive Selection
   ============================================================ */
#define ATA_MASTER  0xE0   /* قرص رئيسي */
#define ATA_SLAVE   0xF0   /* قرص فرعي */
#define ATA_LBA     0x40   /* وضع LBA */

/* ============================================================
   Global State
   ============================================================ */
static ata_drive_info_t g_drives[2];   /* master + slave */
static int g_drive_count = 0;

/* ============================================================
   Boot image: a disk image that GRUB loaded into RAM as a multiboot module.
   It works on any PC (no disk or USB driver needed) and is used as drive 0
   when there is no usable IDE disk.  Its contents live in RAM: writes work
   but are lost at power off.
   ============================================================ */
static uint8_t *g_img;                 /* start of the module, 0 = none */
static uint32_t g_img_sectors;
static int g_use_img;                  /* drive 0 is the image */
static int g_ahci_sel = -1;            /* drive 0 is this AHCI (SATA) disk */
static ata_drive_info_t g_img_info;

static void ata_image_find(void)
{
    const multiboot_info_t *info = multiboot_info();
    const multiboot_module_t *mods;
    uint32_t i;

    g_img = 0;
    g_img_sectors = 0;
    if (!info || !(info->flags & MULTIBOOT_INFO_FLAG_MODULES) ||
        !info->mods_addr || !info->mods_count || info->mods_count > 64u)
        return;
    mods = (const multiboot_module_t *)(uintptr_t)info->mods_addr;
    for (i = 0; i < info->mods_count; i++) {
        const uint8_t *m = (const uint8_t *)(uintptr_t)mods[i].mod_start;
        uint32_t len = mods[i].mod_end > mods[i].mod_start ?
                       mods[i].mod_end - mods[i].mod_start : 0;
        /* a disk image: at least 64 KB, with the 0x55AA boot signature in sector 0 */
        if (len >= 65536u && m[510] == 0x55 && m[511] == 0xAA) {
            g_img = (uint8_t *)(uintptr_t)mods[i].mod_start;
            g_img_sectors = len / 512u;
            memset(&g_img_info, 0, sizeof(g_img_info));
            g_img_info.present = true;
            g_img_info.sectors = g_img_sectors;
            g_img_info.sector_size = 512;
            g_img_info.size_mb = g_img_sectors / 2048u;
            strcpy(g_img_info.model, "NebulaOS boot image (RAM)");
            return;
        }
    }
}

int ata_image_available(void) { return g_img != 0; }
int ata_image_active(void)    { return g_use_img; }

/* AHCI disks (SATA, read only): select one as drive 0, or -1 for the IDE disk */
int ata_ahci_count(void)  { return ahci_disk_count(); }
int ata_ahci_active(void) { return g_ahci_sel >= 0; }
void ata_ahci_allow_writes(uint32_t first, uint32_t count)
{
    ahci_allow_writes(g_ahci_sel, first, count);
}
int ata_ahci_use(int index)
{
    if (index >= ahci_disk_count())
        return -1;
    g_ahci_sel = index;
    if (index >= 0) {
        ata_drive_info_t inf;
        g_use_img = 0;
        (void)ahci_disk_info(index, &inf);
        serial_write("[ata] drive 0 is SATA disk ");
        serial_write(inf.model);
        serial_write(" (AHCI)\n");
    }
    return 0;
}

/* make drive 0 the boot image (1) or the IDE disk (0); -1 when there is no image */
int ata_image_use(int on)
{
    if (on && !g_img)
        return -1;
    g_use_img = on ? 1 : 0;
    if (on)
        g_ahci_sel = -1;
    if (on) {
        serial_write("[ata] drive 0 is the boot image from the multiboot module (");
        serial_write_dec(g_img_sectors / 2048u);
        serial_write(" MB, in RAM)\n");
    }
    return 0;
}

static int ata_image_io(uint32_t lba, uint32_t count, uint8_t *buf, int write)
{
    if (count == 0 || lba >= g_img_sectors || count > g_img_sectors - lba)
        return -1;
    if (write)
        memcpy(g_img + (size_t)lba * 512u, buf, (size_t)count * 512u);
    else
        memcpy(buf, g_img + (size_t)lba * 512u, (size_t)count * 512u);
    return 0;
}

/* block transfers: one command moves many sectors */
static inline void ata_insw(uint16_t port, void *addr, uint32_t cnt)
{
    __asm__ volatile("cld; rep insw" : "+D"(addr), "+c"(cnt) : "d"(port) : "memory");
}
static inline void ata_outsw(uint16_t port, const void *addr, uint32_t cnt)
{
    __asm__ volatile("cld; rep outsw" : "+S"(addr), "+c"(cnt) : "d"(port) : "memory");
}

/* ============================================================
   ata_wait_ready - الانتظار حتى يصبح القرص جاهزاً
   (مستخرج من libata-core.c - ata_wait_ready)
   ============================================================ */
static int ata_wait_ready(void)
{
    extern void serial_write_line(const char *);
    
    /* انتظار حتى ي clears BSY bit */
    int timeout = 100000;
    while (timeout-- > 0) {
        uint8_t status = inb(ATA_PRIMARY_STATUS);
        if (!(status & ATA_SR_BSY))
            break;
        /* تأخير بسيط */
        int i;
        for (i = 0; i < 100; i++);
    }

    if (timeout <= 0) {
        serial_write_line("[ata] wait_ready: timeout");
        return -1;  /* timeout */
    }

    /* التحقق من عدم وجود خطأ */
    uint8_t status = inb(ATA_PRIMARY_STATUS);
    if (status & ATA_SR_ERR) {
        serial_write_line("[ata] wait_ready: error");
        return -2;  /* error */
    }

    return 0;
}

/* ============================================================
   ata_wait_drq - الانتظار حتى تكون البيانات جاهزة
   (مستخرج من ide-io.c - ide_wait_drq)
   ============================================================ */
static int ata_wait_drq(void)
{
    int timeout = 100000;
    while (timeout-- > 0) {
        uint8_t status = inb(ATA_PRIMARY_STATUS);
        if (status & ATA_SR_DRQ)
            break;
        int i;
        for (i = 0; i < 100; i++);
    }

    return (timeout > 0) ? 0 : -1;
}

/* ============================================================
   ata_select_drive - اختيار القرص
   ============================================================ */
static void ata_select_drive(uint8_t drive, uint32_t lba)
{
    uint8_t drive_select = (drive == 0) ? ATA_MASTER : ATA_SLAVE;
    drive_select |= ATA_LBA;

    /* إرسال LBA */
    outb((uint8_t)((lba >> 0) & 0xFF), ATA_PRIMARY_LBA_LOW);
    outb((uint8_t)((lba >> 8) & 0xFF), ATA_PRIMARY_LBA_MID);
    outb((uint8_t)((lba >> 16) & 0xFF), ATA_PRIMARY_LBA_HIGH);

    /* إرسال drive select + LBA bits 24-27 */
    drive_select |= (uint8_t)((lba >> 24) & 0x0F);
    outb(drive_select, ATA_PRIMARY_DRIVE);
}

/* ============================================================
   ata_read_sector - قراءة قطاع واحد (512 bytes)
   (مستخرج من libata-core.c - ata_sff_qc_issue)
   ============================================================ */
int ata_read_sector(uint8_t drive, uint32_t lba, uint8_t *buffer)
{
    if (drive >= 2)
        return -1;
    if (drive == 0 && g_ahci_sel >= 0)
        return ahci_read(g_ahci_sel, lba, 1, buffer);
    if (drive == 0 && g_use_img)
        return ata_image_io(lba, 1, buffer, 0);

    /* الانتظار حتى القرص جاهز */
    if (ata_wait_ready() < 0)
        return -2;

    /* إرسال عدد القطاعات = 1 */
    outb(1, ATA_PRIMARY_SECCOUNT);

    /* اختيار القرص + LBA */
    ata_select_drive(drive, lba);

    /* إرسال أمر القراءة */
    outb(ATA_CMD_READ_SECTORS, ATA_PRIMARY_COMMAND);

    /* الانتظار حتى البيانات جاهزة */
    if (ata_wait_drq() < 0)
        return -3;

    /* قراءة 512 bytes = 256 words */
    ata_insw(ATA_PRIMARY_DATA, buffer, 256);

    return 0;
}

/* wait for BSY to clear; with need_drq also for the data request.
 * 0 ok, -1 timeout, -2 drive error */
static int ata_wait_data(int need_drq)
{
    int timeout = 100000;
    while (timeout-- > 0) {
        uint8_t st = inb(ATA_PRIMARY_STATUS);
        if (!(st & ATA_SR_BSY)) {
            if (st & (ATA_SR_ERR | ATA_SR_DF))
                return -2;
            if (!need_drq || (st & ATA_SR_DRQ))
                return 0;
        }
        { int i; for (i = 0; i < 100; i++); }
    }
    return -1;
}

static void ata_delay_400ns(void)
{
    inb(ATA_PRIMARY_CONTROL); inb(ATA_PRIMARY_CONTROL);
    inb(ATA_PRIMARY_CONTROL); inb(ATA_PRIMARY_CONTROL);
}

/* read `count` (1..128) sectors with a single READ SECTORS command */
int ata_read_sectors(uint8_t drive, uint32_t lba, uint32_t count, uint8_t *buffer)
{
    uint32_t s;
    if (drive >= 2 || count == 0 || count > 128)
        return -1;
    if (drive == 0 && g_ahci_sel >= 0)
        return ahci_read(g_ahci_sel, lba, count, buffer);
    if (drive == 0 && g_use_img)
        return ata_image_io(lba, count, buffer, 0);
    /* only the IDE ports below are limited to 28-bit addresses */
    if (lba >= 0x10000000u || count > 0x10000000u - lba)
        return -1;
    if (ata_wait_ready() < 0)
        return -2;
    outb((uint8_t)count, ATA_PRIMARY_SECCOUNT);
    ata_select_drive(drive, lba);
    outb(ATA_CMD_READ_SECTORS, ATA_PRIMARY_COMMAND);
    ata_delay_400ns();
    for (s = 0; s < count; ++s) {
        if (ata_wait_data(1) < 0)
            return -3;
        ata_insw(ATA_PRIMARY_DATA, buffer + s * 512u, 256);
    }
    return 0;
}

/* write `count` (1..128) sectors with a single WRITE SECTORS command and one
 * cache flush at the end */
int ata_write_sectors(uint8_t drive, uint32_t lba, uint32_t count,
                      const uint8_t *buffer)
{
    uint32_t s;
    if (drive >= 2 || count == 0 || count > 128)
        return -1;
    if (drive == 0 && g_ahci_sel >= 0)
        return ahci_write(g_ahci_sel, lba, count, buffer);
    if (drive == 0 && g_use_img)
        return ata_image_io(lba, count, (uint8_t *)buffer, 1);
    /* only the IDE ports below are limited to 28-bit addresses */
    if (lba >= 0x10000000u || count > 0x10000000u - lba)
        return -1;
    if (ata_wait_ready() < 0)
        return -2;
    outb((uint8_t)count, ATA_PRIMARY_SECCOUNT);
    ata_select_drive(drive, lba);
    outb(ATA_CMD_WRITE_SECTORS, ATA_PRIMARY_COMMAND);
    ata_delay_400ns();
    for (s = 0; s < count; ++s) {
        if (ata_wait_data(1) < 0)
            return -3;
        ata_outsw(ATA_PRIMARY_DATA, buffer + s * 512u, 256);
    }
    if (ata_wait_data(0) < 0)
        return -4;
    outb(ATA_CMD_CACHE_FLUSH, ATA_PRIMARY_COMMAND);
    return ata_wait_ready();
}

/* ============================================================
   ata_write_sector - كتابة قطاع واحد (512 bytes)
   (مستخرج من libata-core.c - ata_sff_qc_issue)
   ============================================================ */
int ata_write_sector(uint8_t drive, uint32_t lba, const uint8_t *buffer)
{
    if (drive >= 2)
        return -1;
    if (drive == 0 && g_ahci_sel >= 0)
        return ahci_write(g_ahci_sel, lba, 1, buffer);
    if (drive == 0 && g_use_img)
        return ata_image_io(lba, 1, (uint8_t *)buffer, 1);

    /* الانتظار حتى القرص جاهز */
    if (ata_wait_ready() < 0)
        return -2;

    /* إرسال عدد القطاعات = 1 */
    outb(1, ATA_PRIMARY_SECCOUNT);

    /* اختيار القرص + LBA */
    ata_select_drive(drive, lba);

    /* إرسال أمر الكتابة */
    outb(ATA_CMD_WRITE_SECTORS, ATA_PRIMARY_COMMAND);

    /* تأخير بسيط */
    int i;
    for (i = 0; i < 1000; i++);

    /* كتابة 512 bytes = 256 words */
    for (i = 0; i < 256; i++) {
        uint16_t data = buffer[i * 2] | (buffer[i * 2 + 1] << 8);
        outw(data, ATA_PRIMARY_DATA);
    }

    /* تفريغ الكاش */
    outb(ATA_CMD_CACHE_FLUSH, ATA_PRIMARY_COMMAND);

    /* الانتظار حتى الانتهاء */
    return ata_wait_ready();
}

/* ============================================================
   ata_identify - تعريف القرص
   (مستخرج من libata-core.c - ata_dev_identify)
   ============================================================ */
int ata_identify(uint8_t drive, ata_drive_info_t *info)
{
    if (drive >= 2 || !info)
        return -1;
    if (drive == 0 && g_ahci_sel >= 0)
        return ahci_disk_info(g_ahci_sel, info);
    if (drive == 0 && g_use_img) {
        *info = g_img_info;
        return 0;
    }

    /* اختيار القرص */
    uint8_t drive_select = (drive == 0) ? ATA_MASTER : ATA_SLAVE;
    outb(drive_select, ATA_PRIMARY_DRIVE);

    /* الانتظار */
    ata_wait_ready();

    /* إرسال أمر IDENTIFY */
    outb(ATA_CMD_IDENTIFY, ATA_PRIMARY_COMMAND);

    /* الانتظار */
    if (ata_wait_drq() < 0)
        return -2;

    /* قراءة 512 bytes من بيانات التعريف */
    uint16_t identify_data[256];
    int i;
    for (i = 0; i < 256; i++) {
        identify_data[i] = inw(ATA_PRIMARY_DATA);
    }

    /* استخراج معلومات القرص (من ATA spec) */
    /* Word 0: General configuration */
    uint16_t config = identify_data[0];
    if (config == 0xFFFF)
        return -3;  /* لا يوجد قرص */

    /* Word 54-55: عدد القطاعات */
    info->sectors = identify_data[54] | ((uint32_t)identify_data[55] << 16);
    info->size_mb = (info->sectors * 512) / (1024 * 1024);

    /* Word 57-58: حجم القطاع */
    info->sector_size = identify_data[57] + (identify_data[58] << 16);
    if (info->sector_size == 0)
        info->sector_size = 512;

    /* اسم القرص (words 27-46) */
    for (i = 0; i < 20; i++) {
        uint16_t word = identify_data[27 + i];
        info->model[i * 2] = (word >> 8) & 0xFF;
        info->model[i * 2 + 1] = word & 0xFF;
    }
    info->model[40] = '\0';

    info->present = true;

    return 0;
}

/* ============================================================
   ata_init - تهيئة نظام الأقراص
   (مستخرج من libata-core.c - ata_init)
   ============================================================ */
int ata_init(void)
{
    int i;
    g_drive_count = 0;

    /* فحص القرصين */
    for (i = 0; i < 2; i++) {
        int ret = ata_identify(i, &g_drives[i]);
        if (ret == 0)
            g_drive_count++;
    }

    /* a disk image loaded by GRUB as a module (see iso/boot/grub/grub.cfg) */
    g_use_img = 0;
    g_ahci_sel = -1;
    ata_image_find();
    (void)ahci_init();                  /* SATA disks */

    /* إذا لم نجد قرص، نستخدم قرص افتراضي (للتجربة في QEMU) */
    if (g_drive_count == 0) {
        g_drives[0].present = false;
        g_drives[0].size_mb = 0;
        if (ahci_disk_count() > 0) {    /* no IDE disk: first SATA disk is drive 0 */
            ata_ahci_use(0);
            (void)ahci_disk_info(0, &g_drives[0]);
            g_drive_count = 1;
        } else if (g_img) {                    /* no IDE disk: boot from the image */
            ata_image_use(1);
            g_drives[0] = g_img_info;
            g_drive_count = 1;
        }
    }

    return g_drive_count;
}

/* ============================================================
   ata_get_info - معلومات القرص
   ============================================================ */
const ata_drive_info_t *ata_get_info(uint8_t drive)
{
    if (drive >= 2)
        return NULL;
    if (drive == 0 && g_ahci_sel >= 0) {
        static ata_drive_info_t ahci_inf;
        (void)ahci_disk_info(g_ahci_sel, &ahci_inf);
        return &ahci_inf;
    }
    if (drive == 0 && g_use_img)
        return &g_img_info;
    return &g_drives[drive];
}
