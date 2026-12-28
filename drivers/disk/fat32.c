/*
 *  NebulaOS FAT32 Filesystem Driver
 *
 *  نظام ملفات FAT32 - قراءة وكتابة الملفات على القرص
 *  مستخرج من linux/fs/fat/ (fatent.c, inode.c, dir.c)
 */

#include "../../include/fs_fat32.h"
#include "../../include/disk/ata.h"
#include "../../include/string.h"

/* ============================================================
   FAT32 Structures (من FAT32 spec)
   ============================================================ */

/* Boot Sector (sector 0) */
typedef struct {
    uint8_t  jump_boot[3];          /* 0x00: EB 58 90 */
    uint8_t  oem_name[8];           /* 0x03: "MSWIN4.1" */
    uint16_t bytes_per_sector;      /* 0x0B: عادة 512 */
    uint8_t  sectors_per_cluster;   /* 0x0D */
    uint16_t reserved_sectors;      /* 0x0E */
    uint8_t  fat_count;             /* 0x10 */
    uint16_t root_entry_count;      /* 0x11: 0 لـ FAT32 */
    uint16_t total_sectors_16;      /* 0x13: 0 لـ FAT32 */
    uint8_t  media_type;            /* 0x15 */
    uint16_t fat_size_16;           /* 0x16: 0 لـ FAT32 */
    uint16_t sectors_per_track;     /* 0x18 */
    uint16_t heads;                 /* 0x1A */
    uint32_t hidden_sectors;        /* 0x1C */
    uint32_t total_sectors_32;      /* 0x20 */
    uint32_t fat_size_32;           /* 0x24 */
    uint16_t ext_flags;             /* 0x28 */
    uint16_t fs_version;            /* 0x2A */
    uint32_t root_cluster;          /* 0x2C */
    uint16_t fs_info_sector;        /* 0x30 */
    uint16_t backup_boot_sector;    /* 0x32 */
    uint8_t  reserved[12];          /* 0x34 */
    uint8_t  drive_number;          /* 0x40 */
    uint8_t  nt_flags;              /* 0x41 */
    uint8_t  signature;             /* 0x42: 0x29 */
    uint32_t volume_id;             /* 0x43 */
    uint8_t  volume_label[11];      /* 0x47 */
    uint8_t  fs_type[8];            /* 0x52: "FAT32   " */
} __attribute__((packed)) fat32_boot_sector_t;

/* Directory Entry */
/* (مُعرف في fs_fat32.h) */

/* ============================================================
   FAT32 Global State
   ============================================================ */
static fat32_boot_sector_t g_boot;
static uint32_t g_fat_start_sector;
static uint32_t g_volume_start_sector;
static uint32_t g_data_start_sector;
static uint32_t g_sectors_per_cluster;
static uint32_t g_root_cluster;
static uint8_t g_sector_buffer[512];
static int g_fat32_initialized = 0;
/* one-sector FAT cache and allocation hint: large files stay fast */
static uint32_t g_cached_fat_lba = 0xFFFFFFFFu;
static uint32_t g_next_free_hint = 2u;

/* ============================================================
   Helper: تحويل اسم الملف إلى FAT32 format
   ============================================================ */
static void fat32_make_name(const char *name, uint8_t *fat_name)
{
    int i;

    /* ملء بالمسافات */
    for (i = 0; i < 11; i++)
        fat_name[i] = ' ';

    /* نسخ الاسم والامتداد */
    int dot_pos = -1;
    int len = 0;
    while (name[len]) {
        if (name[len] == '.')
            dot_pos = len;
        len++;
    }

    /* الاسم (حتى 8 أحرف) */
    int name_len = (dot_pos >= 0) ? dot_pos : len;
    if (name_len > 8) name_len = 8;
    for (i = 0; i < name_len; i++) {
        char c = name[i];
        if (c >= 'a' && c <= 'z')
            c = c - 'a' + 'A';
        fat_name[i] = c;
    }

    /* الامتداد (حتى 3 أحرف) */
    if (dot_pos >= 0) {
        int ext_len = len - dot_pos - 1;
        if (ext_len > 3) ext_len = 3;
        for (i = 0; i < ext_len; i++) {
            char c = name[dot_pos + 1 + i];
            if (c >= 'a' && c <= 'z')
                c = c - 'a' + 'A';
            fat_name[8 + i] = c;
        }
    }
}

/* ============================================================
   Helper: قراءة قطاع من القرص
   ============================================================ */
static int read_sector(uint32_t lba, uint8_t *buffer)
{
    return ata_read_sector(0, g_volume_start_sector + lba, buffer);
}

/* Writing to a real disk is only allowed on a volume labelled NEBULA (or on the
   RAM boot image).  Any other FAT32 partition is mounted read-only, so a disk
   with somebody's data on it can never be damaged by mistake. */
static int g_writable;
extern void serial_write_line(const char *);

uint32_t fat32_volume_start(void) { return g_volume_start_sector; }
int fat32_is_writable(void)       { return g_writable; }

static int write_sector(uint32_t lba, const uint8_t *buffer)
{
    if (!g_writable)
        return -1;
    return ata_write_sector(0, g_volume_start_sector + lba, buffer);
}

/* ============================================================
   Helper: قراءة cluster إلى buffer
   ============================================================ */
static int read_cluster(uint32_t cluster, uint8_t *buffer)
{
    uint32_t sector = g_data_start_sector + (cluster - 2) * g_sectors_per_cluster;
    int i;

    for (i = 0; i < (int)g_sectors_per_cluster; i++) {
        if (read_sector(sector + i, buffer + i * 512) < 0)
            return -1;
    }

    return 0;
}

/* ============================================================
   Helper: قراءة FAT entry
   ============================================================ */
static uint32_t fat32_get_fat_entry(uint32_t cluster)
{
    /* حساب موقع FAT entry */
    uint32_t fat_sector = g_fat_start_sector + (cluster * 4) / 512;
    uint32_t fat_offset = (cluster * 4) % 512;

    if (fat_sector != g_cached_fat_lba) {
        g_cached_fat_lba = 0xFFFFFFFFu;
        if (read_sector(fat_sector, g_sector_buffer) < 0)
            return 0xFFFFFFFF;
        g_cached_fat_lba = fat_sector;
    }

    uint32_t entry = *(uint32_t *)(g_sector_buffer + fat_offset);
    return entry & 0x0FFFFFFF;  /* FAT32 uses 28 bits */
}

/* ============================================================
   Helper: مقارنة أسماء الملفات
   ============================================================ */
static int fat32_name_match(const uint8_t *fat_name, const char *name)
{
    uint8_t expected[11];
    fat32_make_name(name, expected);

    int i;
    for (i = 0; i < 11; i++) {
        if (fat_name[i] != expected[i])
            return 0;
    }
    return 1;
}

/* The BPB label at offset 0x52 is "FAT32   ". The old test looked one byte
 * too far; it is still accepted so a disk that mounted before keeps mounting. */
static int fat32_type_ok(const uint8_t *type)
{
    return type[0] == 'F' && ((type[3] == '3' && type[4] == '2') ||
                              (type[4] == '3' && type[5] == '2'));
}

/* Is the sector at lba the boot sector of a FAT32 volume labelled NEBULA? */
static int vbr_is_nebula(uint32_t lba)
{
    uint8_t sec[512];
    fat32_boot_sector_t b;

    if (lba == 0 || ata_read_sector(0, lba, sec) < 0)
        return 0;
    memcpy(&b, sec, sizeof(b));
    return b.bytes_per_sector == 512 && b.sectors_per_cluster > 0 &&
           fat32_type_ok(b.fs_type) &&
           memcmp(b.volume_label, "NEBULA     ", 11) == 0;
}

/* Finds the FAT32 partition labelled NEBULA on drive 0, in the MBR (4 entries) or in
   the GPT (up to 128 entries).  Returns its first sector, 0 when there is none,
   and stores the size the partition table gives it in *size. */
static uint32_t find_nebula_partition(const uint8_t *mbr, uint32_t *size)
{
    uint8_t sec[512];
    int i;

    if (mbr[450] == 0xEE) {                 /* protective MBR: the disk is GPT */
        uint32_t entries, esize, per_sec, n, lba_lo, lba_hi, end_lo, end_hi;
        uint64_t table;
        if (ata_read_sector(0, 1, sec) < 0 || memcmp(sec, "EFI PART", 8) != 0)
            return 0;
        table = *(uint64_t *)(void *)(sec + 72);
        entries = *(uint32_t *)(void *)(sec + 80);
        esize = *(uint32_t *)(void *)(sec + 84);
        if (esize < 128 || esize > 512 || (esize & (esize - 1)) || table > 0xFFFFFFFFull)
            return 0;
        if (entries > 128)
            entries = 128;
        per_sec = 512u / esize;
        for (n = 0; n < entries; n++) {
            const uint8_t *e;
            uint32_t j;
            if (n % per_sec == 0 &&
                ata_read_sector(0, (uint32_t)table + n / per_sec, sec) < 0)
                return 0;
            e = sec + (n % per_sec) * esize;
            for (j = 0; j < 16 && e[j] == 0; j++) {}
            if (j == 16)
                continue;                   /* unused entry */
            lba_lo = *(const uint32_t *)(const void *)(e + 32);
            lba_hi = *(const uint32_t *)(const void *)(e + 36);
            end_lo = *(const uint32_t *)(const void *)(e + 40);   /* last sector */
            end_hi = *(const uint32_t *)(const void *)(e + 44);
            if (lba_hi == 0 && vbr_is_nebula(lba_lo)) {
                *size = end_hi ? 0xFFFFFFFFu :
                        end_lo >= lba_lo ? end_lo - lba_lo + 1u : 0u;
                return lba_lo;
            }
        }
        return 0;
    }
    for (i = 0; i < 4; i++) {
        const uint8_t *e = mbr + 446 + i * 16;
        uint32_t lba = *(const uint32_t *)(const void *)(e + 8);
        uint8_t type = e[4];
        if (type == 0 || type == 0x05 || type == 0x0F || type == 0x85)
            continue;
        if (vbr_is_nebula(lba)) {
            *size = *(const uint32_t *)(const void *)(e + 12);
            return lba;
        }
    }
    return 0;
}

/* ============================================================
   fat32_init - تهيئة نظام الملفات
   require_nebula: only mount a volume labelled NEBULA (used for SATA disks: a
   Windows disk has other FAT32 volumes, for example the EFI partition).
   ============================================================ */
static int fat32_mount(int require_nebula)
{
    int ret;
    uint8_t raw_sector[512];
    uint32_t partition_start = 0;
    uint32_t partition_size = 0xFFFFFFFFu;     /* no partition table: no limit */
    extern void serial_write_line(const char *);
    extern void serial_write_hex(uint32_t);

    /* قراءة boot sector */
    g_volume_start_sector = 0;
    g_cached_fat_lba = 0xFFFFFFFFu;
    g_next_free_hint = 2u;
    ret = ata_read_sector(0, 0, raw_sector);
    if (ret < 0) {
        serial_write_line("[fat32] read_sector(0) failed");
        return -1;
    }

    memcpy(&g_boot, raw_sector, sizeof(g_boot));
    if (!(g_boot.bytes_per_sector == 512 && g_boot.sectors_per_cluster > 0 &&
          fat32_type_ok(g_boot.fs_type))) {
        /* MBR / GPT disk */
        int i;
        if (require_nebula) {
            partition_start = find_nebula_partition(raw_sector, &partition_size);
        } else {
            for (i = 0; i < 4; ++i) {
                uint8_t *entry = raw_sector + 446 + i * 16;
                uint8_t type = entry[4];
                if (type == 0x0B || type == 0x0C) {
                    partition_start = *(uint32_t *)(entry + 8);
                    partition_size = *(uint32_t *)(entry + 12);
                    break;
                }
            }
        }
        if (!partition_start)
            return -2;
        g_volume_start_sector = partition_start;
        if (read_sector(0, (uint8_t *)&g_boot) < 0)
            return -1;
    }

    /* التحقق من FAT32 */
    if (!fat32_type_ok(g_boot.fs_type)) {
        serial_write_line("[fat32] not FAT32 filesystem");
        return -2;  /* ليس FAT32 */
    }

    /* استخراج المعلومات */
    if (g_boot.bytes_per_sector != 512 || g_boot.sectors_per_cluster == 0 ||
        g_boot.sectors_per_cluster > 32 || g_boot.fat_count == 0 ||
        g_boot.fat_count > 2 || g_boot.fat_size_32 == 0 ||
        g_boot.total_sectors_32 == 0 ||
        g_boot.reserved_sectors >= g_boot.total_sectors_32 ||
        g_boot.fat_size_32 >
            (g_boot.total_sectors_32 - g_boot.reserved_sectors) /
                g_boot.fat_count)
        return -2;
    g_sectors_per_cluster = g_boot.sectors_per_cluster;
    g_root_cluster = g_boot.root_cluster;
    g_fat_start_sector = g_boot.reserved_sectors;
    g_data_start_sector = g_boot.reserved_sectors +
                          (g_boot.fat_size_32 * g_boot.fat_count);
    if (g_data_start_sector >= g_boot.total_sectors_32 ||
        g_root_cluster >=
            (g_boot.total_sectors_32 - g_data_start_sector) /
                g_sectors_per_cluster + 2u)
        return -2;

    if (require_nebula && memcmp(g_boot.volume_label, "NEBULA     ", 11) != 0)
        return -2;
    g_writable = ata_image_active() ||
                 memcmp(g_boot.volume_label, "NEBULA     ", 11) == 0;
    /* A volume that claims to be bigger than its partition would let writes
       land in whatever comes next on the disk. */
    if (g_writable && !ata_image_active() &&
        g_boot.total_sectors_32 > partition_size) {
        g_writable = 0;
        serial_write_line("[fat32] volume is bigger than its partition");
    }
    if (g_writable && ata_ahci_active())
        ata_ahci_allow_writes(partition_start, g_boot.total_sectors_32);
    g_fat32_initialized = 1;
    serial_write_line("[fat32] initialized successfully");
    if (!g_writable)
        serial_write_line("[fat32] mounted READ-ONLY");

    return 0;
}

/* Mounts the volume on drive 0.  When the IDE disk has no FAT32 volume (a normal
   PC: NTFS, AHCI/NVMe, or no IDE at all) and GRUB loaded a disk image as a
   module, drive 0 becomes that image and the mount is tried again. */
int fat32_init(void)
{
    /* ata_init() may already have made a SATA disk drive 0: then only NEBULA */
    int ret = fat32_mount(ata_ahci_active());

    /* no FAT32 on the IDE disk: look at the SATA disks (AHCI, read only) */
    if (ret != 0 && ata_ahci_count() > 0) {
        int i;
        for (i = 0; i < ata_ahci_count() && ret != 0; i++) {
            ata_ahci_use(i);
            ret = fat32_mount(1);
            if (ret != 0)
                serial_write_line("[fat32] no FAT32 volume labelled NEBULA on this SATA disk");
        }
        if (ret != 0)
            ata_ahci_use(-1);
    }
    if (ret != 0 && ata_image_available() && !ata_image_active()) {
        serial_write_line("[fat32] no FAT32 volume on the disk: trying the boot image");
        ata_image_use(1);
        ret = fat32_mount(0);
        if (ret != 0)
            ata_image_use(0);
    }
    return ret;
}

/* ============================================================
   fat32_read_file - قراءة ملف من القرص
   ============================================================ */
int fat32_read_file(const char *path, char *buffer, int max_size)
{
    if (!g_fat32_initialized)
        return -1;

    /* إيجاد الملف في الدليل الجذري */
    uint32_t cluster = g_root_cluster;

    /* تحليل المسار للحصول على اسم الملف */
    const char *fname = path;
    const char *p = path;
    while (*p) {
        if (*p == '/')
            fname = p + 1;
        p++;
    }

    if (fname[0] == '\0')
        return -2;  /* مسار فارغ */

    /* البحث في الدليل الجذري */
    while (cluster < 0x0FFFFFF8 && cluster >= 2) {
        uint8_t cluster_data[512 * 32];  /* cluster واحد */
        if (read_cluster(cluster, cluster_data) < 0)
            return -3;

        /* فحص كل directory entry في الـ cluster */
        fat32_direntry_t *entries = (fat32_direntry_t *)cluster_data;
        int entries_per_cluster = (512 * g_sectors_per_cluster) / sizeof(fat32_direntry_t);
        int i;

        for (i = 0; i < entries_per_cluster; i++) {
            /* نهاية الدليل */
            if (entries[i].name[0] == 0x00)
                return -4;  /* الملف غير موجود */

            /* entry محذوف */
            if (entries[i].name[0] == 0xE5)
                continue;

            /* مقارنة الاسم */
            if (fat32_name_match(entries[i].name, fname)) {
                /* وجدنا الملف! قراءته */
                uint32_t file_cluster = entries[i].cluster_low |
                                       ((uint32_t)entries[i].cluster_high << 16);
                uint32_t file_size = entries[i].file_size;

                /* قراءة الملف cluster by cluster */
                uint32_t bytes_read = 0;
                while (file_cluster < 0x0FFFFFF8 && bytes_read < file_size) {
                    uint8_t *cluster_buf = cluster_data;
                    read_cluster(file_cluster, cluster_buf);

                    uint32_t to_read = file_size - bytes_read;
                    if (to_read > (uint32_t)(512 * g_sectors_per_cluster))
                        to_read = 512 * g_sectors_per_cluster;

                    /* keep one byte for the terminating zero */
                    if (bytes_read + to_read > (uint32_t)max_size - 1u)
                        to_read = (uint32_t)max_size - 1u - bytes_read;
                    if (to_read == 0)
                        break;

                    memcpy(buffer + bytes_read, cluster_buf, to_read);
                    bytes_read += to_read;

                    /* cluster التالي */
                    file_cluster = fat32_get_fat_entry(file_cluster);
                }

                buffer[bytes_read] = '\0';
                return bytes_read;
            }
        }

        /* cluster التالي في الدليل */
        cluster = fat32_get_fat_entry(cluster);
    }

    return -4;  /* الملف غير موجود */
}

static int fat32_set_fat_entry(uint32_t cluster, uint32_t value)
{
    uint32_t fat_sector = g_fat_start_sector + (cluster * 4u) / 512u;
    uint32_t fat_offset = (cluster * 4u) % 512u;
    uint32_t copy;
    uint8_t sector[512];

    g_cached_fat_lba = 0xFFFFFFFFu;
    for (copy = 0; copy < g_boot.fat_count; ++copy) {
        uint32_t lba = fat_sector + copy * g_boot.fat_size_32;
        if (read_sector(lba, sector) < 0)
            return -1;
        *(uint32_t *)(sector + fat_offset) = value;
        if (write_sector(lba, sector) < 0)
            return -1;
    }
    return 0;
}

static void fat32_free_chain(uint32_t cluster)
{
    uint32_t guard = 0;
    while (cluster >= 2u && cluster < 0x0FFFFFF8u && guard++ < 0x100000u) {
        uint32_t next = fat32_get_fat_entry(cluster);
        if (fat32_set_fat_entry(cluster, 0u) < 0)
            return;
        cluster = next;
    }
}

static uint32_t fat32_allocate_cluster(void)
{
    uint32_t data_sectors = g_boot.total_sectors_32 - g_data_start_sector;
    uint32_t max_cluster = data_sectors / g_sectors_per_cluster + 1u;
    uint32_t cluster;
    uint32_t tried;
    uint8_t zero_sector[512];

    memset(zero_sector, 0, sizeof(zero_sector));
    cluster = g_next_free_hint;
    for (tried = 2u; tried <= max_cluster; ++tried, ++cluster) {
        if (cluster < 2u || cluster > max_cluster)
            cluster = 2u;
        if (fat32_get_fat_entry(cluster) == 0u) {
            uint32_t i;
            if (fat32_set_fat_entry(cluster, 0x0FFFFFFFu) < 0)
                return 0;
            for (i = 0; i < g_sectors_per_cluster; ++i) {
                uint32_t lba = g_data_start_sector +
                               (cluster - 2u) * g_sectors_per_cluster + i;
                if (write_sector(lba, zero_sector) < 0) {
                    (void)fat32_set_fat_entry(cluster, 0u);
                    return 0;
                }
            }
            g_next_free_hint = cluster + 1u;
            return cluster;
        }
    }
    return 0;
}

static int fat32_valid_short_name(const char *name)
{
    int base = 0, ext = 0, seen_dot = 0;
    if (!name || !name[0])
        return 0;
    while (*name) {
        char c = *name++;
        if (c == '.') {
            if (seen_dot || base == 0)
                return 0;
            seen_dot = 1;
        } else if (c == '/' || c == '\\' || c == ' ' || c < 0x21 || c > 0x7E) {
            return 0;
        } else if (seen_dot) {
            if (++ext > 3)
                return 0;
        } else if (++base > 8) {
            return 0;
        }
    }
    return base > 0;
}

/* Write or replace a file in the FAT32 root directory (8.3 names). */
int fat32_write_file(const char *path, const char *buffer, int size)
{
    const char *name;
    const char *p;
    uint8_t wanted[11];
    uint32_t dir_cluster;
    uint32_t dir_guard = 0;
    uint32_t entry_sector = 0;
    int entry_slot = -1;
    int found = 0;
    fat32_direntry_t old_entry;
    fat32_direntry_t new_entry;
    uint32_t first_new = 0, previous = 0;
    uint32_t old_cluster = 0;
    uint32_t cluster_bytes;
    uint32_t required_clusters;
    uint32_t written = 0;

    if (!g_fat32_initialized || !path || (!buffer && size != 0) || size < 0)
        return -1;
    name = path;
    for (p = path; *p; ++p)
        if (*p == '/')
            name = p + 1;
    if (!fat32_valid_short_name(name))
        return -1;
    fat32_make_name(name, wanted);

    dir_cluster = g_root_cluster;
    memset(&old_entry, 0, sizeof(old_entry));
    while (dir_cluster >= 2u && dir_cluster < 0x0FFFFFF8u &&
           dir_guard++ < 0x100000u && !found) {
        uint8_t cluster_data[512 * 32];
        int entries_per_cluster = (512 * (int)g_sectors_per_cluster) /
                                  (int)sizeof(fat32_direntry_t);
        int i;
        if (read_cluster(dir_cluster, cluster_data) < 0)
            return -1;
        for (i = 0; i < entries_per_cluster; ++i) {
            fat32_direntry_t *entry = (fat32_direntry_t *)cluster_data + i;
            if (entry->name[0] == 0x00 || entry->name[0] == 0xE5) {
                if (entry_slot < 0) {
                    entry_slot = i;
                    entry_sector = g_data_start_sector +
                        (dir_cluster - 2u) * g_sectors_per_cluster +
                        (uint32_t)i / 16u;
                }
                if (entry->name[0] == 0x00)
                    break;
                continue;
            }
            if (entry->attributes & FAT32_ATTR_VOLUME_ID)
                continue;
            if (memcmp(entry->name, wanted, 11) == 0) {
                if (entry->attributes & FAT32_ATTR_DIRECTORY)
                    return -1;
                old_entry = *entry;
                entry_slot = i;
                entry_sector = g_data_start_sector +
                    (dir_cluster - 2u) * g_sectors_per_cluster +
                    (uint32_t)i / 16u;
                found = 1;
                break;
            }
        }
        if (!found) {
            uint32_t next = fat32_get_fat_entry(dir_cluster);
            if (next >= 0x0FFFFFF8u)
                break;
            dir_cluster = next;
        }
    }
    if (entry_slot < 0)
        return -1; /* root directory is full */

    cluster_bytes = 512u * g_sectors_per_cluster;
    required_clusters = size == 0 ? 0u :
        ((uint32_t)size + cluster_bytes - 1u) / cluster_bytes;
    while (required_clusters--) {
        uint32_t cluster = fat32_allocate_cluster();
        if (!cluster) {
            fat32_free_chain(first_new);
            return -1;
        }
        if (!first_new)
            first_new = cluster;
        if (previous && fat32_set_fat_entry(previous, cluster) < 0) {
            fat32_free_chain(first_new);
            return -1;
        }
        previous = cluster;
    }

    {
        uint32_t cluster = first_new;
        while (cluster && written < (uint32_t)size) {
            uint32_t sector_index;
            for (sector_index = 0; sector_index < g_sectors_per_cluster &&
                 written < (uint32_t)size; ++sector_index) {
                uint8_t sector[512];
                uint32_t amount = (uint32_t)size - written;
                uint32_t lba = g_data_start_sector +
                    (cluster - 2u) * g_sectors_per_cluster + sector_index;
                if (amount > sizeof(sector)) amount = sizeof(sector);
                memset(sector, 0, sizeof(sector));
                memcpy(sector, buffer + written, amount);
                if (write_sector(lba, sector) < 0) {
                    fat32_free_chain(first_new);
                    return -1;
                }
                written += amount;
            }
            if (written < (uint32_t)size)
                cluster = fat32_get_fat_entry(cluster);
            else
                break;
        }
    }

    if (found)
        new_entry = old_entry;
    else {
        memset(&new_entry, 0, sizeof(new_entry));
        memcpy(new_entry.name, wanted, 8);
        memcpy(new_entry.ext, wanted + 8, 3);
        new_entry.attributes = FAT32_ATTR_ARCHIVE;
    }
    new_entry.cluster_low = (uint16_t)(first_new & 0xFFFFu);
    new_entry.cluster_high = (uint16_t)(first_new >> 16);
    new_entry.file_size = (uint32_t)size;
    {
        uint8_t sector[512];
        uint32_t offset = ((uint32_t)entry_slot % 16u) * 32u;
        if (read_sector(entry_sector, sector) < 0) {
            fat32_free_chain(first_new);
            return -1;
        }
        memcpy(sector + offset, &new_entry, sizeof(new_entry));
        if (write_sector(entry_sector, sector) < 0) {
            fat32_free_chain(first_new);
            return -1;
        }
    }
    if (found) {
        old_cluster = old_entry.cluster_low |
                      ((uint32_t)old_entry.cluster_high << 16);
        if (old_cluster >= 2u && old_cluster != first_new)
            fat32_free_chain(old_cluster);
    }
    return size;
}

/* ============================================================
   fat32_list_dir - قراءة محتويات مجلد
   ============================================================ */
int fat32_list_dir(const char *path, fat32_direntry_t *entries, int max_entries)
{
    (void)path;
    if (!g_fat32_initialized)
        return -1;

    uint32_t cluster = g_root_cluster;
    int count = 0;

    while (cluster < 0x0FFFFFF8 && cluster >= 2 && count < max_entries) {
        uint8_t cluster_data[512 * 32];
        if (read_cluster(cluster, cluster_data) < 0)
            return -1;

        fat32_direntry_t *dir_entries = (fat32_direntry_t *)cluster_data;
        int entries_per_cluster = (512 * g_sectors_per_cluster) / sizeof(fat32_direntry_t);
        int i;

        for (i = 0; i < entries_per_cluster && count < max_entries; i++) {
            if (dir_entries[i].name[0] == 0x00)
                return count;

            if (dir_entries[i].name[0] == 0xE5)
                continue;

            memcpy(&entries[count], &dir_entries[i], sizeof(fat32_direntry_t));
            count++;
        }

        cluster = fat32_get_fat_entry(cluster);
    }

    return count;
}

/* ============================================================
   fat32_get_volume_label - الحصول على اسم الـ volume
   ============================================================ */
int fat32_get_volume_label(char *label, int max_len)
{
    if (!g_fat32_initialized)
        return -1;

    /* من boot sector */
    int i;
    for (i = 0; i < 11 && i < max_len - 1; i++) {
        label[i] = g_boot.volume_label[i];
        if (label[i] == ' ') label[i] = '\0';
    }
    label[i] = '\0';

    return 0;
}
